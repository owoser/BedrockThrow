// SPDX-License-Identifier: GPL-3.0-only
#include "compat/TaczProbe.h"
#include <cassert>
#include <cstdio>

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
    std::puts("PASS: identity-safe TaCZ probe parser and version classification");
    return 0;
}
