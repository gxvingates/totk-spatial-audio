// SPDX-FileCopyrightText: Copyright 2026 totk-spatial-audio contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <deque>
#include <mutex>
#include <shared_mutex>
#include <span>
#include <unordered_map>
#include <vector>

#include "audio_core/spatial/object_source.h"

namespace AudioCore::Spatial {

/// Where the game wants a voice placed, as reported by the in-game plugin.
/// Up to this many emitter points per voice (e.g. a sound with two waterfalls).
constexpr u32 MaxPlacementPoints = 4;

struct Placement {
    Position position{};
    /// All emitter points of the sound (position is the nearest). When count > 1 the voice is
    /// rendered as one object per point, its power split by weights (sum of squares = 1).
    std::array<Position, MaxPlacementPoints> points{};
    std::array<f32, MaxPlacementPoints> weights{};
    u32 count{0};
    /// Width handling: wide area/river/waterfall sounds route to the 7.1.4 bed in hybrid mode
    /// while staying 100% in the spatial stream (bed_share = 0 avoids 25 ms comb-filtering with
    /// the dry bed). Rear spread can still set bed_share > 0 if explicitly requested.
    f32 object_share{1.0f};
    f32 bed_share{0.0f};
    bool wide{false};
    /// Stereo pair metadata for 2-channel 3D sounds (0 = mono, 1 = primary/L, 2 = secondary/R).
    /// When the secondary channel uses Mid/Side (-g) matrixing, ObjectBus decodes L/R in EndFrame.
    u8 stereo_role{0};
    u32 stereo_partner{0};
    /// Overhead Atmos canopy mode (0 = normal 3D, 1 = Overhead, 2 = SkyWind, 3 = TreeCanopy, 4 = Enveloping).
    u8 canopy{0};
    /// Filled by the bus from the game's own 5.1 pan of this voice (see SetVanillaPan).
    f32 vanilla_spread{0.0f};
    /// 0..1: how much the game re-picks this sound's emitter points every update (set by the
    /// hook). Only re-picked emitter sets (grass/leaves ambience) take the game's spread.
    f32 repicked{0.0f};
    std::array<f32, 5> vanilla_shape{};
    f32 volume{1.0f};
    f32 priority{0.0f};
    /// Bumped by the plugin each time the voice slot starts a new sound, so a reused
    /// renderer voice id never inherits another sound's object.
    u32 serial{};
    /// Last time the game refreshed this placement; stale placements are ignored.
    std::chrono::steady_clock::time_point updated{};
};

/// Carries dry, unpanned voice audio from the audio renderer to the spatial sink.
///
/// - Placement: written by the `spatial:u` service (game thread), read by the command generator
///   and the renderer.
/// - Audio: every renderer frame, tagged voices write their post-volume mono buffer
///   (Write), and EndFrame pushes one packet. The sink pops packets in order with the
///   same cadence as the bed, so objects stay sample-aligned with the channel mix.
class ObjectBus final : public ObjectSource {
public:
    static ObjectBus& Get();

    // ---- placement (spatial:u service) ----
    void SetPlacement(u32 voice_id, const Placement& placement);
    void ClearPlacement(u32 voice_id);
    void ClearAllPlacements();
    bool IsPlaced(u32 voice_id) const;
    /// Overall dry gain the game requested for this voice (from its mix volumes), applied as
    /// the object's volume so TotK's distance attenuation and mix levels are preserved.
    void SetGain(u32 voice_id, f32 gain);
    /// The game's own dry pan for this voice this frame (its mix volumes on the dry bus,
    /// `count` of them: 6 = FL FR FC LFE SL SR, 2 = stereo). Used to measure how wide TotK
    /// itself renders the sound, and with what shape.
    void SetVanillaPan(u32 voice_id, std::span<const f32> volumes, u32 count);
    /// Fraction of the game's dry pan to keep for a placed voice (0 for point sources).
    f32 GetBedShare(u32 voice_id) const;

    /// Diagnostics: count placed voices by channel count (logged every few seconds).
    void CountPlacedVoice(u32 channel_count);
    /// Diagnostics: dry sends replaced by objects vs effect sends kept, per voice channel.
    void CountSends(u32 dry, u32 wet);

    /// A/B switch: when disabled, nothing is placed and the game's own mix plays (vanilla).
    bool ToggleEnabled();
    /// Turns object placement on or off without a cue (the sink's mode cycle owns the cue).
    void SetEnabled(bool on) {
        enabled.store(on, std::memory_order_relaxed);
    }
    /// Hotkey presses waiting for the sink to advance its render-mode cycle.
    int TakeCycleRequests() {
        return cycle_requests.exchange(0);
    }
    bool IsEnabled() const {
        return enabled.load(std::memory_order_relaxed);
    }
    /// Pending audible cue for the last toggle: 1 = turned on, 2 = turned off, 0 = none.
    /// Consumed by the spatial sink.
    int TakeToggleCue() {
        return toggle_cue.exchange(0);
    }

    /// Placements not refreshed for this long are treated as gone.
    static constexpr std::chrono::milliseconds PlacementTimeout{300};

    // ---- producer (audio renderer DSP thread) ----
    void Write(u32 voice_id, std::span<const s32> mix_samples);
    /// Taps a channel (0..5 = FL FR FC LFE SL SR) of a wet-only reverb return bus (e.g. TotK
    /// Mix 8) for 3D overhead Atmos reverb, sample-aligned with the object packet stream.
    void AccumulateReverb(u32 channel, std::span<const s32> mix_samples, f32 gain);
    void EndFrame(u32 session_id, u32 sample_count);

    // ---- consumer (spatial sink render thread) ----
    void Render(u32 frames, u32 sample_rate,
                const std::function<void(const ObjectBlock&)>& emit) override;
    /// Wet reverb audio popped during the most recent Render() call (consumer-thread only).
    /// Returns an empty span if no wet reverb arrived this pass.
    std::span<const f32> LastReverbChannel(u32 channel) const;

private:
    struct Entry {
        u64 key;
        u32 voice_id;
        Placement placement;
        std::vector<f32> samples;
    };
    struct Packet {
        std::vector<Entry> entries;
        std::array<std::vector<f32>, 6> reverb;
        bool has_reverb{false};
        u32 frames{};
    };

    /// Latency cap: never hold more than ~40 ms of renderer frames (8 x 5 ms) for the sink, so
    /// positioned sounds cannot drift behind the channel bed. Oldest audio is dropped first.
    static constexpr std::size_t MaxQueuedPackets = 8;
    std::size_t max_depth{};
    u64 dropped_packets{};

    mutable std::shared_mutex placement_mutex;
    std::unordered_map<u32, Placement> placements;
    std::unordered_map<u32, f32> gains;
    struct VanillaPan {
        f32 spread{0.0f};
        f32 coherence_boost{1.0f};
        f32 n_eff{1.0f};
        bool mid_side{false};
        std::array<f32, 5> shape{};
        std::array<f32, 6> raw_vols{};
        bool fresh{true};
    };
    std::unordered_map<u32, VanillaPan> vanilla_pans;
    std::atomic<u64> placed_mono{};
    std::atomic<u64> placed_multi{};
    std::atomic<u64> sends_dry{};
    std::atomic<u64> sends_wet{};
    u64 stereo_pairs{};
    u64 stereo_mid_side{};
    u64 reverb_frames{};
    std::atomic<bool> enabled{true};
    std::atomic<int> toggle_cue{0};
    std::atomic<int> cycle_requests{0};
    std::chrono::steady_clock::time_point last_diag{};

    Packet building; // producer-thread only

    std::mutex queue_mutex;
    std::deque<Packet> queue;
    u32 head_offset{}; // frames of queue.front() already consumed

    std::unordered_map<u64, std::vector<f32>> scratch; // consumer-thread only
    std::unordered_map<u64, Placement> scratch_placement;
    std::array<std::vector<f32>, 6> scratch_reverb;
    bool scratch_has_reverb{false};
};

} // namespace AudioCore::Spatial
