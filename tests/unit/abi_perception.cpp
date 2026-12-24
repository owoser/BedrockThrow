// SPDX-License-Identifier: MIT
#include "../../sdk/include/bedrock_throw_client_api.h"
#include "../../sdk/include/bedrock_throw_server_api.h"
#include "../../src-common/state/Perception.h"
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <type_traits>

struct Vec3 {
    float x = 0.f, y = 0.f, z = 0.f;
};
struct ActorUniqueID {
    std::int64_t rawID = 0;
    bool operator==(ActorUniqueID const&) const = default;
    static ActorUniqueID const& INVALID_ID() {
        static ActorUniqueID value{-1};
        return value;
    }
};
struct Tick {
    std::uint64_t tickID = 0;
};
struct Level {
    Tick tick{};
    Tick const& getCurrentTick() const { return tick; }
};

namespace ll::service {
inline Level* mockLevel = nullptr;
inline Level* getLevel() { return mockLevel; }
} // namespace ll::service

namespace bt::perception {
struct Observation {
    std::uint64_t observer = 0;
    std::uint64_t target = 0;
    std::int32_t dimension = 0;
    std::uint64_t updatedAt = 0;
    float thickness = 0.f;
    float effectiveThickness = 0.f;
    float blind = 0.f;
    float deaf = 0.f;
    float concuss = 0.f;
    float effectiveBlind = 0.f;
    float effectiveDeaf = 0.f;
    float lastKnown[3]{};
    bool sightAllowed = false;
    bool hearingAllowed = true;
    bool contactAllowed = false;
    bool targetVisible = false;
    bool lastKnownValid = false;
    bool wardenOverload = false;
    std::uint64_t lastSeenAt = 0;
    std::uint32_t flags = 0;
};
struct LineObservation {
    float thickness = 0.f;
    bool occluded = false;
};
} // namespace bt::perception

namespace bt::flash {
struct ChannelSample {
    float intensity = 0.f;
    std::uint32_t holdRemaining = 0;
    std::uint32_t recoverRemaining = 0;
};
struct Sample {
    std::array<ChannelSample, 3> channels{};
};
struct Status {
    ActorUniqueID actor{};
    int dimension = 0;
    std::uint32_t revision = 0;
    Sample sample{};
};
} // namespace bt::flash

namespace test_state {
inline bool perceptionEnabled = true;
inline std::uint64_t perceptionNow = 4242;
inline int lineCalls = 0;
inline std::uint64_t lastQueryObserver = 0;
inline std::uint64_t lastQueryTarget = 0;
inline std::uint64_t lastSnapshotObserver = 0;
inline bool lineResult = true;
inline bool flashFound = false;
inline bool perceptionFound = false;
inline bool snapshotFound = false;
inline int lastDimension = -1;
inline float lastLineThickness = 0.f;
inline bool lastLineOccluded = false;
inline float lastMinThickness = 0.f;
inline std::uint64_t lastFlashNow = 0;
inline std::int64_t lastFlashTarget = 0;
inline std::uint64_t lastPerceptionNow = 0;
inline bt::perception::Observation perceptionObservation{};
inline bt::perception::Observation snapshotObservation{};
inline bt::flash::Status flashStatus{};
} // namespace test_state

namespace bt::perception {
inline bool enabled() { return test_state::perceptionEnabled; }
inline std::uint64_t now() { return test_state::perceptionNow; }
inline bool queryLine(int dimension, Vec3 const&, Vec3 const&, float minThickness, LineObservation& out) {
    ++test_state::lineCalls;
    test_state::lastDimension = dimension;
    test_state::lastMinThickness = minThickness;
    out.thickness = test_state::lastLineThickness;
    out.occluded = test_state::lastLineOccluded;
    return test_state::lineResult;
}
inline bool query(std::uint64_t observer, std::uint64_t target, Observation& out, std::uint64_t now) {
    test_state::lastQueryObserver = observer;
    test_state::lastQueryTarget = target;
    test_state::lastPerceptionNow = now;
    if (!test_state::perceptionFound) return false;
    out = test_state::perceptionObservation;
    return true;
}
inline bool snapshot(std::uint64_t observer, Observation& out) {
    test_state::lastSnapshotObserver = observer;
    if (!test_state::snapshotFound) return false;
    out = test_state::snapshotObservation;
    return true;
}
} // namespace bt::perception

namespace bt::flash {
inline bool query(ActorUniqueID target, Status& out, std::uint64_t now) {
    test_state::lastFlashTarget = target.rawID;
    test_state::lastFlashNow = now;
    if (!test_state::flashFound) return false;
    out = test_state::flashStatus;
    return true;
}
} // namespace bt::flash

#define BT_PERCEPTION_API_UNIT_TEST
#include "../../src-runtime/PerceptionApi.cpp"

#include "../../sdk/examples/perception.cpp"

static const std::uint64_t invalidActorId =
    static_cast<std::uint64_t>(ActorUniqueID::INVALID_ID().rawID);
static constexpr std::uint64_t negativeObserver = static_cast<std::uint64_t>(std::int64_t{-1234567});
static constexpr std::uint64_t negativeTarget = static_cast<std::uint64_t>(std::int64_t{-7654321});
static constexpr std::int64_t negativeFlashId = -24681357;

template <class T>
void initHeader(T& value) {
    value.struct_size = sizeof(value);
    value.api_version = BT_SERVER_API_VERSION;
}

int main() {
    static_assert(std::is_same_v<GetBedrockThrowClientApiFn, const BtClientApi* (BT_CALL*)(void)>);
    static_assert(std::is_same_v<GetBedrockThrowServerApiFn, const BtServerApi* (BT_CALL*)(void)>);
    static_assert(sizeof(BtSmokeLineRequest) == 40);
    static_assert(sizeof(BtSmokeLineResult) == 16);
    static_assert(sizeof(BtFlashRequest) == 24);
    static_assert(sizeof(BtFlashChannel) == 12);
    static_assert(sizeof(BtFlashResult) == 52);
    static_assert(sizeof(BtPerceptionRequest) == 32);
    static_assert(sizeof(BtPerceptionSnapshotRequest) == 16);
    static_assert(sizeof(BtPerceptionResult) == 80);
    static_assert(offsetof(BtPerceptionResult, reserved) == 78);

    const BtServerApi* api = GetBedrockThrowServerApi();
    assert(api && api->struct_size == sizeof(BtServerApi) && api->api_version == BT_SERVER_API_VERSION);
    assert(api->query_smoke_line && api->query_flash && api->query_perception && api->query_perception_snapshot);

    BtSmokeLineRequest line{};
    initHeader(line);
    line.dimension = 0;
    line.from[0] = 1.f;
    line.to[0] = 2.f;
    BtSmokeLineResult lineResult{};
    initHeader(lineResult);
    assert(api->query_smoke_line(nullptr, &lineResult) == BT_INVALID);
    assert(api->query_smoke_line(&line, nullptr) == BT_INVALID);
    auto badLine = line;
    badLine.api_version = BT_SERVER_API_VERSION + 1;
    assert(api->query_smoke_line(&badLine, &lineResult) == BT_INVALID);
    badLine = line;
    badLine.struct_size = sizeof(badLine) - 1;
    assert(api->query_smoke_line(&badLine, &lineResult) == BT_INVALID);

    // Invalid dimensions, coordinates, degenerate segments and thresholds never reach the world.
    ll::service::mockLevel = nullptr;
    assert(api->query_smoke_line(&line, &lineResult) == BT_UNAVAILABLE);
    Level level{};
    level.tick.tickID = 9999; // deliberately different from the authoritative perception tick
    test_state::perceptionNow = 4242;
    ll::service::mockLevel = &level;
    test_state::lineResult = true;
    test_state::lastLineThickness = 1.75f;
    test_state::lastLineOccluded = true;
    auto invalid = line;
    invalid.dimension = -1;
    assert(api->query_smoke_line(&invalid, &lineResult) == BT_INVALID);
    invalid = line;
    invalid.from[0] = std::numeric_limits<float>::quiet_NaN();
    assert(api->query_smoke_line(&invalid, &lineResult) == BT_INVALID);
    invalid = line;
    invalid.to[1] = std::numeric_limits<float>::infinity();
    assert(api->query_smoke_line(&invalid, &lineResult) == BT_INVALID);
    invalid = line;
    invalid.from[0] = bt::smoke::MaxWorldHorizontal + 1024.f;
    assert(api->query_smoke_line(&invalid, &lineResult) == BT_INVALID);
    invalid = line;
    invalid.to[1] = -bt::smoke::MaxWorldVertical - 1.f;
    assert(api->query_smoke_line(&invalid, &lineResult) == BT_INVALID);
    invalid = line;
    invalid.to[0] = invalid.from[0];
    invalid.to[1] = invalid.from[1];
    invalid.to[2] = invalid.from[2];
    assert(api->query_smoke_line(&invalid, &lineResult) == BT_INVALID);
    invalid = line;
    invalid.min_thickness = -0.1f;
    assert(api->query_smoke_line(&invalid, &lineResult) == BT_INVALID);
    invalid = line;
    invalid.min_thickness = std::numeric_limits<float>::quiet_NaN();
    assert(api->query_smoke_line(&invalid, &lineResult) == BT_INVALID);

    line.min_thickness = 0.f;
    assert(api->query_smoke_line(&line, &lineResult) == BT_OK);
    assert(test_state::lastDimension == 0 && test_state::lastMinThickness == 1.f);
    assert(lineResult.thickness == 1.75f && lineResult.occluded == 1);
    assert(lineResult.reserved[0] == 0 && lineResult.reserved[1] == 0 && lineResult.reserved[2] == 0);

    auto belowThreshold = line;
    belowThreshold.from[0] = 0.f;
    belowThreshold.to[0] = 0.00009f;
    belowThreshold.to[1] = 0.f;
    belowThreshold.to[2] = 0.f;
    int callsBeforeThreshold = test_state::lineCalls;
    assert(api->query_smoke_line(&belowThreshold, &lineResult) == BT_INVALID);
    assert(test_state::lineCalls == callsBeforeThreshold);
    auto aboveThreshold = belowThreshold;
    aboveThreshold.to[0] = 0.0002f;
    assert(api->query_smoke_line(&aboveThreshold, &lineResult) == BT_OK);
    assert(test_state::lineCalls == callsBeforeThreshold + 1);

    // Smoke line queries do not depend on the perception module switch.
    test_state::perceptionEnabled = false;
    assert(api->query_smoke_line(&line, &lineResult) == BT_OK);
    test_state::perceptionEnabled = true;

    line.min_thickness = 2.5f;
    auto extendedLine = line;
    extendedLine.struct_size = sizeof(extendedLine) + 8;
    assert(api->query_smoke_line(&extendedLine, &lineResult) == BT_OK);
    assert(test_state::lastMinThickness == 2.5f);

    BtFlashRequest flash{};
    initHeader(flash);
    flash.target = 77;
    BtFlashResult flashResult{};
    initHeader(flashResult);
    assert(api->query_flash(nullptr, &flashResult) == BT_INVALID);
    assert(api->query_flash(&flash, nullptr) == BT_INVALID);
    auto badFlash = flash;
    badFlash.target = 0;
    assert(api->query_flash(&badFlash, &flashResult) == BT_INVALID);
    badFlash.target = invalidActorId;
    assert(api->query_flash(&badFlash, &flashResult) == BT_INVALID);
    badFlash.target = 0;
    assert(api->query_flash(&badFlash, &flashResult) == BT_INVALID);
    test_state::flashFound = false;
    assert(api->query_flash(&flash, &flashResult) == BT_NOT_FOUND);
    test_state::flashFound = true;
    test_state::perceptionEnabled = false;
    assert(api->query_flash(&flash, &flashResult) == BT_OK);
    test_state::perceptionEnabled = true;
    test_state::flashStatus.dimension = 2;
    test_state::flashStatus.revision = 9;
    test_state::flashStatus.sample.channels[0] = {.8f, 11, 12};
    test_state::flashStatus.sample.channels[1] = {.6f, 13, 14};
    test_state::flashStatus.sample.channels[2] = {.4f, 15, 16};
    flash.now = 0;
    assert(api->query_flash(&flash, &flashResult) == BT_OK);
    assert(test_state::lastFlashTarget == 77 && test_state::lastFlashNow == test_state::perceptionNow);
    assert(flashResult.dimension == 2 && flashResult.revision == 9);
    assert(flashResult.channels[0].intensity == .8f && flashResult.channels[0].hold_remaining == 11);
    assert(flashResult.channels[2].recover_remaining == 16);
    flash.target = static_cast<std::uint64_t>(negativeFlashId);
    flash.now = 0;
    assert(api->query_flash(&flash, &flashResult) == BT_OK);
    assert(test_state::lastFlashTarget == negativeFlashId && test_state::lastFlashNow == test_state::perceptionNow);
    flash.now = 99;
    test_state::flashStatus.sample.channels[0].intensity = std::numeric_limits<float>::quiet_NaN();
    assert(api->query_flash(&flash, &flashResult) == BT_UNAVAILABLE);

    BtPerceptionRequest perception{};
    initHeader(perception);
    perception.observer = 10;
    perception.target = 20;
    BtPerceptionResult perceptionResult{};
    initHeader(perceptionResult);
    assert(api->query_perception(nullptr, &perceptionResult) == BT_INVALID);
    assert(api->query_perception(&perception, nullptr) == BT_INVALID);
    auto badPerception = perception;
    badPerception.observer = 0;
    assert(api->query_perception(&badPerception, &perceptionResult) == BT_INVALID);
    badPerception = perception;
    badPerception.target = badPerception.observer;
    assert(api->query_perception(&badPerception, &perceptionResult) == BT_INVALID);
    badPerception = perception;
    badPerception.target = invalidActorId;
    assert(api->query_perception(&badPerception, &perceptionResult) == BT_INVALID);
    ll::service::mockLevel = nullptr;
    assert(api->query_perception(&perception, &perceptionResult) == BT_UNAVAILABLE);
    ll::service::mockLevel = &level;
    test_state::perceptionEnabled = false;
    assert(api->query_perception(&perception, &perceptionResult) == BT_UNAVAILABLE);
    test_state::perceptionEnabled = true;
    test_state::perceptionFound = false;
    assert(api->query_perception(&perception, &perceptionResult) == BT_NOT_FOUND);
    test_state::perceptionFound = true;
    auto& observation = test_state::perceptionObservation;
    observation = {};
    observation.dimension = 1;
    observation.flags = 0x15;
    observation.updatedAt = 500;
    observation.lastSeenAt = 450;
    observation.lastKnown[0] = 1.f;
    observation.lastKnown[1] = 2.f;
    observation.lastKnown[2] = 3.f;
    observation.thickness = 1.25f;
    observation.effectiveThickness = 2.5f;
    observation.blind = .25f;
    observation.deaf = .5f;
    observation.concuss = .75f;
    observation.effectiveBlind = .3f;
    observation.effectiveDeaf = .4f;
    observation.sightAllowed = true;
    observation.hearingAllowed = true;
    observation.contactAllowed = false;
    observation.targetVisible = true;
    observation.lastKnownValid = true;
    observation.wardenOverload = false;
    perception.observer = negativeObserver;
    perception.target = negativeTarget;
    perception.now = 0;
    assert(api->query_perception(&perception, &perceptionResult) == BT_OK);
    assert(test_state::lastPerceptionNow == test_state::perceptionNow);
    assert(test_state::lastQueryObserver == negativeObserver && test_state::lastQueryTarget == negativeTarget);
    assert(perceptionResult.dimension == 1 && perceptionResult.flags == 0x15);
    assert(perceptionResult.last_known.x == 1.f && perceptionResult.last_known.z == 3.f);
    assert(perceptionResult.sight_allowed == 1 && perceptionResult.target_visible == 1);
    assert(perceptionResult.reserved[0] == 0 && perceptionResult.reserved[1] == 0);
    perception.now = 123;
    assert(api->query_perception(&perception, &perceptionResult) == BT_OK);
    assert(test_state::lastPerceptionNow == 123);

    BtPerceptionSnapshotRequest snapshot{};
    initHeader(snapshot);
    snapshot.observer = 10;
    BtPerceptionResult snapshotResult{};
    initHeader(snapshotResult);
    assert(api->query_perception_snapshot(nullptr, &snapshotResult) == BT_INVALID);
    assert(api->query_perception_snapshot(&snapshot, nullptr) == BT_INVALID);
    auto badSnapshot = snapshot;
    badSnapshot.observer = invalidActorId;
    assert(api->query_perception_snapshot(&badSnapshot, &snapshotResult) == BT_INVALID);
    ll::service::mockLevel = nullptr;
    assert(api->query_perception_snapshot(&snapshot, &snapshotResult) == BT_UNAVAILABLE);
    ll::service::mockLevel = &level;
    test_state::perceptionEnabled = false;
    assert(api->query_perception_snapshot(&snapshot, &snapshotResult) == BT_UNAVAILABLE);
    test_state::perceptionEnabled = true;
    test_state::snapshotFound = false;
    assert(api->query_perception_snapshot(&snapshot, &snapshotResult) == BT_NOT_FOUND);
    test_state::snapshotFound = true;
    observation.lastKnown[0] = std::numeric_limits<float>::quiet_NaN();
    test_state::snapshotObservation = observation;
    snapshot.observer = negativeObserver;
    assert(api->query_perception_snapshot(&snapshot, &snapshotResult) == BT_OK);
    assert(test_state::lastSnapshotObserver == negativeObserver);
    assert(snapshotResult.last_known.x == 0.f);

    BtPerceptionResult result{};
    result.struct_size = sizeof(result);
    result.api_version = BT_SERVER_API_VERSION;
    assert(btCppServerApi() == nullptr);
    assert(btCppQueryPerception(nullptr, 1, 2, result) == BT_UNAVAILABLE);
    std::puts("PASS: ABI headers, nulls, bounds, state, default clock and real PerceptionApi behavior");
}
