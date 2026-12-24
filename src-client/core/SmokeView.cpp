// SPDX-License-Identifier: GPL-3.0-only
#include "SmokeView.h"
#include "ClientWorld.h"
#include "SmokeRender.h"
#include "protocol/Smoke.h"
#include "state/SmokeReplica.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/mod/NativeMod.h"
#include "ll/api/service/TargetedBedrock.h"
#include "mc/client/game/ClientInstance.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/client/renderer/game/LevelRenderer.h"
#include "mc/deps/minecraft_renderer/objects/FrameRenderObject.h"
#include "mc/deps/core/string/HashedString.h"
#include "mc/deps/minecraft_renderer/objects/NameTagRenderObject.h"
#include "mc/deps/minecraft_renderer/objects/ViewRenderObject.h"
#include "mc/network/NetEventCallback.h"
#include "mc/network/NetworkIdentifier.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/level/Level.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace bt::smokeview {
namespace {
constexpr std::size_t maxInbox = bt::smoke::MaxInboxPackets;
static_assert(maxInbox >= static_cast<std::size_t>(bt::smoke::DefaultMaxVolumes) * bt::smoke::MaxSnapshotChunks);

struct Incoming {
    enum class Kind : std::uint8_t { Snapshot, Delta, Event, Remove } kind = Kind::Snapshot;
    bt::smoke::SnapshotHeader snapshot{};
    bt::smoke::DeltaHeader delta{};
    bt::smoke::EventHeader event{};
    bt::smoke::RemoveHeader remove{};
    std::vector<bt::smoke::Cell> cells;
};
struct Target {
    bt::smoke::Vec3f pos{};
    std::string name;
};
struct OutgoingRequest {
    std::uint32_t session = 0;
    std::int32_t dimension = 0;
    std::uint32_t volumeId = 0, knownRevision = 0;
    std::uint16_t flags = 0;
};

std::mutex guard;
bt::smoke::Replica replica;
std::deque<Incoming> inbox;
std::vector<Target> targets;
std::uint32_t activeSession = 0;
std::int32_t activeDimension = -1;
std::uint32_t tickCounter = 0;
std::uint32_t nextFullResync = 0;
std::size_t lastSamples = 0, lastEmitted = 0, lastSuppressed = 0, lastLowDensityCells = 0, lastVortex = 0;
std::size_t lastDisturbedCells = 0, lastReceivedPatchCells = 0, lastAppliedPatchCells = 0;
std::uint64_t lastTotalPatchCells = 0;
std::size_t lastHeld = 0, lastPartial = 0, lastRefilling = 0, lastVortexEmitted = 0;
std::size_t lastSnapshotCells = 0;
std::uint64_t totalAppliedCells = 0;
std::uint8_t lastMinDensity = 0;
bool hookInstalled = false;
bool overflowed = false;
std::uint32_t nextRequestId = 1;
std::unordered_map<std::uint32_t, std::uint32_t> nextResync;
std::atomic_bool enabledFlag{false};
std::atomic_int qualityPref{2};
std::atomic_bool particlesOnlyPref{false};
std::atomic_bool hideNamesPref{true};
std::atomic<float> nameThresholdPref{1.f};

bool push(Incoming&& packet) {
    std::lock_guard lock(guard);
    if (inbox.size() >= maxInbox) {
        overflowed = true;
        return false;
    }
    inbox.push_back(std::move(packet));
    return true;
}

struct SnapshotHandler final
    : ll::network::PacketHandlerBase<SnapshotHandler, bt::smoke::SmokeSnapshot, ll::network::PacketSide::Client> {
    void handlePacket(NetworkIdentifier const&, NetEventCallback&, ll::network::PacketSide,
                      bt::smoke::SmokeSnapshot const& packet) const {
        if (!packet.valid()) return;
        Incoming item;
        item.kind = Incoming::Kind::Snapshot;
        item.snapshot = packet.header;
        item.cells.assign(packet.cells.begin(), packet.cells.begin() + packet.header.cellCount);
        push(std::move(item));
    }
};
struct DeltaHandler final
    : ll::network::PacketHandlerBase<DeltaHandler, bt::smoke::SmokeDelta, ll::network::PacketSide::Client> {
    void handlePacket(NetworkIdentifier const&, NetEventCallback&, ll::network::PacketSide,
                      bt::smoke::SmokeDelta const& packet) const {
        if (!packet.valid()) return;
        Incoming item;
        item.kind = Incoming::Kind::Delta;
        item.delta = packet.header;
        if (packet.header.cellCount)
            item.cells.assign(packet.cells.begin(), packet.cells.begin() + packet.header.cellCount);
        push(std::move(item));
    }
};
struct EventHandler final
    : ll::network::PacketHandlerBase<EventHandler, bt::smoke::SmokeEvent, ll::network::PacketSide::Client> {
    void handlePacket(NetworkIdentifier const&, NetEventCallback&, ll::network::PacketSide,
                      bt::smoke::SmokeEvent const& packet) const {
        if (!packet.valid()) return;
        Incoming item;
        item.kind = Incoming::Kind::Event;
        item.event = packet.header;
        push(std::move(item));
    }
};
struct RemoveHandler final
    : ll::network::PacketHandlerBase<RemoveHandler, bt::smoke::SmokeRemove, ll::network::PacketSide::Client> {
    void handlePacket(NetworkIdentifier const&, NetEventCallback&, ll::network::PacketSide,
                      bt::smoke::SmokeRemove const& packet) const {
        if (!packet.valid()) return;
        Incoming item;
        item.kind = Incoming::Kind::Remove;
        item.remove = packet.header;
        push(std::move(item));
    }
};

char const* effectName(Form form, std::uint8_t tint) {
    static constexpr char const* names[7][4] = {
        {"bedrock_throw:smoke_cloud_white", "bedrock_throw:smoke_cloud_red",
         "bedrock_throw:smoke_cloud_green", "bedrock_throw:smoke_cloud_purple"},
        {"bedrock_throw:smoke_root_white", "bedrock_throw:smoke_root_red",
         "bedrock_throw:smoke_root_green", "bedrock_throw:smoke_root_purple"},
        {"bedrock_throw:smoke_edge_white", "bedrock_throw:smoke_edge_red",
         "bedrock_throw:smoke_edge_green", "bedrock_throw:smoke_edge_purple"},
        {"bedrock_throw:smoke_inner_white", "bedrock_throw:smoke_inner_red",
         "bedrock_throw:smoke_inner_green", "bedrock_throw:smoke_inner_purple"},
        {"bedrock_throw:smoke_wisp_white", "bedrock_throw:smoke_wisp_red",
         "bedrock_throw:smoke_wisp_green", "bedrock_throw:smoke_wisp_purple"},
        {"bedrock_throw:smoke_thin_white", "bedrock_throw:smoke_thin_red",
         "bedrock_throw:smoke_thin_green", "bedrock_throw:smoke_thin_purple"},
        {"bedrock_throw:smoke_vortex_white", "bedrock_throw:smoke_vortex_red",
         "bedrock_throw:smoke_vortex_green", "bedrock_throw:smoke_vortex_purple"},
    };
    return names[std::clamp(int(form), 0, 6)][tint & 3u];
}

void queueResync(std::vector<OutgoingRequest>& requests, std::uint32_t session, std::int32_t dimension,
                 std::uint32_t volumeId, std::uint32_t knownRevision, std::uint16_t flags, std::uint32_t now) {
    if (!session) return;
    if (volumeId) {
        auto it = nextResync.find(volumeId);
        if (it != nextResync.end() && now < it->second) return;
        nextResync[volumeId] = now + 12;
    } else {
        if (now < nextFullResync) return;
        nextFullResync = now + 20;
    }
    requests.push_back({session, dimension, volumeId, knownRevision, flags});
}

void applyInbox(std::uint32_t session, std::int32_t dimension, std::uint32_t now,
                std::vector<OutgoingRequest>& requests, std::size_t& appliedPatchCells, std::size_t& snapshotCells) {
    if (overflowed) {
        overflowed = false;
        inbox.clear();
        nextResync.clear();
        queueResync(requests, session, dimension, 0, 0, bt::smoke::RequestAll, now);
        return;
    }
    while (!inbox.empty()) {
        Incoming packet = std::move(inbox.front());
        inbox.pop_front();
        bt::smoke::ApplyResult result = bt::smoke::ApplyResult::Invalid;
        std::uint32_t volumeId = 0;
        std::uint32_t known = 0;
        switch (packet.kind) {
        case Incoming::Kind::Snapshot:
            volumeId = packet.snapshot.volumeId;
            known = packet.snapshot.revision;
            result = replica.applySnapshot(packet.snapshot, packet.cells);
            break;
        case Incoming::Kind::Delta:
            volumeId = packet.delta.volumeId;
            if (auto* current = replica.find(volumeId)) known = current->revision;
            result = replica.applyDelta(packet.delta, packet.cells);
            break;
        case Incoming::Kind::Event:
            volumeId = packet.event.volumeId;
            if (auto* current = replica.find(volumeId)) known = current->revision;
            result = replica.applyEvent(packet.event);
            break;
        case Incoming::Kind::Remove:
            volumeId = packet.remove.volumeId;
            if (auto* current = replica.find(volumeId)) known = current->revision;
            result = replica.applyRemove(packet.remove);
            break;
        }
        if (result == bt::smoke::ApplyResult::Gap || result == bt::smoke::ApplyResult::Invalid) {
            queueResync(requests, session, dimension, volumeId, known, volumeId ? 0 : bt::smoke::RequestAll, now);
        } else if (result == bt::smoke::ApplyResult::Applied) {
            if (packet.kind == Incoming::Kind::Snapshot) snapshotCells += packet.snapshot.totalCells;
            if (packet.kind == Incoming::Kind::Delta) appliedPatchCells += packet.delta.cellCount;
            if (packet.kind == Incoming::Kind::Remove && !packet.remove.volumeId) nextResync.clear();
            else if (volumeId) nextResync.erase(volumeId);
        }
    }
}

void sendRequest(OutgoingRequest const& request) {
    bt::smoke::SmokeRequest packet;
    packet.header.session = request.session;
    packet.header.requestId = nextRequestId++;
    if (!nextRequestId) nextRequestId = 1;
    packet.header.dimension = request.dimension;
    packet.header.volumeId = request.volumeId;
    packet.header.knownRevision = request.knownRevision;
    packet.header.flags = request.flags;
    if (packet.header.valid()) packet.sendToServer();
}

void refreshTargets(Level& level, Player const& player, std::int32_t dimension) {
    std::vector<Target> found;
    if (auto actors = level.getRuntimeActorList(); !actors.empty()) {
        found.reserve(16);
        for (auto* actor : actors) {
            if (!actor || actor == &player || !actor->mInitialized || !actor->mAdded || actor->mRemoved ||
                !actor->isAlive() || !actor->isPlayer() || std::int32_t(actor->getDimensionId()) != dimension)
                continue;
            auto head = actor->getHeadPos();
            std::string name = actor->getNameTag();
            found.push_back({{head.x, head.y + .35f, head.z}, std::move(name)});
        }
    }
    std::lock_guard lock(guard);
    targets.swap(found);
}

void filterNameTags(ViewRenderObject const& constObj) {
    if (!enabledFlag.load(std::memory_order_relaxed)) return;
    {
        std::lock_guard lock(guard);
        if (!activeSession || !replica.active() || targets.empty()) return;
    }
    auto const& view = constObj.mViewData.get();
    auto cameraGlm = view.mCameraPos.get();
    bt::smoke::Vec3f camera{cameraGlm.x, cameraGlm.y, cameraGlm.z};
    auto& renderObj = const_cast<ViewRenderObject&>(constObj);
    auto& tags = renderObj.mNameTagState.get().mNameTags.get();
    if (tags.empty()) return;
    auto fallbackThreshold = std::clamp(nameThresholdPref.load(std::memory_order_relaxed), .25f, 8.f);

    std::lock_guard lock(guard);
    if (!replica.active() || targets.empty()) return;
    for (auto& tag : tags) {
        auto posGlm = tag.mPos.get();
        bt::smoke::Vec3f tagPos{posGlm.x, posGlm.y, posGlm.z};
        auto const& text = tag.mNameTag.get();
        for (auto const& target : targets) {
            auto direct = target.pos - tagPos;
            auto relative = (target.pos - camera) - tagPos;
            bool located = bt::smoke::dot(direct, direct) <= 2.25f ||
                           bt::smoke::dot(relative, relative) <= 2.25f;
            if (!located) continue;
            if (!text.empty() && !target.name.empty() && text.find(target.name) == std::string::npos) continue;
            bool blocked = false;
            for (auto const& volume : replica.volumes()) {
                if (!volume.active() || volume.dimension != activeDimension || !volume.hideNames) continue;
                float threshold = volume.occlusionMilli >= 250 && volume.occlusionMilli <= 8000
                                      ? float(volume.occlusionMilli) * .001f
                                      : fallbackThreshold;
                std::array<bt::smoke::Volume const*, 1> one{&volume};
                if (bt::smoke::occluded(one, camera, target.pos, threshold)) {
                    blocked = true;
                    break;
                }
            }
            if (!blocked) continue;
            // NameTagRenderObject has no available move assignment in this
            // MCNAPI revision and its LinearAllocator cannot be reconstructed.
            // This collection belongs to the current frame, so suppress the
            // entry in place without moving or allocating render objects.
            tag.mNameTag.get().clear();
            tag.mScale = 0.f;
            tag.mTagColor.get().a = 0.f;
            tag.mTextColor.get().a = 0.f;
            tag.mLineHeight = 0.f;
            break;
        }
    }
}
LL_TYPE_INSTANCE_HOOK(NameTagFilter, ll::memory::HookPriority::High, LevelRenderer,
                      &LevelRenderer::renderLevel, void, ScreenContext& context,
                      FrameRenderObject const& frame) {
    for (auto& view : const_cast<FrameRenderObject&>(frame).mViews.get()) filterNameTags(view);
    origin(context, frame);
}
} // namespace

bool enable() {
    if (!hookInstalled) {
        if (NameTagFilter::hook() != 0) return false;
        hookInstalled = true;
    }
    enabledFlag.store(true, std::memory_order_relaxed);
    return true;
}

void disable() {
    enabledFlag.store(false, std::memory_order_relaxed);
    if (hookInstalled) {
        NameTagFilter::unhook();
        hookInstalled = false;
    }
    clear();
}

void clear() {
    std::lock_guard lock(guard);
    inbox.clear();
    replica.clear();
    targets.clear();
    activeSession = 0;
    activeDimension = -1;
    tickCounter = 0;
    nextFullResync = 0;
    lastSamples = lastEmitted = lastSuppressed = lastLowDensityCells = lastVortex = 0;
    lastDisturbedCells = lastReceivedPatchCells = lastAppliedPatchCells = 0;
    lastTotalPatchCells = totalAppliedCells = 0;
    lastHeld = lastPartial = lastRefilling = lastVortexEmitted = lastSnapshotCells = 0;
    lastMinDensity = 0;
    overflowed = false;
    nextResync.clear();
}

void prefs(int quality, bool particlesOnly) {
    qualityPref.store(std::clamp(quality, 0, 2), std::memory_order_relaxed);
    particlesOnlyPref.store(particlesOnly, std::memory_order_relaxed);
}

void rules(bool hideNames, float nameplateThickness) {
    hideNamesPref.store(hideNames, std::memory_order_relaxed);
    if (!std::isfinite(nameplateThickness)) nameplateThickness = 1.f;
    nameThresholdPref.store(std::clamp(nameplateThickness, .25f, 8.f), std::memory_order_relaxed);
}

void tick(Level& level, Player& player, std::uint32_t session) {
    if (!enabledFlag.load(std::memory_order_relaxed)) return;
    if (!session) {
        clear();
        return;
    }
    if (!clientworld::usable(player, level)) return;
    std::int32_t dimension = std::int32_t(player.getDimensionId());
    auto eye = player.getEyePos();
    bt::smoke::Vec3f eyePos{eye.x, eye.y, eye.z};
    std::vector<Sample> samples;
    std::vector<OutgoingRequest> requests;
    bool active = false;
    std::uint32_t renderTick = 0;
    std::size_t lowDensityCells = 0, disturbedCells = 0, vortexSamples = 0;
    std::size_t receivedPatchCells = 0, appliedPatchCells = 0;
    std::uint64_t totalPatchCells = 0, totalApplied = 0;
    std::size_t held = 0, partial = 0, refilling = 0, snapshotCells = 0;
    std::uint8_t minimum = 0;
    {
        std::lock_guard lock(guard);
        bool fresh = false;
        if (activeSession != session || activeDimension != dimension) {
            replica.reset(session, dimension);
            targets.clear();
            nextResync.clear();
            activeSession = session;
            activeDimension = dimension;
            tickCounter = 0;
            nextFullResync = 0;
            overflowed = false;
            lastTotalPatchCells = totalAppliedCells = 0;
            lastReceivedPatchCells = lastAppliedPatchCells = 0;
            fresh = true;
        }
        auto now = ++tickCounter;
        for (auto const& packet : inbox)
            if (packet.kind == Incoming::Kind::Delta && packet.delta.session == session &&
                packet.delta.dimension == dimension)
                receivedPatchCells += packet.delta.cellCount;
        applyInbox(session, dimension, now, requests, appliedPatchCells, snapshotCells);
        replica.step(1);
        if (replica.takeResync()) queueResync(requests, session, dimension, 0, 0, bt::smoke::RequestAll, now);
        // No-delta static volumes would otherwise be invisible after the
        // first connect. Ask once for the full dimension state even when the
        // early snapshot queue was empty or incomplete.
        if (fresh) queueResync(requests, session, dimension, 0, 0, bt::smoke::RequestAll, now);
        active = replica.active();
        renderTick = now;
        if (active) {
            int quality = qualityPref.load(std::memory_order_relaxed);
            bool particlesOnly = particlesOnlyPref.load(std::memory_order_relaxed);
            SampleOptions options;
            options.quality = quality;
            options.tick = now;
            options.budget = budgetForQuality(quality, particlesOnly);
            options.viewDistance = quality == 0 ? 32.f : quality == 1 ? 42.f : 56.f;
            samples = sample(replica.volumes(), dimension, eyePos, options);
            lastSamples = samples.size();
            minimum = 255;
            for (auto const& volume : replica.volumes()) {
                if (volume.dimension != dimension || !volume.active()) continue;
                for (auto const& cell : volume.cells) {
                    if (cell.deleted()) continue;
                    auto density = bt::smoke::effectiveDensity(volume, cell);
                    minimum = std::min(minimum, density);
                    if (density < 176) ++lowDensityCells;
                    if (cell.holdTicks || cell.regrowRemaining || cell.detached()) ++disturbedCells;
                    if (cell.holdTicks) ++held;
                    else if (cell.regrowRemaining && !cell.detached()) {
                        if (cell.regrowStart) ++partial;
                        else ++refilling;
                    }
                }
            }
            for (auto const& item : samples)
                if (item.form == Form::Vortex) ++vortexSamples;
            lastLowDensityCells = lowDensityCells;
            lastDisturbedCells = disturbedCells;
            lastVortex = vortexSamples;
            lastMinDensity = minimum;
        } else {
            targets.clear();
            lastSamples = lastEmitted = lastSuppressed = lastLowDensityCells = lastVortex = 0;
            lastDisturbedCells = 0;
            lastMinDensity = 0;
            lowDensityCells = disturbedCells = vortexSamples = 0;
        }
        lastHeld = held;
        lastPartial = partial;
        lastRefilling = refilling;
        lastSnapshotCells = snapshotCells;
        lastVortexEmitted = 0;
        totalAppliedCells += appliedPatchCells;
        totalApplied = totalAppliedCells;
        lastReceivedPatchCells = receivedPatchCells;
        lastAppliedPatchCells = appliedPatchCells;
        lastTotalPatchCells += receivedPatchCells;
        totalPatchCells = lastTotalPatchCells;
    }
    for (auto const& request : requests) sendRequest(request);
    if (!active) return;
    auto& world = static_cast<ILevel&>(level);
    std::size_t emitted = 0, suppressed = 0, vortexEmitted = 0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        auto const& item = samples[i];
        float const cameraScale = cameraCoverageScale(eyePos, item.at);
        if (cameraScale <= 0.f) {
            ++suppressed;
            continue;
        }
        Sample emission = item;
        emission.coverage *= cameraScale;
        if (!shouldEmit(emission, renderTick, std::uint32_t(i))) {
            ++suppressed;
            continue;
        }
        std::uint8_t tint = item.tint & 3u;
        world.addParticleEffect(HashedString(effectName(item.form, tint)),
                                Vec3{item.at.x, item.at.y, item.at.z});
        ++emitted;
        if (item.form == Form::Vortex) ++vortexEmitted;
    }
    {
        std::lock_guard lock(guard);
        lastVortexEmitted = vortexEmitted;
        lastEmitted = emitted;
        lastSuppressed = suppressed;
    }
    static bool debugEnabled = [] {
        char* value = nullptr;
        if (_dupenv_s(&value, nullptr, "BT_SMOKE_DEBUG") != 0) return false;
        bool enabled = value && *value && *value != '0';
        std::free(value);
        return enabled;
    }();
    if (debugEnabled && (receivedPatchCells || snapshotCells || renderTick % 10 == 0)) {
        ll::mod::NativeMod::current()->getLogger().info(
            "BT smoke visual tick={} samples={} emitted={} suppressed={} vortex={} lowCells={} disturbed={} "
            "patchesIn={} patchesApplied={} totalPatches={} minDensity={} snapshotsAppliedCells={} "
            "held={} partial={} refilling={} vortexEmitted={} totalApplied={} session={} dim={}",
            renderTick, samples.size(), emitted, suppressed, vortexSamples, lowDensityCells, disturbedCells,
            receivedPatchCells, appliedPatchCells, totalPatchCells, int(minimum), snapshotCells,
            held, partial, refilling, vortexEmitted, totalApplied, session, dimension);
    }
    if (hideNamesPref.load(std::memory_order_relaxed)) refreshTargets(level, player, dimension);
    else {
        std::lock_guard lock(guard);
        targets.clear();
    }
}

Status status() {
    Status result;
    result.enabled = enabledFlag.load(std::memory_order_relaxed);
    result.quality = qualityPref.load(std::memory_order_relaxed);
    result.particlesOnly = particlesOnlyPref.load(std::memory_order_relaxed);
    result.hideNames = hideNamesPref.load(std::memory_order_relaxed);
    result.nameplateThickness = nameThresholdPref.load(std::memory_order_relaxed);
    std::lock_guard lock(guard);
    result.active = replica.active();
    result.session = activeSession;
    result.dimension = activeDimension;
    result.volumes = replica.volumes().size();
    result.cells = 0;
    for (auto const& volume : replica.volumes()) result.cells += volume.cells.size();
    result.samples = lastSamples;
    result.emittedSamples = lastEmitted;
    result.suppressedSamples = lastSuppressed;
    result.lowDensityCells = lastLowDensityCells;
    result.disturbedCells = lastDisturbedCells;
    result.vortexSamples = lastVortex;
    result.receivedPatchCells = lastReceivedPatchCells;
    result.appliedPatchCells = lastAppliedPatchCells;
    result.totalPatchCells = lastTotalPatchCells;
    result.totalAppliedPatchCells = totalAppliedCells;
    result.appliedSnapshotCells = lastSnapshotCells;
    result.heldCells = lastHeld;
    result.partialCells = lastPartial;
    result.refillingCells = lastRefilling;
    result.emittedVortexSamples = lastVortexEmitted;
    result.minEffectiveDensity = lastMinDensity;
    return result;
}
} // namespace bt::smokeview
