// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "TrajectoryModel.h"
#include <string>
#include <string_view>
#include <cstddef>
#include <utility>
#include <vector>

namespace bt::compat::tacz {
inline constexpr std::string_view officialTaczId = "github.com/MRUIAW/TACZ-Bedrock";

struct LipIdentity {
    std::string id;
    std::string version;
};

inline std::string_view trimToml(std::string_view value) {
    while (!value.empty() && (value.front() == ' ' || value.front() == '\t' || value.front() == '\r'))
        value.remove_prefix(1);
    while (!value.empty() && (value.back() == ' ' || value.back() == '\t' || value.back() == '\r'))
        value.remove_suffix(1);
    return value;
}

inline std::string tomlString(std::string_view value) {
    value = trimToml(value);
    if (value.empty() || (value.front() != '"' && value.front() != '\'')) return {};
    char quote = value.front();
    for (std::size_t i = 1; i < value.size(); ++i) {
        if (value[i] != quote) continue;
        if (quote == '"' && i && value[i - 1] == '\\') continue;
        return std::string(value.substr(1, i - 1));
    }
    return {};
}

// Only root-table string keys are needed for lip.toml identity/version. This
// deliberately ignores comments, prefixed keys, and values inside [sections].
inline LipIdentity parseLipIdentity(std::string_view text) {
    LipIdentity result;
    std::size_t offset = 0;
    while (offset < text.size()) {
        auto end = text.find('\n', offset);
        if (end == std::string_view::npos) end = text.size();
        auto line = trimToml(text.substr(offset, end - offset));
        offset = end + 1;
        if (line.empty() || line.front() == '#') continue;
        if (line.front() == '[') break;
        auto equal = line.find('=');
        if (equal == std::string_view::npos) continue;
        auto key = trimToml(line.substr(0, equal));
        if (key != "id" && key != "version") continue;
        auto value = tomlString(line.substr(equal + 1));
        if (value.empty()) continue;
        if (key == "id")
            result.id = std::move(value);
        else
            result.version = std::move(value);
    }
    return result;
}

inline bool officialTaczIdentity(std::string_view id) { return id == officialTaczId; }
inline bool exactTaczModuleName(std::string_view name) {
    auto normalized = trajectory::lower(name);
    return normalized == "tacz" || normalized == "github.com/mruiaw/tacz-bedrock";
}

struct Probe {
    bt::trajectory::TaczCompatibility compatibility = bt::trajectory::TaczCompatibility::Absent;
    bool installed = false;
    bool enabled = false;
    std::string name;
    std::string version;
    std::string reason;
};

struct Candidate {
    std::string name;
    std::string version;
    bool enabled = false;
};

inline std::string resolveTaczVersion(std::string_view manifestVersion, std::string_view lipVersion) {
    return manifestVersion.empty() ? std::string(lipVersion) : std::string(manifestVersion);
}

inline Probe selectProbe(std::vector<Candidate> const& candidates) {
    Probe result;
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
    result.version = selected->version;
    result.compatibility = trajectory::classifyTaczVersion(result.version);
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

Probe probe();
} // namespace bt::compat::tacz
