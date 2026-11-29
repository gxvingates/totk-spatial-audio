// SPDX-FileCopyrightText: Copyright 2026 totk-spatial-audio contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "audio_core/spatial/object_bus.h"

#include <algorithm>
#include <cmath>

#include "common/logging.h"

namespace AudioCore::Spatial {

ObjectBus& ObjectBus::Get() {
    static ObjectBus instance;
    return instance;
}

void ObjectBus::SetPlacement(u32 voice_id, const Placement& placement) {
    std::unique_lock lk{placement_mutex};
    auto& p = placements[voice_id];
    Placement next = placement;
    // Keep each emitter point in the same slot from update to update. Slot k becomes object key
    // ^ (k << 60), so if the game's nearest-points set reshuffles (ambience emitters entering and
    // leaving as you walk) a slot must not jump to a far-away point: that reads as a fast pan.
    if (p.serial == placement.serial && placement.count > 1 && p.count > 0) {
        std::array<Position, MaxPlacementPoints> old_pts = p.points;
        std::array<bool, MaxPlacementPoints> old_live{};
        if (p.count == 1) {
            old_pts[0] = p.position;
            old_live[0] = true;
        } else {
            for (u32 j = 0; j < p.count && j < MaxPlacementPoints; ++j) {
                old_live[j] = p.weights[j] > 0.0f;
            }
        }
        std::array<int, MaxPlacementPoints> slot_of{-1, -1, -1, -1};
        std::array<bool, MaxPlacementPoints> taken{};
        const auto d2 = [](const Position& a, const Position& b) {
            const f32 x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
            return x * x + y * y + z * z;
        };
        // Greedy nearest matching of new points to live old slots (within 3 m).
        for (u32 pass = 0; pass < MaxPlacementPoints; ++pass) {
            f32 best = 9.0f;
            int bi = -1, bj = -1;
            for (u32 i = 0; i < placement.count; ++i) {
                if (slot_of[i] >= 0) continue;
                for (u32 j = 0; j < MaxPlacementPoints; ++j) {
                    if (!old_live[j] || taken[j]) continue;
                    if (const f32 d = d2(placement.points[i], old_pts[j]); d < best) {
                        best = d;
                        bi = static_cast<int>(i);
                        bj = static_cast<int>(j);
                    }
                }
            }
            if (bi < 0) break;
            slot_of[bi] = bj;
            taken[bj] = true;
        }
        // Unmatched points prefer slots nobody used last update, then any free slot.
        for (u32 i = 0; i < placement.count; ++i) {
            if (slot_of[i] >= 0) continue;
            for (int pref = 0; pref < 2 && slot_of[i] < 0; ++pref) {
                for (u32 j = 0; j < MaxPlacementPoints; ++j) {
                    if (!taken[j] && (pref == 1 || !old_live[j])) {
                        slot_of[i] = static_cast<int>(j);
                        taken[j] = true;
                        break;
                    }
                }
            }
        }
        next.points = {};
        next.weights = {};
        next.count = 0;
        for (u32 i = 0; i < placement.count; ++i) {
            const u32 j = static_cast<u32>(slot_of[i]);
            next.points[j] = placement.points[i];
            next.weights[j] = placement.weights[i];
            next.count = std::max(next.count, j + 1);
        }
    }
    p = next;
    p.updated = std::chrono::steady_clock::now();
}

void ObjectBus::CountPlacedVoice(u32 channel_count) {
    (channel_count == 1 ? placed_mono : placed_multi).fetch_add(1, std::memory_order_relaxed);
}

void ObjectBus::CountSends(u32 dry, u32 wet) {
    sends_dry.fetch_add(dry, std::memory_order_relaxed);
    sends_wet.fetch_add(wet, std::memory_order_relaxed);
}

bool ObjectBus::ToggleEnabled() {
    // The spatial sink cycles render modes (bed, hybrid, objects, vanilla) and announces each.
    cycle_requests.fetch_add(1);
    return enabled.load();
}

f32 ObjectBus::GetBedShare(u32 voice_id) const {
    std::shared_lock lk{placement_mutex};
    const auto it = placements.find(voice_id);
    return it != placements.end() ? it->second.bed_share : 0.0f;
}

void ObjectBus::SetGain(u32 voice_id, f32 gain) {
    std::unique_lock lk{placement_mutex};
    gains[voice_id] = gain;
}

void ObjectBus::SetVanillaPan(u32 voice_id, std::span<const f32> v, u32 count) {
    // TotK 5.1 layout as speaker azimuths (degrees, +right): FL FR FC SL SR.
    static constexpr std::array<f32, 5> az{-30.0f, 30.0f, 0.0f, -110.0f, 110.0f};
    std::array<f32, 5> p{};
    if (count >= 6 && v.size() >= 6) {
        p = {v[0] * v[0], v[1] * v[1], v[2] * v[2], v[4] * v[4], v[5] * v[5]};
    } else if (count == 2 && v.size() >= 2) {
        p = {v[0] * v[0], v[1] * v[1], 0.0f, 0.0f, 0.0f};
    } else {
        return;
    }
    f32 total = 0.0f;
    for (const f32 x : p) {
        total += x;
    }
    if (total < 1e-10f) {
        return;
    }
    // Effective number of coherent speakers driven by TotK's 5.1 pan: 1..2 for point sources,
    // 3..5 for wide multi-bin sounds (rivers, large waterfalls). Coherent 5.1 speakers sum
    // partially in amplitude on headphones, whereas decorrelated spatial rendering sums in
    // power; boost only wide sounds (n_eff > 2) to match vanilla loudness.
    f32 l1 = 0.0f;
    if (count >= 6 && v.size() >= 6) {
        l1 = std::abs(v[0]) + std::abs(v[1]) + std::abs(v[2]) + std::abs(v[4]) + std::abs(v[5]);
    } else if (count == 2 && v.size() >= 2) {
        l1 = std::abs(v[0]) + std::abs(v[1]);
    }
    const f32 n_eff = (l1 * l1) / total;
    const f32 target_boost =
        n_eff > 2.0f ? std::min(std::pow(n_eff / 2.0f, 0.4f), 1.6f) : 1.0f;
    constexpr f32 rad = 3.14159265f / 180.0f;
    f32 sx = 0.0f, sz = 0.0f;
    for (std::size_t i = 0; i < p.size(); ++i) {
        p[i] /= total;
        sx += p[i] * std::sin(az[i] * rad);
        sz += p[i] * std::cos(az[i] * rad);
    }
    const f32 r = std::sqrt(sx * sx + sz * sz);
    f32 raw = 0.0f;
    if (count >= 6) {
        // Concentration a pairwise-panned point at the same azimuth would have: anything
        // lower is spread the game added on purpose (near sounds, ambience, wide emitters).
        const f32 a = std::atan2(sx, sz) / rad;
        static constexpr std::array<f32, 6> ring{-110.0f, -30.0f, 0.0f, 30.0f, 110.0f, 250.0f};
        f32 r_pt = 1.0f;
        for (std::size_t i = 0; i + 1 < ring.size(); ++i) {
            f32 x = a;
            if (x < ring[0]) {
                x += 360.0f;
            }
            if (x >= ring[i] && x <= ring[i + 1]) {
                const f32 f = (x - ring[i]) / (ring[i + 1] - ring[i]);
                const f32 c = std::cos(f * 1.5707963f), s = std::sin(f * 1.5707963f);
                const f32 qx = c * c * std::sin(ring[i] * rad) + s * s * std::sin(ring[i + 1] * rad);
                const f32 qz = c * c * std::cos(ring[i] * rad) + s * s * std::cos(ring[i + 1] * rad);
                r_pt = std::sqrt(qx * qx + qz * qz);
                break;
            }
        }
        raw = std::clamp(1.0f - r / std::max(r_pt, 1e-3f), 0.0f, 1.0f);
    }
    std::unique_lock lk{placement_mutex};
    auto& vp = vanilla_pans[voice_id];
    vp.n_eff = n_eff;
    bool has_neg = false;
    for (std::size_t i = 0; i < 6 && i < v.size(); ++i) {
        vp.raw_vols[i] = v[i];
        if (v[i] < -1e-4f) {
            has_neg = true;
        }
    }
    if (has_neg) {
        vp.mid_side = true;
    }
    if (vp.fresh) {
        vp.spread = raw;
        vp.coherence_boost = target_boost;
        vp.shape = p;
        vp.fresh = false;
    } else {
        // ~100 ms smoothing at the renderer's 5 ms frames.
        vp.spread += (raw - vp.spread) * 0.05f;
        vp.coherence_boost += (target_boost - vp.coherence_boost) * 0.05f;
        for (std::size_t i = 0; i < p.size(); ++i) {
            vp.shape[i] += (p[i] - vp.shape[i]) * 0.05f;
        }
    }
}

void ObjectBus::ClearPlacement(u32 voice_id) {
    std::unique_lock lk{placement_mutex};
    placements.erase(voice_id);
    gains.erase(voice_id);
    vanilla_pans.erase(voice_id);
}

void ObjectBus::ClearAllPlacements() {
    std::unique_lock lk{placement_mutex};
    placements.clear();
    gains.clear();
    vanilla_pans.clear();
}

bool ObjectBus::IsPlaced(u32 voice_id) const {
    if (!enabled.load(std::memory_order_relaxed)) {
        return false;
    }
    std::shared_lock lk{placement_mutex};
    if (const auto vp = vanilla_pans.find(voice_id); vp != vanilla_pans.end() && vp->second.mid_side) {
        return false;
    }
    const auto it = placements.find(voice_id);
    return it != placements.end() &&
           std::chrono::steady_clock::now() - it->second.updated < PlacementTimeout;
}

void ObjectBus::Write(u32 voice_id, std::span<const s32> mix_samples) {
    Placement placement;
    {
        std::shared_lock lk{placement_mutex};
        const auto it = placements.find(voice_id);
        if (it == placements.end() ||
            std::chrono::steady_clock::now() - it->second.updated >= PlacementTimeout) {
            return;
        }
        placement = it->second;
        const auto g = gains.find(voice_id);
        f32 boost = 1.0f;
        if (const auto vp = vanilla_pans.find(voice_id); vp != vanilla_pans.end()) {
            placement.vanilla_spread = vp->second.spread;
            placement.vanilla_shape = vp->second.shape;
            boost = vp->second.coherence_boost;
        }
        placement.volume = (g != gains.end() ? g->second : 1.0f) * placement.object_share * boost;
    }
    Entry entry{
        .key = (static_cast<u64>(placement.serial) << 32) | voice_id,
        .placement = placement,
        .samples = std::vector<f32>(mix_samples.size()),
    };
    for (std::size_t i = 0; i < mix_samples.size(); ++i) {
        entry.samples[i] = static_cast<f32>(mix_samples[i]) * (1.0f / 32768.0f);
    }
    building.entries.push_back(std::move(entry));
}

void ObjectBus::EndFrame(u32 session_id, u32 sample_count) {
    // Only the first renderer session feeds the sink's object stream.
    if (session_id != 0) {
        building = {};
        return;
    }
    // Frames with no tagged voices still advance the timeline.
    building.frames = sample_count;
    const auto now = std::chrono::steady_clock::now();
    if (now - last_diag > std::chrono::seconds(5)) {
        last_diag = now;
        LOG_INFO(Audio_Sink,
                 "Spatial bus 5s: placed voice-commands mono={} multichannel={}; object sends: "
                 "dry replaced={} effect kept={}; queue max-depth={} dropped={}",
                 placed_mono.exchange(0), placed_multi.exchange(0), sends_dry.exchange(0),
                 sends_wet.exchange(0), max_depth, dropped_packets);
        max_depth = 0;
        dropped_packets = 0;
        u32 sharp = 0, mid = 0, wide = 0;
        u32 best_wide_id = 0;
        f32 best_wide_neff = 0.0f;
        f32 best_wide_gain = 0.0f;
        f32 best_wide_boost = 1.0f;
        std::array<f32, 6> best_wide_vols{};
        {
            std::shared_lock lk{placement_mutex};
            for (const auto& [id, vp] : vanilla_pans) {
                (vp.spread < 0.2f ? sharp : vp.spread < 0.6f ? mid : wide)++;
                const auto pit = placements.find(id);
                if (pit != placements.end() && now - pit->second.updated < PlacementTimeout &&
                    vp.n_eff > best_wide_neff) {
                    best_wide_neff = vp.n_eff;
                    best_wide_id = id;
                    best_wide_boost = vp.coherence_boost;
                    best_wide_vols = vp.raw_vols;
                    const auto git = gains.find(id);
                    best_wide_gain = git != gains.end() ? git->second : 0.0f;
                }
            }
        }
        LOG_INFO(Audio_Sink, "Spatial bus 5s: TotK pan spread of placed voices: point={} mid={} wide={}",
                 sharp, mid, wide);
        if (best_wide_id != 0 && best_wide_neff > 1.5f) {
            LOG_INFO(Audio_Sink,
                     "Spatial bus 5s: widest active voice id={} gain={:.3f} n_eff={:.2f} boost={:.2f} "
                     "vols=[{:.2f} {:.2f} {:.2f} {:.2f} {:.2f} {:.2f}]",
                     best_wide_id, best_wide_gain, best_wide_neff, best_wide_boost,
                     best_wide_vols[0], best_wide_vols[1], best_wide_vols[2],
                     best_wide_vols[3], best_wide_vols[4], best_wide_vols[5]);
        }
    }
    {
        std::scoped_lock lk{queue_mutex};
        while (queue.size() >= MaxQueuedPackets) {
            queue.pop_front();
            head_offset = 0;
            ++dropped_packets;
        }
        queue.push_back(std::move(building));
        max_depth = std::max(max_depth, queue.size());
    }
    building = {};
}

void ObjectBus::Render(u32 frames, u32 /*sample_rate*/,
                       const std::function<void(const ObjectBlock&)>& emit) {
    for (auto& [key, buf] : scratch) {
        buf.clear();
    }
    scratch_placement.clear();

    u32 written = 0;
    {
        std::scoped_lock lk{queue_mutex};
        while (written < frames && !queue.empty()) {
            Packet& p = queue.front();
            const u32 take = std::min(frames - written, p.frames - head_offset);
            for (const Entry& e : p.entries) {
                auto& buf = scratch[e.key];
                if (buf.size() != frames) {
                    buf.assign(frames, 0.0f);
                }
                const u32 avail = static_cast<u32>(e.samples.size());
                for (u32 n = 0; n < take; ++n) {
                    const u32 src = head_offset + n;
                    buf[written + n] = src < avail ? e.samples[src] : 0.0f;
                }
                scratch_placement[e.key] = e.placement; // latest position in the pass
            }
            written += take;
            head_offset += take;
            if (head_offset >= p.frames) {
                queue.pop_front();
                head_offset = 0;
            }
        }
    }

    for (const auto& [key, placement] : scratch_placement) {
        if (placement.count <= 1) {
            emit(ObjectBlock{
                .key = key,
                .position = placement.position,
                .volume = placement.volume,
                .priority = placement.priority,
                .samples = scratch[key],
                .diffuse = placement.wide || placement.object_share < 0.99f,
                .spread = placement.vanilla_spread,
                .shape = placement.vanilla_shape,
                .repicked = placement.repicked,
            });
            continue;
        }
        // Multi-point sound: one object per emitter point, sharing the voice's audio.
        for (u32 k = 0; k < placement.count && k < MaxPlacementPoints; ++k) {
            if (placement.weights[k] <= 0.0f) {
                continue; // slot kept free for stable point-to-object mapping
            }
            emit(ObjectBlock{
                .key = key ^ (static_cast<u64>(k) << 60),
                .position = placement.points[k],
                .volume = placement.volume * placement.weights[k],
                .priority = placement.priority,
                .samples = scratch[key],
                .diffuse = placement.wide || placement.object_share < 0.99f,
                .multipoint = true,
                .spread = placement.vanilla_spread,
                .shape = placement.vanilla_shape,
                .repicked = placement.repicked,
            });
        }
    }

    // Drop buffers of sounds that ended so the map doesn't grow without bound.
    std::erase_if(scratch, [this](const auto& kv) { return !scratch_placement.contains(kv.first); });
}

} // namespace AudioCore::Spatial
