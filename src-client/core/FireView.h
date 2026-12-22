// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
class Level;
namespace bt::fireview {
void tick(Level&, uint32_t session, unsigned prefs);
void clear();
} // namespace bt::fireview
