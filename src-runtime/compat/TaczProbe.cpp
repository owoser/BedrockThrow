// SPDX-License-Identifier: GPL-3.0-only
#include "compat/TaczProbe.h"
#include "ll/api/mod/ModManagerRegistry.h"
#include "ll/api/mod/Mod.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace bt::compat::tacz {
namespace {
std::string lower(std::string_view value) {
    std::string out(value);
    for (auto& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}
bool mentionsTacz(std::string_view value) {
    auto lowered = lower(value);
    return lowered.find("tacz") != std::string::npos || lowered.find("timeless and classics") != std::string::npos;
}
std::string trim(std::string_view value) {
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())))
        value.remove_prefix(1);
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())))
        value.remove_suffix(1);
    return std::string(value);
}
std::string lipVersion(std::filesystem::path const& dir) {
    std::ifstream input(dir / "lip.toml", std::ios::binary);
    if (!input) return {};
    std::string line;
    while (std::getline(input, line)) {
        auto pos = line.find("version");
        if (pos == std::string::npos) continue;
        auto eq = line.find('=', pos);
        if (eq == std::string::npos || line.find_first_not_of(" \t", eq + 1) == std::string::npos) continue;
        auto value = trim(std::string_view(line).substr(eq + 1));
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
            value = value.substr(1, value.size() - 2);
        if (!value.empty()) return value;
    }
    return {};
}
} // namespace

Probe probe() {
    Probe result;
    bool found = false;
    bool foundEnabled = false;
    std::filesystem::path selectedDir;
    for (auto& mod : ll::mod::ModManagerRegistry::getInstance().mods()) {
        auto const& manifest = mod.getManifest();
        auto dirName = mod.getModDir().filename().string();
        if (!mentionsTacz(mod.getName()) && !mentionsTacz(manifest.name) && !mentionsTacz(dirName)) continue;
        if (!found || (mod.isEnabled() && !foundEnabled)) {
            found = true;
            foundEnabled = mod.isEnabled();
            result.installed = true;
            result.enabled = foundEnabled;
            result.name = mod.getName();
            result.version = manifest.version ? manifest.version->to_string() : std::string{};
            selectedDir = mod.getModDir();
        }
        if (foundEnabled) break;
    }
    if (!found) {
        result.reason = "TaCZ module is not loaded";
        return result;
    }
    if (result.version.empty()) result.version = lipVersion(selectedDir);
    result.compatibility = trajectory::classifyTaczVersion(result.version);
    if (!result.enabled) {
        result.reason = "TaCZ is loaded but disabled";
        return result;
    }
    if (result.compatibility == trajectory::TaczCompatibility::Beta3) {
        result.reason = "TaCZ 1.2.0-beta.3 entity bullets detected";
    } else if (result.version.empty()) {
        result.reason = "TaCZ version is unavailable; entity bullets stay in fallback mode";
    } else {
        result.reason = "TaCZ " + result.version + " is not the verified 1.2.0-beta.3 adapter baseline";
    }
    return result;
}
} // namespace bt::compat::tacz
