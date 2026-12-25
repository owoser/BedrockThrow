// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <span>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace bt::smoke {
using Tick = std::uint32_t;
inline constexpr Tick TicksPerSecond = 20;
inline constexpr std::uint16_t DefaultMaxCells = 4096;
inline constexpr std::uint16_t DefaultMaxVolumes = 8;
inline constexpr std::uint16_t MaxActiveVolumes = 32;
// 200 cells * 20-byte compact wire records + 72-byte header = 4072 bytes.
inline constexpr std::uint16_t SnapshotChunkCells = 200;
inline constexpr std::uint16_t MaxSnapshotChunks = 32;
inline constexpr std::uint16_t DeltaPatchCells = 64;
inline constexpr std::size_t WakePatchBudgetPerVolume = 24;
inline constexpr std::size_t WakePatchBudgetTotal = DeltaPatchCells;
inline constexpr std::size_t MaxInboxPackets =
    static_cast<std::size_t>(MaxActiveVolumes) * MaxSnapshotChunks;
inline constexpr float MaxWorldHorizontal = 30000000.f;
inline constexpr float MaxWorldVertical = 4096.f;
inline constexpr std::uint32_t InvalidIndex = std::numeric_limits<std::uint32_t>::max();

struct Vec3f {
    float x = 0, y = 0, z = 0;
    friend constexpr Vec3f operator+(Vec3f a, Vec3f b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
    friend constexpr Vec3f operator-(Vec3f a, Vec3f b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
    friend constexpr Vec3f operator*(Vec3f a, float s) { return {a.x * s, a.y * s, a.z * s}; }
    friend constexpr bool operator==(Vec3f, Vec3f) = default;
};

inline bool finite(Vec3f v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
inline float dot(Vec3f a, Vec3f b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(Vec3f v) noexcept { return std::sqrt(dot(v, v)); }
inline bool inWorld(Vec3f v) noexcept {
    return finite(v) && std::abs(v.x) <= MaxWorldHorizontal && std::abs(v.z) <= MaxWorldHorizontal &&
           std::abs(v.y) <= MaxWorldVertical;
}

struct Voxel {
    std::int32_t x = 0, y = 0, z = 0;
    constexpr auto operator<=>(Voxel const&) const = default;
    friend constexpr Voxel operator+(Voxel a, Voxel b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
};

struct VoxelHash {
    std::size_t operator()(Voxel const& v) const noexcept {
        std::uint64_t h = static_cast<std::uint32_t>(v.x);
        h = h * 0x9e3779b185ebca87ull ^ static_cast<std::uint32_t>(v.y);
        h = h * 0xc2b2ae3d27d4eb4full ^ static_cast<std::uint32_t>(v.z);
        return static_cast<std::size_t>(h ^ (h >> 29));
    }
};

struct Aabb {
    Voxel min{}, max{};
    constexpr bool valid() const { return min.x <= max.x && min.y <= max.y && min.z <= max.z; }
};

enum class Mode : std::uint8_t { Fixed = 0, Follow = 1 };
enum CellFlags : std::uint8_t { Detached = 1, Deleted = 128 };

struct StreamState {
    std::uint32_t session = 0;
    std::int32_t dimension = 0;
    std::uint64_t scopeId = 0;
    std::uint32_t epoch = 0;
    bool initialized = false;

    std::uint32_t observe(std::uint32_t newSession, std::int32_t newDimension, std::uint64_t newScope) noexcept {
        if (!newSession) return 0;
        if (!initialized || session != newSession) {
            session = newSession;
            dimension = newDimension;
            scopeId = newScope;
            epoch = 1;
            initialized = true;
        } else if (dimension != newDimension || scopeId != newScope) {
            dimension = newDimension;
            scopeId = newScope;
            if (++epoch == 0) epoch = 1;
        } else if (!epoch) {
            epoch = 1;
        }
        return epoch;
    }
};

struct Config {
    float cellSize = .5f;
    float radius = 6.f;
    float height = 5.f;
    float densityScale = 1.f;
    std::uint16_t maxCells = DefaultMaxCells;
    std::uint16_t maxVolumes = DefaultMaxVolumes;
    std::uint16_t durationTicks = 400;
    std::uint16_t spreadTicks = 40;
    std::uint16_t fadeTicks = 60;
    std::uint16_t carveHoldTicks = 12;
    std::uint16_t carveRegrowTicks = 8;
    bool valid() const noexcept {
        return std::isfinite(cellSize) && cellSize >= .125f && cellSize <= 2.f && std::isfinite(radius) &&
               radius > 0 && radius <= 16.f && std::isfinite(height) && height > 0 && height <= 16.f &&
               std::isfinite(densityScale) && densityScale > 0 && densityScale <= 1.f && maxCells > 0 && maxCells <= DefaultMaxCells && maxVolumes > 0 && maxVolumes <= MaxActiveVolumes &&
               durationTicks > 0 && durationTicks <= 1200 && spreadTicks <= durationTicks &&
               fadeTicks <= durationTicks && carveHoldTicks <= 1200 && carveRegrowTicks <= 1200;
    }
};

struct Cell {
    Voxel voxel{};
    std::uint16_t emergeTicks = 0;
    std::uint16_t holdTicks = 0;
    std::uint16_t regrowRemaining = 0;
    std::uint16_t regrowTotal = 0;
    std::uint8_t density = 0;
    std::uint8_t flags = 0;
    std::uint8_t regrowStart = 0;
    std::uint8_t regrowTarget = 0;

    bool deleted() const noexcept { return (flags & Deleted) != 0; }
    bool detached() const noexcept { return (flags & Detached) != 0; }
};
static_assert(sizeof(Cell) == 24);
static_assert(std::is_standard_layout_v<Cell> && std::is_trivially_copyable_v<Cell>);

inline std::int32_t toCell(float world, float cellSize) noexcept {
    double const v = std::floor(static_cast<double>(world) / static_cast<double>(cellSize));
    if (v <= static_cast<double>(std::numeric_limits<std::int32_t>::min()))
        return std::numeric_limits<std::int32_t>::min();
    if (v >= static_cast<double>(std::numeric_limits<std::int32_t>::max()))
        return std::numeric_limits<std::int32_t>::max();
    return static_cast<std::int32_t>(v);
}

inline Voxel toVoxel(Vec3f world, float cellSize) noexcept {
    return {toCell(world.x, cellSize), toCell(world.y, cellSize), toCell(world.z, cellSize)};
}

inline Vec3f cellCenter(Voxel v, float cellSize) noexcept {
    return {(static_cast<float>(v.x) + .5f) * cellSize, (static_cast<float>(v.y) + .5f) * cellSize,
            (static_cast<float>(v.z) + .5f) * cellSize};
}

inline bool cellInWorld(Voxel v, float cellSize) noexcept { return inWorld(cellCenter(v, cellSize)); }

inline bool validCellRecord(Cell const& c, Config const& cfg) noexcept {
    bool const knownFlags = (c.flags & ~(Detached | Deleted)) == 0;
    if (!knownFlags || c.emergeTicks > cfg.spreadTicks || c.regrowRemaining > c.regrowTotal ||
        c.holdTicks > 1200 || c.regrowTotal > 1200 || !cellInWorld(c.voxel, cfg.cellSize))
        return false;
    if (c.deleted()) return c.density == 0 && c.emergeTicks == 0 && c.holdTicks == 0 && c.regrowRemaining == 0 &&
                               c.regrowTotal == 0 && c.regrowStart == 0 && c.regrowTarget == 0 && c.flags == Deleted;
    return true;
}

struct Volume {
    std::uint32_t id = 0, session = 0, revision = 0;
    std::int32_t dimension = 0;
    Mode mode = Mode::Fixed;
    Vec3f source{};
    std::uint64_t sourceEntity = 0;
    Tick age = 0;
    Config config{};
    bool grounded = false;
    std::int32_t groundY = 0;
    std::uint8_t tint = 0;
    std::uint16_t occlusionMilli = 1000;
    bool hideNames = true;
    bool customParticle = false;
    std::vector<Cell> cells;
    std::unordered_map<Voxel, std::uint32_t, VoxelHash> index;
    std::vector<std::uint32_t> slots;
    std::uint32_t slotUsed = 0;
    mutable Aabb cachedBounds{};
    mutable bool boundsDirty = true;

    bool active() const noexcept {
        return id && revision && !cells.empty() && age < config.durationTicks && config.valid();
    }
    std::uint32_t findIndex(Voxel v) const noexcept;
    bool has(Voxel v) const noexcept { return findIndex(v) != InvalidIndex; }
    Cell const* findCell(Voxel v) const noexcept {
        auto i = findIndex(v);
        return i == InvalidIndex ? nullptr : &cells[i];
    }
};

struct SweepResult {
    std::size_t changed = 0;
    std::uint8_t maxReduction = 0;
    bool budgetExhausted = false;
};

class WakeBudget {
    std::uint64_t tick_ = ~std::uint64_t{0};
    std::size_t totalUsed_ = 0;
    std::unordered_map<std::uint32_t, std::size_t> volumeUsed_;

  public:
    void begin(std::uint64_t tick) {
        if (tick_ == tick) return;
        tick_ = tick;
        totalUsed_ = 0;
        volumeUsed_.clear();
    }
    void reset() {
        tick_ = ~std::uint64_t{0};
        totalUsed_ = 0;
        volumeUsed_.clear();
    }
    std::size_t available(std::uint32_t volumeId) const {
        if (totalUsed_ >= WakePatchBudgetTotal) return 0;
        auto it = volumeUsed_.find(volumeId);
        std::size_t const used = it == volumeUsed_.end() ? 0 : it->second;
        if (used >= WakePatchBudgetPerVolume) return 0;
        return std::min(WakePatchBudgetPerVolume - used, WakePatchBudgetTotal - totalUsed_);
    }
    void consume(std::uint32_t volumeId, std::size_t changed) {
        if (!changed) return;
        volumeUsed_[volumeId] += changed;
        totalUsed_ += changed;
    }
    std::size_t totalUsed() const noexcept { return totalUsed_; }
    std::size_t volumeUsed(std::uint32_t volumeId) const {
        auto it = volumeUsed_.find(volumeId);
        return it == volumeUsed_.end() ? 0 : it->second;
    }
};

struct Change {
    std::int32_t dimension = 0;
    std::uint32_t volumeId = 0, revision = 0;
    Tick age = 0;
    Mode mode = Mode::Fixed;
    Vec3f source{};
    std::uint64_t sourceEntity = 0;
    bool sourceChanged = false;
    bool removedVolume = false;
    std::uint32_t baseRevision = 0;
    Tick tick = 0;
    std::vector<Cell> patches;
};

inline std::uint8_t effectiveDensity(Volume const& v, Cell const& c) noexcept {
    if (c.deleted() || v.age >= v.config.durationTicks || c.emergeTicks || c.holdTicks) return 0;
    double d = static_cast<double>(c.density);
    if (v.config.fadeTicks) {
        std::uint32_t const left = v.config.durationTicks > v.age ? v.config.durationTicks - v.age : 0;
        if (left < v.config.fadeTicks) d *= static_cast<double>(left) / v.config.fadeTicks;
    }
    if (d <= 0.0) return 0;
    if (d >= 255.0) return 255;
    return static_cast<std::uint8_t>(d + .5);
}

inline std::uint8_t densityAt(Volume const& v, Voxel voxel) noexcept {
    auto* c = v.findCell(voxel);
    return c ? effectiveDensity(v, *c) : 0;
}
inline std::uint8_t densityAt(Volume const& v, Vec3f world) noexcept {
    return v.config.valid() ? densityAt(v, toVoxel(world, v.config.cellSize)) : 0;
}
inline Tick remaining(Volume const& v) noexcept {
    return v.age >= v.config.durationTicks ? 0 : v.config.durationTicks - v.age;
}
inline Aabb bounds(Volume const& v) noexcept {
    if (!v.boundsDirty) return v.cachedBounds;
    if (v.cells.empty()) {
        Voxel p = v.config.valid() ? toVoxel(v.source, v.config.cellSize) : Voxel{};
        v.cachedBounds = {p, p};
    } else {
        Aabb b{v.cells.front().voxel, v.cells.front().voxel};
        for (auto const& c : v.cells) {
            b.min.x = std::min(b.min.x, c.voxel.x);
            b.min.y = std::min(b.min.y, c.voxel.y);
            b.min.z = std::min(b.min.z, c.voxel.z);
            b.max.x = std::max(b.max.x, c.voxel.x);
            b.max.y = std::max(b.max.y, c.voxel.y);
            b.max.z = std::max(b.max.z, c.voxel.z);
        }
        v.cachedBounds = b;
    }
    v.boundsDirty = false;
    return v.cachedBounds;
}
inline std::size_t voxelHash(Voxel const& v) noexcept { return VoxelHash{}(v); }

inline void resetSlots(Volume& v) {
    std::size_t cap = 16;
    std::size_t const wanted = std::size_t(std::max<std::uint16_t>(v.config.maxCells, 16)) * 2;
    while (cap < wanted) cap <<= 1;
    v.slots.assign(cap, 0);
    v.slotUsed = 0;
}

inline std::uint32_t slotFind(Volume const& v, Voxel key) noexcept {
    if (v.slots.empty()) return InvalidIndex;
    std::size_t const mask = v.slots.size() - 1;
    std::size_t i = voxelHash(key) & mask;
    for (std::size_t n = 0; n < v.slots.size(); ++n) {
        std::uint32_t const value = v.slots[i];
        if (!value) return InvalidIndex;
        if (value != std::numeric_limits<std::uint32_t>::max() && v.cells[value - 1].voxel == key)
            return value - 1;
        i = (i + 1) & mask;
    }
    return InvalidIndex;
}

inline void slotInsertValue(Volume& v, std::uint32_t index) noexcept {
    std::size_t const mask = v.slots.size() - 1;
    std::uint32_t const value = index + 1;
    std::size_t i = voxelHash(v.cells[index].voxel) & mask;
    std::size_t firstTomb = std::numeric_limits<std::size_t>::max();
    for (std::size_t n = 0; n < v.slots.size(); ++n) {
        if (!v.slots[i]) {
            if (firstTomb != std::numeric_limits<std::size_t>::max()) i = firstTomb;
            v.slots[i] = value;
            ++v.slotUsed;
            return;
        }
        if (v.slots[i] == std::numeric_limits<std::uint32_t>::max()) {
            if (firstTomb == std::numeric_limits<std::size_t>::max()) firstTomb = i;
        } else if (v.cells[v.slots[i] - 1].voxel == v.cells[index].voxel) {
            v.slots[i] = value;
            return;
        }
        i = (i + 1) & mask;
    }
    if (firstTomb != std::numeric_limits<std::size_t>::max()) v.slots[firstTomb] = value;
}

inline void rehashSlots(Volume& v) {
    resetSlots(v);
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(v.cells.size()); ++i) slotInsertValue(v, i);
}

inline void slotInsert(Volume& v, std::uint32_t index) noexcept {
    if (v.slots.empty()) resetSlots(v);
    else if ((static_cast<std::size_t>(v.slotUsed) + 1) * 4 >= v.slots.size() * 3) rehashSlots(v);
    slotInsertValue(v, index);
}

inline void slotErase(Volume& v, Voxel key) noexcept {
    if (v.slots.empty()) return;
    std::size_t const mask = v.slots.size() - 1;
    std::size_t i = voxelHash(key) & mask;
    for (std::size_t n = 0; n < v.slots.size(); ++n) {
        if (!v.slots[i]) return;
        if (v.slots[i] != std::numeric_limits<std::uint32_t>::max() && v.cells[v.slots[i] - 1].voxel == key) {
            v.slots[i] = std::numeric_limits<std::uint32_t>::max();
            return;
        }
        i = (i + 1) & mask;
    }
}

inline std::uint32_t Volume::findIndex(Voxel v) const noexcept {
    return slotFind(*this, v);
}

inline void rebuildIndex(Volume& v) {
    v.index.clear();
    v.index.reserve(v.cells.size());
    std::vector<Cell> unique;
    unique.reserve(v.cells.size());
    for (auto c : v.cells) {
        if (c.deleted() || v.index.contains(c.voxel)) continue;
        auto i = static_cast<std::uint32_t>(unique.size());
        v.index.emplace(c.voxel, i);
        unique.push_back(c);
    }
    v.cells.swap(unique);
    rehashSlots(v);
    v.boundsDirty = true;
}

inline void recordPatch(std::vector<Cell>* patches, Cell const& c) {
    if (patches) patches->push_back(c);
}

inline void eraseAt(Volume& v, std::uint32_t i, std::vector<Cell>* patches) {
    if (i >= v.cells.size()) return;
    Cell removed = v.cells[i];
    removed.flags = Deleted;
    removed.density = 0;
    removed.emergeTicks = removed.holdTicks = removed.regrowRemaining = removed.regrowTotal = 0;
    removed.regrowStart = 0;
    removed.regrowTarget = 0;
    recordPatch(patches, removed);
    Voxel const removedVoxel = v.cells[i].voxel;
    v.index.erase(removedVoxel);
    slotErase(v, removedVoxel);
    auto last = static_cast<std::uint32_t>(v.cells.size() - 1);
    if (i != last) {
        Voxel const movedVoxel = v.cells[last].voxel;
        slotErase(v, movedVoxel);
        v.cells[i] = v.cells[last];
        v.index[movedVoxel] = i;
        slotInsert(v, i);
    }
    v.cells.pop_back();
    v.boundsDirty = true;
}

inline std::uint32_t insertOrUpdate(Volume& v, Cell const& c) {
    auto it = v.index.find(c.voxel);
    if (it != v.index.end()) {
        v.cells[it->second] = c;
        return it->second;
    }
    if (v.cells.size() >= v.config.maxCells) return InvalidIndex;
    auto i = static_cast<std::uint32_t>(v.cells.size());
    v.cells.push_back(c);
    v.index.emplace(c.voxel, i);
    slotInsert(v, i);
    v.boundsDirty = true;
    return i;
}

inline std::uint8_t targetDensity(Config const& cfg) noexcept {
    return static_cast<std::uint8_t>(std::clamp<long>(std::lround(255.f * cfg.densityScale), 1L, 255L));
}

inline bool insideDomain(Config const& cfg, Vec3f source, Voxel p, bool grounded = false,
                          std::int32_t groundY = 0) noexcept {
    Voxel const origin = toVoxel(source, cfg.cellSize);
    float const heightCells = std::max(1.f, cfg.height / cfg.cellSize);
    float const radiusCells = std::max(1.f, cfg.radius / cfg.cellSize);
    std::int64_t const dx = std::int64_t{p.x} - std::int64_t{origin.x};
    std::int64_t const dy = std::int64_t{p.y} - std::int64_t{origin.y};
    std::int64_t const dz = std::int64_t{p.z} - std::int64_t{origin.z};
    double const cellLimit = double(radiusCells) + 1.0;
    if (std::abs(double(dx)) > cellLimit || std::abs(double(dz)) > cellLimit) return false;

    double const wx = (double(p.x) + .5) * cfg.cellSize - source.x;
    double const wz = (double(p.z) + .5) * cfg.cellSize - source.z;
    double const radial = std::sqrt(wx * wx + wz * wz);
    if (radial > double(cfg.radius) + 1.e-4) return false;
    float const rn = float(std::clamp(radial / std::max(1.e-5, double(cfg.radius)), 0.0, 1.0));
    float const seed = float(origin.x) * .137f + float(origin.z) * .193f;
    float const angle = std::atan2(float(wz), float(wx));
    float const lobe =
        .50f * std::sin(2.f * angle + rn * 2.2f + seed) +
        .32f * std::sin(3.f * angle - rn * 2.8f - seed * .7f + .8f) +
        .18f * std::sin(5.f * angle + rn * 1.7f + seed * 1.3f);
    float const notchRaw = std::max(0.f, -std::sin(3.f * angle + seed * .9f + rn * 1.5f));
    float const notch = notchRaw * notchRaw;
    float const organic = std::clamp(.98f + .20f * lobe - .28f * notch, .38f, 1.08f);

    if (grounded) {
        int const downCells = std::min(
            static_cast<int>(heightCells) / 2,
            std::max(1, static_cast<int>(std::ceil(std::min(2.5f, cfg.radius * .4f) / cfg.cellSize))));
        if (p.y < groundY - downCells) return false;
        if (p.y < groundY) {
            int const below = groundY - p.y;
            float const reach = 1.f - float(below) / float(downCells + 2) * .55f;
            return rn <= reach;
        }
        float const above = (float(p.y - groundY) + 1.f) * cfg.cellSize;
        if (above <= cfg.cellSize + 1.e-4f) return true;
        float const base = std::sqrt(std::max(0.f, 1.f - rn * rn));
        return above <= std::min(cfg.height, cfg.height * base * organic) + 1.e-4f;
    }

    int const cells = std::max(1, static_cast<int>(heightCells));
    int const down = cells / 2;
    int const up = cells - 1 - down;
    if (dy < -down || dy > up) return false;
    if (down + up == 0) return rn <= organic;
    float const u = std::clamp((float(dy) + float(down)) / float(down + up), 0.f, 1.f);
    float const vertical = u * 2.f - 1.f;
    float const lateral = std::sqrt(std::max(0.f, 1.f - vertical * vertical));
    return rn <= lateral * organic + 1.e-4f;
}

template <class Blocked>
bool hasGroundBelow(Config const& cfg, Voxel origin, Blocked const& blocked, std::int32_t* groundY = nullptr) {
    int const probe =
        std::max(1, static_cast<int>(std::ceil(std::min(2.5f, cfg.radius * .4f) / cfg.cellSize)));
    for (int d = 1; d <= probe; ++d) {
        if (blocked(Voxel{origin.x, origin.y - d, origin.z})) {
            if (groundY) *groundY = origin.y - d + 1;
            return true;
        }
    }
    return false;
}

inline bool adjacentToSmoke(Volume const& v, Voxel p) noexcept {
    static constexpr std::array offsets{Voxel{0, -1, 0}, Voxel{-1, 0, 0}, Voxel{1, 0, 0},
                                       Voxel{0, 0, -1}, Voxel{0, 0, 1}, Voxel{0, 1, 0}};
    for (auto o : offsets) {
        auto* c = v.findCell(p + o);
        if (c && !c->deleted() && effectiveDensity(v, *c) > 0) return true;
    }
    return false;
}

template <class Blocked>
bool spawn(Volume& v, std::uint32_t id, std::int32_t dimension, Vec3f source, Mode mode, Config const& cfg,
           Blocked&& blocked, std::uint64_t sourceEntity = 0) {
    if (!id || !cfg.valid() || !inWorld(source) || (mode != Mode::Fixed && mode != Mode::Follow)) return false;
    v = {};
    v.id = id;
    v.revision = 1;
    v.dimension = dimension;
    v.mode = mode;
    v.source = source;
    v.sourceEntity = sourceEntity;
    v.config = cfg;
    Voxel origin = toVoxel(source, cfg.cellSize);
    if (blocked(origin)) return false;
    std::int32_t groundY = origin.y;
    bool const grounded = hasGroundBelow(cfg, origin, blocked, &groundY);
    v.grounded = grounded;
    v.groundY = groundY;

    struct Node { Voxel p; std::uint16_t depth; };
    std::deque<Node> queue;
    std::uint32_t const maxDepth = static_cast<std::uint32_t>(std::ceil(cfg.radius / cfg.cellSize)) +
                                   static_cast<std::uint32_t>(std::ceil(cfg.height / cfg.cellSize)) + 1u;
    auto delay = [&](Voxel pos, std::uint16_t depth) {
        std::uint32_t value = static_cast<std::uint32_t>(depth) * cfg.spreadTicks / std::max(1u, maxDepth);
        if (grounded) {
            int const dy = std::max(0, pos.y - origin.y);
            std::uint32_t const verticalSteps =
                static_cast<std::uint32_t>(std::max(1.f, std::ceil(cfg.height / cfg.cellSize)));
            value += static_cast<std::uint32_t>(dy) * cfg.spreadTicks / std::max(1u, verticalSteps * 3u);
        }
        return static_cast<std::uint16_t>(std::min<std::uint32_t>(cfg.spreadTicks, value));
    };
    std::uint8_t const fill = targetDensity(cfg);
    Cell originCell{};
    originCell.voxel = origin;
    originCell.density = fill;
    originCell.regrowTarget = fill;
    insertOrUpdate(v, originCell);
    queue.push_back({origin, 0});
    static constexpr std::array steps{Voxel{0, -1, 0}, Voxel{-1, 0, 0}, Voxel{1, 0, 0},
                                      Voxel{0, 0, -1}, Voxel{0, 0, 1}, Voxel{0, 1, 0}};
    while (!queue.empty() && v.cells.size() < cfg.maxCells) {
        Node cur = queue.front();
        queue.pop_front();
        for (auto s : steps) {
            if (v.cells.size() >= cfg.maxCells) break;
            Voxel n = cur.p + s;
            if (!insideDomain(cfg, source, n, grounded, groundY) || v.has(n) || blocked(n)) continue;
            Cell c{};
            c.voxel = n;
            c.density = fill;
            c.regrowTarget = fill;
            c.emergeTicks = delay(n, static_cast<std::uint16_t>(std::min<std::uint32_t>(cur.depth + 1u, 65535u)));
            insertOrUpdate(v, c);
            queue.push_back({n, static_cast<std::uint16_t>(std::min<std::uint32_t>(cur.depth + 1u, 65535u))});
        }
    }
    v.index.reserve(v.cells.size());
    return !v.cells.empty();
}

template <class Blocked>
bool moveSource(Volume& v, Vec3f source, Blocked&& blocked, std::uint64_t sourceEntity = 0,
                std::vector<Cell>* patches = nullptr) {
    if (v.mode != Mode::Follow || !v.config.valid() || !inWorld(source)) return false;
    if (source == v.source && sourceEntity == v.sourceEntity) return false;
    Voxel const origin = toVoxel(source, v.config.cellSize);
    Voxel const previousOrigin = toVoxel(v.source, v.config.cellSize);
    Vec3f const previousSource = v.source;
    bool changed = source != v.source || sourceEntity != v.sourceEntity;
    v.source = source;
    v.sourceEntity = sourceEntity;
    // Sub-voxel movement changes the carrier position but cannot alter the
    // occupancy grid. Avoid a full-domain AABB scan for this common case.
    if (origin == previousOrigin) return changed;
    if (source != previousSource) {
        std::int32_t groundY = origin.y;
        bool const grounded = hasGroundBelow(v.config, origin, blocked, &groundY);
        if (grounded != v.grounded || (grounded && groundY != v.groundY)) {
            v.grounded = grounded;
            v.groundY = groundY;
            changed = true;
        }
    }
    for (std::uint32_t i = 0; i < v.cells.size();) {
        Cell& c = v.cells[i];
        bool const inside = insideDomain(v.config, source, c.voxel, v.grounded, v.groundY);
        if (!inside) {
            if (!c.detached()) {
                if (!v.config.fadeTicks) {
                    eraseAt(v, i, patches);
                    changed = true;
                    continue;
                }
                c.flags |= Detached;
                c.regrowRemaining = v.config.fadeTicks;
                c.regrowTotal = v.config.fadeTicks;
                recordPatch(patches, c);
                changed = true;
            }
            ++i;
            continue;
        }
        if (c.detached()) {
            c.flags &= static_cast<std::uint8_t>(~Detached);
            c.regrowRemaining = 0;
            c.regrowTotal = 0;
            if (c.regrowTarget) c.density = c.regrowTarget;
            recordPatch(patches, c);
            changed = true;
        }
        ++i;
    }
    if (blocked(origin)) return changed;
    if (!insideDomain(v.config, source, origin, v.grounded, v.groundY)) return changed;

    bool purged = false;
    auto ensureRoom = [&]() {
        if (v.cells.size() < v.config.maxCells) return true;
        if (!purged) {
            purged = true;
            for (std::uint32_t i = 0; i < v.cells.size();) {
                if (v.cells[i].detached()) {
                    eraseAt(v, i, patches);
                    changed = true;
                } else {
                    ++i;
                }
            }
        }
        return v.cells.size() < v.config.maxCells;
    };

    struct Node { Voxel p; std::uint16_t depth; };
    std::uint32_t const maxDepth = static_cast<std::uint32_t>(std::ceil(v.config.radius / v.config.cellSize)) +
                                   static_cast<std::uint32_t>(std::ceil(v.config.height / v.config.cellSize)) + 1u;
    auto delay = [&](Voxel pos, std::uint16_t depth) {
        std::uint32_t value = static_cast<std::uint32_t>(depth) * v.config.spreadTicks / std::max(1u, maxDepth);
        if (v.grounded) {
            int const dy = std::max(0, pos.y - origin.y);
            std::uint32_t const verticalSteps =
                static_cast<std::uint32_t>(std::max(1.f, std::ceil(v.config.height / v.config.cellSize)));
            value += static_cast<std::uint32_t>(dy) * v.config.spreadTicks / std::max(1u, verticalSteps * 3u);
        }
        return static_cast<std::uint16_t>(std::min<std::uint32_t>(v.config.spreadTicks, value));
    };

    std::unordered_set<Voxel, VoxelHash> visited;
    visited.reserve(std::min<std::size_t>(v.config.maxCells * 2 + 32, 8200));
    std::deque<Node> queue;
    if (!v.has(origin)) {
        if (!ensureRoom()) return changed;
        Cell c{};
        c.voxel = origin;
        c.density = targetDensity(v.config);
        c.regrowTarget = c.density;
        insertOrUpdate(v, c);
        recordPatch(patches, c);
        changed = true;
    } else if (!ensureRoom()) {
        return changed;
    }
    visited.insert(origin);
    queue.push_back({origin, 0});
    static constexpr std::array steps{Voxel{0, -1, 0}, Voxel{-1, 0, 0}, Voxel{1, 0, 0},
                                      Voxel{0, 0, -1}, Voxel{0, 0, 1}, Voxel{0, 1, 0}};
    while (!queue.empty()) {
        if (!ensureRoom()) break;
        Node cur = queue.front();
        queue.pop_front();
        for (auto s : steps) {
            Voxel n = cur.p + s;
            if (!visited.insert(n).second) continue;
            if (!insideDomain(v.config, source, n, v.grounded, v.groundY) || blocked(n)) continue;
            if (!v.has(n)) {
                if (!ensureRoom()) return changed;
                Cell c{};
                c.voxel = n;
                c.density = targetDensity(v.config);
                c.regrowTarget = c.density;
                c.emergeTicks =
                    delay(n, static_cast<std::uint16_t>(std::min<std::uint32_t>(cur.depth + 1u, 65535u)));
                insertOrUpdate(v, c);
                recordPatch(patches, c);
                changed = true;
            }
            queue.push_back({n, static_cast<std::uint16_t>(std::min<std::uint32_t>(cur.depth + 1u, 65535u))});
        }
    }
    return changed;
}

template <class Blocked>
std::size_t updateTerrain(Volume& v, std::span<Voxel const> changed, Blocked&& blocked,
                          std::vector<Cell>* patches = nullptr) {
    if (!v.config.valid()) return 0;
    std::size_t count = 0;
    std::unordered_set<Voxel, VoxelHash> unique;
    unique.reserve(changed.size() * 2 + 1);
    std::deque<Voxel> queue;
    for (auto p : changed) {
        if (!unique.insert(p).second) continue;
        auto idx = v.findIndex(p);
        if (blocked(p)) {
            if (idx != InvalidIndex) {
                eraseAt(v, idx, patches);
                ++count;
            }
            continue;
        }
        if (!v.has(p) && insideDomain(v.config, v.source, p, v.grounded, v.groundY) && adjacentToSmoke(v, p))
            queue.push_back(p);
    }
    std::uint16_t const emerge = static_cast<std::uint16_t>(std::max<std::uint32_t>(1u, v.config.spreadTicks / 4u));
    static constexpr std::array steps{Voxel{0, -1, 0}, Voxel{-1, 0, 0}, Voxel{1, 0, 0},
                                      Voxel{0, 0, -1}, Voxel{0, 0, 1}, Voxel{0, 1, 0}};
    while (!queue.empty() && v.cells.size() < v.config.maxCells) {
        Voxel p = queue.front();
        queue.pop_front();
        if (v.has(p) || !insideDomain(v.config, v.source, p, v.grounded, v.groundY) || blocked(p)) continue;
        Cell c{};
        c.voxel = p;
        c.density = targetDensity(v.config);
        c.regrowTarget = c.density;
        c.emergeTicks = emerge;
        insertOrUpdate(v, c);
        recordPatch(patches, c);
        ++count;
        for (auto s : steps) {
            Voxel n = p + s;
            if (!v.has(n) && insideDomain(v.config, v.source, n, v.grounded, v.groundY) && !blocked(n)) queue.push_back(n);
        }
    }
    return count;
}
inline bool stepCell(Cell& c, Tick ticks = 1) noexcept {
    if (!ticks) return true;
    if (c.emergeTicks) {
        if (ticks <= c.emergeTicks) {
            c.emergeTicks = static_cast<std::uint16_t>(c.emergeTicks - ticks);
            return true;
        }
        ticks -= c.emergeTicks;
        c.emergeTicks = 0;
        if (!ticks) return true;
    }
    if (c.detached()) {
        std::uint16_t const old = c.regrowRemaining;
        if (!old) return false;
        std::uint16_t const next = static_cast<std::uint16_t>(old > ticks ? old - ticks : 0);
        c.density = static_cast<std::uint8_t>((static_cast<std::uint64_t>(c.density) * next) / old);
        c.regrowRemaining = next;
        return next != 0;
    }
    for (Tick t = 0; t < ticks; ++t) {
        if (c.holdTicks) {
            --c.holdTicks;
            c.density = 0;
            if (!c.holdTicks) {
                if (c.regrowTotal) {
                    c.regrowRemaining = c.regrowTotal;
                    c.density = c.regrowStart;
                } else c.density = c.regrowTarget;
            }
            continue;
        }
        if (c.regrowRemaining) {
            --c.regrowRemaining;
            if (!c.regrowRemaining) c.density = c.regrowTarget;
            else {
                std::uint32_t const span = std::uint32_t(c.regrowTarget) - c.regrowStart;
                std::uint32_t const done = c.regrowTotal - c.regrowRemaining;
                c.density = static_cast<std::uint8_t>(
                    c.regrowStart + (span * done) / std::max<std::uint16_t>(1, c.regrowTotal));
            }
        }
    }
    return true;
}

inline void step(Volume& v, Tick ticks = 1) {
    if (!v.active() || !ticks) return;
    Tick const limit = v.config.durationTicks > v.age ? std::min(ticks, v.config.durationTicks - v.age) : 0;
    for (Tick t = 0; t < limit; ++t) {
        ++v.age;
        for (std::uint32_t i = 0; i < v.cells.size();) {
            if (!stepCell(v.cells[i], 1)) {
                eraseAt(v, i, nullptr);
                continue;
            }
            ++i;
        }
        if (v.age >= v.config.durationTicks) {
            v.cells.clear();
            v.index.clear();
            v.slots.clear();
            v.slotUsed = 0;
            v.boundsDirty = true;
            break;
        }
    }
}

inline bool planCarve(Volume const& v, std::uint32_t i, std::uint16_t holdTicks,
                      std::uint16_t regrowTicks, std::uint8_t residualDensity, Cell& next,
                      std::uint8_t* reduction = nullptr) noexcept {
    if (i >= v.cells.size() || (!holdTicks && !regrowTicks)) return false;
    Cell const& c = v.cells[i];
    if (c.deleted() || c.detached() || c.emergeTicks) return false;
    std::uint8_t const base = c.regrowTarget ? c.regrowTarget : c.density;
    if (!base) return false;
    std::uint8_t const desiredResidual = std::min(residualDensity, base);
    bool const active = c.holdTicks > 0 || c.regrowRemaining > 0;
    if (!active && desiredResidual >= c.density) return false;
    std::uint8_t existingResidual = c.density;
    if (active) {
        existingResidual = c.holdTicks ? (c.regrowTotal ? c.regrowStart : c.density) : c.regrowStart;
        bool const deepen = desiredResidual < existingResidual;
        bool const moreHold = holdTicks > c.holdTicks;
        bool const morePersistent = desiredResidual <= existingResidual && regrowTicks > c.regrowTotal;
        if (!(deepen || moreHold || morePersistent)) return false;
    }
    std::uint8_t const appliedResidual = active ? std::min(existingResidual, desiredResidual) : desiredResidual;
    next = c;
    if (!next.regrowTarget) next.regrowTarget = base;
    if (!active) {
        next.holdTicks = holdTicks;
        next.regrowTotal = regrowTicks;
        next.regrowRemaining = holdTicks ? 0 : regrowTicks;
        next.regrowStart = regrowTicks ? appliedResidual : 0;
        next.density = appliedResidual;
    } else {
        next.holdTicks = std::max(c.holdTicks, holdTicks);
        next.regrowTotal = std::max(c.regrowTotal, regrowTicks);
        next.regrowStart = next.regrowTotal ? appliedResidual : 0;
        if (next.holdTicks) {
            next.regrowRemaining = 0;
            next.density = next.regrowStart;
        } else {
            next.regrowRemaining = next.regrowTotal ? std::max(c.regrowRemaining, regrowTicks) : 0;
            next.density = next.regrowStart;
        }
    }
    if (next.flags == c.flags && next.emergeTicks == c.emergeTicks && next.holdTicks == c.holdTicks &&
        next.regrowRemaining == c.regrowRemaining && next.regrowTotal == c.regrowTotal &&
        next.density == c.density && next.regrowStart == c.regrowStart &&
        next.regrowTarget == c.regrowTarget)
        return false;
    if (reduction) *reduction = static_cast<std::uint8_t>(base > appliedResidual ? base - appliedResidual : 0);
    return true;
}

inline bool carveCell(Volume& v, std::uint32_t i, std::uint16_t holdTicks, std::uint16_t regrowTicks,
                      std::vector<Cell>* patches, std::uint8_t residualDensity = 0) {
    Cell next;
    if (!planCarve(v, i, holdTicks, regrowTicks, residualDensity, next)) return false;
    v.cells[i] = next;
    recordPatch(patches, next);
    return true;
}

inline bool carveCellByStrength(Volume& v, std::uint32_t i, std::uint16_t holdTicks,
                                std::uint16_t regrowTicks, float strength,
                                std::vector<Cell>* patches = nullptr,
                                std::uint8_t* reduction = nullptr) {
    if (i >= v.cells.size() || !std::isfinite(strength) || strength <= 0.f) return false;
    Cell const& c = v.cells[i];
    if (c.deleted() || c.detached() || c.emergeTicks) return false;
    std::uint8_t const base = c.regrowTarget ? c.regrowTarget : c.density;
    if (!base) return false;
    float const clamped = std::clamp(strength, 0.f, 1.f);
    int drop = static_cast<int>(std::lround(static_cast<float>(base) * clamped));
    if (drop == 0) drop = 1;
    std::uint8_t const residual = static_cast<std::uint8_t>(std::max(0, static_cast<int>(base) - drop));
    Cell next;
    if (!planCarve(v, i, holdTicks, regrowTicks, residual, next, reduction)) return false;
    v.cells[i] = next;
    recordPatch(patches, next);
    return true;
}

inline bool segmentAabbInterval(Vec3f a, Vec3f b, Aabb const& box, float cellSize, float& t0, float& t1) noexcept {
    Vec3f dir = b - a;
    float lo = 0.f, hi = 1.f;
    auto axis = [&](float p, float d, float mn, float mx) {
        if (std::abs(d) < 1.e-7f) return p >= mn && p <= mx;
        float u0 = (mn - p) / d, u1 = (mx - p) / d;
        if (u0 > u1) std::swap(u0, u1);
        lo = std::max(lo, u0);
        hi = std::min(hi, u1);
        return lo <= hi;
    };
    float const minX = static_cast<float>(box.min.x) * cellSize;
    float const minY = static_cast<float>(box.min.y) * cellSize;
    float const minZ = static_cast<float>(box.min.z) * cellSize;
    float const maxX = static_cast<float>(box.max.x + 1) * cellSize;
    float const maxY = static_cast<float>(box.max.y + 1) * cellSize;
    float const maxZ = static_cast<float>(box.max.z + 1) * cellSize;
    if (!axis(a.x, dir.x, minX, maxX) || !axis(a.y, dir.y, minY, maxY) || !axis(a.z, dir.z, minZ, maxZ))
        return false;
    t0 = lo;
    t1 = hi;
    return t0 <= t1;
}

template <class Fn>
void traceSegment(Vec3f a, Vec3f b, float cellSize, Fn&& fn) {
    Vec3f delta = b - a;
    double const lineLength = std::sqrt(static_cast<double>(dot(delta, delta)));
    if (lineLength < 1.e-7) {
        fn(toVoxel(a, cellSize), 0.f);
        return;
    }
    Voxel v = toVoxel(a, cellSize);
    std::int32_t const ex = toCell(b.x, cellSize);
    std::int32_t const ey = toCell(b.y, cellSize);
    std::int32_t const ez = toCell(b.z, cellSize);
    int const sx = delta.x > 0 ? 1 : (delta.x < 0 ? -1 : 0);
    int const sy = delta.y > 0 ? 1 : (delta.y < 0 ? -1 : 0);
    int const sz = delta.z > 0 ? 1 : (delta.z < 0 ? -1 : 0);
    double const inf = std::numeric_limits<double>::infinity();
    auto first = [&](float p, float d, std::int32_t cell, int step) noexcept -> double {
        if (!step) return inf;
        double boundary = static_cast<double>(step > 0 ? cell + 1 : cell) * cellSize;
        return (boundary - static_cast<double>(p)) / static_cast<double>(d);
    };
    double tMaxX = first(a.x, delta.x, v.x, sx);
    double tMaxY = first(a.y, delta.y, v.y, sy);
    double tMaxZ = first(a.z, delta.z, v.z, sz);
    double const tDeltaX = sx ? static_cast<double>(cellSize) / std::abs(static_cast<double>(delta.x)) : inf;
    double const tDeltaY = sy ? static_cast<double>(cellSize) / std::abs(static_cast<double>(delta.y)) : inf;
    double const tDeltaZ = sz ? static_cast<double>(cellSize) / std::abs(static_cast<double>(delta.z)) : inf;
    double t = 0.0;
    unsigned guard = static_cast<unsigned>(std::abs(ex - v.x) + std::abs(ey - v.y) + std::abs(ez - v.z) + 8);
    while (t < 1.0 && guard--) {
        double next = std::min(1.0, std::min(tMaxX, std::min(tMaxY, tMaxZ)));
        if (next > t) fn(v, static_cast<float>((next - t) * lineLength));
        if (next >= 1.0) break;
        if (tMaxX <= next + 1.e-9) {
            v.x += sx;
            tMaxX += tDeltaX;
        }
        if (tMaxY <= next + 1.e-9) {
            v.y += sy;
            tMaxY += tDeltaY;
        }
        if (tMaxZ <= next + 1.e-9) {
            v.z += sz;
            tMaxZ += tDeltaZ;
        }
        t = next;
    }
}

inline float segmentDistanceSquared(Vec3f p, Vec3f a, Vec3f b) noexcept {
    Vec3f ab = b - a;
    float const denom = dot(ab, ab);
    float t = denom > 1.e-10f ? std::clamp(dot(p - a, ab) / denom, 0.f, 1.f) : 0.f;
    Vec3f d = p - (a + ab * t);
    return dot(d, d);
}

inline bool sweptBoxOverlapsCell(Vec3f previousCenter, Vec3f currentCenter, Vec3f halfExtent,
                                 Voxel voxel, float cellSize) noexcept {
    if (!finite(previousCenter) || !finite(currentCenter) || !finite(halfExtent) || !(cellSize > 0.f))
        return false;
    Vec3f const lo{static_cast<float>(voxel.x) * cellSize, static_cast<float>(voxel.y) * cellSize,
                   static_cast<float>(voxel.z) * cellSize};
    Vec3f const hi{lo.x + cellSize, lo.y + cellSize, lo.z + cellSize};
    float tMin = 0.f, tMax = 1.f;
    auto axis = [&](float p, float d, float h, float cmin, float cmax) {
        float const mn = cmin - h;
        float const mx = cmax + h;
        if (std::abs(d) < 1.e-7f) return p >= mn && p <= mx;
        float t0 = (mn - p) / d;
        float t1 = (mx - p) / d;
        if (t0 > t1) std::swap(t0, t1);
        tMin = std::max(tMin, t0);
        tMax = std::min(tMax, t1);
        return tMin <= tMax + 1.e-6f;
    };
    return axis(previousCenter.x, currentCenter.x - previousCenter.x, std::abs(halfExtent.x), lo.x, hi.x) &&
           axis(previousCenter.y, currentCenter.y - previousCenter.y, std::abs(halfExtent.y), lo.y, hi.y) &&
           axis(previousCenter.z, currentCenter.z - previousCenter.z, std::abs(halfExtent.z), lo.z, hi.z);
}

inline std::size_t carveRay(Volume& v, Vec3f from, Vec3f to, float radius, std::uint16_t holdTicks,
                            std::uint16_t regrowTicks, std::vector<Cell>* patches = nullptr) {
    if (!v.config.valid() || v.cells.empty() || !inWorld(from) || !inWorld(to) || !std::isfinite(radius) ||
        radius < 0)
        return 0;
    float t0 = 0, t1 = 1;
    if (!segmentAabbInterval(from, to, bounds(v), v.config.cellSize, t0, t1)) return 0;
    Vec3f a = from + (to - from) * t0;
    Vec3f b = from + (to - from) * t1;
    int const reach = radius > 0 ? static_cast<int>(std::ceil(radius / v.config.cellSize)) : 0;
    std::vector<std::uint32_t> indices;
    auto visit = [&](Voxel base, float) {
        for (int dx = -reach; dx <= reach; ++dx)
            for (int dy = -reach; dy <= reach; ++dy)
                for (int dz = -reach; dz <= reach; ++dz) {
                    Voxel p{base.x + dx, base.y + dy, base.z + dz};
                    auto i = v.findIndex(p);
                    if (i == InvalidIndex) continue;
                    if (radius > 0 && segmentDistanceSquared(cellCenter(p, v.config.cellSize), from, to) > radius * radius)
                        continue;
                    indices.push_back(i);
                }
    };
    traceSegment(a, b, v.config.cellSize, visit);
    std::sort(indices.begin(), indices.end());
    indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
    std::size_t changed = 0;
    for (auto i : indices)
        if (carveCell(v, i, holdTicks, regrowTicks, patches)) ++changed;
    return changed;
}

inline std::size_t carveSphere(Volume& v, Vec3f center, float radius, std::uint16_t holdTicks,
                               std::uint16_t regrowTicks, std::vector<Cell>* patches = nullptr,
                               std::uint8_t residualDensity = 0) {
    if (!v.config.valid() || !inWorld(center) || !std::isfinite(radius) || radius < 0) return 0;
    float const r2 = radius * radius;
    std::size_t changed = 0;
    for (std::uint32_t i = 0; i < v.cells.size(); ++i) {
        Vec3f d = cellCenter(v.cells[i].voxel, v.config.cellSize) - center;
        if (dot(d, d) <= r2 + 1.e-5f && carveCell(v, i, holdTicks, regrowTicks, patches, residualDensity))
            ++changed;
    }
    return changed;
}

inline std::size_t carveBox(Volume& v, Vec3f min, Vec3f max, std::uint16_t holdTicks,
                            std::uint16_t regrowTicks, std::vector<Cell>* patches = nullptr,
                            std::uint8_t residualDensity = 0) {
    if (!v.config.valid() || !inWorld(min) || !inWorld(max)) return 0;
    if (min.x > max.x) std::swap(min.x, max.x);
    if (min.y > max.y) std::swap(min.y, max.y);
    if (min.z > max.z) std::swap(min.z, max.z);
    std::size_t changed = 0;
    for (std::uint32_t i = 0; i < v.cells.size(); ++i) {
        Vec3f c = cellCenter(v.cells[i].voxel, v.config.cellSize);
        if (c.x >= min.x && c.x <= max.x && c.y >= min.y && c.y <= max.y && c.z >= min.z && c.z <= max.z &&
            carveCell(v, i, holdTicks, regrowTicks, patches, residualDensity))
            ++changed;
    }
    return changed;
}
inline std::uint8_t combinedDensity(std::span<Volume const* const> volumes, Vec3f point) noexcept {
    double transmittance = 1.0;
    for (auto* v : volumes) {
        if (!v || !v->active()) continue;
        std::uint8_t d = densityAt(*v, point);
        if (d) transmittance *= 1.0 - static_cast<double>(d) / 255.0;
    }
    double const value = (1.0 - transmittance) * 255.0;
    return value <= 0.0 ? 0 : value >= 255.0 ? 255 : static_cast<std::uint8_t>(value + .5);
}

inline float thickness(std::span<Volume const* const> volumes, Vec3f from, Vec3f to) noexcept {
    if (!finite(from) || !finite(to)) return 0;
    Vec3f delta = to - from;
    if (dot(delta, delta) < 1.e-12f) return 0;
    float cellSize = std::numeric_limits<float>::infinity();
    float first = 1.f, last = 0.f;
    bool intersects = false;
    for (auto* v : volumes) {
        if (!v || !v->active() || !v->config.valid()) continue;
        float a = 0, b = 1;
        if (!segmentAabbInterval(from, to, bounds(*v), v->config.cellSize, a, b)) continue;
        first = std::min(first, a);
        last = std::max(last, b);
        cellSize = std::min(cellSize, v->config.cellSize);
        intersects = true;
    }
    if (!intersects || !std::isfinite(cellSize)) return 0;
    Vec3f a = from + delta * first;
    Vec3f b = from + delta * last;
    double total = 0;
    traceSegment(a, b, cellSize, [&](Voxel voxel, float worldLength) {
        Vec3f p = cellCenter(voxel, cellSize);
        std::uint8_t d = combinedDensity(volumes, p);
        total += static_cast<double>(d) / 255.0 * worldLength;
    });
    return static_cast<float>(total);
}

inline bool occluded(std::span<Volume const* const> volumes, Vec3f from, Vec3f to,
                     float minThickness = 1.f) noexcept {
    if (!finite(from) || !finite(to)) return false;
    if (combinedDensity(volumes, from) >= 153) return true;
    return thickness(volumes, from, to) >= minThickness;
}

class World {
    static constexpr std::size_t MaxHistoryEntries = 16;
    static constexpr std::size_t MaxHistoryCells = 512;
    static constexpr std::size_t MaxRemovedEntries = 512;
    Config defaults_{};
    std::vector<Volume> volumes_;
    std::vector<Change> changes_;
    std::unordered_map<std::uint32_t, std::deque<Change>> history_;
    std::unordered_map<std::uint32_t, std::uint32_t> removedRevision_;
    std::deque<std::uint32_t> removedOrder_;
    std::uint32_t nextId_ = 0;
    Tick now_ = 0;

    struct SeenKey {
        std::int32_t dimension = 0;
        std::uint64_t source = 0, segment = 0;
        friend bool operator==(SeenKey const&, SeenKey const&) = default;
    };
    struct SeenHash {
        std::size_t operator()(SeenKey const& k) const noexcept {
            std::uint64_t h = static_cast<std::uint32_t>(k.dimension);
            h = h * 0x9e3779b185ebca87ull ^ k.source;
            h = h * 0xc2b2ae3d27d4eb4full ^ k.segment;
            return static_cast<std::size_t>(h ^ (h >> 29));
        }
    };
    std::unordered_map<SeenKey, Tick, SeenHash> seen_;

    bool duplicate(std::int32_t dim, std::uint64_t source, std::uint64_t segment) {
        if (!source && !segment) return false;
        SeenKey key{dim, source, segment};
        auto it = seen_.find(key);
        if (it != seen_.end() && now_ - it->second <= 2) return true;
        seen_[key] = now_;
        return false;
    }
    Volume* findMutable(std::uint32_t id) noexcept {
        auto it = std::find_if(volumes_.begin(), volumes_.end(), [&](auto const& v) { return v.id == id; });
        return it == volumes_.end() ? nullptr : &*it;
    }
    static void mergePatch(std::vector<Cell>& dst, std::vector<Cell>&& src) {
        if (src.empty()) return;
        if (dst.empty()) {
            dst = std::move(src);
            return;
        }
        std::unordered_map<Voxel, std::size_t, VoxelHash> index;
        index.reserve(dst.size() * 2 + 1);
        for (std::size_t i = 0; i < dst.size(); ++i) index.emplace(dst[i].voxel, i);
        for (auto& cell : src) {
            auto [it, inserted] = index.emplace(cell.voxel, dst.size());
            if (inserted) dst.push_back(cell);
            else dst[it->second] = cell;
        }
    }
    void noteRemoved(std::uint32_t id, std::uint32_t revision) {
        if (auto it = removedRevision_.find(id); it != removedRevision_.end()) {
            it->second = std::max(it->second, revision);
            return;
        }
        removedRevision_.emplace(id, revision);
        removedOrder_.push_back(id);
        while (removedOrder_.size() > MaxRemovedEntries) {
            auto oldest = removedOrder_.front();
            removedOrder_.pop_front();
            removedRevision_.erase(oldest);
        }
    }
    void rememberChange(Change const& c) {
        if (c.removedVolume) {
            noteRemoved(c.volumeId, c.revision);
            history_.erase(c.volumeId);
            return;
        }
        if (c.patches.size() > DeltaPatchCells) {
            history_.erase(c.volumeId);
            return;
        }
        auto& queue = history_[c.volumeId];
        queue.push_back(c);
        std::size_t cells = 0;
        for (auto const& item : queue) cells += item.patches.size();
        while (queue.size() > MaxHistoryEntries || cells > MaxHistoryCells) {
            cells -= queue.front().patches.size();
            queue.pop_front();
        }
        if (queue.empty()) history_.erase(c.volumeId);
    }
    void record(Volume const& v, std::vector<Cell> patches, bool sourceChanged = false, bool removed = false) {
        for (auto it = changes_.rbegin(); it != changes_.rend(); ++it) {
            if (it->volumeId != v.id || it->tick != now_) continue;
            it->revision = v.revision;
            it->age = v.age;
            it->mode = v.mode;
            it->source = v.source;
            it->sourceEntity = v.sourceEntity;
            it->sourceChanged = it->sourceChanged || sourceChanged;
            it->removedVolume = it->removedVolume || removed;
            if (it->removedVolume) it->patches.clear();
            else mergePatch(it->patches, std::move(patches));
            return;
        }
        Change c;
        c.dimension = v.dimension;
        c.volumeId = v.id;
        c.revision = v.revision;
        c.age = v.age;
        c.mode = v.mode;
        c.source = v.source;
        c.sourceEntity = v.sourceEntity;
        c.sourceChanged = sourceChanged;
        c.removedVolume = removed;
        c.baseRevision = v.revision ? v.revision - 1 : 0;
        c.tick = now_;
        if (!removed) c.patches = std::move(patches);
        changes_.push_back(std::move(c));
    }

public:
    explicit World(Config defaults = {}) : defaults_(defaults) {}
    void reset(Config defaults = {}) {
        defaults_ = defaults;
        volumes_.clear();
        changes_.clear();
        history_.clear();
        removedRevision_.clear();
        removedOrder_.clear();
        seen_.clear();
        nextId_ = 0;
        now_ = 0;
    }
    void clear() {
        volumes_.clear();
        changes_.clear();
        history_.clear();
        removedRevision_.clear();
        removedOrder_.clear();
        seen_.clear();
        nextId_ = 0;
        now_ = 0;
    }
    void clearDimension(std::int32_t dimension) {
        for (auto const& volume : volumes_)
            if (volume.dimension == dimension) noteRemoved(volume.id, volume.revision + 1);
        std::erase_if(volumes_, [&](auto const& v) { return v.dimension == dimension; });
        std::erase_if(changes_, [&](auto const& c) { return c.dimension == dimension; });
        for (auto it = history_.begin(); it != history_.end();) {
            auto const* volume = find(it->first);
            if (!volume || volume->dimension == dimension) it = history_.erase(it);
            else ++it;
        }
    }
    bool empty() const noexcept { return volumes_.empty(); }
    bool anyActive() const noexcept {
        return std::any_of(volumes_.begin(), volumes_.end(), [](Volume const& v) { return v.active(); });
    }
    std::uint32_t lastRemovedRevision(std::uint32_t id) const noexcept {
        auto it = removedRevision_.find(id);
        return it == removedRevision_.end() ? 0 : it->second;
    }
    bool replay(std::uint32_t id, std::uint32_t knownRevision, std::vector<Change>& out) const {
        out.clear();
        auto const* current = find(id);
        if (!current || !current->active()) return false;
        if (knownRevision >= current->revision) return knownRevision == current->revision;
        auto it = history_.find(id);
        if (it == history_.end()) return false;
        std::uint32_t cursor = knownRevision;
        for (auto const& change : it->second) {
            if (change.baseRevision != cursor) {
                if (out.empty()) continue;
                return false;
            }
            if (change.removedVolume) return false;
            out.push_back(change);
            cursor = change.revision;
            if (cursor == current->revision) return true;
        }
        return false;
    }
    Config const& defaults() const noexcept { return defaults_; }

    void step(Tick ticks = 1) {
        now_ += ticks;
        for (std::uint32_t i = 0; i < volumes_.size();) {
            Volume& v = volumes_[i];
            bt::smoke::step(v, ticks);
            if (!v.active()) {
                v.revision++;
                record(v, {}, false, true);
                auto last = static_cast<std::uint32_t>(volumes_.size() - 1);
                if (i != last) volumes_[i] = std::move(volumes_[last]);
                volumes_.pop_back();
                continue;
            }
            ++i;
        }
        if (seen_.size() > 512)
            std::erase_if(seen_, [&](auto const& e) { return now_ - e.second > 2; });
    }

    std::size_t stepRecovered(Tick ticks = 1) {
        now_ += ticks;
        std::size_t recoveredCells = 0;
        for (std::uint32_t i = 0; i < volumes_.size();) {
            Volume& v = volumes_[i];
            if (v.active()) for (Tick t = 0; t < ticks; ++t) {
                for (std::uint32_t cell = 0; cell < v.cells.size();) {
                    bool const recovering = !v.cells[cell].deleted() && !v.cells[cell].detached() &&
                                            (v.cells[cell].holdTicks || v.cells[cell].regrowRemaining);
                    if (!stepCell(v.cells[cell], 1)) {
                        eraseAt(v, cell, nullptr);
                        continue;
                    }
                    if (recovering && !v.cells[cell].holdTicks && !v.cells[cell].regrowRemaining)
                        ++recoveredCells;
                    ++cell;
                }
                ++v.age;
                if (v.age >= v.config.durationTicks) {
                    v.cells.clear();
                    v.index.clear();
                    v.slots.clear();
                    v.slotUsed = 0;
                    v.boundsDirty = true;
                    break;
                }
            }
            if (!v.active()) {
                v.revision++;
                record(v, {}, false, true);
                auto last = static_cast<std::uint32_t>(volumes_.size() - 1);
                if (i != last) volumes_[i] = std::move(volumes_[last]);
                volumes_.pop_back();
                continue;
            }
            ++i;
        }
        if (seen_.size() > 512)
            std::erase_if(seen_, [&](auto const& e) { return now_ - e.second > 2; });
        return recoveredCells;
    }
    template <class Blocked>
    std::uint32_t create(std::int32_t dimension, Vec3f source, Mode mode, Config const& cfg, Blocked&& blocked,
                         std::uint64_t sourceEntity = 0, std::uint32_t explicitId = 0) {
        if (!cfg.valid() || !inWorld(source)) return 0;
        std::uint32_t active = 0;
        for (auto const& v : volumes_)
            if (v.dimension == dimension && v.active()) ++active;
        if (active >= cfg.maxVolumes) return 0;
        std::uint32_t id = explicitId;
        if (id) {
            if (find(id)) return 0;
            nextId_ = std::max(nextId_, id);
        } else {
            if (++nextId_ == 0) ++nextId_;
            id = nextId_;
        }
        Volume v;
        if (!spawn(v, id, dimension, source, mode, cfg, blocked, sourceEntity)) return 0;
        volumes_.push_back(std::move(v));
        return id;
    }

    template <class Blocked>
    bool moveSource(std::uint32_t volumeId, Vec3f source, Blocked&& blocked, std::uint64_t sourceEntity = 0) {
        Volume* v = findMutable(volumeId);
        if (!v || !inWorld(source)) return false;
        bool const moved = source != v->source || sourceEntity != v->sourceEntity;
        std::vector<Cell> patches;
        if (!bt::smoke::moveSource(*v, source, blocked, sourceEntity, &patches)) return false;
        v->revision++;
        record(*v, std::move(patches), moved);
        return true;
    }

    template <class Blocked>
    std::size_t updateTerrain(std::int32_t dimension, std::span<Voxel const> changed, Blocked&& blocked) {
        if (changed.empty()) return 0;
        Aabb region{changed.front(), changed.front()};
        for (auto p : changed) {
            region.min.x = std::min(region.min.x, p.x);
            region.min.y = std::min(region.min.y, p.y);
            region.min.z = std::min(region.min.z, p.z);
            region.max.x = std::max(region.max.x, p.x);
            region.max.y = std::max(region.max.y, p.y);
            region.max.z = std::max(region.max.z, p.z);
        }
        std::size_t total = 0;
        for (std::uint32_t i = 0; i < volumes_.size(); ++i) {
            Volume& v = volumes_[i];
            if (v.dimension != dimension || !v.active()) continue;
            Aabb b = bounds(v);
            if (b.max.x < region.min.x - 1 || b.min.x > region.max.x + 1 || b.max.y < region.min.y - 1 ||
                b.min.y > region.max.y + 1 || b.max.z < region.min.z - 1 || b.min.z > region.max.z + 1)
                continue;
            std::vector<Cell> patches;
            auto n = bt::smoke::updateTerrain(v, changed, blocked, &patches);
            if (n) {
                v.revision++;
                total += n;
                record(v, std::move(patches));
            }
        }
        return total;
    }

    template <class Blocked>
    std::size_t updateTerrainVolume(std::uint32_t volumeId, std::span<Voxel const> changed, Blocked&& blocked) {
        Volume* v = findMutable(volumeId);
        if (!v || !v->active() || changed.empty()) return 0;
        std::vector<Cell> patches;
        auto n = bt::smoke::updateTerrain(*v, changed, blocked, &patches);
        if (n) {
            v->revision++;
            record(*v, std::move(patches));
        }
        return n;
    }

    std::size_t carveRayVolume(std::uint32_t volumeId, Vec3f from, Vec3f to, float radius,
                               std::uint16_t holdTicks, std::uint16_t regrowTicks) {
        Volume* v = findMutable(volumeId);
        if (!v || !v->active()) return 0;
        std::vector<Cell> patches;
        auto n = bt::smoke::carveRay(*v, from, to, radius, holdTicks, regrowTicks, &patches);
        if (n) {
            v->revision++;
            record(*v, std::move(patches));
        }
        return n;
    }

    std::size_t carveSphereVolume(std::uint32_t volumeId, Vec3f center, float radius, std::uint16_t holdTicks,
                                  std::uint16_t regrowTicks, std::uint8_t residualDensity = 0) {
        Volume* v = findMutable(volumeId);
        if (!v || !v->active()) return 0;
        std::vector<Cell> patches;
        auto n = bt::smoke::carveSphere(*v, center, radius, holdTicks, regrowTicks, &patches, residualDensity);
        if (n) {
            v->revision++;
            record(*v, std::move(patches));
        }
        return n;
    }

    std::size_t carveBoxVolume(std::uint32_t volumeId, Vec3f min, Vec3f max, std::uint16_t holdTicks,
                               std::uint16_t regrowTicks, std::uint8_t residualDensity = 0) {
        Volume* v = findMutable(volumeId);
        if (!v || !v->active()) return 0;
        std::vector<Cell> patches;
        auto n = bt::smoke::carveBox(*v, min, max, holdTicks, regrowTicks, &patches, residualDensity);
        if (n) {
            v->revision++;
            record(*v, std::move(patches));
        }
        return n;
    }

    SweepResult disturbVolume(std::uint32_t volumeId, Vec3f previousCenter, Vec3f currentCenter,
                              Vec3f halfSize, float walkRadius, float strengthPercent,
                              std::uint16_t holdTicks, std::uint16_t regrowTicks, std::size_t budget) {
        SweepResult result;
        Volume* v = findMutable(volumeId);
        if (!v || !v->active() || !v->config.valid() || !budget) return result;
        if (!finite(previousCenter) || !finite(currentCenter) || !finite(halfSize) ||
            !std::isfinite(walkRadius) || !std::isfinite(strengthPercent))
            return result;
        float const strength = std::clamp(strengthPercent / 100.f, 0.f, 1.f);
        if (!(strength > 0.f) || (!holdTicks && !regrowTicks)) return result;
        std::size_t existingCount = 0;
        std::unordered_set<Voxel, VoxelHash> existingPatches;
        for (auto it = changes_.rbegin(); it != changes_.rend(); ++it) {
            if (it->volumeId != volumeId || it->tick != now_) continue;
            if (it->removedVolume || it->patches.size() > DeltaPatchCells) return result;
            existingCount = it->patches.size();
            if (existingCount) {
                existingPatches.reserve(existingCount * 2 + 1);
                for (auto const& patch : it->patches) existingPatches.insert(patch.voxel);
            }
            break;
        }
        std::size_t newSlots = DeltaPatchCells - existingCount;
        float const radius = std::max(0.f, std::abs(walkRadius));
        Vec3f const extent{std::max(std::abs(halfSize.x), radius), std::max(std::abs(halfSize.y), radius),
                           std::max(std::abs(halfSize.z), radius)};
        Vec3f const lo{std::min(previousCenter.x, currentCenter.x) - extent.x,
                       std::min(previousCenter.y, currentCenter.y) - extent.y,
                       std::min(previousCenter.z, currentCenter.z) - extent.z};
        Vec3f const hi{std::max(previousCenter.x, currentCenter.x) + extent.x,
                       std::max(previousCenter.y, currentCenter.y) + extent.y,
                       std::max(previousCenter.z, currentCenter.z) + extent.z};
        float const cs = v->config.cellSize;
        Aabb const vb = bounds(*v);
        int const x0 = std::max(vb.min.x, toCell(lo.x, cs));
        int const x1 = std::min(vb.max.x, toCell(hi.x, cs));
        int const y0 = std::max(vb.min.y, toCell(lo.y, cs));
        int const y1 = std::min(vb.max.y, toCell(hi.y, cs));
        int const z0 = std::max(vb.min.z, toCell(lo.z, cs));
        int const z1 = std::min(vb.max.z, toCell(hi.z, cs));
        if (x0 > x1 || y0 > y1 || z0 > z1) return result;
        struct Candidate {
            std::uint32_t index = 0;
            Voxel voxel{};
            float distance = 0.f;
        };
        std::vector<Candidate> candidates;
        for (int x = x0; x <= x1; ++x) {
            for (int y = y0; y <= y1; ++y) {
                for (int z = z0; z <= z1; ++z) {
                    Voxel p{x, y, z};
                    if (!sweptBoxOverlapsCell(previousCenter, currentCenter, extent, p, cs)) continue;
                    auto i = v->findIndex(p);
                    if (i == InvalidIndex) continue;
                    Cell const& c = v->cells[i];
                    if (c.deleted() || c.detached() || c.emergeTicks) continue;
                    if (!c.regrowTarget && !c.density) continue;
                    candidates.push_back({i, p, segmentDistanceSquared(cellCenter(p, cs), previousCenter, currentCenter)});
                }
            }
        }
        std::sort(candidates.begin(), candidates.end(), [](Candidate const& a, Candidate const& b) {
            if (a.distance != b.distance) return a.distance < b.distance;
            return a.voxel < b.voxel;
        });
        std::vector<Cell> patches;
        patches.reserve(std::min<std::size_t>(budget, candidates.size()));
        for (auto const& candidate : candidates) {
            if (result.changed >= budget) {
                result.budgetExhausted = true;
                break;
            }
            bool const existing = existingPatches.contains(candidate.voxel);
            if (!existing && !newSlots) {
                result.budgetExhausted = true;
                continue;
            }
            Cell const& c = v->cells[candidate.index];
            std::uint8_t const base = c.regrowTarget ? c.regrowTarget : c.density;
            int drop = static_cast<int>(std::lround(static_cast<float>(base) * strength));
            if (drop == 0) drop = 1;
            std::uint8_t const residual = static_cast<std::uint8_t>(std::max(0, static_cast<int>(base) - drop));
            Cell next;
            std::uint8_t reduction = 0;
            if (!planCarve(*v, candidate.index, holdTicks, regrowTicks, residual, next, &reduction)) continue;
            v->cells[candidate.index] = next;
            patches.push_back(next);
            if (!existing) {
                existingPatches.insert(candidate.voxel);
                --newSlots;
            }
            ++result.changed;
            result.maxReduction = std::max(result.maxReduction, reduction);
        }
        if (result.changed) {
            v->revision++;
            record(*v, std::move(patches));
        }
        return result;
    }

    std::size_t carveRay(std::int32_t dimension, std::uint64_t source, std::uint64_t segment, Vec3f from, Vec3f to,
                         float radius, std::uint16_t holdTicks, std::uint16_t regrowTicks) {
        if (duplicate(dimension, source, segment)) return 0;
        std::size_t total = 0;
        for (std::uint32_t i = 0; i < volumes_.size(); ++i) {
            Volume& v = volumes_[i];
            if (v.dimension != dimension || !v.active()) continue;
            std::vector<Cell> patches;
            auto n = bt::smoke::carveRay(v, from, to, radius, holdTicks, regrowTicks, &patches);
            if (n) {
                v.revision++;
                total += n;
                record(v, std::move(patches));
            }
        }
        return total;
    }

    std::size_t carveSphere(std::int32_t dimension, std::uint64_t source, std::uint64_t segment, Vec3f center,
                            float radius, std::uint16_t holdTicks, std::uint16_t regrowTicks,
                            std::uint8_t residualDensity = 0) {
        if (duplicate(dimension, source, segment)) return 0;
        std::size_t total = 0;
        for (std::uint32_t i = 0; i < volumes_.size(); ++i) {
            Volume& v = volumes_[i];
            if (v.dimension != dimension || !v.active()) continue;
            std::vector<Cell> patches;
            auto n = bt::smoke::carveSphere(v, center, radius, holdTicks, regrowTicks, &patches, residualDensity);
            if (n) {
                v.revision++;
                total += n;
                record(v, std::move(patches));
            }
        }
        return total;
    }

    std::size_t carveBox(std::int32_t dimension, std::uint64_t source, std::uint64_t segment, Vec3f min, Vec3f max,
                         std::uint16_t holdTicks, std::uint16_t regrowTicks,
                         std::uint8_t residualDensity = 0) {
        if (duplicate(dimension, source, segment)) return 0;
        std::size_t total = 0;
        for (std::uint32_t i = 0; i < volumes_.size(); ++i) {
            Volume& v = volumes_[i];
            if (v.dimension != dimension || !v.active()) continue;
            std::vector<Cell> patches;
            auto n = bt::smoke::carveBox(v, min, max, holdTicks, regrowTicks, &patches, residualDensity);
            if (n) {
                v.revision++;
                total += n;
                record(v, std::move(patches));
            }
        }
        return total;
    }

    float thickness(std::int32_t dimension, Vec3f from, Vec3f to) const noexcept {
        std::array<Volume const*, MaxActiveVolumes> list{};
        std::size_t count = 0;
        for (auto const& v : volumes_)
            if (v.dimension == dimension && count < list.size()) list[count++] = &v;
        return bt::smoke::thickness(std::span<Volume const* const>(list.data(), count), from, to);
    }
    bool occluded(std::int32_t dimension, Vec3f from, Vec3f to, float minThickness = 1.f) const noexcept {
        std::array<Volume const*, MaxActiveVolumes> list{};
        std::size_t count = 0;
        for (auto const& v : volumes_)
            if (v.dimension == dimension && count < list.size()) list[count++] = &v;
        return bt::smoke::occluded(std::span<Volume const* const>(list.data(), count), from, to, minThickness);
    }
    bool active(std::int32_t dimension) const noexcept {
        return std::any_of(volumes_.begin(), volumes_.end(),
                           [&](auto const& v) { return v.dimension == dimension && v.active(); });
    }
    Volume const* find(std::uint32_t id) const noexcept {
        auto it = std::find_if(volumes_.begin(), volumes_.end(), [&](auto const& v) { return v.id == id; });
        return it == volumes_.end() ? nullptr : &*it;
    }
    Volume* find(std::uint32_t id) noexcept { return findMutable(id); }
    std::span<Volume const> volumes() const noexcept { return volumes_; }
    bool erase(std::uint32_t id) {
        auto it = std::find_if(volumes_.begin(), volumes_.end(), [&](auto const& v) { return v.id == id; });
        if (it == volumes_.end()) return false;
        it->revision++;
        record(*it, {}, false, true);
        auto i = static_cast<std::size_t>(it - volumes_.begin());
        auto last = volumes_.size() - 1;
        if (i != last) volumes_[i] = std::move(volumes_[last]);
        volumes_.pop_back();
        return true;
    }
    std::vector<Change> takeChanges() {
        auto out = std::exchange(changes_, {});
        for (auto const& change : out) {
            if (change.removedVolume) noteRemoved(change.volumeId, change.revision);
            rememberChange(change);
        }
        return out;
    }
};
} // namespace bt::smoke