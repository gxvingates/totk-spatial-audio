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
#include <cstdlib>
#include <bit>
#include <chrono>
#include <cmath>
#include <mutex>
#include <algorithm>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <format>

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
    case 0xE4:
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
    std::array<f32, 3> world_local{};
    f32 distance{};
    Clock::time_point time{};
    // Every distinct emitter point of this update (an entry can have several, e.g. two
    // waterfalls of one sound). Nearest first is not guaranteed.
    std::array<AudioCore::Spatial::Position, AudioCore::Spatial::MaxPlacementPoints> pts{};
    std::array<std::array<f32, 3>, AudioCore::Spatial::MaxPlacementPoints> world_pts{};
    std::array<f32, AudioCore::Spatial::MaxPlacementPoints> pts_dist{};
    u32 n{0};
    u64 emitter_matrix{}; // diagnostics: emitter 3x4 matrix the point came from (x3)
    std::array<u64, 31> regs{}; // diagnostics: x0..x28, fp, sp at the point hook
};

/// Adds a point to `p`, merging near-duplicates and keeping the nearest MaxPlacementPoints.
void AddPoint(Point& p, const AudioCore::Spatial::Position& pos, const std::array<f32, 3>& world,
              f32 dist) {
    constexpr f32 merge_sq = 0.75f * 0.75f;
    for (u32 i = 0; i < p.n; ++i) {
        const f32 dx = p.pts[i][0] - pos[0], dy = p.pts[i][1] - pos[1], dz = p.pts[i][2] - pos[2];
        if (dx * dx + dy * dy + dz * dz < merge_sq) {
            if (dist < p.pts_dist[i]) {
                p.pts[i] = pos;
                p.world_pts[i] = world;
                p.pts_dist[i] = dist;
            }
            return;
        }
    }
    if (p.n < p.pts.size()) {
        p.pts[p.n] = pos;
        p.world_pts[p.n] = world;
        p.pts_dist[p.n] = dist;
        ++p.n;
        return;
    }
    u32 far = 0;
    for (u32 i = 1; i < p.n; ++i) {
        if (p.pts_dist[i] > p.pts_dist[far]) {
            far = i;
        }
    }
    if (dist < p.pts_dist[far]) {
        p.pts[far] = pos;
        p.world_pts[far] = world;
        p.pts_dist[far] = dist;
    }
}

/// Camera listener (listener 1), refreshed by every point hook. All object positions are expressed
/// in this frame, because the player hears from the camera.
struct Camera {
    std::array<f32, 12> m{}; // row-major 3x4 world matrix
    std::array<f32, 3> pos{};
    Clock::time_point time{};
} g_camera;

std::mutex g_points_mutex;
std::unordered_map<u64, Point> g_points; // contributor entry -> nearest point this update
std::unordered_map<u32, u32> g_serials;  // node id -> serial of the sound currently on it
std::unordered_map<u32, u64> g_owner;    // node id -> sound object last seen on it

// Diagnostics, logged every few seconds.
struct Stats {
    u64 points{}, listener2{}, fallback{}, followed{}, follow_far{}, follow_seen{}, misses{}, sounds{},
        multipoint{}, wide{}, b32_single{}, b32_field{}, b64_multi{}, stereo_kept{}, wide_ground{},
        canopy{}, with_3d{}, with_entries{}, with_point{}, with_voice{}, voices{};
    f64 follow_dist_sum{};
    u64 sound_types[4]{};
    Clock::time_point last{};
} g_stats;

AudioCore::Spatial::Position DomeDir(f32 az_deg, f32 el_deg) {
    constexpr f32 rad = 3.14159265f / 180.0f;
    const f32 az = az_deg * rad;
    const f32 el = el_deg * rad;
    const f32 ce = std::cos(el);
    constexpr f32 r = 5.0f;
    return {r * ce * std::sin(az), r * std::sin(el), -r * ce * std::cos(az)};
}

struct DomeSpec {
    u8 mode{0};   // 0 = none, 1 = clean zero-delay dynamic Atmos dome object(s)
    u8 max_ch{2}; // 2 for mono/stereo weather, 4 for quad cavern/dungeon beds
    std::array<AudioCore::Spatial::Position, 4> pos{};
};

struct CachedAsset {
    std::string name;
    bool ground_foliage{false}; // Env_GrassShake* / Env_BushShake: always keep steady in 5.1 bed
    bool is_bgm{false};
    u8 bgm_tier{0}; // 1 = multi-stem / vertical highlight BGM, 2 = general stereo/4ch BGM
    DomeSpec dome_with_3d{};
    DomeSpec dome_no_3d{};
};
std::unordered_map<u64, CachedAsset> g_asset_cache;
std::unordered_map<std::string, u32> g_asset_diag;
Clock::time_point g_asset_diag_logged{};

DomeSpec ClassifyDome(std::string_view name, bool has_3d, u8& bgm_tier_out) {
    bgm_tier_out = 0;
    if (name.empty()) {
        return {};
    }
    const auto stereo_dome = [](f32 az_deg, f32 el_deg) {
        return DomeSpec{1, 2, {DomeDir(-az_deg, el_deg), DomeDir(+az_deg, el_deg), {}, {}}};
    };
    const auto mono_dome = [](f32 az_deg, f32 el_deg) {
        return DomeSpec{1, 2, {DomeDir(az_deg, el_deg), DomeDir(-az_deg, el_deg), {}, {}}};
    };
    const auto quad_dome = [](f32 el_deg) {
        return DomeSpec{1,
                        4,
                        {DomeDir(-45.0f, el_deg), DomeDir(+45.0f, el_deg),
                         DomeDir(-135.0f, el_deg), DomeDir(+135.0f, el_deg)}};
    };
    // 1) Depths 4-channel underground cavern bed -> 4 independent dynamic overhead corner objects
    if (name == "BaseNoise_UnderGrond_4ch") {
        return quad_dome(35.0f);
    }
    // Dungeon 4-corner base noise (separate mono streams per corner)
    if (name == "Env_BaseNoise_Dungeon_Front_L") {
        return mono_dome(-45.0f, 35.0f);
    }
    if (name == "Env_BaseNoise_Dungeon_Front_R") {
        return mono_dome(+45.0f, 35.0f);
    }
    if (name == "Env_BaseNoise_Dungeon_Rear_L") {
        return mono_dome(-135.0f, 35.0f);
    }
    if (name == "Env_BaseNoise_Dungeon_Rear_R") {
        return mono_dome(+135.0f, 35.0f);
    }
    // 2) Rain: TotK plays Near (2ch) + Far (2ch) simultaneously -> 4 independent dynamic overhead
    //    objects forming a crisp, zero-delay 360-degree Atmos sky dome!
    if (name.starts_with("Env_Rain_Near")) {
        return stereo_dome(50.0f, 50.0f);
    }
    if (name.starts_with("Env_Rain_Far")) {
        return stereo_dome(130.0f, 45.0f);
    }
    if (!has_3d && name.starts_with("Env_Rain_")) {
        return stereo_dome(55.0f, 55.0f);
    }
    // 3) Distant thunder, Ascend whoosh, non-3D Supercell storm & non-3D ThunderFall
    if (name.starts_with("Env_FarawayThunder") || name.starts_with("Env_BrownNoise_Ascending") ||
        (!has_3d && (name.starts_with("Supercell_") || name.starts_with("ThunderFall")))) {
        return stereo_dome(55.0f, 60.0f);
    }
    // 4) Forest tree canopies: Far (2ch) wide overhead sides + Near (1ch) directly overhead
    if (name.starts_with("Env_ForestShake_Far")) {
        return stereo_dome(75.0f, 42.0f);
    }
    if (name.starts_with("Env_ForestShake_Near") || name.starts_with("Env_ForestShake")) {
        return mono_dome(0.0f, 55.0f);
    }
    // 5) Skydiving, tower launch, blizzards & sky winds (clean dynamic overhead objects)
    if (name == "Wind_Glide_Base_01") {
        return mono_dome(-65.0f, 42.0f);
    }
    if (name == "Wind_Glide_Move_01") {
        return mono_dome(+65.0f, 42.0f);
    }
    if (name.starts_with("Wind_Glide_")) {
        return stereo_dome(50.0f, 55.0f);
    }
    if (name.starts_with("Env_SuperHeavySnow") || name.starts_with("Env_Wind_Global")) {
        return stereo_dome(65.0f, 45.0f);
    }
    if (name.starts_with("Env_FieldWind_Strong") || name.starts_with("wind_high_") ||
        name.starts_with("wind_low_") || name.starts_with("Pl_CannonJump_Wind") ||
        name == "SkyObj_AncientMemoryIsland_FallWind") {
        return mono_dome(0.0f, 50.0f);
    }
    // 6) Steady biome winds & Depths gloom area washes
    // Env_Miasma_Area_ms uses shifting 8-entry terrain probes across the Depths floor (which
    // swirled and popped on probe misses); placing it steadily wide & low (-15 deg) keeps gloom
    // grounded below you with zero swirling or popping.
    if (name.starts_with("Env_Miasma_Area_ms")) {
        return stereo_dome(80.0f, -15.0f);
    }
    if (name.starts_with("Env_FieldWind_") || name.starts_with("Env_Miasma_OpeningField")) {
        return stereo_dome(90.0f, 25.0f);
    }
    // 7) Non-3D ambient forest insects
    if (!has_3d && name.starts_with("Env_ForestInsect")) {
        return mono_dome(0.0f, 38.0f);
    }
    // 8) Teleporting, Skyview Tower blast-off & Lightroot/Shrine pillars (overhead Atmos lift!)
    if (name.starts_with("Event_Demo_MapWarp") || name.starts_with("MapWarp_Horse") ||
        name.starts_with("Dm_CheckPoint_LightFall") ||
        name.starts_with("Dm_CheckPoint_LightPillar") ||
        name.starts_with("Dm_CheckPoint_Shine") || name == "Dm_ZonauShrineEntrance_Open") {
        return stereo_dome(45.0f, 60.0f);
    }
    if (name.starts_with("DmF_SY_Cannon_C15_") || name.starts_with("DmF_SY_Cannon_C16_") ||
        name.starts_with("DmF_SY_Cannon_C17_") || name.starts_with("DmF_SY_Cannon_C18_")) {
        return stereo_dome(45.0f, 60.0f);
    }
    // 9) Tiered Atmos Music (covers all 1,009 BGM_* streams in TotK automatically!)
    // Tier 1 (EDEN_SPATIAL_MUSIC >= 1): true multi-stem scores + vertical cinematic highlights.
    // Tier 2 (EDEN_SPATIAL_MUSIC >= 2): all remaining stereo & 4-channel BGM tracks placed on a
    // clean, wide front-elevated Atmos hall stage (keeping bass/melody strong in front).
    if (name.starts_with("BGM_")) {
        // 9a) Skydive & Chasm Dive multi-stem orchestra (43 stems)
        if (name.starts_with("BGM_SkyDive_") || name.starts_with("BGM_DeepHoleDive_")) {
            bgm_tier_out = 1;
            if (name.contains("_Pf_") && (name.contains("_L") || name.ends_with("IntroL"))) {
                return DomeSpec{1,
                                4,
                                {DomeDir(-40.0f, 35.0f), DomeDir(-110.0f, 30.0f),
                                 DomeDir(-75.0f, 50.0f), DomeDir(-145.0f, 25.0f)}};
            }
            if (name.contains("_Pf_") && (name.contains("_R") || name.ends_with("IntroR"))) {
                return DomeSpec{1,
                                4,
                                {DomeDir(+40.0f, 35.0f), DomeDir(+110.0f, 30.0f),
                                 DomeDir(+75.0f, 50.0f), DomeDir(+145.0f, 25.0f)}};
            }
            if (name.contains("_Fl_")) {
                return stereo_dome(40.0f, 52.0f);
            }
            if (name.contains("_Sax_")) {
                return stereo_dome(30.0f, 30.0f);
            }
            if (name.contains("_Blowing_0")) {
                return mono_dome(-55.0f, 48.0f);
            }
            if (name.contains("_Blowing_1")) {
                return mono_dome(+55.0f, 48.0f);
            }
            if (name.contains("_HarpAndVc_") || name.contains("_Vla_") ||
                name.contains("_Vn_BendDown") || name.contains("_Pizz")) {
                return stereo_dome(75.0f, 25.0f);
            }
            return stereo_dome(50.0f, 35.0f);
        }
        // 9b) Sky Island multi-stem score (34 stems): bass wide & low, melody floating overhead
        if (name.starts_with("BGM_EnvSky_")) {
            bgm_tier_out = 1;
            if (name.contains("_Bass_")) {
                return stereo_dome(50.0f, 8.0f);
            }
            return stereo_dome(45.0f, 48.0f);
        }
        // 9c) Overworld / Cave multi-stem ambience music (122 stems): Part0/1 front, Part2/3 aloft
        if (name.starts_with("BGM_EnvField_")) {
            bgm_tier_out = 1;
            if (name.contains("_Part2_") || name.contains("_Part3_")) {
                return stereo_dome(65.0f, 38.0f);
            }
            return stereo_dome(45.0f, 18.0f);
        }
        // 9d) Region discovery chords (8 stems): Main wide front, Sub high shimmer
        if (name.starts_with("BGM_LocationOpen_")) {
            bgm_tier_out = 1;
            if (name.contains("_Sub")) {
                return stereo_dome(50.0f, 48.0f);
            }
            return stereo_dome(45.0f, 22.0f);
        }
        // 9e) Stable Trotters ensemble stems
        if (name.starts_with("BGM_HorseInn_Ens")) {
            bgm_tier_out = 1;
            if (name.contains("Fl")) {
                return stereo_dome(35.0f, 32.0f);
            }
            if (name.contains("Bodhran")) {
                return stereo_dome(55.0f, 10.0f);
            }
            return stereo_dome(50.0f, 22.0f);
        }
        // 9f) Skyview Tower launch, Item/Heart fanfares, Dragons, Thunderhead Isles
        if (name.starts_with("BGM_DmF_SY_Cannon_") || name.starts_with("BGM_Get") ||
            name.starts_with("BGM_Dragon") || name.starts_with("BGM_Cumulonimbus")) {
            bgm_tier_out = 1;
            return DomeSpec{1,
                            4,
                            {DomeDir(-48.0f, 38.0f), DomeDir(+48.0f, 38.0f),
                             DomeDir(-125.0f, 32.0f), DomeDir(+125.0f, 32.0f)}};
        }
        // 9g) Universal catch-all for ALL other stereo & 4-channel BGM tracks in TotK:
        // clean wide front-elevated stage (+18 deg) for 2ch, elevated 4-corner dome for 4ch.
        bgm_tier_out = 2;
        return DomeSpec{1,
                        4,
                        {DomeDir(-45.0f, 18.0f), DomeDir(+45.0f, 18.0f),
                         DomeDir(-130.0f, 22.0f), DomeDir(+130.0f, 22.0f)}};
    }
    return {};
}

/// Reads Nintendo's AMTA v5 asset name from holder+0x30 (verified 100% across TotK .bars).
/// Cached by AMTA address so steady-state cost is a single hash lookup.
CachedAsset LookupAsset(Core::Memory::Memory& mem, u64 holder) {
    if (holder == 0) {
        return {};
    }
    const u64 amta = mem.Read64(holder + 0x30);
    if (amta < 0x10000000ull) {
        return {};
    }
    {
        std::scoped_lock lk{g_points_mutex};
        if (const auto it = g_asset_cache.find(amta); it != g_asset_cache.end()) {
            return it->second;
        }
    }
    CachedAsset res{};
    if (mem.IsValidVirtualAddressRange(amta, 0x38) && mem.Read32(amta) == 0x41544d41u) { // "AMTA"
        const u32 sz = mem.Read32(amta + 8);
        const u32 rel = mem.Read32(amta + 0x24);
        if (sz >= 0x38 && sz <= 0x4000 && 0x24u + rel < sz) {
            const u64 pos = amta + 0x24ull + rel;
            const u32 max_len = std::min<u32>(sz - (0x24u + rel), 96u);
            if (mem.IsValidVirtualAddressRange(pos, max_len)) {
                std::string name;
                name.reserve(32);
                bool ok = true;
                for (u32 i = 0; i < max_len; ++i) {
                    const u8 ch = mem.Read8(pos + i);
                    if (ch == 0) {
                        break;
                    }
                    if (ch < 32 || ch >= 127) {
                        ok = false;
                        break;
                    }
                    name.push_back(static_cast<char>(ch));
                }
                if (ok && name.size() >= 2) {
                    res.ground_foliage =
                        name.starts_with("Env_GrassShake") || name.starts_with("Env_BushShake");
                    res.is_bgm = name.starts_with("BGM_");
                    u8 t1 = 0, t2 = 0;
                    res.dome_with_3d = ClassifyDome(name, true, t1);
                    res.dome_no_3d = ClassifyDome(name, false, t2);
                    res.bgm_tier = std::max(t1, t2);
                    res.name = std::move(name);
                }
            }
        }
    }
    {
        std::scoped_lock lk{g_points_mutex};
        if (g_asset_cache.size() > 4096) {
            g_asset_cache.clear();
        }
        g_asset_cache.emplace(amta, res);
    }
    return res;
}

struct JumpWatch {
    std::array<f32, 3> dir{};
    Clock::time_point last{};
    std::array<Clock::time_point, 3> recent{};
    u32 ri{};
    Clock::time_point handback_until{};
    u32 jumps{}, updates{}, handed_back{}, entries{}, points{};
    f32 distance{}, width{-1.0f};
    bool fallback{};
    bool vanilla{};            // left to the game's own mix for the rest of the sound's life
    bool field_ambience{};     // 32-bin multi-emitter terrain/foliage wash: keep TotK's native 5.1 pan
    std::array<std::array<f32, 3>, AudioCore::Spatial::MaxPlacementPoints> prev_world{};
    u32 prev_n{};
    f32 repick{};              // 0 = emitters fixed in the world .. 1 = re-picked every update
    const char* reason{"no"};
    Clock::time_point bins_logged{};
};
u32 g_bin_lines{};
std::unordered_map<u64, JumpWatch> g_jumpy;
Clock::time_point g_camera_cut{};
Clock::time_point g_jumpy_logged{};

void MaybeLogStats() {
    const auto now = Clock::now();
    if (now - g_stats.last < std::chrono::seconds(5)) {
        return;
    }
    if (g_stats.last != Clock::time_point{}) {
        LOG_INFO(Kernel_SVC,
                 "TotK spatial 5s: point-hooks={} listener2-hooks={} fallback-positioned={} (via +0x168: {}, "
                 "too-far: {}, avg-dist {:.1f}m) multi-point={} wide={} b32-single={} b32-field={} b64-multi={} "
                 "canopy={} stereo-kept={} sound-hooks={} 3d={} entries={} positioned={} voiced={} "
                 "voices-tagged={} tracked-entries={}",
                 g_stats.points, g_stats.listener2, g_stats.fallback, g_stats.followed,
                 g_stats.follow_far,
                 g_stats.follow_seen ? g_stats.follow_dist_sum / g_stats.follow_seen : 0.0,
                 g_stats.multipoint, g_stats.wide, g_stats.b32_single, g_stats.b32_field,
                 g_stats.b64_multi, g_stats.canopy, g_stats.stereo_kept, g_stats.sounds,
                 g_stats.with_3d, g_stats.with_entries, g_stats.with_point, g_stats.with_voice,
                 g_stats.voices, g_points.size());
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

/// World offset -> listener space (+x right, +y up, -z forward, Windows Spatial Audio axes).
/// By default the listener is the camera, full orientation included (as in Atmos games).
/// EDEN_SPATIAL_LEVEL_LISTENER=1 keeps it level instead: the camera's heading without its pitch
/// or roll, so tilting the camera does not swing sounds up or down.
/// `m` is the camera's row-major 3x4 world matrix; its columns are the camera axes.
AudioCore::Spatial::Position ToListener(const std::array<f32, 12>& m, const std::array<f32, 3>& d) {
    static const bool level = [] {
        const char* v = std::getenv("EDEN_SPATIAL_LEVEL_LISTENER");
        return v && v[0] == '1';
    }();
    if (!level) {
        return {m[0] * d[0] + m[4] * d[1] + m[8] * d[2], m[1] * d[0] + m[5] * d[1] + m[9] * d[2],
                m[2] * d[0] + m[6] * d[1] + m[10] * d[2]};
    }
    // Camera forward is -Z (third column, negated); flatten it onto the horizontal plane.
    f32 fx = -m[2], fz = -m[10];
    f32 fl = std::sqrt(fx * fx + fz * fz);
    if (fl < 1e-4f) {
        // Looking straight up/down: fall back to the camera's up vector projected flat.
        fx = m[1];
        fz = m[9];
        fl = std::max(std::sqrt(fx * fx + fz * fz), 1e-4f);
    }
    fx /= fl;
    fz /= fl;
    // right = forward x up(0,1,0) = (-fz, 0, fx)
    const f32 rx = -fz, rz = fx;
    return {d[0] * rx + d[2] * rz, d[1], -(d[0] * fx + d[2] * fz)};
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
    AudioCore::Spatial::Position local = ToListener(m, d);
    const f32 dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!std::isfinite(dist) || dist > 5000.0f) {
        return;
    }

    const auto now = Clock::now();
    std::scoped_lock lk{g_points_mutex};
    g_camera.m = m;
    g_camera.pos = l;
    g_camera.time = now;
    ++g_stats.points;
    MaybeLogStats();
    auto& p = g_points[entry];
    // Several emitter points can feed one entry (area sounds, paired waterfalls) in one tight
    // loop (~<1 ms). Start a fresh set each 60 Hz frame (~16.7 ms) so consecutive frames never
    // merge camera-rotated duplicates of the same emitter.
    if (now - p.time > std::chrono::milliseconds(5)) {
        p = Point{};
        p.local = local;
        p.world_local = e;
        p.distance = dist;
        p.time = now;
        p.emitter_matrix = ctx.r[3];
        for (u32 i = 0; i < 29; ++i) {
            p.regs[i] = ctx.r[i];
        }
        p.regs[29] = ctx.fp;
        p.regs[30] = ctx.sp;
    } else if (dist < p.distance) {
        p.local = local;
        p.world_local = e;
        p.distance = dist;
    }
    AddPoint(p, local, e, dist);
}

/// Diagnostics: find a fixed pointer path sound -> ... -> emitter matrix, so positions can be read
/// for every 3D sound directly. Breadth-first over the sound's pointer graph, depth <= 3.
std::unordered_map<std::string, u32> g_paths;
Clock::time_point g_paths_logged{};

void FindEmitterPath(Core::Memory::Memory& mem, u64 sound, const Point& pt) {
    const u64 target = pt.emitter_matrix;
    struct Node {
        u64 addr;
        std::string path;
    };
    std::vector<Node> frontier{{sound, "sound"}};
    for (int depth = 0; depth < 3; ++depth) {
        std::vector<Node> next;
        for (const auto& n : frontier) {
            if (!mem.IsValidVirtualAddressRange(n.addr, 0x200)) {
                continue;
            }
            for (u64 off = 0; off < 0x200; off += 8) {
                const u64 q = mem.Read64(n.addr + off);
                if (q == target || (q < target && target - q <= 0x80 && (target - q) % 4 == 0)) {
                    const std::string path = n.path + std::format("->+{:#x}", off) +
                                             (q == target ? "" : std::format(" (matrix at +{:#x})", target - q));
                    ++g_paths[path];
                }
                // Any pointer the point hook had in a register (emitter object, list, params...).
                for (u32 r = 0; r < 31; ++r) {
                    const u64 v = pt.regs[r];
                    if (v >= 0x2000000000 && v < 0x2200000000 && q == v && r != 3) {
                        ++g_paths[n.path + std::format("->+{:#x} == point-hook {}", off,
                                                       r == 29 ? std::string("fp")
                                                               : r == 30 ? std::string("sp")
                                                                         : std::format("x{}", r))];
                    }
                }
                if (depth < 2 && ((q >= 0x2000000000 && q < 0x2200000000) ||
                                  (q >= 0x80000000 && q < 0x100000000)) && next.size() < 256) {
                    next.push_back({q, n.path + std::format("->+{:#x}", off)});
                }
            }
        }
        frontier = std::move(next);
    }
}

/// Listener-2 (player-centred) emitter points. Only the emitter's world position is used; it is
/// placed relative to the camera listener captured by HookPoint.
struct Listener2Site {
    s64 emitter_fp_offset; // emitter world position at [x29 + this]
    u32 entry_reg;
    // replaced instruction: ldr x<dst>, [x<base>, #imm]
    u32 ldr_dst;
    u32 ldr_base;
    u64 ldr_imm;
};

constexpr Listener2Site Totk100Listener2{
    .emitter_fp_offset = -0x58, .entry_reg = 26, .ldr_dst = 21, .ldr_base = 27, .ldr_imm = 0xb8};

void HookListener2(Core::System& system, const Listener2Site& S, ThreadContext& ctx) {
    auto& mem = system.ApplicationMemory();
    ctx.r[S.ldr_dst] = mem.Read64(ctx.r[S.ldr_base] + S.ldr_imm);

    const u64 entry = ctx.r[S.entry_reg];
    if (entry == 0) {
        return;
    }
    const u64 fp = ctx.fp;
    const std::array<f32, 3> e{ReadF32(mem, fp + S.emitter_fp_offset),
                               ReadF32(mem, fp + S.emitter_fp_offset + 4),
                               ReadF32(mem, fp + S.emitter_fp_offset + 8)};
    const auto now = Clock::now();
    std::scoped_lock lk{g_points_mutex};
    ++g_stats.listener2;
    if (now - g_camera.time > std::chrono::milliseconds(250)) {
        return; // no fresh camera yet
    }
    const auto& m = g_camera.m;
    const std::array<f32, 3> d{e[0] - g_camera.pos[0], e[1] - g_camera.pos[1],
                               e[2] - g_camera.pos[2]};
    const AudioCore::Spatial::Position local = ToListener(m, d);
    const f32 dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!std::isfinite(dist) || dist > 5000.0f) {
        return;
    }
    auto& p = g_points[entry];
    if (now - p.time > std::chrono::milliseconds(5)) {
        p = Point{};
        p.local = local;
        p.world_local = e;
        p.distance = dist;
        p.time = now;
    } else if (dist < p.distance) {
        p.local = local;
        p.world_local = e;
        p.distance = dist;
    }
    AddPoint(p, local, e, dist);
}

/// Fallback position for sounds whose contributor entries never reached the point hook: follow the
/// panner -> emitter links found in game (sound+0x148 -> slot -> object, matrix at +0x20) and
/// accept the nearest candidate that is a genuine rigid transform.
bool IsRigid(const std::array<f32, 12>& m) {
    for (const f32 v : m) {
        if (!std::isfinite(v)) {
            return false;
        }
    }
    const auto dot = [&](int a, int b) {
        return m[a] * m[b] + m[a + 4] * m[b + 4] + m[a + 8] * m[b + 8];
    };
    for (int c = 0; c < 3; ++c) {
        if (std::abs(dot(c, c) - 1.0f) > 0.02f) {
            return false; // column not unit length
        }
    }
    if (std::abs(dot(0, 1)) > 0.02f || std::abs(dot(0, 2)) > 0.02f || std::abs(dot(1, 2)) > 0.02f) {
        return false;
    }
    return std::abs(m[3]) < 20000.0f && std::abs(m[7]) < 20000.0f && std::abs(m[11]) < 20000.0f &&
           (std::abs(m[3]) + std::abs(m[7]) + std::abs(m[11])) > 0.01f;
}

/// Diagnostics for sounds with no position: search the sound's pointer graph for rigid transforms
/// and log the path plus distance from the camera, along with listener ids and panner class.
struct MissStat {
    u32 hits{};
    f64 dist_sum{};
};
std::unordered_map<std::string, MissStat> g_miss_paths;
std::unordered_map<std::string, u32> g_miss_kinds;
Clock::time_point g_miss_logged{};

void ProbeUnpositioned(Core::Memory::Memory& mem, u64 sound, u64 list_entries, u32 count) {
    // listener ids and panner class
    std::string kind = "listeners=";
    for (u32 i = 0; i < count && i < 4; ++i) {
        const u64 e = mem.Read64(list_entries + 8ull * i);
        kind += e ? std::format("{}{}", mem.Read16(e + 2), (mem.Read8(e) & 1) ? "a" : "i") : "-";
        kind += ",";
    }
    const u64 panner = mem.Read64(sound + 0x148);
    kind += std::format(" panner-vt={:#x}", panner ? mem.Read64(panner) : 0);
    ++g_miss_kinds[kind];

    struct Node {
        u64 addr;
        std::string path;
    };
    std::vector<Node> frontier{{sound, "sound"}};
    for (int depth = 0; depth < 3; ++depth) {
        std::vector<Node> next;
        for (const auto& n : frontier) {
            if (!mem.IsValidVirtualAddressRange(n.addr, 0x200)) {
                continue;
            }
            for (u64 off = 0; off < 0x200; off += 8) {
                const u64 q = mem.Read64(n.addr + off);
                if (q < 0x2000000000 || q >= 0x2200000000 || !mem.IsValidVirtualAddressRange(q, 0x90)) {
                    continue;
                }
                for (u64 k = 0; k <= 0x60; k += 0x10) {
                    std::array<f32, 12> m{};
                    for (u32 i = 0; i < 12; ++i) {
                        m[i] = ReadF32(mem, q + k + 4 * i);
                    }
                    if (!IsRigid(m)) {
                        continue;
                    }
                    const f32 dx = m[3] - g_camera.pos[0], dy = m[7] - g_camera.pos[1],
                              dz = m[11] - g_camera.pos[2];
                    const f32 dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                    if (dist > 500.0f) {
                        continue;
                    }
                    auto& st = g_miss_paths[n.path + std::format("->+{:#x} (matrix at +{:#x})", off, k)];
                    ++st.hits;
                    st.dist_sum += dist;
                }
                if (depth < 2 && next.size() < 192) {
                    next.push_back({q, n.path + std::format("->+{:#x}", off)});
                }
            }
        }
        frontier = std::move(next);
    }

    const auto now = Clock::now();
    if (now - g_miss_logged > std::chrono::seconds(10)) {
        g_miss_logged = now;
        std::vector<std::pair<u32, std::string>> top;
        for (const auto& [path, st] : g_miss_paths) {
            top.emplace_back(st.hits, std::format("{} avg-dist={:.1f}m", path, st.dist_sum / st.hits));
        }
        std::sort(top.rbegin(), top.rend());
        for (size_t i = 0; i < top.size() && i < 12; ++i) {
            LOG_INFO(Kernel_SVC, "TotK spatial MISS-path x{}: {}", top[i].first, top[i].second);
        }
        std::vector<std::pair<u32, std::string>> kinds;
        for (const auto& [k, n] : g_miss_kinds) {
            kinds.emplace_back(n, k);
        }
        std::sort(kinds.rbegin(), kinds.rend());
        for (size_t i = 0; i < kinds.size() && i < 8; ++i) {
            LOG_INFO(Kernel_SVC, "TotK spatial MISS-kind x{}: {}", kinds[i].first, kinds[i].second);
        }
    }
}

bool FallbackPosition(Core::Memory::Memory& mem, u64 sound, Point& out) {
    if (Clock::now() - g_camera.time > std::chrono::milliseconds(250)) {
        return false;
    }
    const auto place = [&](const std::array<f32, 12>& m, Point& p) {
        const auto& c = g_camera.m;
        const std::array<f32, 3> d{m[3] - g_camera.pos[0], m[7] - g_camera.pos[1],
                                   m[11] - g_camera.pos[2]};
        p.distance = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        p.local = ToListener(c, d);
        p.time = Clock::now();
    };
    // 1) The transform the sound follows: sound+0x168 -> 3x4 world matrix. Found on every
    //    listener-2-only sound sampled in game (blacksmith, impacts, ...).
    if (const u64 follow = mem.Read64(sound + 0x168);
        follow >= 0x2000000000 && follow < 0x2200000000 &&
        mem.IsValidVirtualAddressRange(follow, 48)) {
        std::array<f32, 12> m{};
        for (u32 i = 0; i < 12; ++i) {
            m[i] = ReadF32(mem, follow + 4 * i);
        }
        if (IsRigid(m)) {
            place(m, out);
            g_stats.follow_dist_sum += out.distance;
            ++g_stats.follow_seen;
            // Farther than this it is an area/zone anchor rather than the sound's own emitter;
            // let the panner/emitter links below position it instead.
            if (out.distance < 100.0f) {
                ++g_stats.followed;
                return true;
            }
            ++g_stats.follow_far;
        }
    }
    // 2) Panner -> emitter links.
    const u64 panner = mem.Read64(sound + 0x148);
    if (panner == 0 || !mem.IsValidVirtualAddressRange(panner + 0x1c0, 0x40)) {
        return false;
    }
    bool have = false;
    for (u64 slot = 0x1c0; slot <= 0x1f8; slot += 8) {
        const u64 obj = mem.Read64(panner + slot);
        if (obj < 0x2000000000 || obj >= 0x2200000000 || !mem.IsValidVirtualAddressRange(obj, 0x1c0)) {
            continue;
        }
        for (const u64 link : {0xd0ull, 0x1b0ull, 0x1b8ull, 0x168ull}) {
            const u64 em = mem.Read64(obj + link);
            if (em < 0x2000000000 || em >= 0x2200000000 ||
                !mem.IsValidVirtualAddressRange(em + 0x20, 48)) {
                continue;
            }
            std::array<f32, 12> m{};
            for (u32 i = 0; i < 12; ++i) {
                m[i] = ReadF32(mem, em + 0x20 + 4 * i);
            }
            if (!IsRigid(m)) {
                continue;
            }
            const auto& c = g_camera.m;
            const std::array<f32, 3> d{m[3] - g_camera.pos[0], m[7] - g_camera.pos[1],
                                       m[11] - g_camera.pos[2]};
            const f32 dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (dist > 3000.0f || (have && dist >= out.distance)) {
                continue;
            }
            out.local = ToListener(c, d);
            out.distance = dist;
            out.time = Clock::now();
            have = true;
        }
    }
    return have;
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
    // Resolve holder + AMTA asset name early so non-3D weather/sky sounds (rain, thunder, wind)
    // can be promoted to 7.1.4 overhead Atmos canopy even when TotK plays them without 3D points.
    const u64 holder_ref = mem.Read64(sound + L.sound_holder);
    const u64 holder = holder_ref ? mem.Read64(holder_ref + 8) : 0;
    const u64 svoice = holder ? mem.Read64(holder + L.holder_voice) : 0;
    const CachedAsset asset = LookupAsset(mem, holder);
    static const bool canopy_on = [] {
        const char* v = std::getenv("EDEN_SPATIAL_CANOPY");
        return !v || v[0] != '0';
    }();
    // EDEN_SPATIAL_MUSIC: 0 = vanilla 5.1 bed music, 1 = multi-stem & vertical highlights only,
    // 2 (default) = full Atmos music covering all 1,009 BGM_* tracks (with custom 3D stem placement
    // for SkyDive, DeepHoleDive, EnvSky, EnvField, LocationOpen, Tower Launch, Fanfares & Dragons).
    static const int music_mode = [] {
        const char* v = std::getenv("EDEN_SPATIAL_MUSIC");
        return v ? std::clamp(std::atoi(v), 0, 2) : 2;
    }();
    const auto record_asset_diag = [&](const char* route) {
        if (asset.name.empty()) {
            return;
        }
        const auto now = Clock::now();
        std::scoped_lock lk{g_points_mutex};
        ++g_asset_diag[std::format("{} [{}]", asset.name, route)];
        if (now - g_asset_diag_logged > std::chrono::seconds(10)) {
            g_asset_diag_logged = now;
            std::vector<std::pair<u32, std::string>> top;
            top.reserve(g_asset_diag.size());
            for (const auto& [k, n] : g_asset_diag) {
                top.emplace_back(n, k);
            }
            std::sort(top.rbegin(), top.rend());
            std::string summary;
            for (std::size_t i = 0; i < top.size() && i < 14; ++i) {
                if (i != 0) {
                    summary += ", ";
                }
                summary += std::format("{}x{}", top[i].second, top[i].first);
            }
            if (!summary.empty()) {
                LOG_INFO(Kernel_SVC, "TotK spatial assets 10s: {}", summary);
            }
            g_asset_diag.clear();
        }
    };

    const u64 s3d = mem.Read64(sound + L.sound_3d);
    u32 count = 0;
    u64 entries = 0;
    Point best{};
    bool have = false;
    u64 best_entry = 0;
    Point diag_point{};
    if (s3d != 0) {
        {
            std::scoped_lock lk{g_points_mutex};
            ++g_stats.with_3d;
        }
        const u64 list = mem.Read64(s3d + L.sound3d_entries);
        count = list ? mem.Read32(list) : 0;
        entries = list ? mem.Read64(list + 8) : 0;
        if (count > 16 || entries == 0) {
            count = 0; // no usable contributor entries: rely on the fallback below
        }
        if (count != 0) {
            std::scoped_lock lk{g_points_mutex};
            ++g_stats.with_entries;
        }
        {
            const auto now = Clock::now();
            std::scoped_lock lk{g_points_mutex};
            const bool fresh_cam = now - g_camera.time < std::chrono::milliseconds(250);
            for (u32 i = 0; i < count; ++i) {
                const u64 e = mem.Read64(entries + 8ull * i);
                if (e == 0 || (mem.Read8(e) & 1) == 0) {
                    continue; // inactive contributor
                }
                const auto it = g_points.find(e);
                if (it == g_points.end() || now - it->second.time > std::chrono::milliseconds(500)) {
                    continue;
                }
                Point ep = it->second;
                // If HookPoint skipped a beat (e.g. occlusion/slow tick/hitch), re-project the cached
                // world coordinates against the live camera so turning never lags or drops the sound.
                if (fresh_cam && now - ep.time > std::chrono::milliseconds(35)) {
                    const auto reproject = [&](const std::array<f32, 3>& w, f32& dist_out) {
                        const std::array<f32, 3> d{w[0] - g_camera.pos[0], w[1] - g_camera.pos[1],
                                                   w[2] - g_camera.pos[2]};
                        dist_out = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                        return ToListener(g_camera.m, d);
                    };
                    ep.local = reproject(ep.world_local, ep.distance);
                    for (u32 k = 0; k < ep.n; ++k) {
                        ep.pts[k] = reproject(ep.world_pts[k], ep.pts_dist[k]);
                    }
                }
                if (!have || ep.distance < best.distance) {
                    const Point keep = best;
                    best = ep;
                    best_entry = e;
                    // carry over points already merged from other entries
                    for (u32 k = 0; have && k < keep.n; ++k) {
                        AddPoint(best, keep.pts[k], keep.world_pts[k], keep.pts_dist[k]);
                    }
                    have = true;
                } else {
                    for (u32 k = 0; k < ep.n; ++k) {
                        AddPoint(best, ep.pts[k], ep.world_pts[k], ep.pts_dist[k]);
                    }
                }
                diag_point = ep;
            }
        }
    }
    const bool via_fallback = !have;
    if (!have && s3d != 0) {
        std::scoped_lock lk{g_points_mutex};
        if (FallbackPosition(mem, sound, best)) {
            ++g_stats.fallback;
            have = true;
        }
    }
    const bool allow_dome =
        canopy_on && (!asset.is_bgm || (asset.bgm_tier > 0 && asset.bgm_tier <= music_mode));
    const DomeSpec dome = allow_dome ? (have ? asset.dome_with_3d : asset.dome_no_3d) : DomeSpec{};
    if (!have && dome.mode == 0) {
        record_asset_diag(s3d != 0 ? "miss-3d" : "2d");
        if (s3d != 0) {
            std::scoped_lock lk{g_points_mutex};
            if (Clock::now() - g_camera.time < std::chrono::milliseconds(250) &&
                (++g_stats.misses & 31) == 0 && g_miss_paths.size() < 4096) {
                ProbeUnpositioned(mem, sound, entries, count);
            }
        }
        return;
    }
    if (have) {
        std::scoped_lock lk{g_points_mutex};
        ++g_stats.with_point;
        // Sample ~1 in 64 positioned sounds for the path search (it reads a lot of memory).
        if (diag_point.emitter_matrix != 0 && (g_stats.with_point & 63) == 0 &&
            g_paths.size() < 2048) {
            FindEmitterPath(mem, sound, diag_point);
        }
        const auto now = Clock::now();
        if (now - g_paths_logged > std::chrono::seconds(10) && !g_paths.empty()) {
            g_paths_logged = now;
            std::vector<std::pair<u32, std::string>> top;
            for (const auto& [path, n] : g_paths) {
                top.emplace_back(n, path);
            }
            std::sort(top.rbegin(), top.rend());
            for (size_t i = 0; i < top.size() && i < 16; ++i) {
                LOG_INFO(Kernel_SVC, "TotK spatial path x{}: {}", top[i].first, top[i].second);
            }
        }
    }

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

    // One placement for every voice of this sound. Multi-point sounds get one object per point,
    // power split by inverse distance (nearer points louder), sum of squared weights = 1.
    AudioCore::Spatial::Placement placement{
        .position = best.local,
        .volume = 1.0f, // renderer supplies the game's gain
        .priority = 1.0f / (1.0f + best.distance),
    };
    f32 width_seen = -1.0f;
    u32 best_bins = 0;
    u64 best_mask = 0;
    // Angular width from TotK's own bins: entry+1 = bin count (power of two), entry+0x28 = mask
    // of occupied bins. Wide sounds route to the 7.1.4 bed in hybrid mode without splitting
    // energy into TotK's dry bed (which caused 25 ms comb-filtering against the spatial stream).
    if (best_entry != 0) {
        const u32 bins = mem.Read8(best_entry + 1);
        best_bins = bins;
        if (bins != 0 && bins <= 64 && (bins & (bins - 1)) == 0) {
            const u64 mask = mem.Read64(best_entry + 0x28);
            best_mask = mask;
            const f32 width = static_cast<f32>(std::popcount(mask)) / static_cast<f32>(bins);
            width_seen = width;
            if (width > 0.125f) {
                placement.wide = true;
                std::scoped_lock lk{g_points_mutex};
                ++g_stats.wide;
            }
        }
    }
    // Rear spread: as the sound moves behind the listener, shift part of its energy to TotK's
    // own 5.1 pan (vanilla's smoother rear rendering on headphones). EDEN_SPATIAL_REAR_SPREAD
    // in 0..1 scales it; 0 keeps rear sounds as pure objects.
    {
        static const f32 rear_spread = [] {
            const char* v = std::getenv("EDEN_SPATIAL_REAR_SPREAD");
            return v ? std::clamp(static_cast<f32>(std::atof(v)), 0.0f, 1.0f) : 0.0f;
        }();
        const auto& q = best.local;
        const f32 len = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
        const f32 rear = len > 1e-3f ? std::clamp(q[2] / len, 0.0f, 1.0f) : 0.0f;
        const f32 rear_share = 1.0f - 0.4f * rear * rear_spread;
        if (rear_share < placement.object_share) {
            placement.object_share = rear_share;
            placement.bed_share = std::sqrt(
                std::max(0.0f, 1.0f - placement.object_share * placement.object_share));
        }
    }
    bool hand_back = false;
    // Direction-jump watch. Some ambience (leaves, grass) is placed from emitter points that hop
    // around the listener as you move; positioned exactly, it whips from side to side. A sound
    // whose direction jumps by more than 60 degrees three times within 2 s is left unplaced (exactly
    // vanilla) for the rest of its life.
    // EDEN_SPATIAL_HANDBACK=0 disables the hand-back (jumps are still logged).
    {
        static const bool handback_on = [] {
            const char* v = std::getenv("EDEN_SPATIAL_HANDBACK");
            return v && v[0] == '1'; // off by default: behaviour-based guessing misfires
        }();
        static const bool field_ambience_on = [] {
            const char* v = std::getenv("EDEN_SPATIAL_FIELD_AMBIENCE");
            return !v || v[0] != '0'; // on by default: keep 32-bin terrain/foliage washes in 5.1 bed
        }();
        const auto now = Clock::now();
        std::scoped_lock lk{g_points_mutex};
        // Measure in world space (camera axes undone), so turning or snapping the camera never
        // counts as a jump: only the emitter itself hopping to a different place does.
        const auto& q = best.local;
        const auto& cm = g_camera.m;
        const std::array<f32, 3> wq{cm[0] * q[0] + cm[1] * q[1] + cm[2] * q[2],
                                    cm[4] * q[0] + cm[5] * q[1] + cm[6] * q[2],
                                    cm[8] * q[0] + cm[9] * q[1] + cm[10] * q[2]};
        const f32 len = std::sqrt(wq[0] * wq[0] + wq[1] * wq[1] + wq[2] * wq[2]);
        const std::array<f32, 3> dir = len > 1e-4f ? std::array<f32, 3>{wq[0] / len, wq[1] / len, wq[2] / len}
                                                   : std::array<f32, 3>{0.0f, 0.0f, -1.0f};
        // Camera cuts (cutscenes, respawn, fast travel, camera reset) teleport the listener and
        // make every sound jump at once: ignore jumps for a moment after one.
        {
            static std::array<f32, 3> last_cam{};
            static Clock::time_point last_cam_time{};
            const auto& cp = g_camera.pos;
            const f32 dx = cp[0] - last_cam[0], dy = cp[1] - last_cam[1], dz = cp[2] - last_cam[2];
            if (dx * dx + dy * dy + dz * dz > 9.0f &&
                now - last_cam_time < std::chrono::milliseconds(500)) {
                g_camera_cut = now;
            }
            last_cam = cp;
            last_cam_time = now;
        }
        const bool after_cut = now - g_camera_cut < std::chrono::milliseconds(750);
        auto& j = g_jumpy[sound];
        if (!after_cut && j.last != Clock::time_point{} && now - j.last < std::chrono::milliseconds(150) &&
            j.dir[0] * dir[0] + j.dir[1] * dir[1] + j.dir[2] * dir[2] < 0.5f) {
            ++j.jumps;
            j.recent[j.ri++ % j.recent.size()] = now;
            const auto oldest = *std::min_element(j.recent.begin(), j.recent.end());
            if (now - oldest < std::chrono::seconds(2)) {
                j.vanilla = true; // for the rest of this sound's life
                j.reason = "jumps";
            }
        }
        // Emitter re-picking: how many of this update's points are not where any point was last
        // update (in world space, 1 m tolerance). Fixed emitters (crickets, birds in trees, a
        // river) score ~0 even while you walk; the grass/leaves ambience, whose points the game
        // re-picks around the view every update, scores high.
        if (best.n > 1) {
            std::array<std::array<f32, 3>, AudioCore::Spatial::MaxPlacementPoints> w{};
            u32 moved = 0;
            for (u32 k = 0; k < best.n; ++k) {
                const auto& lp = best.pts[k];
                w[k] = {cm[0] * lp[0] + cm[1] * lp[1] + cm[2] * lp[2] + g_camera.pos[0],
                        cm[4] * lp[0] + cm[5] * lp[1] + cm[6] * lp[2] + g_camera.pos[1],
                        cm[8] * lp[0] + cm[9] * lp[1] + cm[10] * lp[2] + g_camera.pos[2]};
                bool found = false;
                for (u32 o = 0; o < j.prev_n && !found; ++o) {
                    const f32 dx = w[k][0] - j.prev_world[o][0], dy = w[k][1] - j.prev_world[o][1],
                              dz = w[k][2] - j.prev_world[o][2];
                    found = dx * dx + dy * dy + dz * dz < 1.0f;
                }
                moved += found ? 0 : 1;
            }
            if (j.prev_n > 0) {
                const f32 frac = static_cast<f32>(moved) / static_cast<f32>(best.n);
                j.repick += (frac - j.repick) * 0.1f;
            }
            j.prev_world = w;
            j.prev_n = best.n;
        } else {
            j.prev_n = 0;
        }
        placement.repicked = j.repick;
        j.dir = dir;
        j.last = now;
        ++j.updates;
        j.entries = count;
        j.points = best.n;
        j.distance = best.distance;
        j.fallback = via_fallback;
        j.width = width_seen;
        // Enveloping ambience: three or more emitter points spread all around the listener (the
        // average of their unit directions nearly cancels). It has no single direction, and TotK
        // itself renders it as a steady wash, so it is left to the vanilla mix from the start.
        if (!j.vanilla && best.n >= 3) {
            f32 sx = 0.0f, sy = 0.0f, sz = 0.0f;
            for (u32 k = 0; k < best.n; ++k) {
                const auto& pt = best.pts[k];
                const f32 l = std::sqrt(pt[0] * pt[0] + pt[1] * pt[1] + pt[2] * pt[2]);
                if (l > 1e-4f) {
                    sx += pt[0] / l;
                    sy += pt[1] / l;
                    sz += pt[2] / l;
                }
            }
            const f32 r = std::sqrt(sx * sx + sy * sy + sz * sz) / static_cast<f32>(best.n);
            if (r < 0.5f) {
                j.vanilla = true;
                j.reason = "surround";
            }
        }
        // TotK uses 32 angular bins (bins == 32) with 3-4 shifting probes for terrain/foliage
        // field washes (grass, leaves, ambient wind) and 64 bins for discrete world emitters
        // (waterfalls, rivers, birds, crickets, torches). Requiring >= 3 points avoids latching
        // 2-emitter discrete sources (e.g. a pair of braziers) while catching all foliage washes.
        if (best_bins == 32) {
            if (best.n >= 3) {
                j.field_ambience = true;
                ++g_stats.b32_field;
            } else {
                ++g_stats.b32_single;
            }
        } else if (best_bins == 64 && best.n >= 2) {
            ++g_stats.b64_multi;
        }
        // Bin study: log TotK's per-entry angular bins next to the emitter points for
        // multi-emitter sounds, ~2x per second each, to learn how the game spreads them.
        if (best.n >= 3 && now - j.bins_logged > std::chrono::milliseconds(500) &&
            g_bin_lines < 4000) {
            j.bins_logged = now;
            ++g_bin_lines;
            std::string line;
            for (u32 i = 0; i < count && i < 16; ++i) {
                const u64 e = mem.Read64(entries + 8ull * i);
                if (e == 0 || (mem.Read8(e) & 1) == 0) {
                    continue;
                }
                line += std::format(" e{}[l{} b{} m{:016x} d{:.1f} ms{:.2f}]", i, mem.Read8(e + 2),
                                    mem.Read8(e + 1), mem.Read64(e + 0x28), ReadF32(mem, e + 8),
                                    ReadF32(mem, e + 0x1c));
            }
            line += " pts";
            for (u32 k = 0; k < best.n; ++k) {
                const auto& pt = best.pts[k];
                const f32 hz = std::sqrt(pt[0] * pt[0] + pt[2] * pt[2]);
                line += std::format(" az{:.0f}/el{:.0f}/{:.1f}m",
                                    std::atan2(pt[0], -pt[2]) * 57.2958f,
                                    std::atan2(pt[1], std::max(hz, 1e-4f)) * 57.2958f,
                                    best.pts_dist[k]);
            }
            const auto& cf = g_camera.m;
            line += std::format(" camyaw{:.0f} repick{:.2f}", std::atan2(-cf[2], -cf[10]) * 57.2958f,
                                j.repick);
            LOG_INFO(Kernel_SVC, "TotK spatial bins sound={:#x}{}", sound, line);
        }
        static const bool stereo_on = [] {
            const char* v = std::getenv("EDEN_SPATIAL_STEREO");
            return !v || v[0] != '0'; // on by default: decode Mid/Side stereo into paired L/R Atmos
        }();
        // Multichannel (> 2 ch) or disabled stereo stays in TotK's native 5.1 bed.
        // 2-channel stereo sounds (rivers, waterfalls, fires, shrines) are decoded back to clean
        // L/R in ObjectBus::EndFrame and placed as a true 3D stereo pair (zero all-pass phasing).
        // Wide mono sounds also stay in the spatial pipeline (routed smoothly to the 7.1.4 bed in
        // hybrid mode via placement.wide + full-arc synthesis) so close-up sources like braziers
        // never pop out to vanilla 5.1 as you walk past them.
        const bool is_dome = dome.mode != 0 && channels <= dome.max_ch;
        if (!is_dome && (channels > 2 || (channels == 2 && !stereo_on))) {
            hand_back = true;
            ++g_stats.stereo_kept;
        }
        if (is_dome) {
            // Name-classified overhead Atmos dome sound (rain, distant thunder, sky wind, tree
            // canopy, 4ch Depths cavern): rendered as clean zero-delay dynamic Atmos objects
            // (exact same crisp spherical HRTF as overhead world emitters, zero boxiness).
            placement.canopy = 1;
            placement.wide = false;
            placement.position = dome.pos[0];
            placement.priority = 0.5f;
            ++g_stats.canopy;
        } else if ((field_ambience_on && (asset.ground_foliage || j.field_ambience)) ||
                   (handback_on && j.vanilla)) {
            hand_back = true;
            ++j.handed_back;
        }
        if (now - g_jumpy_logged > std::chrono::seconds(5)) {
            g_jumpy_logged = now;
            std::vector<std::pair<u32, u64>> top;
            for (const auto& [snd, st] : g_jumpy) {
                if (st.jumps > 0 || st.vanilla) {
                    top.emplace_back(st.jumps, snd);
                }
            }
            std::sort(top.rbegin(), top.rend());
            for (size_t i = 0; i < top.size() && i < 6; ++i) {
                const auto& st = g_jumpy[top[i].second];
                LOG_INFO(Kernel_SVC,
                         "TotK spatial jumpy sound={:#x} jumps={} updates={} handed-back={} "
                         "entries={} points={} dist={:.1f} src={} width={:.2f} vanilla={}",
                         top[i].second, st.jumps, st.updates, st.handed_back, st.entries, st.points,
                         st.distance, st.fallback ? "fallback" : "entries", st.width,
                         st.vanilla ? st.reason : "no");
            }
            std::erase_if(g_jumpy, [&](const auto& kv) { return now - kv.second.last > std::chrono::seconds(10); });
            for (auto& [snd, st] : g_jumpy) {
                st.jumps = st.updates = st.handed_back = 0;
            }
        }
    }
    // Full-arc lobe synthesis for extended 64-bin sources (rivers, wide waterfalls):
    // HookPoint only retains the 4 nearest emitter points, which on a river bank all bunch into
    // one direction and drop the rest of the river stretching past you. TotK's entry+0x28 mask
    // and per-bin attenuation gains (+0x30) + distances (+0x34) hold EVERY occupied direction.
    // Partition the full occupied angular arc into up to 4 lobes so all modes hear the whole river.
    const bool is_dome_active = placement.canopy != 0 && !hand_back;
    if (is_dome_active) {
        record_asset_diag(channels == 4 ? "dome-4ch" : channels == 2 ? "dome-st" : "dome-1ch");
    } else if (hand_back) {
        record_asset_diag(asset.ground_foliage ? "bed-foliage"
                          : channels > 2       ? "bed-mch"
                                               : "bed-b32");
    } else {
        record_asset_diag(channels == 2 ? "3d-st" : "3d");
    }
    bool built_arc = false;
    if (!hand_back && !is_dome_active && best_entry != 0 && best_bins == 64 && best_mask != 0) {
        const u32 occ = static_cast<u32>(std::popcount(best_mask));
        if (occ > best.n && occ >= 4) {
            struct BinInfo {
                u32 idx;
                f32 gain;
                f32 dist;
            };
            std::vector<BinInfo> bins_list;
            bins_list.reserve(occ);
            for (u32 b = 0; b < 64; ++b) {
                if (((best_mask >> b) & 1ull) == 0) {
                    continue;
                }
                f32 bd = ReadF32(mem, best_entry + 0x34 + 8ull * b);
                if (!std::isfinite(bd) || bd < 0.1f || bd > 5000.0f) {
                    bd = std::max(best.distance, 1.0f);
                }
                f32 bg = ReadF32(mem, best_entry + 0x30 + 8ull * b);
                if (!std::isfinite(bg) || bg <= 1e-6f) {
                    bg = 1.0f / std::max(bd, 1.0f);
                }
                bins_list.push_back({b, bg, bd});
            }
            if (bins_list.size() >= 4) {
                // Find the largest empty gap around the 64-bin ring so the occupied bins unwrap
                // into a single contiguous arc without wrapping artifacts.
                u32 max_gap = 0;
                std::size_t gap_after = 0;
                const std::size_t m = bins_list.size();
                for (std::size_t i = 0; i < m; ++i) {
                    const u32 cur = bins_list[i].idx;
                    const u32 nxt = bins_list[(i + 1) % m].idx;
                    const u32 gap = (nxt + 64 - cur) % 64;
                    if (gap > max_gap) {
                        max_gap = gap;
                        gap_after = i;
                    }
                }
                const std::size_t start = (gap_after + 1) % m;
                const u32 u0 = bins_list[start].idx;
                std::vector<u32> unwrapped(m);
                for (std::size_t k = 0; k < m; ++k) {
                    const u32 idx = bins_list[(start + k) % m].idx;
                    unwrapped[k] = idx >= u0 ? idx : idx + 64;
                }
                const u32 span = std::max<u32>(unwrapped.back() - unwrapped.front(), 1);
                if (span >= 10) {
                    placement.wide = true; // >= 56 deg arc: wide area/river source
                }
                // Average elevation from HookPoint points (and per-point az/el for matching).
                constexpr f32 two_pi = 6.28318530718f;
                f32 avg_el = 0.0f;
                std::array<f32, AudioCore::Spatial::MaxPlacementPoints> pt_az{};
                std::array<f32, AudioCore::Spatial::MaxPlacementPoints> pt_el{};
                for (u32 k = 0; k < best.n; ++k) {
                    const auto& pt = best.pts[k];
                    const f32 hz = std::sqrt(pt[0] * pt[0] + pt[2] * pt[2]);
                    pt_az[k] = std::atan2(pt[0], -pt[2]);
                    pt_el[k] = std::atan2(pt[1], std::max(hz, 1e-4f));
                    avg_el += pt_el[k];
                }
                if (best.n > 0) {
                    avg_el /= static_cast<f32>(best.n);
                }
                // Partition the full occupied arc into up to 4 angular sectors.
                struct Sector {
                    f32 sum_u{};
                    f32 sum_w{};
                    f32 max_g{};
                    f32 min_d{1e9f};
                    bool used{false};
                };
                std::array<Sector, AudioCore::Spatial::MaxPlacementPoints> sectors{};
                for (std::size_t k = 0; k < m; ++k) {
                    const auto& bi = bins_list[(start + k) % m];
                    const u32 rel = unwrapped[k] - unwrapped.front();
                    const u32 s = std::min<u32>(
                        AudioCore::Spatial::MaxPlacementPoints - 1,
                        (rel * AudioCore::Spatial::MaxPlacementPoints) / (span + 1));
                    auto& sec = sectors[s];
                    sec.sum_u += bi.gain * static_cast<f32>(unwrapped[k]);
                    sec.sum_w += bi.gain;
                    sec.max_g = std::max(sec.max_g, bi.gain);
                    sec.min_d = std::min(sec.min_d, bi.dist);
                    sec.used = true;
                }
                u32 out_n = 0;
                f32 norm = 0.0f;
                for (u32 s = 0; s < AudioCore::Spatial::MaxPlacementPoints; ++s) {
                    const auto& sec = sectors[s];
                    if (!sec.used || sec.sum_w <= 0.0f) {
                        continue;
                    }
                    const f32 u_mid = sec.sum_u / sec.sum_w;
                    const f32 az = u_mid * (two_pi / 64.0f);
                    // Use the nearest HookPoint elevation within 30 deg if available, else avg_el.
                    f32 el = avg_el;
                    f32 best_da = 0.5236f; // 30 deg
                    for (u32 k = 0; k < best.n; ++k) {
                        f32 da = std::fmod(az - pt_az[k] + 3.14159265f * 3.0f, two_pi) - 3.14159265f;
                        if (std::abs(da) < best_da) {
                            best_da = std::abs(da);
                            el = pt_el[k];
                        }
                    }
                    const f32 d = std::max(sec.min_d, 1.0f);
                    const f32 ce = std::cos(el);
                    placement.points[out_n] = {d * ce * std::sin(az), d * std::sin(el),
                                               -d * ce * std::cos(az)};
                    placement.weights[out_n] = sec.max_g;
                    norm += sec.max_g * sec.max_g;
                    ++out_n;
                }
                if (out_n > 1 && norm > 0.0f) {
                    norm = std::sqrt(norm);
                    for (u32 k = 0; k < out_n; ++k) {
                        placement.weights[k] /= norm;
                    }
                    placement.count = out_n;
                    built_arc = true;
                    std::scoped_lock lk{g_points_mutex};
                    ++g_stats.multipoint;
                }
            }
        }
    }
    if (!is_dome_active && !built_arc && best.n > 1) {
        f32 norm{0.0f};
        for (u32 k = 0; k < best.n; ++k) {
            const f32 w = 1.0f / std::max(best.pts_dist[k], 1.0f);
            placement.points[k] = best.pts[k];
            placement.weights[k] = w;
            norm += w * w;
        }
        norm = std::sqrt(norm);
        for (u32 k = 0; k < best.n; ++k) {
            placement.weights[k] /= norm;
        }
        placement.count = best.n;
        {
            std::scoped_lock lk{g_points_mutex};
            ++g_stats.multipoint;
        }
    }
    auto& bus = AudioCore::Spatial::ObjectBus::Get();
    std::array<u32, 8> ch_nodes{};
    u32 ch_count = 0;
    for (u32 c = 0; c < channels && c < 8 && node != 0; ++c) {
        const u64 chobj = node - static_cast<s64>(delta);
        const u64 vinfo = mem.Read64(chobj + L.channel_voicetype);
        if (vinfo != 0) {
            ch_nodes[ch_count++] = mem.Read32(vinfo + L.voiceinfo_node_id);
        }
        node = mem.Read64(node + 8);
    }
    const auto rotate_y = [](const AudioCore::Spatial::Position& p, f32 rad) {
        const f32 c = std::cos(rad), s = std::sin(rad);
        return AudioCore::Spatial::Position{p[0] * c - p[2] * s, p[1], p[0] * s + p[2] * c};
    };
    const bool stereo_pair = !hand_back && !is_dome_active && channels == 2 && ch_count == 2;
    AudioCore::Spatial::Position stereo_pos_l = best.local;
    AudioCore::Spatial::Position stereo_pos_r = best.local;
    if (stereo_pair) {
        if (built_arc && placement.count >= 2) {
            // Left half of the unwrapped 64-bin arc -> L; right half -> R.
            const u32 half = placement.count / 2;
            const auto blend_pts = [&](u32 a, u32 b) {
                AudioCore::Spatial::Position acc{};
                f32 wsum = 0.0f;
                for (u32 k = a; k < b; ++k) {
                    const f32 w = std::max(placement.weights[k], 1e-4f);
                    acc[0] += placement.points[k][0] * w;
                    acc[1] += placement.points[k][1] * w;
                    acc[2] += placement.points[k][2] * w;
                    wsum += w;
                }
                if (wsum > 0.0f) {
                    acc[0] /= wsum;
                    acc[1] /= wsum;
                    acc[2] /= wsum;
                }
                return acc;
            };
            stereo_pos_l = blend_pts(0, half);
            stereo_pos_r = blend_pts(half, placement.count);
        } else {
            // Spread L and R symmetrically around the emitter's direction at its exact elevation:
            // +/-15 deg at distance, widening smoothly to +/-35 deg up close.
            const f32 half_deg = std::clamp(35.0f - best.distance * 1.0f, 15.0f, 35.0f);
            const f32 half_rad = half_deg * (3.14159265f / 180.0f);
            stereo_pos_l = rotate_y(best.local, -half_rad);
            stereo_pos_r = rotate_y(best.local, +half_rad);
        }
    }
    for (u32 c = 0; c < ch_count; ++c) {
        const u32 node_id = ch_nodes[c];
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
            ++g_stats.voices;
        }
        if (hand_back) {
            // Not placed at all: the voice plays exactly as in vanilla.
            bus.ClearPlacement(node_id);
        } else if (is_dome_active) {
            auto voice_placement = placement;
            voice_placement.serial = serial;
            voice_placement.count = 1;
            // If a symmetric stereo dome rule matched a 1-channel asset (e.g. mono BGM/SFX),
            // center it horizontally at the rule's elevation instead of panning it left.
            if (channels == 1 && std::abs(dome.pos[0][0] + dome.pos[1][0]) < 1e-2f &&
                std::abs(dome.pos[0][0]) > 1e-2f) {
                voice_placement.position = {0.0f, dome.pos[0][1], dome.pos[0][2]};
            } else {
                voice_placement.position = dome.pos[c < 4 ? c : 0];
            }
            if (channels == 2 && ch_count == 2) {
                voice_placement.stereo_role = c == 0 ? 1 : 2;
                voice_placement.stereo_partner = ch_nodes[1 - c];
            }
            bus.SetPlacement(node_id, voice_placement);
        } else if (stereo_pair) {
            auto voice_placement = placement;
            voice_placement.serial = serial;
            voice_placement.count = 1;
            voice_placement.position = c == 0 ? stereo_pos_l : stereo_pos_r;
            voice_placement.stereo_role = c == 0 ? 1 : 2;
            voice_placement.stereo_partner = ch_nodes[1 - c];
            bus.SetPlacement(node_id, voice_placement);
        } else {
            auto voice_placement = placement;
            voice_placement.serial = serial;
            bus.SetPlacement(node_id, voice_placement);
        }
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
    switch (imm) {
    case 0xE0:
    case 0xE2:
        HookPoint(system, *layout, ctx);
        break;
    case 0xE1:
    case 0xE3:
        HookSound(system, *layout, ctx);
        break;
    case 0xE4:
        HookListener2(system, Totk100Listener2, ctx);
        break;
    }
    arm->SetContext(ctx);
}

} // namespace Kernel::Svc
