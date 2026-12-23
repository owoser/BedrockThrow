// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <filesystem>
#include <string>

namespace bt::host {
// Locate the mod root, compile packs into cache/compiled (or reuse an
// identical cached result), and merge the result into the world pack files.
bool prepare();

// Compile into cache/preview without touching compiled cache or any world.
// Use sameResources() before deciding whether a hot reload only needs rules.
bool validate();
bool sameResources();

// MOD/cache/compiled and MOD respectively. Only local menu code should use
// root() for config/packs.json; the dedicated server resolves its world
// directories from server.properties while deploying.
std::filesystem::path compiled();
std::filesystem::path root();

// Local menu helpers. Changes apply on the next world/process start and are
// deliberately not applied to the currently active world.
bool setEnabled(std::string const& id, bool enabled);
bool rescan();
} // namespace bt::host