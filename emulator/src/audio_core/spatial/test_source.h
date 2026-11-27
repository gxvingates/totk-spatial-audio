// SPDX-FileCopyrightText: Copyright 2026 totk-spatial-audio contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cmath>
#include <numbers>
#include <vector>

#include "audio_core/spatial/object_source.h"

namespace AudioCore::Spatial {

/// Diagnostic objects for verifying a real object-audio path end to end:
///  0: pulsed tone circling the listener at ear level (2 m, 8 s per lap)
///  1: pulsed tone sweeping front -> directly overhead -> behind (needs height speakers)
///  2: pulsed tone circling below ear level
/// Enable with EDEN_SPATIAL_TEST=1.
class TestObjectSource final : public ObjectSource {
public:
    void Render(u32 frames, u32 sample_rate,
                const std::function<void(const ObjectBlock&)>& emit) override {
        constexpr f32 two_pi = 2.0f * std::numbers::pi_v<f32>;
        const f32 dt = 1.0f / static_cast<f32>(sample_rate);
        const f32 t = static_cast<f32>(time_samples) * dt;

        for (u32 i = 0; i < 3; ++i) {
            auto& buf = buffers[i];
            buf.resize(frames);
            const f32 freq = 330.0f * static_cast<f32>(i + 1);
            for (u32 n = 0; n < frames; ++n) {
                const f32 ts = t + static_cast<f32>(n) * dt;
                // 4 Hz pulse so localisation cues are easy to hear.
                const f32 env = std::fmod(ts * 4.0f + static_cast<f32>(i) * 0.33f, 1.0f) < 0.5f
                                    ? 0.25f
                                    : 0.0f;
                phase[i] = std::fmod(phase[i] + two_pi * freq * dt, two_pi);
                buf[n] = env * std::sin(phase[i]);
            }

            Position pos{};
            if (i == 0) {
                const f32 a = two_pi * t / 8.0f;
                pos = {2.0f * std::sin(a), 0.0f, -2.0f * std::cos(a)};
            } else if (i == 1) {
                const f32 a = std::numbers::pi_v<f32> * (0.5f + 0.5f * std::sin(two_pi * t / 10.0f));
                pos = {0.0f, 2.0f * std::sin(a), -2.0f * std::cos(a)};
            } else {
                const f32 a = -two_pi * t / 12.0f;
                pos = {2.0f * std::sin(a), -1.2f, -2.0f * std::cos(a)};
            }

            emit(ObjectBlock{
                .key = 0x7E57'0000ull + i,
                .position = pos,
                .volume = 1.0f,
                .priority = 1.0f,
                .samples = buf,
            });
        }
        time_samples += frames;
    }

private:
    u64 time_samples{};
    std::array<f32, 3> phase{};
    std::array<std::vector<f32>, 3> buffers;
};

} // namespace AudioCore::Spatial
