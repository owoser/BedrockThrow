// SPDX-License-Identifier: GPL-3.0-only
#include "compat/TaczProbe.h"
#include <cassert>
#include <cstdio>
#include <string>

int main() {
    using namespace bt::compat::tacz;
    auto standard = parseLipIdentity(R"(
format = 4
id = "github.com/MRUIAW/TACZ-Bedrock"
version = "1.2.0-beta.3"

[info]
version = "9.9.9"
)");
    assert(standard.id == officialTaczId && standard.version == "1.2.0-beta.3");
    assert(officialTaczIdentity(standard.id) && !officialTaczIdentity("github.com/example/tacz"));

    auto comments = parseLipIdentity(R"(
# id = "github.com/example/tacz"
loader_version = "9.9.9"
id = 'github.com/MRUIAW/TACZ-Bedrock' # stable id
version = '1.2.0-beta.3' # tested baseline
min_version = "0.1.0"
)");
    assert(comments.id == officialTaczId && comments.version == "1.2.0-beta.3");

    auto sectionOnly = parseLipIdentity(R"(
[package]
id = "github.com/MRUIAW/TACZ-Bedrock"
version = "1.2.0-beta.3"
)");
    assert(sectionOnly.id.empty() && sectionOnly.version.empty());
    assert(exactTaczModuleName("tacz") && exactTaczModuleName("GitHub.com/MRUIAW/TACZ-Bedrock"));
    assert(!exactTaczModuleName("tacz-compat-plus"));

    assert(bt::trajectory::classifyTaczVersion("1.2.0-beta.3") == bt::trajectory::TaczCompatibility::Beta3);
    assert(bt::trajectory::classifyTaczVersion("1.2.0-beta.4") ==
           bt::trajectory::TaczCompatibility::UnsupportedVersion);
    // R-09: selection logic is shared by the production probe() endpoint.
    assert(parseLipIdentity("").id.empty() && parseLipIdentity("").version.empty());
    auto absent = selectProbe({});
    assert(!absent.installed && absent.compatibility == bt::trajectory::TaczCompatibility::Absent &&
           absent.reason.find("not loaded") != std::string::npos);

    Candidate activeCandidate;
    activeCandidate.name = "tacz";
    activeCandidate.version = resolveTaczVersion("1.2.0-beta.3", "9.9.9");
    activeCandidate.enabled = true;
    auto active = selectProbe({activeCandidate});
    assert(active.installed && active.enabled && active.compatibility == bt::trajectory::TaczCompatibility::Beta3);
    assert(resolveTaczVersion("", "1.2.0-beta.3") == "1.2.0-beta.3");

    Candidate disabledCandidate = activeCandidate;
    disabledCandidate.enabled = false;
    auto disabled = selectProbe({disabledCandidate});
    assert(disabled.installed && !disabled.enabled && disabled.compatibility == bt::trajectory::TaczCompatibility::Beta3);
    assert(disabled.reason.find("disabled") != std::string::npos);

    Candidate otherEnabled = activeCandidate;
    otherEnabled.name = "tacz-copy";
    auto ambiguous = selectProbe({activeCandidate, otherEnabled});
    assert(ambiguous.installed && ambiguous.enabled);
    assert(ambiguous.compatibility == bt::trajectory::TaczCompatibility::UnsupportedVersion);
    assert(ambiguous.reason.find("ambiguous") != std::string::npos);

    auto mixed = selectProbe({disabledCandidate, activeCandidate});
    assert(mixed.enabled && mixed.name == "tacz" && mixed.compatibility == bt::trajectory::TaczCompatibility::Beta3);
    Candidate missingVersion;
    missingVersion.name = "tacz";
    missingVersion.enabled = true;
    auto unavailable = selectProbe({missingVersion});
    assert(unavailable.installed && unavailable.enabled && unavailable.version.empty());
    assert(unavailable.compatibility == bt::trajectory::TaczCompatibility::Absent);
    assert(unavailable.reason.find("unavailable") != std::string::npos);

    std::puts("PASS: identity-safe TaCZ probe parser and version classification");
    return 0;
}
