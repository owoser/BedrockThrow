// SPDX-License-Identifier: GPL-3.0-only
#include "state/Migration.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
using namespace bt;
using namespace bt::migration;
namespace fs = std::filesystem;

struct FakeItem {
    std::string id;
    Kind kind;
    Rules defaults;
};
struct FakeCatalog {
    std::vector<FakeItem> items;
};

[[noreturn]] void reject(char const* test, char const* what, std::string_view detail = {}) {
    if (detail.empty()) {
        std::fprintf(stderr, "FAIL [%s]: %s\n", test, what);
    } else {
        std::fprintf(stderr, "FAIL [%s]: %s: %.*s\n", test, what, int(detail.size()), detail.data());
    }
    std::exit(1);
}
void check(bool value, char const* test, char const* what) {
    if (!value) reject(test, what);
}
void checkNear(float actual, float expected, char const* test, char const* what, float eps = .0005f) {
    if (std::abs(actual - expected) > eps) {
        char detail[128]{};
        std::snprintf(detail, sizeof(detail), "got %.6f expected %.6f", double(actual), double(expected));
        reject(test, what, detail);
    }
}
std::string readBytes(fs::path const& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input) return {};
    return std::string(std::istreambuf_iterator<char>(input), {});
}
void writeBytes(fs::path const& file, std::string_view text) {
    std::ofstream output(file, std::ios::binary | std::ios::trunc);
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!output) reject("fixture", "cannot write test fixture");
}

nlohmann::json legacyDocument(int schema, Rules const& values) {
    nlohmann::json obj = {{"schema", schema}};
    for (auto const& field : rule::fields) {
        if (field.key == rule::testShield || field.key >= rule::bounce) continue;
        if (schema == 1 && rule::introducedInV2(field.key)) continue;
        if (schema != 4 && field.key >= rule::splashUp && field.key <= rule::bottlePush) continue;
        obj[field.name] = values[field.key];
    }
    return obj;
}

FakeCatalog defaultCatalog() {
    return FakeCatalog{{
        {"bedrock_throw:m67_frag", Frag, Rules{}},
        {"bedrock_throw:m18_smoke", Smoke, Rules{}},
        {"bedrock_throw:m84_flash", Flash, Rules{}},
    }};
}

std::string legacyText(int schema, Rules const& values) { return legacyDocument(schema, values).dump(2) + '\n'; }

void testLegacySchemaAndCurves(fs::path const& dir, FakeCatalog const& catalog) {
    for (int schema : {1, 4}) {
        Rules legacy;
        legacy[rule::blind] = 4.f;
        legacy[rule::ringing] = 6.f;
        legacy[rule::flashRadius] = 2.f;
        legacy[rule::flashFullRadius] = 4.f;
        legacy[rule::flashConcussRadius] = 6.5f;

        auto path = dir / ("legacy-" + std::to_string(schema) + ".json");
        writeBytes(path, legacyText(schema, legacy));

        State parsed;
        std::string error;
        check(readStateFile(path, parsed, &error), "legacy-schema", "readStateFile must accept legacy schema");
        check(parsed.schema == schema, "legacy-schema", "parsed schema must be preserved before migration");
        checkNear(parsed.global[rule::flashRadius], 2.f, "small-radius", "radius from file");
        checkNear(parsed.global[rule::flashFullRadius], 2.f, "small-radius", "read must clamp full radius");
        checkNear(parsed.global[rule::flashConcussRadius], 2.f, "small-radius", "read must clamp concuss radius");

        State migrated = parsed;
        bool changed = false;
        check(migrateState(migrated, catalog, changed, &error), "legacy-schema", "migrateState must succeed");
        check(changed, "legacy-schema", "legacy schema must report migration");
        check(migrated.schema == 7, "legacy-schema", "migration must produce schema 7");
        auto flash = migrated.items.find("bedrock_throw:m84_flash");
        check(flash != migrated.items.end(), "legacy-schema", "changed legacy values must become per-item rules");
        checkNear(flash->second.rules[rule::blindHold], rule::legacyBlindHold(4.f), "legacy-curves", "blind hold");
        checkNear(flash->second.rules[rule::blindFade], rule::legacyBlindFade(4.f), "legacy-curves", "blind fade");
        checkNear(flash->second.rules[rule::deafHold], rule::legacyDeafHold(6.f), "legacy-curves", "deaf hold");
        checkNear(flash->second.rules[rule::deafRecover], rule::legacyDeafRecover(6.f), "legacy-curves", "deaf recover");
        check(flash->second.rules[rule::flashFullRadius] <= 2.f, "small-radius", "full radius stays bounded");
        check(flash->second.rules[rule::flashConcussRadius] <= 2.f, "small-radius", "concuss radius stays bounded");
        check(flash->second.rules.error() == nullptr, "small-radius", "migrated flash item must validate");
        checkNear(migrated.global[rule::blind], Rules{}[rule::blind], "legacy-schema",
                  "migrated non-global legacy values reset in global page");

        auto saved = dir / ("legacy-" + std::to_string(schema) + "-migrated.json");
        check(saveStateFile(saved, migrated, &error), "legacy-schema", "save migrated state");
        State reread;
        check(readStateFile(saved, reread, &error), "legacy-schema", "reread schema 7 state");
        check(reread.schema == 7 && reread.items.contains("bedrock_throw:m84_flash"), "legacy-schema",
              "saved migrated state must round-trip");
        checkNear(reread.items.at("bedrock_throw:m84_flash").rules[rule::flashConcussRadius], 2.f, "small-radius",
                  "clamped concuss radius must survive save/read");
    }
}

void testSchemaFiveAndSix(fs::path const& dir, FakeCatalog const& catalog) {
    auto make = [&](int schema, nlohmann::json items) {
        nlohmann::json obj = {{"schema", schema}, {"rules", {{"numbers", 1}}}, {"items", std::move(items)}};
        return obj.dump(2) + '\n';
    };
    nlohmann::json bounceItem = {
        {"kind", "flash"}, {"rules", {{"bounce", .5f}, {"blind", 4.f}, {"ringing", 6.f}}}};

    for (int schema : {5, 6}) {
        auto path = dir / ("schema-" + std::to_string(schema) + ".json");
        writeBytes(path, make(schema, {{"bedrock_throw:m84_flash", bounceItem}}));
        State state;
        std::string error;
        check(readStateFile(path, state, &error), "schema5/6", "read modern historical schema");
        check(state.schema == schema, "schema5/6", "schema preserved before migration");
        check(state.global[rule::numbers] == 1.f, "schema5/6", "global page preserved");
        bool changed = false;
        check(migrateState(state, catalog, changed, &error), "schema5/6", "migrate modern historical schema");
        check(changed && state.schema == 7, "schema5/6", "schema5/6 migrates to schema7");
        auto found = state.items.find("bedrock_throw:m84_flash");
        if (schema == 5) {
            check(found != state.items.end(), "schema5/6", "schema5 retains pre-bounce overrides");
            checkNear(found->second.rules[rule::bounce], Rules{}[rule::bounce], "schema5/6",
                      "schema5 must drop post-bounce overrides");
        } else {
            check(found != state.items.end(), "schema5/6", "schema6 keeps bounce override");
            checkNear(found->second.rules[rule::bounce], .5f, "schema5/6", "schema6 bounce value");
            checkNear(found->second.rules[rule::blindHold], rule::legacyBlindHold(4.f), "schema5/6",
                      "schema6 derived blind hold");
            checkNear(found->second.rules[rule::deafRecover], rule::legacyDeafRecover(6.f), "schema5/6",
                      "schema6 derived deaf recover");
        }
    }

    // Fields introduced by schema 7 are ignored for older documents, even if the
    // JSON contains them, matching the historical reader contract.
    nlohmann::json voxelItem = {
        {"kind", "smoke"}, {"rules", {{"smokeVoxelSize", .75f}, {"smokeHeight", 3.5f}, {"smokeLife", 18.f}}}};
    auto oldPath = dir / "schema-6-introduced.json";
    writeBytes(oldPath, make(6, {{"bedrock_throw:m18_smoke", voxelItem}}));
    State oldState;
    std::string error;
    check(readStateFile(oldPath, oldState, &error), "schema5/6", "read schema6 introduced field");
    bool changed = false;
    check(migrateState(oldState, catalog, changed, &error), "schema5/6", "migrate schema6 introduced field");
    auto oldSmoke = oldState.items.find("bedrock_throw:m18_smoke");
    check(oldSmoke != oldState.items.end(), "schema5/6", "schema6 smoke item survives via schema6 override");
    checkNear(oldSmoke->second.rules[rule::smokeVoxelSize], Rules{}[rule::smokeVoxelSize], "schema5/6",
              "schema6 must not promote schema7-only overrides");
    checkNear(oldSmoke->second.rules[rule::smokeHeight], Rules{}[rule::smokeHeight], "schema5/6",
              "schema6 smokeHeight must use the new default");
    checkNear(oldSmoke->second.rules[rule::smokeLife], 18.f, "schema5/6", "schema6 smokeLife override survives");
}

void testSchemaSevenPruneRoundTrip(fs::path const& dir, FakeCatalog const& catalog) {
    Rules defaults;
    float alternateRadius = defaults[rule::radius] == 6.f ? 5.f : 6.f;
    State initial;
    initial.global[rule::numbers] = 1.f;
    Rules override = defaults;
    override[rule::radius] = alternateRadius;
    Rules smokeOverride = defaults;
    smokeOverride[rule::smokeHeight] = 3.5f;
    smokeOverride[rule::smokeActive] = 8.f;
    initial.items["bedrock_throw:m67_frag"] = {Frag, override};
    initial.items["bedrock_throw:removed"] = {Frag, override};
    initial.items["bedrock_throw:m84_flash"] = {Smoke, override};
    initial.items["bedrock_throw:m18_smoke"] = {Smoke, smokeOverride};

    auto path = dir / "schema-7.json";
    std::string error;
    check(saveStateFile(path, initial, &error), "schema7", "save schema7 fixture");
    State loaded;
    check(readStateFile(path, loaded, &error), "schema7", "read schema7 fixture");
    check(loaded.schema == 7 && loaded.items.size() == 4, "schema7", "round-trip preserves valid JSON items");
    checkNear(loaded.items.at("bedrock_throw:m67_frag").rules[rule::radius], alternateRadius, "schema7",
              "round-trip radius");
    checkNear(loaded.items.at("bedrock_throw:m18_smoke").rules[rule::smokeHeight], 3.5f, "schema7",
              "round-trip explicit smokeHeight");
    checkNear(loaded.items.at("bedrock_throw:m18_smoke").rules[rule::smokeActive], 8.f, "schema7",
              "round-trip explicit legacy smokeActive");

    bool changed = false;
    State migrated = loaded;
    check(migrateState(migrated, catalog, changed, &error), "schema7", "prune schema7 state");
    check(changed, "schema7", "removing stale/mismatched items reports dirty");
    check(migrated.schema == 7, "schema7", "schema7 remains 7");
    check(migrated.items.size() == 2 && migrated.items.contains("bedrock_throw:m67_frag") &&
              migrated.items.contains("bedrock_throw:m18_smoke"),
          "schema7", "only matching catalog items remain");
    check(!migrated.items.contains("bedrock_throw:removed"), "schema7", "unknown item removed");
    check(!migrated.items.contains("bedrock_throw:m84_flash"), "schema7", "kind mismatch removed");
    checkNear(migrated.items.at("bedrock_throw:m18_smoke").rules[rule::smokeHeight], 3.5f, "schema7",
              "explicit smokeHeight survives migration");
    checkNear(migrated.items.at("bedrock_throw:m18_smoke").rules[rule::smokeActive], 8.f, "schema7",
              "explicit legacy smokeActive survives migration");
    checkNear(loaded.global[rule::smokeHidePlayers], 0.f, "schema7", "legacy player entity hiding is disabled");
    checkNear(loaded.global[rule::smokeHideMobs], 0.f, "schema7", "legacy mob entity hiding is disabled");
    checkNear(loaded.global[rule::smokeHideOutlines], 1.f, "schema7", "new global outline default");

    auto legacyGlobalsPath = dir / "schema-7-missing-visibility.json";
    writeBytes(legacyGlobalsPath, R"({"schema":7,"rules":{"numbers":1},"items":{}})"
               "\n");
    State legacyGlobals;
    check(readStateFile(legacyGlobalsPath, legacyGlobals, &error), "schema7",
          "read schema7 file predating visibility switches");
    checkNear(legacyGlobals.global[rule::smokeHidePlayers], 0.f, "schema7",
              "missing legacy player visibility switch keeps disabled default");
    checkNear(legacyGlobals.global[rule::smokeHideMobs], 0.f, "schema7",
              "missing legacy mob visibility switch keeps disabled default");
    checkNear(legacyGlobals.global[rule::smokeHideOutlines], 1.f, "schema7",
              "missing outline switch keeps default 1");
    checkNear(Rules{}[rule::smokeActive], 32.f, "schema7", "new per-scope smoke default is 32");

    auto saved = dir / "schema-7-pruned.json";
    check(saveStateFile(saved, migrated, &error), "schema7", "save pruned state");
    State reread;
    check(readStateFile(saved, reread, &error), "schema7", "reread pruned state");
    check(reread.items.size() == 2 && reread.items.contains("bedrock_throw:m67_frag") &&
              reread.items.contains("bedrock_throw:m18_smoke"),
          "schema7", "pruned state must round-trip");
    checkNear(reread.items.at("bedrock_throw:m67_frag").rules[rule::radius], alternateRadius, "schema7",
              "pruned override survives round-trip");
    checkNear(reread.items.at("bedrock_throw:m18_smoke").rules[rule::smokeHeight], 3.5f, "schema7",
              "explicit smokeHeight survives round-trip");
    bool again = true;
    State stable = reread;
    check(migrateState(stable, catalog, again, &error), "schema7", "second migration succeeds");
    check(!again, "schema7", "clean second migration must be idempotent");
}

void testRejectedFilesStayUntouched(fs::path const& dir) {
    struct Case {
        char const* name;
        std::string text;
        char const* errorNeedle;
    };
    std::vector<Case> cases{
        {"malformed.json", "{not json\n", "malformed"},
        {"schema-8.json", R"({"schema":8,"rules":{},"items":{}})", "schema"},
        {"missing-rules.json", R"({"schema":5,"items":{}})", "rules"},
        {"bad-kind.json", R"({"schema":5,"rules":{},"items":{"bedrock_throw:m84_flash":{"kind":"laser","rules":{}}}})", "kind"},
        {"bad-value.json", R"({"schema":7,"rules":{},"items":{"bedrock_throw:m67_frag":{"kind":"frag","rules":{"radius":999}}}})", "rules"},
        {"bad-item-map.json", R"({"schema":7,"rules":{},"items":[]})", "items"},
    };
    for (auto const& item : cases) {
        auto path = dir / item.name;
        writeBytes(path, item.text);
        auto before = readBytes(path);
        State state;
        std::string error;
        check(!readStateFile(path, state, &error), "reject", item.name);
        check(!error.empty(), "reject", item.name);
        if (error.find(item.errorNeedle) == std::string::npos) {
            std::fprintf(stderr, "reject detail %s: %s\n", item.name, error.c_str());
            reject("reject", "error should identify the failure");
        }
        check(readBytes(path) == before, "reject", "invalid file must not be overwritten");
    }
    auto huge = dir / "too-large.json";
    writeBytes(huge, std::string(MaxSaveBytes + 1, ' '));
    State state;
    std::string error;
    check(!readStateFile(huge, state, &error), "reject", "oversized file rejected");
    check(readBytes(huge).size() == MaxSaveBytes + 1, "reject", "oversized file preserved");
}

void testMigrationBackupAndFailure(fs::path const& dir, FakeCatalog const& catalog) {
    Rules legacy;
    legacy[rule::blind] = 4.f;
    legacy[rule::ringing] = 6.f;
    legacy[rule::flashRadius] = 2.f;
    auto path = dir / "rules.json";
    auto original = legacyText(4, legacy);
    writeBytes(path, original);

    State state;
    std::string error;
    check(readStateFile(path, state, &error), "backup", "read legacy source");
    bool changed = false;
    check(migrateState(state, catalog, changed, &error), "backup", "migrate before persist");
    check(persistMigration(path, state, &error), "backup", "persist migrated state");
    auto backup = path;
    backup += ".bak";
    check(fs::exists(backup), "backup", "backup must be written");
    check(readBytes(backup) == original, "backup", "backup must contain pre-migration bytes");
    State reread;
    check(readStateFile(path, reread, &error), "backup", "migrated destination must be readable");
    check(reread.schema == 7 && reread.items.contains("bedrock_throw:m84_flash"), "backup",
          "destination must contain migrated item");
    check(readBytes(path) != original, "backup", "destination must be replaced only after backup succeeds");

    // A directory at the backup destination makes the atomic replace fail.
    auto blockedPath = dir / "blocked.json";
    auto blockedOriginal = legacyText(4, legacy);
    writeBytes(blockedPath, blockedOriginal);
    auto blockedBackup = blockedPath;
    blockedBackup += ".bak";
    fs::create_directories(blockedBackup);
    State blocked;
    check(readStateFile(blockedPath, blocked, &error), "backup-failure", "read protected source");
    check(migrateState(blocked, catalog, changed, &error), "backup-failure", "migrate protected source");
    check(!persistMigration(blockedPath, blocked, &error), "backup-failure", "backup failure must reject save");
    check(!error.empty(), "backup-failure", "backup failure should report an error");
    check(readBytes(blockedPath) == blockedOriginal, "backup-failure", "original survives failed backup");
    auto leftover = blockedPath;
    leftover += ".tmp";
    check(!fs::exists(leftover), "backup-failure", "save temp must not be created after backup failure");
}
} // namespace

int main() {
    auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    auto dir = fs::temp_directory_path() / ("bedrock-throw-migration-" + std::to_string(stamp));
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) reject("fixture", "cannot create temporary directory", ec.message());

    auto catalog = defaultCatalog();
    testLegacySchemaAndCurves(dir, catalog);
    testSchemaFiveAndSix(dir, catalog);
    testSchemaSevenPruneRoundTrip(dir, catalog);
    testRejectedFilesStayUntouched(dir);
    testMigrationBackupAndFailure(dir, catalog);

    fs::remove_all(dir, ec);
    std::puts("PASS: migration legacy schema/curves/small radius, prune, corrupt rejection, backup and round-trip");
    return 0;
}
