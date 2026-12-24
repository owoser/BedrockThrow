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
} // namespace

Probe probe() {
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
        std::string manifestVersion;
        if (manifest.version) manifestVersion = manifest.version->to_string();
        candidate.version = resolveTaczVersion(manifestVersion, lip.version);
        candidates.push_back(std::move(candidate));
    }
    return selectProbe(candidates);
}
} // namespace bt::compat::tacz
