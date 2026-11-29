// SPDX-FileCopyrightText: Copyright 2026 totk-spatial-audio contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <functional>
#include <span>

#include "common/common_types.h"

namespace AudioCore::Spatial {

/// Listener-relative position in meters, in Windows Spatial Audio axes:
/// +x right, +y up, -z forward.
using Position = std::array<f32, 3>;

/// One block of mono audio for a positional object, rendered for the current
/// spatial-audio pass.
struct ObjectBlock {
    /// Stable id for the lifetime of the sound (e.g. renderer voice id + generation).
    u64 key;
    Position position;
    /// Linear gain applied by the endpoint renderer (0..1).
    f32 volume;
    /// Higher wins when the endpoint has fewer dynamic objects than active sounds.
    f32 priority;
    /// Exactly `frames` mono float samples, valid until the visitor returns.
    std::span<const f32> samples;
    /// Wide or multi-point sound (waterfall, ambience bed): hybrid rendering keeps these in the
    /// speaker bed and sends only point sources as dynamic objects.
    bool diffuse{false};
    /// One of several emitter points of the same sound (key bits 60-61 = point slot).
    bool multipoint{false};
    /// One half (L or R) of a decoded 3D stereo pair (naturally decorrelated, no all-pass).
    bool stereo{false};
    /// Stereo channel role: 0 = mono, 1 = primary/L, 2 = secondary/R.
    u8 stereo_role{0};
    /// Non-zero for name-classified overhead Atmos canopy sounds (rain, thunder, sky wind,
    /// tree canopy, enveloping biome ambience): rendered across the 7.1.4 ceiling + surround bed
    /// with flat prime-delay decorrelation instead of collapsing to a single 3D point.
    /// 1 = Overhead (70% top), 2 = SkyWind (55% top), 3 = TreeCanopy (65% top), 4 = Enveloping (35% top).
    u8 canopy{0};
    /// How spread out TotK's own panner plays this sound (0 = a point, 1 = all around), measured
    /// from the game's 5.1 mix volumes, and that 5.1 power shape (FL FR FC SL SR, sum 1).
    f32 spread{0.0f};
    std::array<f32, 5> shape{};
    /// 0..1, how much the game re-picks this sound's emitter points every update.
    f32 repicked{0.0f};
};

/// Supplies positional audio to the spatial sink. Called on the sink's render
/// thread once per pass, with the same frame count the static bed is pulled with,
/// so objects and bed stay sample-aligned.
class ObjectSource {
public:
    virtual ~ObjectSource() = default;

    /// Produce `frames` samples for every active object and pass each block to `emit`.
    /// Objects not emitted in a pass are treated as ended.
    virtual void Render(u32 frames, u32 sample_rate,
                        const std::function<void(const ObjectBlock&)>& emit) = 0;
};

} // namespace AudioCore::Spatial
