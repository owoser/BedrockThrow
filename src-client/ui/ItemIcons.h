// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <string>
#include <vector>
class MinecraftUIRenderContext;
namespace bt::icons {
struct Entry {
    std::string id, label;
};
std::vector<Entry> entries();
bool draw(MinecraftUIRenderContext&, std::string const&, float x, float y, float side);
void refresh();
bool enable();
void disable();
} // namespace bt::icons
