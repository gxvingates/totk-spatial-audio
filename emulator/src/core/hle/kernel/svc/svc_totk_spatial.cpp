// SPDX-FileCopyrightText: Copyright 2026 totk-spatial-audio contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Emulator-side hooks that give TotK's positional sounds their real 3D positions.
//
// Hook "point" runs where TotK's sound engine has just computed one emitter point and the
// listener for a contributor entry (FUN_7100a5ca2c in 1.0.0, FUN_710098ab84 in 1.1.0). We record, per entry, the nearest
// emitter point in listener space.
//
// Hook "sound" runs at the start of TotK's per-sound gain builder (FUN_71009c67b8 in 1.0.0).
// It resolves the sound's contributor entries to the recorded point and tags every voice of the
// sound (by renderer node id) with that position, so the audio renderer can turn the voice into a
// Windows Spatial Audio object.
//
// TotK listener space is +x right, +y up, -z forward: the same convention as Windows Spatial
// Audio, so positions pass through unchanged.

#include "core/hle/kernel/svc/svc_totk_spatial.h"

#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <mutex>
#include <unordered_map>

#include "audio_core/spatial/object_bus.h"
#include "common/logging.h"
#include "core/arm/arm_interface.h"
#include "core/core.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/kernel/kernel.h"
#include "core/hle/kernel/physical_core.h"
#include "core/hle/kernel/svc_types.h"
#include "core/memory.h"

namespace Kernel::Svc {
namespace {

using Clock = std::chrono::steady_clock;

/// Per-version layout. All offsets were traced on the running game (see docs/ARCHITECTURE.md).
struct Layout {
    // --- point hook: replaces `ldp s0, s1, [x29, #-0x88]` ---
    s64 emitter_fp_offset;  // emitter world position (3 floats) at [x29 + this]
    s64 listener_fp_offset; // listener world position (3 floats) at [x29 + this]
    u32 entry_reg;          // register holding the contributor entry
    u32 listener_reg;       // register holding the listener 3x4 world matrix
    // --- sound hook: replaces `sub sp, sp, #imm` ---
    u64 sound_prologue_sp;  // the #imm of that sub
    u64 sound_3d;           // sound -> 3D object
    u64 sound3d_entries;    // 3D object -> {u32 count; u32 pad; u64 entries[]}
    u64 sound_holder;       // sound -> holder; holder+8 -> voice holder
    u64 holder_voice;       // voice holder -> sound voice
    u64 voice_list_head;    // sound voice -> first channel node
    u64 voice_list_count;   // sound voice -> u32 channel count
    u64 voice_list_delta;   // sound voice -> s32 node-to-object delta
    u64 channel_voicetype;  // channel object -> nn::audio::VoiceType (first field: VoiceInfo*)
    u64 voiceinfo_node_id;  // VoiceInfo -> u32 renderer node id
};

constexpr Layout Totk100{
    .emitter_fp_offset = -0x88,
    .listener_fp_offset = -0xd8,
    .entry_reg = 27,
    .listener_reg = 24,
    .sound_prologue_sp = 0xd0,
    .sound_3d = 0x140,
    .sound3d_entries = 0x80,
    .sound_holder = 0xe8,
    .holder_voice = 0xe0,
    .voice_list_head = 0xf8,
    .voice_list_count = 0x100,
    .voice_list_delta = 0x104,
    .channel_voicetype = 0x80,
    .voiceinfo_node_id = 0x44,
};

// TotK 1.1.0 (main D5AD6AC7...): same structs and SDK (B9046C31) as 1.0.0. The point hook lives in
// FUN_710098ab84 at 0x710098b010 with a different frame layout and the entry in x26; the sound
// hook is FUN_71009d586c, whose prologue reserves 0xe0.
constexpr Layout Totk110{
    .emitter_fp_offset = -0x98,
    .listener_fp_offset = -0xc8,
    .entry_reg = 26,
    .listener_reg = 24,
    .sound_prologue_sp = 0xe0,
    .sound_3d = 0x140,
    .sound3d_entries = 0x80,
    .sound_holder = 0xe8,
    .holder_voice = 0xe0,
    .voice_list_head = 0xf8,
    .voice_list_count = 0x100,
    .voice_list_delta = 0x104,
    .channel_voicetype = 0x80,
    .voiceinfo_node_id = 0x44,
};

const Layout* LayoutFor(u32 imm) {
    switch (imm) {
    case 0xE0:
    case 0xE1:
        return &Totk100;
    case 0xE2:
    case 0xE3:
        return &Totk110;
    default:
        return nullptr;
    }
}

struct Point {
    AudioCore::Spatial::Position local{};
    f32 distance{};
    Clock::time_point time{};
};

std::mutex g_points_mutex;
std::unordered_map<u64, Point> g_points; // contributor entry -> nearest point this update
std::unordered_map<u32, u32> g_serials;  // node id -> serial of the sound currently on it
std::unordered_map<u32, u64> g_owner;    // node id -> sound object last seen on it

// Diagnostics, logged every few seconds.
struct Stats {
    u64 points{}, sounds{}, with_3d{}, with_entries{}, with_point{}, with_voice{}, voices{};
    u64 sound_types[4]{};
    Clock::time_point last{};
} g_stats;

void MaybeLogStats() {
    const auto now = Clock::now();
    if (now - g_stats.last < std::chrono::seconds(5)) {
        return;
    }
    if (g_stats.last != Clock::time_point{}) {
        LOG_INFO(Kernel_SVC,
                 "TotK spatial 5s: point-hooks={} sound-hooks={} 3d={} entries={} positioned={} "
                 "voiced={} voices-tagged={} tracked-entries={}",
                 g_stats.points, g_stats.sounds, g_stats.with_3d, g_stats.with_entries,
                 g_stats.with_point, g_stats.with_voice, g_stats.voices, g_points.size());
    }
    g_stats = Stats{};
    g_stats.last = now;
}

f32 AsF32(u32 bits) {
    return std::bit_cast<f32>(bits);
}

f32 ReadF32(Core::Memory::Memory& mem, u64 addr) {
    return AsF32(mem.Read32(addr));
}

void HookPoint(Core::System& system, const Layout& L, ThreadContext& ctx) {
    auto& mem = system.ApplicationMemory();
    const u64 fp = ctx.fp;

    // Emulate the replaced instruction: ldp s0, s1, [x29, #-0x88]
    const u32 s0 = mem.Read32(fp + L.emitter_fp_offset);
    const u32 s1 = mem.Read32(fp + L.emitter_fp_offset + 4);
    ctx.v[0] = {s0, 0};
    ctx.v[1] = {s1, 0};

    const u64 entry = ctx.r[L.entry_reg];
    const u64 listener = ctx.r[L.listener_reg];
    if (entry == 0 || listener == 0) {
        return;
    }

    const std::array<f32, 3> e{AsF32(s0), AsF32(s1), ReadF32(mem, fp + L.emitter_fp_offset + 8)};
    const std::array<f32, 3> l{ReadF32(mem, fp + L.listener_fp_offset),
                               ReadF32(mem, fp + L.listener_fp_offset + 4),
                               ReadF32(mem, fp + L.listener_fp_offset + 8)};
    std::array<f32, 12> m{};
    for (u32 i = 0; i < 12; ++i) {
        m[i] = ReadF32(mem, listener + 4 * i);
    }
    const std::array<f32, 3> d{e[0] - l[0], e[1] - l[1], e[2] - l[2]};
    // Listener matrix is row-major 3x4 (rotation | translation); local = R^T * d.
    AudioCore::Spatial::Position local{
        m[0] * d[0] + m[4] * d[1] + m[8] * d[2],
        m[1] * d[0] + m[5] * d[1] + m[9] * d[2],
        m[2] * d[0] + m[6] * d[1] + m[10] * d[2],
    };
    const f32 dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!std::isfinite(dist) || dist > 5000.0f) {
        return;
    }

    const auto now = Clock::now();
    std::scoped_lock lk{g_points_mutex};
    ++g_stats.points;
    MaybeLogStats();
    auto& p = g_points[entry];
    // Several emitter points can feed one entry (area sounds); keep the nearest of this update.
    if (now - p.time > std::chrono::milliseconds(20) || dist < p.distance) {
        p = Point{local, dist, now};
    }
}

void HookSound(Core::System& system, const Layout& L, ThreadContext& ctx) {
    // Emulate the replaced instruction: sub sp, sp, #imm
    ctx.sp -= L.sound_prologue_sp;

    auto& mem = system.ApplicationMemory();
    const u64 sound = ctx.r[0];
    if (sound == 0) {
        return;
    }
    {
        std::scoped_lock lk{g_points_mutex};
        ++g_stats.sounds;
        MaybeLogStats();
    }
    const u64 s3d = mem.Read64(sound + L.sound_3d);
    if (s3d == 0) {
        return; // not a 3D sound
    }
    {
        std::scoped_lock lk{g_points_mutex};
        ++g_stats.with_3d;
    }
    const u64 list = mem.Read64(s3d + L.sound3d_entries);
    if (list == 0) {
        return;
    }
    const u32 count = mem.Read32(list);
    const u64 entries = mem.Read64(list + 8);
    if (count == 0 || count > 16 || entries == 0) {
        return;
    }
    {
        std::scoped_lock lk{g_points_mutex};
        ++g_stats.with_entries;
    }

    Point best{};
    bool have = false;
    {
        const auto now = Clock::now();
        std::scoped_lock lk{g_points_mutex};
        for (u32 i = 0; i < count; ++i) {
            const u64 e = mem.Read64(entries + 8ull * i);
            if (e == 0 || (mem.Read8(e) & 1) == 0) {
                continue; // inactive contributor
            }
            const auto it = g_points.find(e);
            if (it == g_points.end() || now - it->second.time > std::chrono::milliseconds(250)) {
                continue;
            }
            if (!have || it->second.distance < best.distance) {
                best = it->second;
                have = true;
            }
        }
    }
    if (!have) {
        return;
    }
    {
        std::scoped_lock lk{g_points_mutex};
        ++g_stats.with_point;
    }

    // Voices of this sound: holder -> sound voice -> intrusive list of channel objects.
    const u64 holder_ref = mem.Read64(sound + L.sound_holder);
    const u64 holder = holder_ref ? mem.Read64(holder_ref + 8) : 0;
    const u64 svoice = holder ? mem.Read64(holder + L.holder_voice) : 0;
    if (svoice == 0) {
        return;
    }
    {
        std::scoped_lock lk{g_points_mutex};
        ++g_stats.with_voice;
    }
    const u32 channels = mem.Read32(svoice + L.voice_list_count);
    const s32 delta = static_cast<s32>(mem.Read32(svoice + L.voice_list_delta));
    u64 node = mem.Read64(svoice + L.voice_list_head);

    auto& bus = AudioCore::Spatial::ObjectBus::Get();
    for (u32 c = 0; c < channels && c < 8 && node != 0; ++c) {
        const u64 chobj = node - static_cast<s64>(delta);
        const u64 vinfo = mem.Read64(chobj + L.channel_voicetype);
        if (vinfo != 0) {
            const u32 node_id = mem.Read32(vinfo + L.voiceinfo_node_id);
            u32 serial;
            {
                std::scoped_lock lk{g_points_mutex};
                auto& owner = g_owner[node_id];
                auto& s = g_serials[node_id];
                if (owner != sound) {
                    owner = sound;
                    ++s;
                }
                serial = s;
            }
            {
                std::scoped_lock lk{g_points_mutex};
                ++g_stats.voices;
            }
            bus.SetPlacement(node_id, AudioCore::Spatial::Placement{
                                          .position = best.local,
                                          .volume = 1.0f, // renderer supplies the game's gain
                                          .priority = 1.0f / (1.0f + best.distance),
                                          .serial = serial,
                                      });
        }
        node = mem.Read64(node + 8);
    }
}

} // namespace

void CallTotkSpatial(Core::System& system, u32 imm) {
    const Layout* layout = LayoutFor(imm);
    auto& kernel = system.Kernel();
    auto& process = GetCurrentProcess(kernel);
    auto* arm = process.GetArmInterface(kernel.CurrentPhysicalCoreIndex());
    ThreadContext ctx{};
    arm->GetContext(ctx);
    if (layout == nullptr) {
        LOG_ERROR(Kernel_SVC, "TotK spatial: svc {:#x} has no layout for this game version", imm);
        return;
    }
    if ((imm & 1) == 0) {
        HookPoint(system, *layout, ctx);
    } else {
        HookSound(system, *layout, ctx);
    }
    arm->SetContext(ctx);
}

} // namespace Kernel::Svc
