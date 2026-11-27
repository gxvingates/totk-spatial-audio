// SPDX-FileCopyrightText: Copyright 2026 totk-spatial-audio contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "audio_core/sink/sink.h"

namespace AudioCore::Spatial {
class ObjectSource;
}

namespace AudioCore::Sink {

/// Output sink using Windows Spatial Audio (ISpatialAudioClient).
///
/// The game's channel mix is written to static bed objects on its native channels only
/// (FL FR C LFE + Switch surrounds -> side surrounds). Nothing is upmixed, and height bed
/// channels stay unused. Positional sounds from the ObjectSource become dynamic audio objects
/// with real 3D positions, which the active endpoint renderer (Dolby Atmos for Home Theater /
/// Headphones, DTS:X, Windows Sonic) encodes natively.
class SpatialSink final : public Sink {
public:
    explicit SpatialSink(std::string_view device_id);
    ~SpatialSink() override;

    SinkStream* AcquireSinkStream(Host& system, u32 system_channels, const std::string& name,
                                  StreamType type) override;
    void CloseStream(SinkStream* stream) override;
    void CloseStreams() override;
    f32 GetDeviceVolume() const override;
    void SetDeviceVolume(f32 volume) override;
    void SetSystemVolume(f32 volume) override;

    /// Object provider for the render stream that owns dynamic objects. Not owned.
    static void SetObjectSource(Spatial::ObjectSource* source);

private:
    std::string device_id;
    std::vector<std::unique_ptr<SinkStream>> streams;
    bool objects_claimed{false};
};

/// Render endpoints that currently have a spatial audio format enabled.
std::vector<std::string> ListSpatialSinkDevices(bool capture);

/// Nominal latency of the backend, in samples at 48 kHz.
u32 GetSpatialLatency();

} // namespace AudioCore::Sink
