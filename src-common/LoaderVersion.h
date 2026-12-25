// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "ll/api/Versions.h"
#include "ll/api/mod/NativeMod.h"

namespace bedrock_throw {
constexpr bool supportedLoader(unsigned major, unsigned minor, unsigned patch, bool prerelease) {
    return major == 26 && minor == 60 && patch >= 14 && !prerelease;
}

static_assert(supportedLoader(26, 60, 14, false) && supportedLoader(26, 60, 15, false));
static_assert(!supportedLoader(26, 60, 13, false) && !supportedLoader(26, 61, 0, false));
static_assert(!supportedLoader(26, 60, 15, true) && !supportedLoader(27, 60, 14, false));

inline bool checkLoaderVersion() {
    auto const v = ll::getLoaderVersion();
    if (supportedLoader(v.major, v.minor, v.patch, v.preRelease.has_value())) return true;
    ll::mod::NativeMod::current()->getLogger().error(
        "BedrockThrow requires LeviLamina >=26.60.14 <26.61.0 (stable), found {}", v.to_string());
    return false;
}
} // namespace bedrock_throw
