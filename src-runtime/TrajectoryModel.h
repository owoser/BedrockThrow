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
    static constexpr std::size_t recentCapacity = 16;
    struct Recent {
        std::uint64_t tick = UINT64_MAX;
        std::size_t count = 0;
        std::array<Stored, recentCapacity> segments{};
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

    static std::optional<Stored> uncovered(Track const& track, Vec3f from, Vec3f to, std::uint64_t tick) {
        float len = length(to - from);
        if (!(len >= minSegment) || !std::isfinite(len)) return std::nullopt;
        if (track.recent.tick != tick || track.recent.count == 0) return Stored{from, to};
        Vec3f dir = (to - from) * (1.f / len);
        std::array<Interval, recentCapacity> covered{};
        std::size_t count = 0;
        for (std::size_t i = 0; i < track.recent.count; ++i) {
            Vec3f a = track.recent.segments[i].from - from;
            Vec3f b = track.recent.segments[i].to - from;
            float pa = dot(a, dir), pb = dot(b, dir);
            float perpA = length(a - dir * pa), perpB = length(b - dir * pb);
            if (perpA > overlapTolerance || perpB > overlapTolerance) continue;
            float lo = std::clamp(std::min(pa, pb), 0.f, len);
            float hi = std::clamp(std::max(pa, pb), 0.f, len);
            if (hi - lo > minSegment) covered[count++] = {lo, hi};
        }
        if (count == 0) return Stored{from, to};
        std::sort(covered.begin(), covered.begin() + count,
                  [](Interval x, Interval y) { return x.lo < y.lo || (x.lo == y.lo && x.hi < y.hi); });
        float cursor = 0.f;
        float bestStart = 0.f, bestEnd = 0.f;
        auto consider = [&](float start, float end) {
            if (end - start > bestEnd - bestStart) {
                bestStart = start;
                bestEnd = end;
            }
        };
        for (std::size_t i = 0; i < count; ++i) {
            if (covered[i].lo > cursor) consider(cursor, covered[i].lo);
            cursor = std::max(cursor, covered[i].hi);
        }
        if (cursor < len) consider(cursor, len);
        if (bestEnd - bestStart < minSegment) return std::nullopt;
        return Stored{from + dir * bestStart, from + dir * bestEnd};
    }

  public:
    static constexpr float minSegment = 1e-4f;
    static constexpr float maxSegment = 64.f;
    static constexpr float overlapTolerance = .125f;
    static constexpr std::size_t maxSources = 4096;
    static constexpr std::uint64_t maxAge = 80;

    std::optional<Segment> observe(std::uint64_t source, int dimension, Vec3f from, Vec3f to, std::uint64_t tick) {
        if (!source || !usable(from, to)) return std::nullopt;
        auto it = tracks.find(source);
        if (it == tracks.end()) {
            if (tracks.size() >= maxSources) prune(tick);
            if (tracks.size() >= maxSources) return std::nullopt;
            it = tracks.emplace(source, Track{}).first;
        }
        auto& t = it->second;
        if (t.dimension != dimension || (t.hasLast && tick < t.lastTick) ||
            (t.hasLast && tick > t.lastTick && tick - t.lastTick > maxAge)) {
            t = Track{};
            t.dimension = dimension;
        }
        if (t.recent.tick != tick) {
            t.recent = Recent{};
            t.recent.tick = tick;
        }
        auto fresh = uncovered(t, from, to, tick);
        t.seenTick = tick;
        t.lastTick = tick;
        t.lastFrom = from;
        t.last = to;
        t.hasLast = true;
        if (!fresh) return std::nullopt;
        if (t.recent.count < recentCapacity) {
            t.recent.segments[t.recent.count++] = Stored{from, to};
        } else {
            std::move(t.recent.segments.begin() + 1, t.recent.segments.end(), t.recent.segments.begin());
            t.recent.segments.back() = Stored{from, to};
        }
        t.segment = t.segment == UINT64_MAX ? 1 : t.segment + 1;
        return Segment{source, t.segment, dimension, fresh->from, fresh->to};
    }

    // First observation only establishes an authoritative baseline. It never
    // guesses a backwards segment from velocity or posDelta.
    std::optional<Segment> scan(std::uint64_t source, int dimension, Vec3f current, std::uint64_t tick) {
        if (!source || !finite(current)) return std::nullopt;
        auto it = tracks.find(source);
        if (it != tracks.end() && it->second.dimension == dimension && it->second.hasLast) {
            auto& t = it->second;
            t.seenTick = tick;
            float d = length(current - t.last);
            if (!std::isfinite(d) || d < minSegment) return std::nullopt;
            return observe(source, dimension, t.last, current, tick);
        }
        if (it == tracks.end()) {
            if (tracks.size() >= maxSources) prune(tick);
            if (tracks.size() >= maxSources) return std::nullopt;
            it = tracks.emplace(source, Track{}).first;
        }
        auto& t = it->second;
        t = Track{};
        t.dimension = dimension;
        t.seenTick = tick;
        t.lastTick = tick;
        t.last = current;
        t.lastFrom = current;
        t.hasLast = true;
        return std::nullopt;
    }

    std::optional<Segment> finish(std::uint64_t source, int dimension, Vec3f current, std::uint64_t tick) {
        std::optional<Segment> result;
        auto it = tracks.find(source);
        if (it != tracks.end() && it->second.dimension == dimension && it->second.hasLast)
            result = observe(source, dimension, it->second.last, current, tick);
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
;
} // namespace bt::trajectory
