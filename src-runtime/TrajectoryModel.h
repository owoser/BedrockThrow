// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace bt::trajectory {
enum class ProjectileKind : std::uint8_t { None, Arrow, VanillaProjectile, TaczBullet };
enum class TaczCompatibility : std::uint8_t { Absent, Beta3, UnsupportedVersion };

struct Vec3f {
    float x = 0.f, y = 0.f, z = 0.f;
};

inline bool finite(Vec3f v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
inline Vec3f operator+(Vec3f a, Vec3f b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3f operator-(Vec3f a, Vec3f b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3f operator*(Vec3f v, float scale) { return {v.x * scale, v.y * scale, v.z * scale}; }
inline float dot(Vec3f a, Vec3f b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(Vec3f v) { return std::sqrt(dot(v, v)); }

inline std::string lower(std::string_view value) {
    std::string result(value);
    for (auto& c : result)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return result;
}

inline TaczCompatibility classifyTaczVersion(std::string_view version) {
    if (version.empty()) return TaczCompatibility::Absent;
    while (!version.empty() && (version.front() == ' ' || version.front() == '\t'))
        version.remove_prefix(1);
    if (!version.empty() && (version.front() == 'v' || version.front() == 'V')) version.remove_prefix(1);
    while (!version.empty() && (version.front() == ' ' || version.front() == '\t'))
        version.remove_prefix(1);
    if (version == "1.2.0-beta.3") return TaczCompatibility::Beta3;
    return TaczCompatibility::UnsupportedVersion;
}

inline ProjectileKind classifyProjectile(std::string_view type, bool taczBeta3Ready) {
    if (type == "tacz:bullet") return taczBeta3Ready ? ProjectileKind::TaczBullet : ProjectileKind::None;
    if (type == "minecraft:arrow" || type == "minecraft:tipped_arrow" || type == "minecraft:spectral_arrow")
        return ProjectileKind::Arrow;
    static constexpr std::string_view projectiles[] = {
        "minecraft:thrown_trident",   "minecraft:snowball",       "minecraft:egg",
        "minecraft:ender_pearl",      "minecraft:xp_bottle",      "minecraft:splash_potion",
        "minecraft:lingering_potion", "minecraft:small_fireball", "minecraft:fireball",
        "minecraft:dragon_fireball",  "minecraft:wither_skull",   "minecraft:wither_skull_dangerous",
        "minecraft:shulker_bullet",   "minecraft:llama_spit",     "minecraft:fishing_hook",
    };
    for (auto candidate : projectiles)
        if (type == candidate) return ProjectileKind::VanillaProjectile;
    return ProjectileKind::None;
}

struct Segment {
    std::uint64_t source = 0;
    std::uint64_t index = 0;
    int dimension = 0;
    Vec3f from{};
    Vec3f to{};
};

struct ScanWindow {
    std::size_t start = 0;
    std::size_t count = 0;
    std::size_t next = 0;
};

inline bool scanDue(std::uint64_t now, std::uint64_t last, std::uint64_t interval) {
    return last == 0 || now < last || now - last >= interval;
}

inline bool shouldEnumerateEntities(bool anyActiveSmoke) { return anyActiveSmoke; }

inline ScanWindow planScan(std::size_t cursor, std::size_t total, std::size_t budget) {
    if (!total || !budget) return {};
    std::size_t start = cursor % total;
    std::size_t count = std::min(total - start, budget);
    return {start, count, (start + count) % total};
}

class SegmentTracker {
    struct Stored {
        Vec3f from{};
        Vec3f to{};
    };
    struct Recent {
        std::uint64_t tick = UINT64_MAX;
        std::vector<Stored> segments;
    };
    struct Track {
        int dimension = 0;
        std::uint64_t segment = 0;
        std::uint64_t seenTick = 0;
        std::uint64_t lastTick = 0;
        bool hasLast = false;
        Vec3f last{};
        Vec3f lastFrom{};
        Recent recent{};
    };
    std::unordered_map<std::uint64_t, Track> tracks;

    static bool usable(Vec3f from, Vec3f to) {
        if (!finite(from) || !finite(to)) return false;
        float d = length(to - from);
        return std::isfinite(d) && d >= minSegment && d <= maxSegment;
    }

    struct Interval {
        float lo = 0.f;
        float hi = 0.f;
    };

    static std::vector<Stored> uncovered(Track const& track, Vec3f from, Vec3f to, std::uint64_t tick) {
        float len = length(to - from);
        if (!(len >= minSegment) || !std::isfinite(len)) return {};
        if (track.recent.tick != tick || track.recent.segments.empty()) return {Stored{from, to}};
        Vec3f dir = (to - from) * (1.f / len);
        std::vector<Interval> covered;
        covered.reserve(track.recent.segments.size());
        for (auto const& segment : track.recent.segments) {
            Vec3f a = segment.from - from;
            Vec3f b = segment.to - from;
            float pa = dot(a, dir), pb = dot(b, dir);
            float perpA = length(a - dir * pa), perpB = length(b - dir * pb);
            if (perpA > overlapTolerance || perpB > overlapTolerance) continue;
            float lo = std::clamp(std::min(pa, pb), 0.f, len);
            float hi = std::clamp(std::max(pa, pb), 0.f, len);
            if (hi - lo > minSegment) covered.push_back({lo, hi});
        }
        if (covered.empty()) return {Stored{from, to}};
        std::sort(covered.begin(), covered.end(), [](Interval x, Interval y) {
            return x.lo < y.lo || (x.lo == y.lo && x.hi < y.hi);
        });
        std::vector<Stored> gaps;
        auto appendGap = [&](float start, float end) {
            if (end - start >= minSegment) gaps.push_back(Stored{from + dir * start, from + dir * end});
        };
        float cursor = 0.f;
        for (auto const& interval : covered) {
            if (interval.lo > cursor) appendGap(cursor, interval.lo);
            cursor = std::max(cursor, interval.hi);
        }
        if (cursor < len) appendGap(cursor, len);
        return gaps;
    }

    static void baseline(Track& track, int dimension, Vec3f point, std::uint64_t tick, bool keepSegment) {
        if (!keepSegment) track = Track{};
        track.dimension = dimension;
        track.seenTick = tick;
        track.lastTick = tick;
        track.lastFrom = point;
        track.last = point;
        track.hasLast = true;
        track.recent.tick = tick;
        track.recent.segments.clear();
    }

    static std::uint64_t nextSegment(Track& track) {
        track.segment = track.segment == UINT64_MAX ? 1 : track.segment + 1;
        return track.segment;
    }

  public:
    static constexpr float minSegment = 1e-4f;
    static constexpr float maxSegment = 64.f;
    static constexpr float overlapTolerance = .125f;
    static constexpr std::size_t maxSources = 4096;
    static constexpr std::uint64_t maxAge = 80;

    std::vector<Segment> observe(std::uint64_t source, int dimension, Vec3f from, Vec3f to, std::uint64_t tick) {
        if (!source || !finite(from) || !finite(to)) return {};
        float len = length(to - from);
        if (!std::isfinite(len)) return {};
        auto it = tracks.find(source);
        if (it == tracks.end()) {
            if (tracks.size() >= maxSources) prune(tick);
            if (tracks.size() >= maxSources) return {};
            it = tracks.emplace(source, Track{}).first;
        }
        auto& track = it->second;
        bool reset = track.dimension != dimension ||
                     (track.hasLast && (tick < track.lastTick || (tick > track.lastTick && tick - track.lastTick > maxAge)));
        if (reset) {
            track = Track{};
            track.dimension = dimension;
        }
        if (len > maxSegment) {
            baseline(track, dimension, to, tick, !reset);
            return {};
        }
        if (len < minSegment) {
            track.seenTick = tick;
            return {};
        }
        if (track.recent.tick != tick) {
            track.recent.tick = tick;
            track.recent.segments.clear();
        }
        auto fresh = uncovered(track, from, to, tick);
        track.seenTick = tick;
        track.lastTick = tick;
        track.lastFrom = from;
        track.last = to;
        track.hasLast = true;
        if (fresh.empty()) return {};
        std::vector<Segment> result;
        result.reserve(fresh.size());
        for (auto const& piece : fresh) {
            track.recent.segments.push_back(piece);
            result.push_back(Segment{source, nextSegment(track), dimension, piece.from, piece.to});
        }
        return result;
    }

    // First observation only establishes an authoritative baseline. It never
    // guesses a backwards segment from velocity or posDelta. A finite jump over
    // maxSegment explicitly rebaselines instead of poisoning the track forever.
    std::vector<Segment> scan(std::uint64_t source, int dimension, Vec3f current, std::uint64_t tick) {
        if (!source || !finite(current)) return {};
        auto it = tracks.find(source);
        if (it == tracks.end()) {
            if (tracks.size() >= maxSources) prune(tick);
            if (tracks.size() >= maxSources) return {};
            it = tracks.emplace(source, Track{}).first;
            baseline(it->second, dimension, current, tick, false);
            return {};
        }
        auto& track = it->second;
        bool reset = track.dimension != dimension || !track.hasLast || tick < track.lastTick ||
                     (tick > track.lastTick && tick - track.lastTick > maxAge);
        if (reset) {
            track = Track{};
            baseline(track, dimension, current, tick, false);
            return {};
        }
        track.seenTick = tick;
        float d = length(current - track.last);
        if (!std::isfinite(d)) return {};
        if (d < minSegment) return {};
        if (d > maxSegment) {
            baseline(track, dimension, current, tick, true);
            return {};
        }
        return observe(source, dimension, track.last, current, tick);
    }

    std::vector<Segment> finish(std::uint64_t source, int dimension, Vec3f current, std::uint64_t tick) {
        std::vector<Segment> result;
        auto it = tracks.find(source);
        if (it != tracks.end() && it->second.dimension == dimension && it->second.hasLast) {
            bool expired = tick < it->second.lastTick ||
                           (tick > it->second.lastTick && tick - it->second.lastTick > maxAge);
            if (!expired) result = observe(source, dimension, it->second.last, current, tick);
        }
        tracks.erase(source);
        return result;
    }

    void erase(std::uint64_t source) { tracks.erase(source); }

    void prune(std::uint64_t now, std::uint64_t maxAgeTicks = maxAge) {
        for (auto it = tracks.begin(); it != tracks.end();) {
            if (now > it->second.seenTick && now - it->second.seenTick > maxAgeTicks)
                it = tracks.erase(it);
            else
                ++it;
        }
    }

    void clear() { tracks.clear(); }
    std::size_t size() const { return tracks.size(); }
};
} // namespace bt::trajectory
