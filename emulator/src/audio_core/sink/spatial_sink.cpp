// SPDX-FileCopyrightText: Copyright 2026 totk-spatial-audio contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "audio_core/sink/spatial_sink.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <thread>
#include <string_view>
#include <unordered_map>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <avrt.h>
#include <mmdeviceapi.h>
#include <spatialaudioclient.h>
// Defines PKEY_Device_FriendlyName in this translation unit.
#include <initguid.h>
#include <propkeydef.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>
#include <sapi.h>

#include "audio_core/sink/sink_stream.h"
#include "audio_core/spatial/object_bus.h"
#include "audio_core/spatial/object_source.h"
#include "audio_core/spatial/test_source.h"
#include "common/logging.h"

namespace AudioCore::Sink {
namespace {

using Microsoft::WRL::ComPtr;

constexpr u32 SampleRate = 48000;
constexpr u32 BedChannels = 6; // Switch layout: FL FR C LFE BL BR
constexpr f32 DefaultObjectDistance = 1.0f; // meters

std::atomic<Spatial::ObjectSource*> g_object_source{nullptr};

std::string Narrow(const wchar_t* w) {
    if (!w) {
        return {};
    }
    const int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(len > 0 ? len - 1 : 0, '\0');
    if (len > 1) {
        WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), len, nullptr, nullptr);
    }
    return s;
}

std::string FriendlyName(IMMDevice* device) {
    ComPtr<IPropertyStore> props;
    if (FAILED(device->OpenPropertyStore(STGM_READ, &props))) {
        return {};
    }
    PROPVARIANT pv;
    PropVariantInit(&pv);
    std::string name;
    if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR) {
        name = Narrow(pv.pwszVal);
    }
    PropVariantClear(&pv);
    return name;
}

bool SupportsObjects(IMMDevice* device) {
    ComPtr<ISpatialAudioClient> client;
    if (FAILED(device->Activate(__uuidof(ISpatialAudioClient), CLSCTX_INPROC_SERVER, nullptr,
                                reinterpret_cast<void**>(client.GetAddressOf())))) {
        return false;
    }
    return client->IsSpatialAudioStreamAvailable(__uuidof(ISpatialAudioObjectRenderStream),
                                                 nullptr) == S_OK;
}

ComPtr<IMMDevice> FindDevice(std::string_view wanted) {
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                IID_PPV_ARGS(&enumerator)))) {
        return nullptr;
    }
    ComPtr<IMMDevice> device;
    if (!wanted.empty() && wanted != auto_device_name) {
        ComPtr<IMMDeviceCollection> devices;
        if (SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices))) {
            UINT count = 0;
            devices->GetCount(&count);
            for (UINT i = 0; i < count; ++i) {
                ComPtr<IMMDevice> d;
                if (SUCCEEDED(devices->Item(i, &d)) && FriendlyName(d.Get()) == wanted) {
                    return d;
                }
            }
        }
        LOG_WARNING(Audio_Sink, "Spatial: device '{}' not found, using default", wanted);
    }
    enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
    return device;
}

/// Speaker directions for the 7.1.4 static layout, used only to pan dynamic objects that the
/// endpoint has no free object slots for. Azimuth degrees (positive = right), elevation degrees.
struct StaticSpeaker {
    AudioObjectType type;
    f32 azimuth;
    f32 elevation;
};
constexpr std::array<StaticSpeaker, 11> OverflowSpeakers{{
    {AudioObjectType_FrontLeft, -30.0f, 0.0f},
    {AudioObjectType_FrontRight, 30.0f, 0.0f},
    {AudioObjectType_FrontCenter, 0.0f, 0.0f},
    {AudioObjectType_SideLeft, -90.0f, 0.0f},
    {AudioObjectType_SideRight, 90.0f, 0.0f},
    {AudioObjectType_BackLeft, -150.0f, 0.0f},
    {AudioObjectType_BackRight, 150.0f, 0.0f},
    {AudioObjectType_TopFrontLeft, -45.0f, 45.0f},
    {AudioObjectType_TopFrontRight, 45.0f, 45.0f},
    {AudioObjectType_TopBackLeft, -135.0f, 45.0f},
    {AudioObjectType_TopBackRight, 135.0f, 45.0f},
}};

/// Switch bed channel -> static object. The Switch's 5.1 surrounds are ITU 5.1 surrounds, which
/// sit on the side pair in a 7.1.4 layout. Mapping 1:1 with no spreading.
constexpr std::array<AudioObjectType, BedChannels> BedMap{
    AudioObjectType_FrontLeft,   AudioObjectType_FrontRight, AudioObjectType_FrontCenter,
    AudioObjectType_LowFrequency, AudioObjectType_SideLeft,  AudioObjectType_SideRight,
};

constexpr AudioObjectType StaticMask = static_cast<AudioObjectType>(
    AudioObjectType_FrontLeft | AudioObjectType_FrontRight | AudioObjectType_FrontCenter |
    AudioObjectType_LowFrequency | AudioObjectType_SideLeft | AudioObjectType_SideRight |
    AudioObjectType_BackLeft | AudioObjectType_BackRight | AudioObjectType_TopFrontLeft |
    AudioObjectType_TopFrontRight | AudioObjectType_TopBackLeft | AudioObjectType_TopBackRight);

std::array<f32, 3> SpeakerVector(const StaticSpeaker& s) {
    constexpr f32 deg = std::numbers::pi_v<f32> / 180.0f;
    const f32 az = s.azimuth * deg;
    const f32 el = s.elevation * deg;
    return {std::sin(az) * std::cos(el), std::sin(el), -std::cos(az) * std::cos(el)};
}

/// Decorrelator for extra copies (1..3) of a multi-point sound (e.g. twin waterfalls sharing one
/// mono voice). Uses a flat, non-recursive pure delay (11 / 19 / 29 ms at 48 kHz) rather than a
/// feedback all-pass filter: 100% flat frequency response (zero metallic/compressed-air coloration)
/// while breaking cross-head comb-filter phasing when two identical sources pan behind the listener.
class Decorrelator {
public:
    Decorrelator(const std::array<u32, 3>& d, f32 gain) : active{gain > 0.0f} {
        buf.assign(std::max<u32>(d[0], 1), 0.0f);
    }
    explicit Decorrelator(u32 copy, f32 gain) : active{(copy & 3) != 0 && gain > 0.0f} {
        // 0 ms, 11 ms, 19 ms, 29 ms at 48 kHz: long enough to decorrelate broadband water/wind
        // across critical bands (no rear comb-filtering) without audible slap-back echo.
        static constexpr std::array<u32, 4> delays{0, 528, 912, 1392};
        const u32 d = delays[copy & 3];
        if (d > 0) {
            buf.assign(d, 0.0f);
        } else {
            active = false;
        }
    }

    void Process(f32* data, u32 frames) {
        if (!active || buf.empty()) {
            return;
        }
        const std::size_t d = buf.size();
        for (u32 n = 0; n < frames; ++n) {
            const f32 out = buf[pos];
            buf[pos] = data[n];
            pos = pos + 1 == d ? 0 : pos + 1;
            data[n] = out;
        }
    }

private:
    std::vector<f32> buf;
    std::size_t pos{};
    bool active{false};
};

/// Rear timbral compensation for binaural (headphone) rendering. Generic HRTFs dull sources
/// behind the listener (high roll-off, upper-mid dip); this counter-EQ rises with how far behind
/// the object is: a high shelf at 5 kHz plus a presence peak at 2.8 kHz. Direction is unchanged.
class RearCompensation {
public:
    void Process(f32* data, u32 frames, f32 rear, f32 max_db) {
        const f32 amount = std::clamp(rear, 0.0f, 1.0f) * max_db;
        // Smooth the amount so objects swinging behind don't click.
        smoothed += (amount - smoothed) * 0.25f;
        if (smoothed < 0.05f) {
            return;
        }
        if (std::abs(smoothed - last_db) > 0.05f) {
            last_db = smoothed;
            shelf.SetHighShelf(5000.0f, last_db);
            peak.SetPeak(2800.0f, 1.0f, last_db * 0.6f);
        }
        for (u32 n = 0; n < frames; ++n) {
            data[n] = peak.Tick(shelf.Tick(data[n]));
        }
    }

private:
    struct Biquad {
        f32 b0{1}, b1{}, b2{}, a1{}, a2{}, z1{}, z2{};
        f32 Tick(f32 x) {
            const f32 y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
        void Set(f32 nb0, f32 nb1, f32 nb2, f32 na0, f32 na1, f32 na2) {
            b0 = nb0 / na0; b1 = nb1 / na0; b2 = nb2 / na0; a1 = na1 / na0; a2 = na2 / na0;
        }
        // RBJ audio-EQ cookbook.
        void SetHighShelf(f32 f0, f32 db) {
            const f32 A = std::pow(10.0f, db / 40.0f);
            const f32 w = 2.0f * std::numbers::pi_v<f32> * f0 / 48000.0f;
            const f32 c = std::cos(w), sn = std::sin(w);
            const f32 alpha = sn / 2.0f * std::sqrt(2.0f); // S = 1
            const f32 sq = 2.0f * std::sqrt(A) * alpha;
            Set(A * ((A + 1) + (A - 1) * c + sq), -2 * A * ((A - 1) + (A + 1) * c),
                A * ((A + 1) + (A - 1) * c - sq), (A + 1) - (A - 1) * c + sq,
                2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - sq);
        }
        void SetPeak(f32 f0, f32 q, f32 db) {
            const f32 A = std::pow(10.0f, db / 40.0f);
            const f32 w = 2.0f * std::numbers::pi_v<f32> * f0 / 48000.0f;
            const f32 alpha = std::sin(w) / (2.0f * q);
            const f32 c = std::cos(w);
            Set(1 + alpha * A, -2 * c, 1 - alpha * A, 1 + alpha / A, -2 * c, 1 - alpha / A);
        }
    };
    Biquad shelf, peak;
    f32 smoothed{0.0f};
    f32 last_db{-100.0f};
};

/// 3D overhead Atmos reverb renderer for TotK's dedicated wet reverb return bus (Mix 8).
/// Feeds the four Atmos ceiling channels (TFL/TFR/TBL/TBR) with mutually-prime pure delays
/// (17 / 23 / 29 / 37 ms at 48 kHz) so ceiling reflections stay completely uncorrelated from
/// the ear-level reverb bed and from each other, plus gentle air-absorption filtering
/// (180 Hz HP / 5.5 kHz LP) for a clean, cavernous overhead canopy with zero metallic ringing.
class CeilingReverb {
public:
    CeilingReverb() {
        static constexpr std::array<std::size_t, 4> delays{816, 1104, 1392, 1776};
        for (std::size_t c = 0; c < 4; ++c) {
            ch[c].buf.assign(delays[c], 0.0f);
        }
    }

    void Reset() {
        if (!dirty) {
            return;
        }
        for (auto& c : ch) {
            std::fill(c.buf.begin(), c.buf.end(), 0.0f);
            c.pos = 0;
            c.hp_x = 0.0f;
            c.hp_y = 0.0f;
            c.lp_y = 0.0f;
        }
        dirty = false;
    }

    void Mix(std::span<const f32> fl, std::span<const f32> fr, std::span<const f32> fc,
             std::span<const f32> sl, std::span<const f32> sr, f32 gain, f32* tfl_out, f32* tfr_out,
             f32* tbl_out, f32* tbr_out, u32 frames) {
        const bool has_in = !fl.empty() || !fr.empty() || !fc.empty() || !sl.empty() || !sr.empty();
        if (!has_in && !dirty) {
            return;
        }
        if (has_in) {
            dirty = true;
        }
        constexpr f32 hp_a = 0.9767f; // ~180 Hz 1-pole high-pass @ 48 kHz
        constexpr f32 lp_a = 0.5130f; // ~5.5 kHz 1-pole low-pass @ 48 kHz
        std::array<f32*, 4> outs{tfl_out, tfr_out, tbl_out, tbr_out};
        for (u32 n = 0; n < frames; ++n) {
            const f32 s_fl = n < fl.size() ? fl[n] : 0.0f;
            const f32 s_fr = n < fr.size() ? fr[n] : 0.0f;
            const f32 s_fc = n < fc.size() ? fc[n] : 0.0f;
            const f32 s_sl = n < sl.size() ? sl[n] : 0.0f;
            const f32 s_sr = n < sr.size() ? sr[n] : 0.0f;
            const std::array<f32, 4> in{
                (s_fl + 0.35f * s_fc + 0.25f * s_sl) * 0.9186f, // TFL
                (s_fr + 0.35f * s_fc + 0.25f * s_sr) * 0.9186f, // TFR
                (s_sl + 0.25f * s_fl) * 0.9701f,                // TBL
                (s_sr + 0.25f * s_fr) * 0.9701f,                // TBR
            };
            for (std::size_t c = 0; c < 4; ++c) {
                auto& st = ch[c];
                const f32 x = in[c];
                const f32 hp = hp_a * (st.hp_y + x - st.hp_x);
                st.hp_x = x;
                st.hp_y = hp;
                st.lp_y += lp_a * (hp - st.lp_y);
                const f32 delayed = st.buf[st.pos];
                st.buf[st.pos] = st.lp_y;
                st.pos = st.pos + 1 == st.buf.size() ? 0 : st.pos + 1;
                outs[c][n] += delayed * gain;
            }
        }
    }

private:
    struct Channel {
        std::vector<f32> buf;
        std::size_t pos{};
        f32 hp_x{0.0f};
        f32 hp_y{0.0f};
        f32 lp_y{0.0f};
    };
    std::array<Channel, 4> ch;
    bool dirty{false};
};

class SpatialSinkStream final : public SinkStream {
public:
    SpatialSinkStream(Host& host, StreamType type_, u32 system_channels_, ComPtr<IMMDevice> device_,
                      bool owns_objects_, std::string name_)
        : SinkStream{host, type_}, device{std::move(device_)}, owns_objects{owns_objects_} {
        name = std::move(name_);
        system_channels = system_channels_;
        device_channels = BedChannels;
        for (std::size_t i = 0; i < OverflowSpeakers.size(); ++i) {
            speaker_vectors[i] = SpeakerVector(OverflowSpeakers[i]);
        }
        // Demo switches for verifying object audio by ear:
        //   EDEN_SPATIAL_SOLO=1    mute the channel bed; only positioned objects are heard
        //   EDEN_SPATIAL_HEIGHT=n  multiply each object's up/down offset by n
        solo_objects = std::getenv("EDEN_SPATIAL_SOLO") != nullptr;
        if (const char* h = std::getenv("EDEN_SPATIAL_HEIGHT")) {
            height_scale = std::clamp(static_cast<f32>(std::atof(h)), 0.0f, 20.0f);
        }
        //   EDEN_SPATIAL_RENDER=hybrid|bed|objects  hybrid (default): point sources & localized
        //                                           stereo as dynamic objects, multi-point & wide
        //                                           sounds in the 7.1.4 bed.
        hybrid_mode = true;
        if (const char* m = std::getenv("EDEN_SPATIAL_RENDER")) {
            bed_mode = std::string_view{m} == "bed";
            hybrid_mode = std::string_view{m} == "hybrid";
            if (!bed_mode && !hybrid_mode && std::string_view{m} != "objects") {
                hybrid_mode = true;
            }
        }
        active_mode = bed_mode ? Mode::Bed : hybrid_mode ? Mode::Hybrid : Mode::Objects;
        mode = active_mode;
        if (owns_objects) {
            tts_thread = std::jthread([this] { SynthesizeAnnouncements(); });
        }
        if (owns_objects) {
            LOG_INFO(Audio_Sink, "Spatial: render mode {}",
                     bed_mode      ? "bed (true positions panned into 7.1.4)"
                     : hybrid_mode ? "hybrid (point sources as objects, wide sounds in the bed)"
                                   : "dynamic objects");
        }
        //   EDEN_SPATIAL_OBJECT_DISTANCE=m  fixed object distance in meters (direction exact)
        if (const char* d = std::getenv("EDEN_SPATIAL_OBJECT_DISTANCE")) {
            object_distance = std::clamp(static_cast<f32>(std::atof(d)), 0.5f, 20.0f);
            if (owns_objects) {
                LOG_INFO(Audio_Sink, "Spatial: object distance {:.1f} m", object_distance);
            }
        }
        //   EDEN_SPATIAL_REAR_EQ=n   rear timbral compensation for headphones, max boost in dB
        //                            (0 disables; use 0 on real speakers)
        if (const char* r = std::getenv("EDEN_SPATIAL_REAR_EQ")) {
            rear_eq_db = std::clamp(static_cast<f32>(std::atof(r)), 0.0f, 12.0f);
            if (owns_objects) {
                LOG_INFO(Audio_Sink, "Spatial: rear compensation up to +{:.1f} dB", rear_eq_db);
            }
        }
        //   EDEN_SPATIAL_OBJECT_DB=n  trim applied to every object's volume, in dB
        if (const char* g = std::getenv("EDEN_SPATIAL_OBJECT_DB")) {
            const f32 db = std::clamp(static_cast<f32>(std::atof(g)), -24.0f, 12.0f);
            object_gain = std::pow(10.0f, db / 20.0f);
            if (owns_objects) {
                LOG_INFO(Audio_Sink, "Spatial: object gain trim {:+.1f} dB", db);
            }
        }
        //   EDEN_SPATIAL_HEIGHT_CROSSOVER=deg  elevation at which a sound is fully in the overhead
        //                                     speakers (bed mode); lower = more height content
        if (const char* h = std::getenv("EDEN_SPATIAL_HEIGHT_CROSSOVER")) {
            height_crossover = std::clamp(static_cast<f32>(std::atof(h)), 10.0f, 90.0f);
        }
        //   EDEN_SPATIAL_DECORRELATION=g  all-pass gain 0..0.7 decorrelating the extra points of
        //                                 multi-point sounds (0 off; higher = more spacious)
        if (const char* d = std::getenv("EDEN_SPATIAL_DECORRELATION")) {
            decorrelation = std::clamp(static_cast<f32>(std::atof(d)), 0.0f, 0.7f);
        }
        //   EDEN_SPATIAL_REAR_WIDTH=w  0..1, pushes sounds behind you out toward the rear
        //                              speakers so sources behind stay apart (0 = exact)
        if (const char* r = std::getenv("EDEN_SPATIAL_REAR_WIDTH")) {
            rear_width = std::clamp(static_cast<f32>(std::atof(r)), 0.0f, 1.0f);
        }
        //   EDEN_SPATIAL_NEAR=m  sounds closer than this spread around you instead of pointing
        //                        (a source at the listener has no meaningful direction)
        //   EDEN_SPATIAL_VANILLA_SPREAD=k  0..1, how much of TotK's own spread (near sounds,
        //                                ambience) is kept; 0 = every sound a sharp point
        if (const char* v = std::getenv("EDEN_SPATIAL_VANILLA_SPREAD")) {
            vanilla_spread = std::clamp(static_cast<f32>(std::atof(v)), 0.0f, 1.0f);
        }
        if (const char* n = std::getenv("EDEN_SPATIAL_NEAR")) {
            near_radius = std::clamp(static_cast<f32>(std::atof(n)), 0.0f, 5.0f);
        }
        //   EDEN_SPATIAL_SURROUND_BACK=p  0..0.5, power fraction of the 5.1 bed's +-110 deg
        //                                 surround channels (SL/SR) placed onto 7.1 BackLeft/
        //                                 BackRight (+-150 deg), constant-power with Side (+-90).
        //                                 0.30 matches ITU 5.1 +-110 deg geometry cleanly without
        //                                 bleeding stereo music or dialogue into the rears.
        if (const char* sb = std::getenv("EDEN_SPATIAL_SURROUND_BACK")) {
            surround_back = std::clamp(static_cast<f32>(std::atof(sb)), 0.0f, 0.5f);
        }
        //   EDEN_SPATIAL_REVERB_HEIGHT=g  0..1.5, wet gain of TotK's dedicated reverb bus (Mix 8)
        //                                 fed into the 4 overhead Atmos channels (TFL/TFR/TBL/TBR)
        //                                 with prime pure-delay decorrelation (0 disables).
        if (const char* rh = std::getenv("EDEN_SPATIAL_REVERB_HEIGHT")) {
            reverb_height = std::clamp(static_cast<f32>(std::atof(rh)), 0.0f, 1.5f);
        }
        if (owns_objects) {
            LOG_INFO(Audio_Sink,
                     "Spatial: height crossover {:.0f} deg, decorrelation {:.2f}, rear width "
                     "{:.2f}, near radius {:.2f} m, surround back {:.2f}, reverb height {:.2f}",
                     height_crossover, decorrelation, rear_width, near_radius, surround_back,
                     reverb_height);
        }
        if (owns_objects && (solo_objects || height_scale != 1.0f)) {
            LOG_INFO(Audio_Sink, "Spatial: demo mode, solo objects={} height x{}", solo_objects,
                     height_scale);
        }
        if (owns_objects && std::getenv("EDEN_SPATIAL_TEST") != nullptr) {
            test_source = std::make_unique<Spatial::TestObjectSource>();
            LOG_INFO(Audio_Sink, "Spatial: EDEN_SPATIAL_TEST set, playing test objects");
        }
        worker = std::jthread([this](std::stop_token st) { RenderThread(st); });
    }

    ~SpatialSinkStream() override {
        Finalize();
    }

    void Finalize() override {
        if (worker.joinable()) {
            worker.request_stop();
            if (event) {
                SetEvent(event);
            }
            worker.join();
        }
        if (event) {
            CloseHandle(event);
            event = nullptr;
        }
    }

    void Start(bool resume) override {
        if (!paused) {
            return;
        }
        LOG_INFO(Audio_Sink, "Spatial: stream '{}' start (resume={})", name, resume);
        paused = false;
    }

    void Stop() override {
        if (paused) {
            return;
        }
        LOG_INFO(Audio_Sink, "Spatial: stream '{}' stop", name);
        SignalPause();
    }

private:
    bool Activate() {
        statics = {};
        overflow_statics = {};
        objects.clear();
        stream.Reset();
        client.Reset();

        if (FAILED(device->Activate(__uuidof(ISpatialAudioClient), CLSCTX_INPROC_SERVER, nullptr,
                                    reinterpret_cast<void**>(client.GetAddressOf())))) {
            LOG_ERROR(Audio_Sink, "Spatial: ISpatialAudioClient unavailable on this endpoint");
            return false;
        }
        if (client->IsSpatialAudioStreamAvailable(__uuidof(ISpatialAudioObjectRenderStream),
                                                  nullptr) != S_OK) {
            LOG_ERROR(Audio_Sink, "Spatial: no spatial format enabled on '{}'. Enable Dolby "
                                  "Atmos / DTS:X / Windows Sonic for this device.",
                      FriendlyName(device.Get()));
            return false;
        }

        format = {};
        format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
        format.nChannels = 1;
        format.nSamplesPerSec = SampleRate;
        format.wBitsPerSample = 32;
        format.nBlockAlign = 4;
        format.nAvgBytesPerSec = SampleRate * 4;
        if (FAILED(client->IsAudioObjectFormatSupported(&format))) {
            LOG_ERROR(Audio_Sink, "Spatial: endpoint does not accept 48 kHz float objects");
            return false;
        }

        UINT32 max_dynamic = 0;
        client->GetMaxDynamicObjectCount(&max_dynamic);
        AudioObjectType native_mask{};
        client->GetNativeStaticObjectTypeMask(&native_mask);

        SpatialAudioObjectRenderStreamActivationParams params{};
        params.ObjectFormat = &format;
        params.StaticObjectTypeMask = StaticMask;
        params.MinDynamicObjectCount = 0;
        params.MaxDynamicObjectCount = owns_objects ? max_dynamic : 0;
        params.Category = AudioCategory_GameEffects;
        params.EventHandle = event;
        params.NotifyObject = nullptr;

        PROPVARIANT pv;
        PropVariantInit(&pv);
        pv.vt = VT_BLOB;
        pv.blob.cbSize = sizeof(params);
        pv.blob.pBlobData = reinterpret_cast<BYTE*>(&params);
        const HRESULT hr = client->ActivateSpatialAudioStream(
            &pv, __uuidof(ISpatialAudioObjectRenderStream),
            reinterpret_cast<void**>(stream.GetAddressOf()));
        if (FAILED(hr)) {
            LOG_ERROR(Audio_Sink, "Spatial: ActivateSpatialAudioStream failed 0x{:08X}",
                      static_cast<u32>(hr));
            return false;
        }

        for (std::size_t c = 0; c < BedChannels; ++c) {
            stream->ActivateSpatialAudioObject(BedMap[c], &statics[c]);
        }
        if (owns_objects) {
            for (std::size_t i = 0; i < OverflowSpeakers.size(); ++i) {
                // Bed and overflow share front/side objects; only the rest are new.
                const auto it = std::find(BedMap.begin(), BedMap.end(), OverflowSpeakers[i].type);
                if (it == BedMap.end()) {
                    stream->ActivateSpatialAudioObject(OverflowSpeakers[i].type,
                                                       &overflow_statics[i]);
                }
            }
        }

        if (FAILED(stream->Start())) {
            LOG_ERROR(Audio_Sink, "Spatial: stream Start failed");
            return false;
        }
        LOG_INFO(Audio_Sink,
                 "Spatial: '{}' active, stream '{}', max dynamic objects {}, native static mask "
                 "0x{:X}",
                 FriendlyName(device.Get()), name, params.MaxDynamicObjectCount,
                 static_cast<u32>(native_mask));
        return true;
    }

    void RenderThread(std::stop_token st) {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        DWORD task_index = 0;
        HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task_index);
        event = CreateEventW(nullptr, FALSE, FALSE, nullptr);

        bool active = false;
        while (!st.stop_requested()) {
            if (!active) {
                active = Activate();
                if (!active) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
                    continue;
                }
            }
            if (WaitForSingleObject(event, 100) != WAIT_OBJECT_0) {
                ++wait_timeouts;
                continue;
            }
            if (st.stop_requested()) {
                break;
            }

            UINT32 dynamic_available = 0;
            UINT32 frames = 0;
            HRESULT hr = stream->BeginUpdatingAudioObjects(&dynamic_available, &frames);
            if (FAILED(hr)) {
                // SPTLAUDCLNT_E_RESOURCES_INVALIDATED etc: endpoint or format changed.
                LOG_WARNING(Audio_Sink, "Spatial: stream invalidated (0x{:08X}), reopening",
                            static_cast<u32>(hr));
                active = false;
                continue;
            }

            PollToggleKey();
            RenderBed(frames);
            if (owns_objects) {
                RenderObjects(frames, dynamic_available);
            }
            stream->EndUpdatingAudioObjects();

            // Heartbeat roughly every 10 s so stalls can be diagnosed from the log.
            ++passes;
            if (++heartbeat >= 1000) {
                heartbeat = 0;
                LOG_INFO(Audio_Sink,
                         "Spatial: '{}' passes={} paused={} queued={} objects={} bed_sounds={} "
                         "wait_timeouts={} last_frames={}",
                         name, passes, paused.load(), GetQueueSize(), objects.size(),
                         last_bed_sounds, wait_timeouts, frames);
            }
        }

        if (stream) {
            stream->Stop();
        }
        objects.clear();
        statics = {};
        overflow_statics = {};
        stream.Reset();
        client.Reset();
        if (mmcss) {
            AvRevertMmThreadCharacteristics(mmcss);
        }
        CoUninitialize();
    }

    /// A/B toggle: F3 while an Eden window is in the foreground switches spatial objects off
    /// (vanilla mix) and on. Polled here so it works regardless of which widget has focus.
    /// Speaks the mode names once at startup into 48 kHz buffers (Windows SAPI rendering to
    /// memory), so the F3 announcement plays inside the game's own output, not another device.
    void SynthesizeAnnouncements() {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        static constexpr std::array<const wchar_t*, 6> phrases{
            L"Spatial", L"Spatial", L"Spatial", L"Vanilla", L"Spatial only", L"Full mix"};
        for (std::size_t i = 0; i < phrases.size(); ++i) {
            ComPtr<ISpVoice> voice;
            ComPtr<ISpStream> sp;
            ComPtr<IStream> mem;
            if (FAILED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&voice))) ||
                FAILED(CoCreateInstance(CLSID_SpStream, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&sp))) ||
                FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &mem))) {
                break;
            }
            WAVEFORMATEX wf{WAVE_FORMAT_PCM, 1, SampleRate, SampleRate * 2, 2, 16, 0};
            if (FAILED(sp->SetBaseStream(mem.Get(), SPDFID_WaveFormatEx, &wf)) ||
                FAILED(voice->SetOutput(sp.Get(), TRUE)) ||
                FAILED(voice->Speak(phrases[i], SPF_DEFAULT, nullptr))) {
                break;
            }
            STATSTG st{};
            HGLOBAL h{};
            if (FAILED(mem->Stat(&st, STATFLAG_NONAME)) || FAILED(GetHGlobalFromStream(mem.Get(), &h))) {
                break;
            }
            const auto* pcm = static_cast<const s16*>(GlobalLock(h));
            if (pcm) {
                const std::size_t n = static_cast<std::size_t>(st.cbSize.QuadPart) / 2;
                auto& out = announcements[i];
                out.resize(n);
                for (std::size_t k = 0; k < n; ++k) {
                    out[k] = static_cast<f32>(pcm[k]) / 32768.0f;
                }
                GlobalUnlock(h);
            }
        }
        announcements_ready.store(true, std::memory_order_release);
        if (SUCCEEDED(co)) {
            CoUninitialize();
        }
    }

    /// F3 (or the Qt hotkey) toggles Spatial (hybrid by default) <-> Vanilla and announces it.
    void PollToggleKey() {
        if (!owns_objects) {
            return;
        }
        auto& bus = Spatial::ObjectBus::Get();
        int presses = bus.TakeCycleRequests();
        bus.TakeToggleCue(); // the old beep cue is replaced by spoken announcements
        const bool down = (GetAsyncKeyState(VK_F3) & 0x8000) != 0;
        if (down && !f3_was_down) {
            DWORD pid = 0;
            GetWindowThreadProcessId(GetForegroundWindow(), &pid);
            if (pid == GetCurrentProcessId()) {
                ++presses;
            }
        }
        f3_was_down = down;
        const bool f7_mod = ((GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_MENU) |
                              GetAsyncKeyState(VK_SHIFT)) & 0x8000) != 0;
        const bool f7_down = !f7_mod && (GetAsyncKeyState(VK_F7) & 0x8000) != 0;
        if (f7_down && !f7_was_down && pass_counter - last_solo_pass >= 25) {
            DWORD pid = 0;
            GetWindowThreadProcessId(GetForegroundWindow(), &pid);
            if (pid == GetCurrentProcessId()) {
                last_solo_pass = pass_counter;
                solo_objects = !solo_objects;
                LOG_INFO(Audio_Sink, "Spatial: F7 -> {}", solo_objects ? "spatial only (5.1 bed muted)" : "full mix");
                const std::size_t idx = solo_objects ? 4 : 5;
                if (announcements_ready.load(std::memory_order_acquire) &&
                    !announcements[idx].empty()) {
                    speech = &announcements[idx];
                    speech_pos = 0;
                } else {
                    cue_freq = solo_objects ? 1760.0f : 880.0f;
                    cue_left = SampleRate / 6;
                }
            }
        }
        f7_was_down = f7_down;
        // The Qt shortcut and the key poll can both see one press: count it once.
        if (presses == 0 || pass_counter - last_cycle_pass < 25) {
            return;
        }
        last_cycle_pass = pass_counter;
        mode = (mode == Mode::Vanilla) ? active_mode : Mode::Vanilla;
        bed_mode = mode == Mode::Bed;
        hybrid_mode = mode == Mode::Hybrid;
        bus.SetEnabled(mode != Mode::Vanilla);
        static constexpr std::array<const char*, 4> names{"bed", "hybrid", "objects", "vanilla"};
        LOG_INFO(Audio_Sink, "Spatial: F3 -> {} mode", names[static_cast<int>(mode)]);
        if (announcements_ready.load(std::memory_order_acquire) &&
            !announcements[static_cast<int>(mode)].empty()) {
            speech = &announcements[static_cast<int>(mode)];
            speech_pos = 0;
        } else {
            cue_freq = mode == Mode::Vanilla ? 440.0f : 1320.0f;
            cue_left = SampleRate / 6;
        }
    }

    void RenderBed(u32 frames) {
        bed_buffers = {};
        bed.assign(static_cast<std::size_t>(frames) * BedChannels, 0);
        if (!paused) {
            ProcessAudioOutAndRender(bed, frames);
            if (solo_objects) {
                std::fill(bed.begin(), bed.end(), s16{0});
            }
        }
        // Audible confirmation of the A/B toggle: high beep = spatial on, low beep = off.
        if (owns_objects) {
            if (speech) {
                // Spoken mode name, centred (front left + right).
                for (u32 n = 0; n < frames && speech_pos < speech->size(); ++n, ++speech_pos) {
                    const s32 v = static_cast<s32>((*speech)[speech_pos] * 0.6f * 32767.0f);
                    for (int c = 0; c < 2; ++c) {
                        s16& o = bed[n * BedChannels + c];
                        o = static_cast<s16>(std::clamp(o + v, -32768, 32767));
                    }
                }
                if (speech_pos >= speech->size()) {
                    speech = nullptr;
                }
            }
            for (u32 n = 0; n < frames && cue_left > 0; ++n, --cue_left) {
                cue_phase += 2.0f * std::numbers::pi_v<f32> * cue_freq / SampleRate;
                const s16 v = static_cast<s16>(6000.0f * std::sin(cue_phase));
                bed[n * BedChannels + 0] = static_cast<s16>(std::clamp(bed[n * BedChannels + 0] + v, -32768, 32767));
                bed[n * BedChannels + 1] = static_cast<s16>(std::clamp(bed[n * BedChannels + 1] + v, -32768, 32767));
            }
        }
        // Overflow-only statics (backs, heights) must still be serviced every pass.
        overflow_mix.assign(OverflowSpeakers.size() * frames, 0.0f);
        // Constant-power placement of ITU 5.1's +-110 deg surrounds (SL/SR) across 7.1 Side
        // (+-90 deg) and Back (+-150 deg) speakers when Spatial is active, so 5.1 bed reverb and
        // field ambience engage the rear speakers naturally without bleeding music/dialogue back.
        const bool split_surrounds = owns_objects && surround_back > 0.0f && mode != Mode::Vanilla;
        const f32 side_gain = split_surrounds ? std::sqrt(1.0f - surround_back) : 1.0f;
        const f32 back_gain = split_surrounds ? std::sqrt(surround_back) : 0.0f;
        for (std::size_t c = 0; c < BedChannels; ++c) {
            f32* out = GetObjectBuffer(statics[c].Get(), frames);
            if (!out) {
                continue;
            }
            if (split_surrounds && (c == 4 || c == 5)) {
                // OverflowSpeakers indices: 5 = BackLeft, 6 = BackRight.
                f32* back = &overflow_mix[(c == 4 ? 5 : 6) * frames];
                for (u32 n = 0; n < frames; ++n) {
                    const f32 s = static_cast<f32>(bed[n * BedChannels + c]) * (1.0f / 32768.0f);
                    out[n] = s * side_gain;
                    back[n] += s * back_gain;
                }
            } else {
                for (u32 n = 0; n < frames; ++n) {
                    out[n] = static_cast<f32>(bed[n * BedChannels + c]) * (1.0f / 32768.0f);
                }
            }
        }
    }

    struct Pending {
        u64 key;
        Spatial::Position position;
        f32 volume;
        f32 priority;
        std::vector<f32> samples;
        f32 spread{0.0f};
        bool diffuse{false};
        bool multipoint{false};
        std::array<f32, 5> shape{};
        u8 canopy{0};
        u8 stereo_role{0};
    };

    /// Glides each sound's direction toward its latest position (~40 ms time constant) so
    /// position updates that arrive in steps never snap. New sounds start at their position.
    Spatial::Position Smooth(u64 key, const Spatial::Position& target, f32& unstable) {
        const auto unit = [](const Spatial::Position& v) {
            const f32 l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            return l > 1e-4f ? Spatial::Position{v[0] / l, v[1] / l, v[2] / l}
                             : Spatial::Position{0.0f, 0.0f, -1.0f};
        };
        auto [it, fresh] = smoothed.try_emplace(key, SmoothState{target, pass_counter, unit(target)});
        auto& st = it->second;
        st.last_pass = pass_counter;
        if (fresh) {
            unstable = 0.0f;
            return target;
        }
        // Direction stability: the length of the averaged unit direction stays near 1 for a
        // steady source (even while the camera turns) and collapses when the direction keeps
        // jumping around the listener, as some ambience emitters do. Unstable sounds are spread
        // around the listener instead of being thrown from side to side.
        const auto u = unit(target);
        for (int i = 0; i < 3; ++i) {
            st.avg_dir[i] += (u[i] - st.avg_dir[i]) * 0.035f;
        }
        const f32 r = std::sqrt(st.avg_dir[0] * st.avg_dir[0] + st.avg_dir[1] * st.avg_dir[1] +
                                st.avg_dir[2] * st.avg_dir[2]);
        const f32 want = std::clamp((0.85f - r) / 0.4f, 0.0f, 1.0f);
        st.unstable += (want - st.unstable) * (want > st.unstable ? 0.2f : 0.02f);
        unstable = st.unstable;
        // A jump of more than ~60 degrees is a different emitter taking over, not motion: cut
        // over (the gain ramp makes it a 10 ms crossfade) instead of sweeping across the head.
        const auto cur = unit(st.pos);
        if (cur[0] * u[0] + cur[1] * u[1] + cur[2] * u[2] < 0.5f) {
            st.pos = target;
            return target;
        }
        constexpr f32 alpha = 0.22f; // per 10 ms pass
        for (int i = 0; i < 3; ++i) {
            st.pos[i] += (target[i] - st.pos[i]) * alpha;
        }
        return st.pos;
    }

    void RenderObjects(u32 frames, u32 dynamic_available) {
        ++pass_counter;
        // Forget smoothing state for sounds not seen for ~1 s.
        if ((pass_counter & 127) == 0) {
            std::erase_if(smoothed, [&](const auto& kv) { return pass_counter - kv.second.last_pass > 100; });
            std::erase_if(last_gains, [&](const auto& kv) { return !smoothed.contains(kv.first); });
            std::erase_if(decorrelators, [&](const auto& kv) {
                return !smoothed.contains(kv.first) && !objects.contains(kv.first);
            });
            std::erase_if(canopy_states, [&](const auto& kv) {
                return pass_counter - kv.second.pass > 100;
            });
        }
        Spatial::ObjectSource* source = test_source ? test_source.get() : g_object_source.load();
        if (!source) {
            source = &Spatial::ObjectBus::Get();
        }
        pending.clear();
        if (source && !paused) {
            source->Render(frames, SampleRate, [&](const Spatial::ObjectBlock& b) {
                if (b.samples.size() < frames) {
                    return;
                }
                f32 unstable = 0.0f;
                Spatial::Position pos = Smooth(b.key, b.position, unstable);
                pos[1] *= height_scale;
                // Direction is what the renderer needs; TotK's own distance attenuation is
                // already in the object's volume. Place every object at a fixed distance with its
                // exact direction so the endpoint renderer does not attenuate it a second time.
                const f32 len = std::sqrt(pos[0] * pos[0] + pos[1] * pos[1] + pos[2] * pos[2]);
                // Near field: blend from pointing to surrounding as the sound reaches the listener.
                (void)unstable; // spreading unstable sounds evenly sounded boxed in; see the hook
                // Wide decoded stereo sounds (rivers, large waterfalls) keep their decoded L/R
                // spread in the 7.1.4 bed (with zero all-pass phasing and full overhead lift).
                // Discrete single/localized stereo sources stay razor-sharp dynamic objects.
                const bool wide_stereo = b.stereo && (b.diffuse || b.spread > 0.2f);
                const f32 game_spread =
                    wide_stereo
                        ? b.spread
                        : b.multipoint
                              ? b.spread * std::clamp((b.repicked - 0.2f) / 0.4f, 0.0f, 1.0f)
                              : 0.0f;
                const f32 spread = std::max(std::clamp((game_spread - 0.1f) / 0.6f, 0.0f, 1.0f) *
                                                vanilla_spread,
                                            (near_radius > 0.0f && len < near_radius)
                                                ? 1.0f - len / near_radius
                                                : 0.0f);
                if (rear_width > 0.0f && len > 1e-3f && pos[2] > 0.0f) {
                    // Rear hemisphere: d = degrees off dead-behind, warped d' = 90 (d/90)^k.
                    const f32 hz = std::sqrt(pos[0] * pos[0] + pos[2] * pos[2]);
                    if (hz > 1e-4f) {
                        constexpr f32 rad = std::numbers::pi_v<f32> / 180.0f;
                        const f32 d = std::atan2(std::abs(pos[0]), pos[2]) / rad; // 0 behind, 90 side
                        const f32 dw = 90.0f * std::pow(d / 90.0f, 1.0f - 0.6f * rear_width);
                        const f32 sx = pos[0] < 0.0f ? -1.0f : 1.0f;
                        pos[0] = sx * hz * std::sin(dw * rad);
                        pos[2] = hz * std::cos(dw * rad);
                    }
                }
                if (len > 1e-3f) {
                    const f32 k = object_distance / len;
                    pos = {pos[0] * k, pos[1] * k, pos[2] * k};
                } else {
                    pos = {0.0f, 0.0f, -object_distance};
                }
                pending.push_back(Pending{b.key, pos, b.volume, b.priority,
                                          {b.samples.begin(), b.samples.begin() + frames},
                                          spread, b.diffuse || wide_stereo || spread > 0.3f,
                                          b.multipoint, b.shape, b.canopy, b.stereo_role});
            });
        }

        // Overhead Atmos canopy sounds (rain, distant thunder, sky wind, tree canopy):
        // always routed through the 7.1.4 ceiling + surround canopy renderer with constant-power
        // prime pure-delay decorrelation (zero metallic resonance, zero L/R cross-bleed).
        last_bed_sounds = 0;
        for (const auto& p : pending) {
            if (p.canopy != 0) {
                ++last_bed_sounds;
                RenderCanopy(p, frames);
            }
        }
        std::erase_if(pending, [](const Pending& p) { return p.canopy != 0; });

        // Keep already-placed objects stable: they win ties against newcomers.
        std::stable_sort(pending.begin(), pending.end(), [&](const Pending& a, const Pending& b) {
            const f32 pa = a.priority + (objects.contains(a.key) ? 0.25f : 0.0f);
            const f32 pb = b.priority + (objects.contains(b.key) ? 0.25f : 0.0f);
            return pa > pb;
        });

        for (auto& [key, obj] : objects) {
            obj.seen = false;
        }

        // Bed mode: every positioned sound is panned by its true direction (elevation included)
        // across the 7.1.4 static channels instead of becoming a dynamic object. The endpoint
        // renders those channels like any speaker bed (smooth headphone virtualisation).
        if (bed_mode || hybrid_mode) {
            for (auto& p : pending) {
                if (hybrid_mode && !p.diffuse) {
                    continue;
                }
                ++last_bed_sounds;
                // Extra copies (1..3) of a multi-point sound get a flat pure delay (11/19/29 ms)
                // so twin waterfalls stay completely uncorrelated and phase-free behind you.
                if (const u32 copy = static_cast<u32>(p.key >> 60) & 3; copy != 0) {
                    auto dit = decorrelators.find(p.key);
                    if (dit == decorrelators.end()) {
                        dit = decorrelators.emplace(p.key, Decorrelator{copy, decorrelation}).first;
                    }
                    dit->second.Process(p.samples.data(), frames);
                }
                PanToStatics(p, frames);
            }
            if (hybrid_mode) {
                std::erase_if(pending, [](const Pending& p) { return p.diffuse; });
            } else {
                pending.clear();
            }
        }

        for (const auto& p : pending) {
            auto it = objects.find(p.key);
            if (it == objects.end() && dynamic_available > 0) {
                ComPtr<ISpatialAudioObject> obj;
                if (SUCCEEDED(stream->ActivateSpatialAudioObject(AudioObjectType_Dynamic, &obj))) {
                    --dynamic_available;
                    it = objects.emplace(p.key, ActiveObject{std::move(obj), false}).first;
                }
            }
            if (it == objects.end()) {
                PanToStatics(p, frames);
                continue;
            }
            it->second.seen = true;
            ISpatialAudioObject* obj = it->second.object.Get();
            obj->SetPosition(p.position[0], p.position[1], p.position[2]);
            // SetVolume is limited to 0..1; any boost beyond that is applied to the samples.
            const f32 v = std::max(p.volume * object_gain, 0.0f);
            obj->SetVolume(std::min(v, 1.0f));
            if (f32* out = GetObjectBuffer(obj, frames)) {
                const f32 boost = std::max(v, 1.0f);
                for (u32 n = 0; n < frames; ++n) {
                    out[n] = p.samples[n] * boost;
                }
                // Copies 1..3 of a multi-point sound carry the point index in key bits 60-61.
                if (const u32 copy = static_cast<u32>(p.key >> 60) & 3; copy != 0) {
                    auto dit = decorrelators.find(p.key);
                    if (dit == decorrelators.end()) {
                        dit = decorrelators.emplace(p.key, Decorrelator{copy, decorrelation}).first;
                    }
                    dit->second.Process(out, frames);
                }
                if (rear_eq_db > 0.0f) {
                    // Positions are listener-relative with -z forward: behind means z > 0.
                    const f32 len = std::sqrt(p.position[0] * p.position[0] +
                                              p.position[1] * p.position[1] +
                                              p.position[2] * p.position[2]);
                    const f32 rear = len > 1e-3f ? p.position[2] / len : 0.0f;
                    rear_eq[p.key].Process(out, frames, rear, rear_eq_db);
                }
            }
        }

        // End objects whose sound stopped this pass.
        for (auto it = objects.begin(); it != objects.end();) {
            if (!it->second.seen) {
                if (f32* out = GetObjectBuffer(it->second.object.Get(), frames)) {
                    std::fill_n(out, frames, 0.0f);
                }
                it->second.object->SetEndOfStream(0);
                decorrelators.erase(it->first);
                rear_eq.erase(it->first);
                it = objects.erase(it);
            } else {
                ++it;
            }
        }

        // 3D overhead Atmos reverb from TotK's dedicated wet reverb return bus (Mix 8).
        // Feeds TFL/TFR/TBL/TBR (overflow_mix indices 7..10) with prime pure delays and air
        // absorption. Stays audible in F7 (Spatial only) so overhead reverb can be heard solo;
        // resets cleanly when F3 switches to Vanilla.
        if (owns_objects && !paused && mode != Mode::Vanilla && reverb_height > 0.0f &&
            source == &Spatial::ObjectBus::Get()) {
            auto& bus = Spatial::ObjectBus::Get();
            ceiling_reverb.Mix(bus.LastReverbChannel(0), bus.LastReverbChannel(1),
                               bus.LastReverbChannel(2), bus.LastReverbChannel(4),
                               bus.LastReverbChannel(5), reverb_height, &overflow_mix[7 * frames],
                               &overflow_mix[8 * frames], &overflow_mix[9 * frames],
                               &overflow_mix[10 * frames], frames);
        } else {
            ceiling_reverb.Reset();
        }

        FlushOverflow(frames);
    }

    /// Fallback when the endpoint has no free dynamic object: pan by real direction (including
    /// elevation) across the 7.1.4 statics with a power-normalised cosine panner.
    /// Pans a positioned sound across the 7.1.4 statics with layered pairwise panning (the law
    /// channel-based Atmos renderers use): elevation splits energy between the ear-level ring
    /// and the overhead ring (constant power, fully overhead at 45 degrees and above, ear-level
    /// only below the horizon); within each ring the sound pans constant-power between the two
    /// speakers either side of its azimuth.
    void PanToStatics(const Pending& p, u32 frames) {
        const auto gains = ComputeGains(p.position, p.spread, p.shape);
        MixGains(p, gains, frames);
    }

    /// Constant-power 7.1.4 overhead canopy renderer for rain, distant thunder, sky wind,
    /// and tree canopies. Stereo pairs keep L on left speakers and R on right speakers; front/back
    /// and height/ear taps use flat mutually-prime pure delays so the canopy sounds wide, natural,
    /// and completely free of comb-filtering or metallic all-pass coloration.
    void RenderCanopy(const Pending& p, u32 frames) {
        auto [it, fresh] = canopy_states.try_emplace(p.key);
        auto& st = it->second;
        if (fresh || st.canopy != p.canopy || st.stereo_role != p.stereo_role) {
            st.taps.clear();
            st.canopy = p.canopy;
            st.stereo_role = p.stereo_role;
            st.last_vol = 0.0f;
            // Overhead power fraction per canopy class (1=Overhead, 2=SkyWind, 3=TreeCanopy, 4=Enveloping)
            static constexpr std::array<f32, 5> top_frac{0.0f, 0.70f, 0.55f, 0.65f, 0.35f};
            const f32 top_p = top_frac[std::min<u8>(p.canopy, 4)];
            const f32 ear_p = 1.0f - top_p;
            const auto add_tap = [&](u32 spk, f32 power, std::size_t delay_samples) {
                if (power <= 1e-6f) {
                    return;
                }
                CanopyState::Tap tap;
                tap.spk = spk;
                tap.gain = std::sqrt(power);
                if (delay_samples > 0) {
                    tap.buf.assign(delay_samples, 0.0f);
                }
                st.taps.push_back(std::move(tap));
            };
            // OverflowSpeakers: 0=FL 1=FR 2=FC 3=SL 4=SR 5=BL 6=BR 7=TFL 8=TFR 9=TBL 10=TBR
            if (p.stereo_role == 1) {
                add_tap(7, 0.50f * top_p, 0);    // TFL (0 ms)
                add_tap(9, 0.50f * top_p, 912);  // TBL (19 ms)
                add_tap(0, 0.40f * ear_p, 336);  // FL (7 ms)
                add_tap(3, 0.35f * ear_p, 624);  // SL (13 ms)
                add_tap(5, 0.25f * ear_p, 1392); // BL (29 ms)
            } else if (p.stereo_role == 2) {
                add_tap(8, 0.50f * top_p, 0);    // TFR (0 ms)
                add_tap(10, 0.50f * top_p, 1104);// TBR (23 ms)
                add_tap(1, 0.40f * ear_p, 432);  // FR (9 ms)
                add_tap(4, 0.35f * ear_p, 816);  // SR (17 ms)
                add_tap(6, 0.25f * ear_p, 1488); // BR (31 ms)
            } else {
                add_tap(7, 0.25f * top_p, 0);    // TFL (0 ms)
                add_tap(8, 0.25f * top_p, 528);  // TFR (11 ms)
                add_tap(9, 0.25f * top_p, 912);  // TBL (19 ms)
                add_tap(10, 0.25f * top_p, 1392);// TBR (29 ms)
                add_tap(0, 0.25f * ear_p, 336);  // FL (7 ms)
                add_tap(1, 0.25f * ear_p, 816);  // FR (17 ms)
                add_tap(3, 0.25f * ear_p, 1104); // SL (23 ms)
                add_tap(4, 0.25f * ear_p, 1776); // SR (37 ms)
            }
        }
        const bool resume = !fresh && st.pass + 1 != pass_counter;
        st.pass = pass_counter;
        const f32 v1 = std::max(p.volume * object_gain, 0.0f);
        const f32 v0 = (fresh || resume) ? 0.0f : st.last_vol;
        st.last_vol = v1;
        const f32 step = (v1 - v0) / static_cast<f32>(std::max<u32>(frames, 1));
        for (auto& tap : st.taps) {
            f32* mix = &overflow_mix[tap.spk * frames];
            if (tap.buf.empty()) {
                for (u32 n = 0; n < frames; ++n) {
                    const f32 v = (v0 + step * static_cast<f32>(n + 1)) * tap.gain;
                    mix[n] += p.samples[n] * v;
                }
            } else {
                const std::size_t d = tap.buf.size();
                for (u32 n = 0; n < frames; ++n) {
                    const f32 v = (v0 + step * static_cast<f32>(n + 1)) * tap.gain;
                    const f32 out = tap.buf[tap.pos];
                    tap.buf[tap.pos] = p.samples[n];
                    tap.pos = tap.pos + 1 == d ? 0 : tap.pos + 1;
                    mix[n] += out * v;
                }
            }
        }
    }

    /// Smoothed directional distribution of a multi-emitter sound. The emitter points of
    /// ambience like grass and leaves are re-picked by the game every update; panned one by one
    /// they whirl around the listener. Summing their speaker power, smoothing it over ~100 ms
    /// and feeding each speaker its own decorrelated copy renders where the sound is spread
    /// (front and low for grass, all around under trees, two lobes for two waterfalls) without
    /// the whirl, and without collapsing to a phantom centre.
    void RenderDistributions(u32 frames) {
        static constexpr std::array<std::array<u32, 3>, OverflowSpeakers.size()> delays{{
            {7, 17, 31}, {11, 19, 37}, {13, 23, 41}, {5, 29, 43}, {7, 31, 47},
            {11, 23, 53}, {13, 19, 47}, {5, 17, 37}, {7, 23, 43}, {11, 29, 41},
            {13, 31, 53}}};
        for (auto& [base, now] : dist_now) {
            auto [it, fresh] = dist_state.try_emplace(base);
            auto& st = it->second;
            if (fresh) {
                for (std::size_t i = 0; i < OverflowSpeakers.size(); ++i) {
                    st.decor.emplace_back(delays[i], decorrelation);
                }
                st.power = now.power;
            } else {
                const bool resume = st.pass + 1 != pass_counter;
                for (std::size_t i = 0; i < st.power.size(); ++i) {
                    st.power[i] = resume ? now.power[i]
                                         : st.power[i] + (now.power[i] - st.power[i]) * 0.1f;
                }
                if (resume) {
                    st.gain = {};
                }
            }
            st.pass = pass_counter;
            const auto& src = *now.samples;
            const f32 inv = 1.0f / static_cast<f32>(std::max<u32>(frames, 1));
            for (std::size_t i = 0; i < st.power.size(); ++i) {
                const f32 g = std::sqrt(std::max(st.power[i], 0.0f));
                const f32 g0 = fresh ? g : st.gain[i];
                st.gain[i] = g;
                if (g < 1e-5f && g0 < 1e-5f) {
                    continue;
                }
                // Coherent speaker mixing avoids comb-filter phasing on wide broadband sounds
                // (waterfalls, rivers) while keeping smooth panning across the 7.1.4 bed.
                f32* mix = &overflow_mix[i * frames];
                const f32 step = (g - g0) * inv;
                for (u32 n = 0; n < frames; ++n) {
                    mix[n] += (g0 + step * static_cast<f32>(n + 1)) * src[n];
                }
            }
        }
        if ((pass_counter & 127) == 0) {
            std::erase_if(dist_state, [&](const auto& kv) { return pass_counter - kv.second.pass > 100; });
        }
    }

    /// Layered pairwise gains (unit power) for a direction, with optional near-field spread.
    std::array<f32, 11> ComputeGains(const Spatial::Position& position, f32 spread,
                                     const std::array<f32, 5>& shape) const {
        constexpr f32 pi = std::numbers::pi_v<f32>;
        const f32 x = position[0], y = position[1], z = position[2];
        const f32 horiz = std::sqrt(x * x + z * z);
        const f32 az = (horiz > 1e-5f) ? std::atan2(x, -z) * 180.0f / pi : 0.0f; // +right
        const f32 el = std::atan2(y, std::max(horiz, 1e-5f)) * 180.0f / pi;

        // OverflowSpeakers indices: 0 FL(-30) 1 FR(30) 2 FC(0) 3 SL(-90) 4 SR(90) 5 BL(-150)
        // 6 BR(150) 7 TFL(-45) 8 TFR(45) 9 TBL(-135) 10 TBR(135). Rings sorted by azimuth.
        static constexpr std::array<std::pair<f32, int>, 7> ear{{
            {-150, 5}, {-90, 3}, {-30, 0}, {0, 2}, {30, 1}, {90, 4}, {150, 6}}};
        static constexpr std::array<std::pair<f32, int>, 4> top{{
            {-135, 9}, {-45, 7}, {45, 8}, {135, 10}}};

        std::array<f32, OverflowSpeakers.size()> gains{};
        const auto pan_ring = [&](const auto& ring, f32 layer_gain) {
            if (layer_gain <= 0.0f) {
                return;
            }
            const std::size_t n = ring.size();
            for (std::size_t i = 0; i < n; ++i) {
                const auto& [a0, s0] = ring[i];
                const auto& [a1raw, s1] = ring[(i + 1) % n];
                const f32 a1 = (i + 1 == n) ? a1raw + 360.0f : a1raw;
                f32 a = az;
                if (a < a0) {
                    a += 360.0f;
                }
                if (a >= a0 && a <= a1) {
                    const f32 f = (a - a0) / (a1 - a0);
                    gains[s0] += layer_gain * std::cos(f * pi / 2.0f);
                    gains[s1] += layer_gain * std::sin(f * pi / 2.0f);
                    return;
                }
            }
        };
        const f32 t = std::clamp(el / height_crossover, 0.0f, 1.0f);
        const f32 pointed = std::sqrt(std::max(0.0f, 1.0f - spread * spread));
        pan_ring(ear, pointed * std::cos(t * pi / 2.0f));
        pan_ring(top, pointed * std::sin(t * pi / 2.0f));
        if (spread > 0.0f) {
            f32 shape_total = 0.0f;
            for (const f32 x : shape) {
                shape_total += x;
            }
            if (shape_total > 1e-6f) {
                // Spread part takes the shape of TotK's own 5.1 pan (power), lifted into the
                // overhead ring by elevation t so tall overhead stereo waterfalls stay overhead.
                const f32 ear_p = std::cos(t * pi / 2.0f) * std::cos(t * pi / 2.0f);
                const f32 top_p = 1.0f - ear_p;
                std::array<f32, 11> wide{};
                wide[0] = shape[0] * ear_p;
                wide[1] = shape[1] * ear_p;
                wide[2] = shape[2] * ear_p;
                wide[3] = shape[3] * 0.7f * ear_p;
                wide[5] = shape[3] * 0.3f * ear_p;
                wide[4] = shape[4] * 0.7f * ear_p;
                wide[6] = shape[4] * 0.3f * ear_p;
                if (top_p > 1e-6f) {
                    wide[7] = (shape[0] + 0.5f * shape[2]) * top_p; // TFL
                    wide[8] = (shape[1] + 0.5f * shape[2]) * top_p; // TFR
                    wide[9] = shape[3] * top_p;                     // TBL
                    wide[10] = shape[4] * top_p;                    // TBR
                }
                // Combine in power so the total stays 1 at every spread.
                for (std::size_t i = 0; i < gains.size(); ++i) {
                    const f32 pointed_p = gains[i] * gains[i];
                    gains[i] = std::sqrt(pointed_p + spread * spread * wide[i] / shape_total);
                }
            } else {
                // No game pan available: even, constant-power spread over the ear-level ring.
                const f32 each = spread / std::sqrt(static_cast<f32>(ear.size()));
                for (const auto& [a, s] : ear) {
                    gains[s] += each;
                }
            }
        }
        return gains;
    }

    void MixGains(const Pending& p, const std::array<f32, 11>& gains, u32 frames) {

        const f32 vol = std::max(p.volume * object_gain, 0.0f);
        auto [lg, fresh] = last_gains.try_emplace(p.key);
        // Same sound panned last pass: ramp from its gains. Back after a gap: fade in from 0.
        const bool resume = !fresh && lg->second.pass + 1 != pass_counter;
        lg->second.pass = pass_counter;
        auto& prev = lg->second.g;
        const f32 inv = 1.0f / static_cast<f32>(std::max<u32>(frames, 1));
        for (std::size_t i = 0; i < gains.size(); ++i) {
            const f32 g = gains[i] * vol;
            const f32 g0 = fresh ? g : resume ? 0.0f : prev[i];
            prev[i] = g;
            if (g < 1e-5f && g0 < 1e-5f) {
                continue;
            }
            f32* mix = &overflow_mix[i * frames];
            const f32 step = (g - g0) * inv;
            for (u32 n = 0; n < frames; ++n) {
                mix[n] += (g0 + step * static_cast<f32>(n + 1)) * p.samples[n];
            }
        }
    }

    void FlushOverflow(u32 frames) {
        for (std::size_t i = 0; i < OverflowSpeakers.size(); ++i) {
            const f32* mix = &overflow_mix[i * frames];
            ISpatialAudioObject* target = overflow_statics[i].Get();
            if (!target) {
                // Shares the bed object; add on top of the bed written this pass.
                const auto it =
                    std::find(BedMap.begin(), BedMap.end(), OverflowSpeakers[i].type);
                if (it == BedMap.end()) {
                    continue;
                }
                f32* out = bed_buffers[static_cast<std::size_t>(it - BedMap.begin())];
                if (out) {
                    for (u32 n = 0; n < frames; ++n) {
                        out[n] += mix[n];
                    }
                }
                continue;
            }
            if (f32* out = GetObjectBuffer(target, frames)) {
                std::copy_n(mix, frames, out);
            }
        }
    }

    f32* GetObjectBuffer(ISpatialAudioObject* obj, u32 frames) {
        if (!obj) {
            return nullptr;
        }
        BYTE* buffer = nullptr;
        UINT32 bytes = 0;
        if (FAILED(obj->GetBuffer(&buffer, &bytes)) || bytes < frames * sizeof(f32)) {
            return nullptr;
        }
        // Remember bed buffers so overflow panning can add to them.
        for (std::size_t c = 0; c < BedChannels; ++c) {
            if (statics[c].Get() == obj) {
                bed_buffers[c] = reinterpret_cast<f32*>(buffer);
            }
        }
        return reinterpret_cast<f32*>(buffer);
    }

    struct ActiveObject {
        ComPtr<ISpatialAudioObject> object;
        bool seen;
    };

    ComPtr<IMMDevice> device;
    ComPtr<ISpatialAudioClient> client;
    ComPtr<ISpatialAudioObjectRenderStream> stream;
    std::array<ComPtr<ISpatialAudioObject>, BedChannels> statics;
    std::array<ComPtr<ISpatialAudioObject>, OverflowSpeakers.size()> overflow_statics;
    std::array<f32*, BedChannels> bed_buffers{};
    std::array<std::array<f32, 3>, OverflowSpeakers.size()> speaker_vectors{};
    std::unordered_map<u64, ActiveObject> objects;
    std::unordered_map<u64, Decorrelator> decorrelators;
    struct SmoothState {
        Spatial::Position pos;
        u64 last_pass;
        Spatial::Position avg_dir{}; // ~300 ms average of the unit direction
        f32 unstable{0.0f};          // 0 steady .. 1 direction jumping around
    };
    /// Per-key speaker gains of the previous pass, ramped across each block so gain changes
    /// (including direction cut-overs) never click.
    struct LastGains {
        std::array<f32, OverflowSpeakers.size()> g{};
        u64 pass{};
    };
    std::unordered_map<u64, LastGains> last_gains;
    struct DistNow {
        std::array<f32, 11> power{};
        const std::vector<f32>* samples{};
    };
    struct DistState {
        std::array<f32, 11> power{};
        std::array<f32, 11> gain{};
        std::vector<Decorrelator> decor;
        u64 pass{};
    };
    std::unordered_map<u64, DistNow> dist_now;
    std::unordered_map<u64, DistState> dist_state;
    std::vector<f32> scratch_mono;
    std::unordered_map<u64, SmoothState> smoothed;
    u64 pass_counter{};
    std::unordered_map<u64, RearCompensation> rear_eq;
    struct CanopyState {
        struct Tap {
            u32 spk{};
            f32 gain{};
            std::vector<f32> buf;
            std::size_t pos{};
        };
        std::vector<Tap> taps;
        u8 canopy{0};
        u8 stereo_role{0};
        f32 last_vol{0.0f};
        u64 pass{0};
    };
    std::unordered_map<u64, CanopyState> canopy_states;
    CeilingReverb ceiling_reverb;
    std::vector<Pending> pending;
    std::vector<s16> bed;
    std::vector<f32> overflow_mix;
    std::unique_ptr<Spatial::TestObjectSource> test_source;
    WAVEFORMATEX format{};
    HANDLE event{};
    bool solo_objects{false};
    f32 object_gain{1.0f};
    bool bed_mode{false};
    bool hybrid_mode{false};
    enum class Mode { Bed, Hybrid, Objects, Vanilla };
    Mode active_mode{Mode::Hybrid};
    Mode mode{Mode::Hybrid};
    u64 last_cycle_pass{0};
    u64 last_solo_pass{0};
    std::array<std::vector<f32>, 6> announcements;
    std::atomic<bool> announcements_ready{false};
    const std::vector<f32>* speech{nullptr};
    std::size_t speech_pos{0};
    std::jthread tts_thread;
    f32 object_distance{DefaultObjectDistance};
    f32 rear_eq_db{0.0f};
    bool f3_was_down{false};
    bool f7_was_down{false};
    f32 cue_freq{0.0f};
    f32 cue_phase{0.0f};
    u32 cue_left{0};
    f32 height_scale{1.0f};
    f32 height_crossover{45.0f};
    f32 decorrelation{0.45f};
    f32 rear_width{0.0f};
    f32 near_radius{0.75f};
    f32 vanilla_spread{1.0f};
    f32 surround_back{0.30f};
    f32 reverb_height{0.45f};
    u64 passes{};
    u32 heartbeat{};
    u32 last_bed_sounds{};
    u64 wait_timeouts{};
    bool owns_objects;
    std::jthread worker;
};

/// Capture streams are not handled by this backend.
class SpatialNullStream final : public SinkStream {
public:
    using SinkStream::SinkStream;
    void AppendBuffer(SinkBuffer&, std::span<s16>) override {}
    std::vector<s16> ReleaseBuffer(u64) override {
        return {};
    }
};

} // namespace

SpatialSink::SpatialSink(std::string_view device_id_) : device_id{device_id_} {
    device_channels = BedChannels;
}

SpatialSink::~SpatialSink() {
    CloseStreams();
}

SinkStream* SpatialSink::AcquireSinkStream(Host& system, u32 system_channels_,
                                           const std::string& name, StreamType type) {
    system_channels = system_channels_;
    if (type == StreamType::In) {
        auto& s = streams.emplace_back(std::make_unique<SpatialNullStream>(system, type));
        return s.get();
    }
    // COM must be initialised on this thread to enumerate devices.
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    auto device = FindDevice(device_id);
    if (SUCCEEDED(com)) {
        CoUninitialize();
    }
    const bool owns = type == StreamType::Render && !objects_claimed;
    objects_claimed |= owns;
    auto& s = streams.emplace_back(std::make_unique<SpatialSinkStream>(
        system, type, system_channels_, std::move(device), owns, name));
    s->SetDeviceVolume(device_volume);
    return s.get();
}

void SpatialSink::CloseStream(SinkStream* stream) {
    std::erase_if(streams, [stream](const auto& s) { return s.get() == stream; });
}

void SpatialSink::CloseStreams() {
    streams.clear();
    objects_claimed = false;
}

f32 SpatialSink::GetDeviceVolume() const {
    return device_volume;
}

void SpatialSink::SetDeviceVolume(f32 volume) {
    device_volume = volume;
    for (auto& s : streams) {
        s->SetDeviceVolume(volume);
    }
}

void SpatialSink::SetSystemVolume(f32 volume) {
    for (auto& s : streams) {
        s->SetSystemVolume(volume);
    }
}

void SpatialSink::SetObjectSource(Spatial::ObjectSource* source) {
    g_object_source.store(source);
}

std::vector<std::string> ListSpatialSinkDevices(bool capture) {
    std::vector<std::string> names;
    if (capture) {
        return names;
    }
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDeviceCollection> devices;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                   IID_PPV_ARGS(&enumerator))) &&
        SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices))) {
        UINT count = 0;
        devices->GetCount(&count);
        for (UINT i = 0; i < count; ++i) {
            ComPtr<IMMDevice> d;
            if (SUCCEEDED(devices->Item(i, &d)) && SupportsObjects(d.Get())) {
                names.push_back(FriendlyName(d.Get()));
            }
        }
    }
    if (SUCCEEDED(com)) {
        CoUninitialize();
    }
    return names;
}

u32 GetSpatialLatency() {
    // Spatial render passes are 10 ms (480 frames at 48 kHz) on current Windows builds.
    return 480;
}

} // namespace AudioCore::Sink
