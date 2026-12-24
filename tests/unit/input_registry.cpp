// SPDX-License-Identifier: GPL-3.0-only
#define BT_UNIT_TEST
#include "ClientLifecycle.h"
#include "pack/Registry.h"
#include "pack/Host.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <filesystem>

namespace bt::host {
bool prepare() { return false; }
std::filesystem::path compiled() { return {}; }
} // namespace bt::host

#include "pack/Registry.cpp"

namespace {
using bt::clientlifecycle::CatalogSync;
using bt::clientlifecycle::Greeting;
using bt::clientlifecycle::PacketStatus;
using bt::clientlifecycle::SerializedState;
using LockedLifecycle = SerializedState<std::uint32_t>;
constexpr std::uint32_t SourceA = 11, SourceB = 22;
constexpr std::uint32_t SessionA = 101, SessionB = 202;

struct Sink {
    bt::Rules rules;
    bool creative = false;
    std::uint32_t viewSession = 0;
    CatalogSync sync;
};

struct Outcome {
    bool accepted = false;
    bool published = false;
    PacketStatus status = PacketStatus::NoCandidate;
    bt::pack::ReceiveStatus packStatus = bt::pack::ReceiveStatus::Invalid;
};

bt::Settings::Data snapshot(std::uint32_t session, std::uint32_t revision, float enabled, float radius,
                            std::uint32_t permissions = 0) {
    bt::pack::Catalog catalog;
    bt::pack::Info info;
    info.id = "test";
    info.name = "Test Pack";
    info.version = "1.0.0";
    info.description = "cross-layer fixture";
    info.authors = {"Tester"};
    catalog.packs.push_back(info);

    bt::pack::Item item;
    item.id = "test:probe_smoke";
    item.flight = "test:probe_flight";
    item.name = "Probe Smoke";
    item.pack = "test";
    item.trigger = "timer";
    item.smokeParticle = "test:probe_smoke";
    item.kind = bt::Smoke;
    item.rules[bt::rule::smokeRadius] = radius;
    item.defaults[bt::rule::smokeRadius] = radius;
    item.fields.push_back({"smokeRadius", "radius", "slider", 1.f, 12.f, 0.5f});
    item.sounds.emplace("equip", "test.probe.equip");
    item.physics = nlohmann::json{{"gravity", 0.05}};
    item.effects = nlohmann::json{{"smoke", nlohmann::json{{"radius", radius}}}};
    catalog.items.push_back(item);

    bt::Settings::Data data;
    data.session = session;
    data.revision = revision;
    data.registryRevision = revision;
    data.permissions = permissions;
    data.rules = bt::Rules{};
    data.rules[bt::rule::enabled] = enabled;
    data.rules[bt::rule::smokeRadius] = radius;
    std::string error;
    assert(bt::pack::encode(catalog, data.catalog, &error));
    return data;
}

bt::Settings::Data emptySnapshot(std::uint32_t session, std::uint32_t revision, std::uint32_t permissions = 0) {
    bt::pack::Catalog catalog;
    bt::Settings::Data data;
    data.session = session;
    data.revision = revision;
    data.registryRevision = revision;
    data.permissions = permissions;
    data.rules = bt::Rules{};
    data.rules[bt::rule::enabled] = 1;
    std::string error;
    assert(bt::pack::encode(catalog, data.catalog, &error));
    return data;
}

Outcome apply(LockedLifecycle& lifecycle, Sink& sink, bt::Settings::Data const& data, std::uint32_t source) {
    Outcome outcome;
    outcome.accepted = lifecycle.applyPacket(
        data.session, source,
        [&] {
            outcome.packStatus = bt::pack::receive(data);
            if (outcome.packStatus != bt::pack::ReceiveStatus::Published) return;
            outcome.published = true;
            sink.rules = data.rules;
            sink.creative = (data.permissions & bt::Creative) != 0;
            sink.viewSession = data.session;
            sink.sync.accepted(data.session, true);
        },
        &outcome.status, true);
    return outcome;
}

void resetView() {
    bt::pack::clearView();
}

void testPendingSettingsNeverWriteGlobalView() {
    resetView();
    LockedLifecycle lifecycle;
    Sink sink;
    lifecycle.beginJoin(1, false, [] {});
    auto beforeConfirm = apply(lifecycle, sink, snapshot(SessionA, 10, 0, 7), SourceA);
    assert(!beforeConfirm.accepted && beforeConfirm.status == PacketStatus::NoCandidate);
    assert(!beforeConfirm.published && bt::pack::view()->items.empty());

    assert(lifecycle.confirm(1, SessionA, SourceA).greeting == Greeting::Staged);
    auto wrongSource = apply(lifecycle, sink, snapshot(SessionA, 10, 0, 7), SourceB);
    assert(!wrongSource.accepted && wrongSource.status == PacketStatus::WrongSource);
    assert(!wrongSource.published);

    // Settings arriving before joinLevel is verified but never committed globally.
    auto early = apply(lifecycle, sink, snapshot(SessionA, 10, 0, 7), SourceA);
    assert(!early.accepted && early.status == PacketStatus::AcceptedPending);
    assert(!early.published && bt::pack::view()->items.empty());

    assert(lifecycle.joinLevel(false, [] {}).session == SessionA);
    // A rejected pre-join snapshot leaves the view empty, so activation must
    // schedule a bounded Refresh and only mark synced after publication.
    sink.sync.reset();
    assert(!sink.sync.due(SessionA, 1000));
    assert(sink.sync.due(SessionA, 1500));
    auto active = apply(lifecycle, sink, snapshot(SessionA, 10, 0, 7), SourceA);
    assert(active.accepted && active.published && active.status == PacketStatus::AcceptedActive);
    assert(active.packStatus == bt::pack::ReceiveStatus::Published);
    auto const catalog = bt::pack::view();
    auto const* item = bt::pack::find(*catalog, "test:probe_smoke");
    assert(item && item->rules[bt::rule::smokeRadius] == 7);
}

void testStaleRevisionAndSameRevisionReply() {
    resetView();
    LockedLifecycle lifecycle;
    Sink sink;
    lifecycle.beginJoin(2, false, [] {});
    assert(lifecycle.confirm(2, SessionA, SourceA).greeting == Greeting::Staged);
    assert(lifecycle.joinLevel(false, [] {}).session == SessionA);

    auto first = apply(lifecycle, sink, snapshot(SessionA, 2, 0, 8, bt::Creative), SourceA);
    assert(first.published && sink.rules[bt::rule::enabled] == 0 && sink.creative);
    auto const firstView = bt::pack::view();

    // A delayed older revision is rejected before rules, permissions, overlay or
    // sync state can be committed.
    auto stale = apply(lifecycle, sink, snapshot(SessionA, 1, 1, 9), SourceA);
    assert(stale.accepted && !stale.published);
    assert(stale.packStatus == bt::pack::ReceiveStatus::Stale);
    assert(bt::pack::view() == firstView);
    assert(sink.rules[bt::rule::enabled] == 0 && sink.creative && sink.sync.syncedSession() == SessionA);

    // Same-revision menu replies remain valid and update rules and catalog.
    auto sameRevision = apply(lifecycle, sink, snapshot(SessionA, 2, 1, 6), SourceA);
    assert(sameRevision.published && sameRevision.packStatus == bt::pack::ReceiveStatus::Published);
    assert(sink.rules[bt::rule::enabled] == 1 && !sink.creative);
    auto const replyView = bt::pack::view();
    auto const* item = bt::pack::find(*replyView, "test:probe_smoke");
    assert(item && item->rules[bt::rule::smokeRadius] == 6);

    // An encoded but incomplete catalog must not commit rules or stop retries.
    auto incomplete = apply(lifecycle, sink, emptySnapshot(SessionA, 3), SourceA);
    assert(incomplete.accepted && !incomplete.published);
    assert(incomplete.packStatus == bt::pack::ReceiveStatus::Incomplete);
    assert(bt::pack::view() == replyView);
    assert(sink.rules[bt::rule::enabled] == 1 && !sink.creative);
}

void testNewSessionIsolatesOldViewAndLowerRevision() {
    resetView();
    LockedLifecycle lifecycle;
    Sink sink;
    lifecycle.beginJoin(3, false, [] {});
    assert(lifecycle.confirm(3, SessionA, SourceA).greeting == Greeting::Staged);
    assert(lifecycle.joinLevel(false, [] {}).session == SessionA);
    auto old = apply(lifecycle, sink, snapshot(SessionA, 10, 0, 9), SourceA);
    assert(old.published);

    lifecycle.leave([] {});
    lifecycle.beginJoin(4, false, [] {});
    // A restarted server can reuse the same source while binding a distinct
    // session to the new join request.
    assert(lifecycle.confirm(4, SessionB, SourceA).greeting == Greeting::Staged);
    assert(lifecycle.joinLevel(false, [] {}).session == SessionB);

    // Old same-source session packets cannot be committed into the new active session.
    auto oldSession = apply(lifecycle, sink, snapshot(SessionA, 11, 1, 3), SourceA);
    assert(!oldSession.accepted && !oldSession.published);
    assert(sink.rules[bt::rule::enabled] == 0 && sink.viewSession == SessionA);
    auto wrongSource = apply(lifecycle, sink, snapshot(SessionB, 11, 1, 3), SourceB);
    assert(!wrongSource.accepted && !wrongSource.published);

    // Even before an explicit clear, a lower revision from a different session
    // must not be pinned by the previous session's view revision.
    auto fresh = apply(lifecycle, sink, snapshot(SessionB, 3, 1, 4), SourceA);
    assert(fresh.published && fresh.packStatus == bt::pack::ReceiveStatus::Published);
    assert(sink.viewSession == SessionB && sink.rules[bt::rule::enabled] == 1);
    assert(sink.sync.syncedSession() == SessionB);
    auto const* item = bt::pack::find(*bt::pack::view(), "test:probe_smoke");
    assert(item && item->rules[bt::rule::smokeRadius] == 4);
}

} // namespace

int main() {
    testPendingSettingsNeverWriteGlobalView();
    testStaleRevisionAndSameRevisionReply();
    testNewSessionIsolatesOldViewAndLowerRevision();
    std::puts("PASS: cross-layer Settings activation, stale rejection, same-revision reply and session isolation");
    return 0;
}
