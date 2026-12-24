// SPDX-License-Identifier: GPL-3.0-only
#include "compat/TaczProbe.h"
#include "ll/api/mod/ModManagerRegistry.h"
#include "ll/api/mod/Mod.h"
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace bt::compat::tacz {
namespace {
std::string readLip(std::filesystem::path const& dir) {
    std::ifstream input(dir / "lip.toml", std::ios::binary);
    if (!input) return {};
    std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (text.size() > 64 * 1024) text.resize(64 * 1024);
    return text;
}

struct Candidate {
    std::string name;
    std::string version;
    bool enabled = false;
};

void setVersion(Probe& result, std::string const& version) {
    result.version = version;
    result.compatibility = trajectory::classifyTaczVersion(version);
}
} // namespace

Probe probe() {
    Probe result;
    std::vector<Candidate> candidates;
    for (auto& mod : ll::mod::ModManagerRegistry::getInstance().mods()) {
        auto const& manifest = mod.getManifest();
        auto lip = parseLipIdentity(readLip(mod.getModDir()));
        bool identity = !lip.id.empty() ? officialTaczIdentity(lip.id)
                                        : exactTaczModuleName(mod.getName()) || exactTaczModuleName(manifest.name);
        if (!identity) continue;
        Candidate candidate;
        candidate.name = mod.getName();
        candidate.enabled = mod.isEnabled();
        if (manifest.version) candidate.version = manifest.version->to_string();
        if (candidate.version.empty()) candidate.version = lip.version;
        candidates.push_back(std::move(candidate));
    }
    if (candidates.empty()) {
        result.reason = "official TaCZ module is not loaded";
        return result;
    }
    result.installed = true;
    std::vector<Candidate const*> active;
    for (auto const& candidate : candidates)
        if (candidate.enabled) active.push_back(&candidate);
    if (active.size() > 1) {
        result.enabled = true;
        result.reason = "multiple enabled TaCZ candidates; refusing ambiguous entity-bullet adapter";
        result.compatibility = trajectory::TaczCompatibility::UnsupportedVersion;
        return result;
    }
    Candidate const* selected = active.empty() ? &candidates.front() : active.front();
    result.enabled = selected->enabled;
    result.name = selected->name;
    setVersion(result, selected->version);
    if (!result.enabled) {
        result.reason = "TaCZ is loaded but disabled";
    } else if (result.compatibility == trajectory::TaczCompatibility::Beta3) {
        result.reason = "official TaCZ 1.2.0-beta.3 entity bullets detected";
    } else if (result.version.empty()) {
        result.reason = "TaCZ version is unavailable; entity bullets stay in fallback mode";
    } else {
        result.reason = "TaCZ " + result.version + " is not the verified 1.2.0-beta.3 adapter baseline";
    }
    return result;
}
} // namespace bt::compat::tacz
