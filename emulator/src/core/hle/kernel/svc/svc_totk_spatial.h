// SPDX-FileCopyrightText: Copyright 2026 totk-spatial-audio contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "common/common_types.h"

namespace Core {
class System;
}

namespace Kernel::Svc {

/// SVC numbers used by the TotK spatial-audio hooks. Horizon does not use these; the
/// version-specific .pchtxt mod patches `svc #N` over one instruction at each hook site.
/// Even numbers capture emitter points, odd numbers tag a sound's voices.
constexpr u32 TotkSpatialSvcFirst = 0xE0;
constexpr u32 TotkSpatialSvcLast = 0xE3;

constexpr bool IsTotkSpatialSvc(u32 imm) {
    return imm >= TotkSpatialSvcFirst && imm <= TotkSpatialSvcLast;
}

/// Runs the hook for `imm`, including the instruction its `svc` replaced.
void CallTotkSpatial(Core::System& system, u32 imm);

} // namespace Kernel::Svc
