// SPDX-License-Identifier: GPL-3.0-only
#include "Perception.h"
#include "Flash.h"
#include "../sdk/include/bedrock_throw_server_api.h"
#include "ll/api/service/Bedrock.h"
#include "mc/deps/core/math/Vec3.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/Tick.h"
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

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
template <class T>
bool validHeader(T const* value) {
    return value && value->api_version == BT_SERVER_API_VERSION && value->struct_size >= sizeof(T);
}
bool finite3(float const value[3]) {
    return value && std::isfinite(value[0]) && std::isfinite(value[1]) && std::isfinite(value[2]);
}
std::uint64_t effectiveNow(std::uint64_t requested) {
    if (requested) return requested;
    if (auto level = ll::service::getLevel()) return level->getCurrentTick().tickID;
    return 0;
}
void fillPerception(bt::perception::Observation const& in, BtPerceptionResult& out) {
    out.dimension = in.dimension;
    out.flags = in.flags;
    out.updated_at = in.updatedAt;
    out.last_seen_at = in.lastSeenAt;
    out.last_known.x = in.lastKnown[0];
    out.last_known.y = in.lastKnown[1];
    out.last_known.z = in.lastKnown[2];
    out.thickness = in.thickness;
    out.effective_thickness = in.effectiveThickness;
    out.blind = in.blind;
    out.deaf = in.deaf;
    out.concuss = in.concuss;
    out.effective_blind = in.effectiveBlind;
    out.effective_deaf = in.effectiveDeaf;
    out.sight_allowed = in.sightAllowed ? 1 : 0;
    out.hearing_allowed = in.hearingAllowed ? 1 : 0;
    out.contact_allowed = in.contactAllowed ? 1 : 0;
    out.target_visible = in.targetVisible ? 1 : 0;
    out.last_known_valid = in.lastKnownValid ? 1 : 0;
    out.warden_overload = in.wardenOverload ? 1 : 0;
    out.reserved[0] = out.reserved[1] = 0;
}
int32_t BT_CALL querySmokeLine(BtSmokeLineRequest const* request, BtSmokeLineResult* result) {
    if (!validHeader(request) || !validHeader(result) || !finite3(request->from) || !finite3(request->to) ||
        !std::isfinite(request->min_thickness) || request->min_thickness < 0.f)
        return BT_INVALID;
    Vec3 from{request->from[0], request->from[1], request->from[2]};
    Vec3 to{request->to[0], request->to[1], request->to[2]};
    bt::perception::LineObservation observation{};
    float threshold = request->min_thickness > 0.f ? request->min_thickness : 1.f;
    if (!bt::perception::queryLine(request->dimension, from, to, threshold, observation)) return BT_UNAVAILABLE;
    result->thickness = observation.thickness;
    result->occluded = observation.occluded ? 1 : 0;
    result->reserved[0] = result->reserved[1] = result->reserved[2] = 0;
    return BT_OK;
}
int32_t BT_CALL queryFlash(BtFlashRequest const* request, BtFlashResult* result) {
    if (!validHeader(request) || !validHeader(result) || request->target == 0) return BT_INVALID;
    auto now = effectiveNow(request->now);
    bt::flash::Status status{};
    if (!bt::flash::query(ActorUniqueID{static_cast<std::int64_t>(request->target)}, status, now))
        return BT_NOT_FOUND;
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
    if (!validHeader(request) || !validHeader(result) || request->observer == 0 || request->target == 0 ||
        request->observer == request->target)
        return BT_INVALID;
    if (!ll::service::getLevel()) return BT_UNAVAILABLE;
    bt::perception::Observation observation{};
    auto now = effectiveNow(request->now);
    if (!bt::perception::query(request->observer, request->target, observation, now)) return BT_NOT_FOUND;
    fillPerception(observation, *result);
    return BT_OK;
}
int32_t BT_CALL queryPerceptionSnapshot(BtPerceptionSnapshotRequest const* request, BtPerceptionResult* result) {
    if (!validHeader(request) || !validHeader(result) || request->observer == 0) return BT_INVALID;
    bt::perception::Observation observation{};
    if (!bt::perception::snapshot(request->observer, observation)) return BT_NOT_FOUND;
    fillPerception(observation, *result);
    return BT_OK;
}
constexpr BtServerApi api{sizeof(BtServerApi), BT_SERVER_API_VERSION, querySmokeLine, queryFlash, queryPerception,
                          queryPerceptionSnapshot};
} // namespace

extern "C" __declspec(dllexport) BtServerApi const* BT_CALL GetBedrockThrowServerApi() { return &api; }