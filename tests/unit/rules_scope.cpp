// SPDX-License-Identifier: GPL-3.0-only
// Focused offline tests for global smoke visibility switches, the per-scope
// smoke default, legacy config preservation and protocol generation gating.
#define BT_UNIT_TEST
#include "config/Rules.h"
#include "protocol/Hello.h"
#include "state/Migration.h"
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string_view>

namespace {
using namespace bt;

bool nearEqual(float a, float b) { return std::abs(a - b) <= .0005f; }

void testRuleFields() {
    static_assert(rule::count == 141);
    static_assert(rule::smokeActive == 92);
    static_assert(rule::smokeHidePlayers == 138);
    static_assert(rule::smokeHideMobs == 139);
    static_assert(rule::smokeHideOutlines == 140);
    static_assert(sizeof(Rules) == 141 * sizeof(float));

    Rules defaults;
    assert(nearEqual(defaults[rule::smokeActive], 32.f));
    assert(nearEqual(defaults[rule::smokeHidePlayers], 0.f));
    assert(nearEqual(defaults[rule::smokeHideMobs], 0.f));
    assert(nearEqual(defaults[rule::smokeHideOutlines], 1.f));
    assert(nearEqual(defaults[rule::pvpHideName], 1.f));
    assert(std::string_view(rule::fields[size_t(rule::smokeActive)].title) == "每作用域活跃烟团上限");
    for (auto key : {rule::smokeHidePlayers, rule::smokeHideMobs, rule::smokeHideOutlines}) {
        auto const& spec = rule::fields[size_t(key)];
        assert(spec.page == rule::General);
        assert(spec.toggle());
        assert(migration::isGlobal(spec));
        assert(!rule::introducedInV4(key));
    }

    Rules explicitLegacy;
    explicitLegacy[rule::smokeActive] = 8.f;
    explicitLegacy[rule::smokeHidePlayers] = 0.f;
    explicitLegacy[rule::smokeHideOutlines] = 0.f;
    assert(!explicitLegacy.error());
    assert(nearEqual(explicitLegacy[rule::smokeActive], 8.f));
    explicitLegacy[rule::smokeHideMobs] = 2.f;
    assert(explicitLegacy.error() != nullptr);
}

void testMigrationPreservesLegacyValues() {
    nlohmann::json oldState = {
        {"schema", 7},
        {"rules", {{"numbers", 1}}},
        {"items", nlohmann::json::object()},
    };
    migration::State parsed;
    std::string error;
    assert(migration::readStateText(oldState.dump(), parsed, &error));
    assert(parsed.schema == 7);
    assert(nearEqual(parsed.global[rule::smokeHidePlayers], 0.f));
    assert(nearEqual(parsed.global[rule::smokeHideMobs], 0.f));
    assert(nearEqual(parsed.global[rule::smokeHideOutlines], 1.f));
    assert(nearEqual(parsed.global[rule::smokeActive], 32.f));

    nlohmann::json legacyExplicit = {
        {"schema", 7},
        {"rules", {{"smokeHidePlayers", 1}, {"smokeHideMobs", 1}, {"smokeHideOutlines", 0}}},
        {"items", {
            {"test:legacy_smoke", {
                {"kind", "smoke"},
                {"rules", {{"smokeActive", 8}, {"smokeHeight", 3.5}}},
            }},
        }},
    };
    migration::State loaded;
    assert(migration::readStateText(legacyExplicit.dump(), loaded, &error));
    assert(nearEqual(loaded.global[rule::smokeHidePlayers], 0.f));
    assert(nearEqual(loaded.global[rule::smokeHideMobs], 0.f));
    assert(nearEqual(loaded.global[rule::smokeHideOutlines], 0.f));
    assert(nearEqual(loaded.items.at("test:legacy_smoke").rules[rule::smokeActive], 8.f));
    assert(nearEqual(loaded.items.at("test:legacy_smoke").rules[rule::smokeHeight], 3.5f));

    std::string saved;
    assert(migration::writeStateText(loaded, saved, &error));
    migration::State reread;
    assert(migration::readStateText(saved, reread, &error));
    assert(nearEqual(reread.global[rule::smokeHidePlayers], 0.f));
    assert(nearEqual(reread.items.at("test:legacy_smoke").rules[rule::smokeActive], 8.f));
}

void testProtocolGenerationBumped() {
    static_assert(hello_protocol::Generation == 3);
    std::array<unsigned char, hello_protocol::WireSize> current{'B', 'T', 3, hello_protocol::Greeting};
    assert(hello_protocol::valid(current, hello_protocol::Greeting));
    assert(!hello_protocol::valid(current, hello_protocol::Ack));
    auto previous = current;
    previous[2] = 2;
    assert(!hello_protocol::valid(previous, hello_protocol::Greeting));
}
} // namespace

int main() {
    testRuleFields();
    testMigrationPreservesLegacyValues();
    testProtocolGenerationBumped();
    std::puts("PASS: visibility switches, per-scope smoke default, legacy migration and protocol generation");
    return 0;
}
