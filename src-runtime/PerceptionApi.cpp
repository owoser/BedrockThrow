// SPDX-License-Identifier: GPL-3.0-only
#include "../sdk/include/bedrock_throw_server_api.h"
#include "state/Smoke.h"
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

#ifndef BT_PERCEPTION_API_UNIT_TEST
#include "Perception.h"
#include "Flash.h"
#include "ll/api/service/Bedrock.h"
#include "mc/deps/core/math/Vec3.h"
#include "mc/legacy/ActorUniqueID.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/Tick.h"
#endif

static_assert(unsigned(BT_PERCEPTION_SMOKE_OCCLUDED) == unsigned(bt::perception::SmokeOccluded));
static_assert(unsigned(BT_PERCEPTION_VISUAL_BLINDED) == unsigned(bt::perception::VisualBlinded));
static_assert(unsigned(BT_PERCEPTION_HEARING_DEAF) == unsigned(bt::perception::HearingDeaf));
static_assert(unsigned(BT_PERCEPTION_CONTACT_SENSE) == unsigned(bt::perception::ContactSense));
static_assert(unsigned(BT_PERCEPTION_RECOVERY_DELAY) == unsigned(bt::perception::RecoveryDelay));
static_assert(unsigned(BT_PERCEPTION_LAST_KNOWN) == unsigned(bt::perception::LastKnown));
static_assert(unsigned(BT_PERCEPTION_WARDEN_OVERLOAD) == unsigned(bt::perception::WardenOverload));
static_assert(unsigned(BT_PERCEPTION_CONTROL_BLOCKED) == unsigned(bt::perception::ControlBlocked));
static_assert(unsigned(BT_PERCEPTION_NAME_TAG_HIDDEN) == unsigned(bt::perception::NameTagHidden));

namespace {
constexpr float minSegmentSquared = 1.e-8f;

template <class T>
bool validHeader(T const* value) {
    return value && value->api_version == BT_SERVER_API_VERSION && value->struct_size >= sizeof(T);
}

bool validActorId(std::uint64_t id) {
    if (id == 0) return false;
    return !(ActorUniqueID{static_cast<std::int64_t>(id)} == ActorUniqueID::INVALID_ID());
}
bool finite3(float const value[3]) {
    return std::isfinite(value[0]) && std::isfinite(value[1]) && std::isfinite(value[2]);
}
bool withinWorld(float const value[3]) {
    return std::abs(value[0]) <= bt::smoke::MaxWorldHorizontal && std::abs(value[2]) <= bt::smoke::MaxWorldHorizontal &&
           std::abs(value[1]) <= bt::smoke::MaxWorldVertical;
}
bool validSegment(float const from[3], float const to[3]) {
    if (!finite3(from) || !finite3(to) || !withinWorld(from) || !withinWorld(to)) return false;
    float dx = to[0] - from[0];
    float dy = to[1] - from[1];
    float dz = to[2] - from[2];
    float squared = dx * dx + dy * dy + dz * dz;
    return std::isfinite(squared) && squared >= minSegmentSquared;
}
float finiteOrZero(float value) { return std::isfinite(value) ? value : 0.f; }
void fillPerception(bt::perception::Observation const& in, BtPerceptionResult& out) {
    out.dimension = in.dimension;
    out.flags = in.flags;
    out.updated_at = in.updatedAt;
    out.last_seen_at = in.lastSeenAt;
    out.last_known.x = finiteOrZero(in.lastKnown[0]);
    out.last_known.y = finiteOrZero(in.lastKnown[1]);
    out.last_known.z = finiteOrZero(in.lastKnown[2]);
    out.thickness = finiteOrZero(in.thickness);
    out.effective_thickness = finiteOrZero(in.effectiveThickness);
    out.blind = finiteOrZero(in.blind);
    out.deaf = finiteOrZero(in.deaf);
    out.concuss = finiteOrZero(in.concuss);
    out.effective_blind = finiteOrZero(in.effectiveBlind);
    out.effective_deaf = finiteOrZero(in.effectiveDeaf);
    out.sight_allowed = in.sightAllowed ? 1 : 0;
    out.hearing_allowed = in.hearingAllowed ? 1 : 0;
    out.contact_allowed = in.contactAllowed ? 1 : 0;
    out.target_visible = in.targetVisible ? 1 : 0;
    out.last_known_valid = in.lastKnownValid ? 1 : 0;
    out.warden_overload = in.wardenOverload ? 1 : 0;
    out.reserved[0] = out.reserved[1] = 0;
}

int32_t BT_CALL querySmokeLine(BtSmokeLineRequest const* request, BtSmokeLineResult* result) {
    if (!validHeader(request) || !validHeader(result) || request->dimension < 0 || !validSegment(request->from, request->to) ||
        !std::isfinite(request->min_thickness) || request->min_thickness < 0.f)
        return BT_INVALID;
    auto level = ll::service::getLevel();
    if (!level) return BT_UNAVAILABLE;
    Vec3 from{request->from[0], request->from[1], request->from[2]};
    Vec3 to{request->to[0], request->to[1], request->to[2]};
    bt::perception::LineObservation observation{};
    float threshold = request->min_thickness > 0.f ? request->min_thickness : 1.f;
    if (!bt::perception::queryLine(request->dimension, from, to, threshold, observation)) return BT_UNAVAILABLE;
    if (!std::isfinite(observation.thickness) || observation.thickness < 0.f) return BT_UNAVAILABLE;
    result->thickness = observation.thickness;
    result->occluded = observation.occluded ? 1 : 0;
    result->reserved[0] = result->reserved[1] = result->reserved[2] = 0;
    return BT_OK;
}

int32_t BT_CALL queryFlash(BtFlashRequest const* request, BtFlashResult* result) {
    if (!validHeader(request) || !validHeader(result) || !validActorId(request->target)) return BT_INVALID;
    auto level = ll::service::getLevel();
    if (!level) return BT_UNAVAILABLE;
    auto now = request->now ? request->now : bt::perception::now();
    bt::flash::Status status{};
    if (!bt::flash::query(ActorUniqueID{static_cast<std::int64_t>(request->target)}, status, now)) return BT_NOT_FOUND;
    for (unsigned i = 0; i < 3; ++i) {
        if (!std::isfinite(status.sample.channels[i].intensity)) return BT_UNAVAILABLE;
    }
    result->dimension = status.dimension;
    result->revision = status.revision;
    for (unsigned i = 0; i < 3; ++i) {
        auto const& channel = status.sample.channels[i];
        result->channels[i].intensity = channel.intensity;
        result->channels[i].hold_remaining = channel.holdRemaining;
        result->channels[i].recover_remaining = channel.recoverRemaining;
    }
    return BT_OK;
}

int32_t BT_CALL queryPerception(BtPerceptionRequest const* request, BtPerceptionResult* result) {
    if (!validHeader(request) || !validHeader(result) || !validActorId(request->observer) ||
        !validActorId(request->target) || request->observer == request->target)
        return BT_INVALID;
    auto level = ll::service::getLevel();
    if (!level || !bt::perception::enabled()) return BT_UNAVAILABLE;
    auto now = request->now ? request->now : bt::perception::now();
    bt::perception::Observation observation{};
    if (!bt::perception::query(request->observer, request->target, observation, now)) return BT_NOT_FOUND;
    fillPerception(observation, *result);
    return BT_OK;
}

int32_t BT_CALL queryPerceptionSnapshot(BtPerceptionSnapshotRequest const* request, BtPerceptionResult* result) {
    if (!validHeader(request) || !validHeader(result) || !validActorId(request->observer)) return BT_INVALID;
    if (!ll::service::getLevel() || !bt::perception::enabled()) return BT_UNAVAILABLE;
    bt::perception::Observation observation{};
    if (!bt::perception::snapshot(request->observer, observation)) return BT_NOT_FOUND;
    fillPerception(observation, *result);
    return BT_OK;
}

constexpr BtServerApi api{sizeof(BtServerApi), BT_SERVER_API_VERSION, querySmokeLine, queryFlash, queryPerception,
                          queryPerceptionSnapshot};
} // namespace

extern "C" __declspec(dllexport) BtServerApi const* BT_CALL GetBedrockThrowServerApi() { return &api; }
