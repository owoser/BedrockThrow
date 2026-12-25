// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstddef>
#include <cstdint>

class Level;
class Player;

namespace bt::smokeview {
struct Status {
    bool enabled = false;
    bool active = false;
    bool fallback = true;
    bool particlesOnly = false;
    bool hideNames = true;
    float nameplateThickness = 1.f;
    int quality = 2;
    std::uint32_t session = 0;
    std::int32_t dimension = -1;
    std::size_t volumes = 0;
    std::size_t cells = 0;
    std::size_t samples = 0;
    // Read-only render feedback for local diagnosis. Patch counters prove that
    // authoritative wake/carve deltas reached this client, while low-density
    // and rim-curl counters show how those patches reached the visual layer.
    std::size_t emittedSamples = 0;
    std::size_t suppressedSamples = 0;
    std::size_t lowDensityCells = 0;
    std::size_t disturbedCells = 0;
    std::size_t vortexSamples = 0;
    std::size_t receivedPatchCells = 0;
    std::size_t appliedPatchCells = 0;
    std::uint64_t totalPatchCells = 0;
    std::uint64_t totalAppliedPatchCells = 0;
    // Large cuts use snapshots. Partial wakes and full cuts can be diagnosed
    // from cell timers, but the wire format does not identify the actor.
    std::size_t appliedSnapshotCells = 0;
    std::size_t heldCells = 0;
    std::size_t partialCells = 0;
    std::size_t refillingCells = 0;
    std::size_t emittedVortexSamples = 0;
    std::uint8_t minEffectiveDensity = 0;
    std::size_t coreSamples = 0;
    std::size_t customVolumes = 0;
    std::uint64_t scope = 0;
    std::uint32_t streamEpoch = 0;
};

// Required integration surface. tick() consumes the shared bt::smoke::Replica,
// advances local timers, samples visual layers and refreshes nameplate targets.
inline constexpr std::size_t MaxVolumesPerRoom = 32;

bool enable();
void disable();
void clear();
// scopeId defaults to the shared world (0). A session, dimension or scope
// change clears the room's replica and queued packets so stale snapshots from
// the previous room cannot reappear.
void tick(Level& level, Player& player, std::uint32_t session, std::uint64_t scopeId = 0);
void prefs(int quality, bool particlesOnly);
void rules(bool hideNames, float nameplateThickness);
Status status();
} // namespace bt::smokeview
