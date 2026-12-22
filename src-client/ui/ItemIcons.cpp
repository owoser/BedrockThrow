// SPDX-License-Identifier: GPL-3.0-only
#include "ItemIcons.h"
#include "../../sdk/include/bedrock_throw_client_api.h"
#include "config/Rules.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/service/TargetedBedrock.h"
#include "mc/client/game/ClientInstance.h"
#include "mc/client/renderer/screen/MinecraftUIRenderContext.h"
#include "mc/resources/ResourcePackManager.h"
#include "mc/resources/PackInstance.h"
#include "mc/deps/core/file/PathView.h"
#include "mc/deps/core/resource/ResourceLocation.h"
#include "mc/deps/minecraft_renderer/renderer/TexturePtr.h"
#include "mc/deps/minecraft_renderer/renderer/BedrockTextureData.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/item/Item.h"
#include "mc/world/item/ResolvedItemIconInfo.h"
#include <nlohmann/json.hpp>
#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
namespace bt::icons {
namespace {
std::recursive_mutex mutex;
std::map<std::string, std::string> overrides;
std::vector<Entry> menu;
std::map<std::string, std::vector<std::string>> atlas;
std::map<std::string, std::string> cache;
std::atomic_bool stale = true;
LL_TYPE_INSTANCE_HOOK(Rebuild, ll::memory::HookPriority::Normal, ResourcePackManager,
                      &ResourcePackManager::_composeFullStack, void) {
    origin();
    stale = true;
}
bool valid(char const* id) {
    if (!id) return false;
    std::string_view s(id);
    auto colon = s.find(':');
    return s.size() <= 127 && colon != s.npos && colon > 0 && colon + 1 < s.size() &&
           s.find(':', colon + 1) == s.npos && s.find("..") == s.npos &&
           s.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_:./-") == s.npos;
}
bool pathOk(std::string const& s) {
    return s.starts_with("textures/") && s.size() < 256 && s.find("..") == s.npos &&
           s.find_first_of(":\\") == s.npos && s.find('\0') == s.npos;
}
void readAtlas(ResourcePackManager& packs) {
    atlas.clear();
    cache.clear();
    // Resource stack iteration is top first. Keep the winning entry for each key.
    packs.iteratePacks([](PackInstance const& pack) {
        std::string text;
        if (!pack.getResource(Core::Path("textures/item_texture.json"), text)) return;
        auto doc = nlohmann::json::parse(text, nullptr, false, true);
        if (!doc.is_object() || !doc.contains("texture_data") || !doc["texture_data"].is_object()) return;
        for (auto const& [key, entry] : doc["texture_data"].items()) {
            if (!entry.is_object() || !entry.contains("textures") || atlas.contains(key)) continue;
            auto const& value = entry.at("textures");
            std::vector<std::string> paths;
            auto append = [&](auto const& v) {
                auto p = v.is_object() && v.contains("path") ? &v.at("path") : &v;
                auto s = p->is_string() ? p->template get<std::string>() : std::string{};
                if (s.ends_with(".png") || s.ends_with(".tga")) s.resize(s.size() - 4);
                paths.push_back(pathOk(s) ? s : "");
            };
            if (value.is_array()) {
                for (auto const& v : value)
                    append(v);
            } else
                append(value);
            if (!paths.empty()) atlas.emplace(key, std::move(paths));
        }
    });
}
std::string resolve(std::string const& id) {
    auto ci = ll::service::getClientInstance();
    if (!ci || !ci->getLocalPlayer()) return {};
    if (stale.exchange(false)) readAtlas(ci->getResourcePackManager());
    if (auto found = cache.find(id); found != cache.end()) return found->second;
    std::string key;
    int frame = 0;
    if (auto it = overrides.find(id); it != overrides.end()) key = it->second;
    if (key.empty()) {
        ItemStack stack(ItemStack::EMPTY_ITEM());
        stack.reinit(id, 1, 0);
        if (auto* item = stack.mItem.get(); item && stack.getTypeName() == id) {
            auto icon = item->getIconInfo(stack, 0, true);
            key = icon.mIconName.get();
            frame = icon.mIconFrame;
        }
    }
    std::string path;
    if (auto it = atlas.find(key); it != atlas.end()) {
        auto const& variants = it->second;
        path = variants[frame >= 0 && size_t(frame) < variants.size() ? size_t(frame) : 0];
    } else if (pathOk(key))
        path = key;
    if (cache.size() >= 512) cache.clear();
    cache.emplace(id, path);
    return path;
}
int32_t BT_CALL add(char const* id, char const* key) {
    if (!valid(id) || (key && std::strlen(key) > 127)) return BT_INVALID;
    std::lock_guard lock(mutex);
    if (identify(id) != Unknown || overrides.contains(id)) return BT_DUPLICATE;
    if (overrides.size() >= 128) return BT_CAPACITY;
    overrides.emplace(id, key ? key : "");
    cache.erase(id);
    return BT_OK;
}
int32_t BT_CALL removePresentation(char const* id) {
    if (!valid(id)) return BT_INVALID;
    std::lock_guard lock(mutex);
    if (!overrides.erase(id)) return BT_NOT_FOUND;
    std::erase_if(menu, [&](auto const& row) { return row.id == id; });
    cache.erase(id);
    return BT_OK;
}
int32_t BT_CALL lookup(char const* id, char* output, uint32_t size) {
    if (!valid(id) || !output || !size) return BT_INVALID;
    output[0] = 0;
    std::lock_guard lock(mutex);
    auto ci = ll::service::getClientInstance();
    if (!ci || !ci->getLocalPlayer()) return BT_UNAVAILABLE;
    auto path = resolve(id);
    if (path.empty()) return BT_NOT_FOUND;
    if (path.size() >= size) return BT_CAPACITY;
    std::memcpy(output, path.c_str(), path.size() + 1);
    return BT_OK;
}
int32_t BT_CALL addMenu(char const* id, char const* label) {
    if (!valid(id) || !label || !*label || std::strlen(label) > 96 || std::strpbrk(label, "\r\n\t"))
        return BT_INVALID;
    std::lock_guard lock(mutex);
    if (identify(id) != Unknown || std::ranges::any_of(menu, [&](auto const& row) { return row.id == id; }))
        return BT_DUPLICATE;
    if (menu.size() >= 128) return BT_CAPACITY;
    menu.push_back({id, label});
    return BT_OK;
}
int32_t BT_CALL removeMenu(char const* id) {
    if (!valid(id)) return BT_INVALID;
    std::lock_guard lock(mutex);
    cache.erase(id);
    return std::erase_if(menu, [&](auto const& row) { return row.id == id; }) ? BT_OK : BT_NOT_FOUND;
}
} // namespace
void refresh() { stale = true; }
std::vector<Entry> entries() {
    std::lock_guard lock(mutex);
    return menu;
}
bool draw(MinecraftUIRenderContext& ctx, std::string const& id, float x, float y, float side) {
    std::lock_guard lock(mutex);
    auto path = resolve(id);
    if (path.empty()) return false;
    auto texture = ctx.getTexture(ResourceLocation(Core::PathView(path)), false);
    auto const& data = texture.mClientTexture.get();
    if (!data || data->mIsMissingTexture == IsMissingTexture::Yes) return false;
    ctx.drawImage(data->mClientTexture.get(), {std::round(x), std::round(y)}, {side, side}, {0, 0}, {1, 1}, false);
    return true;
}
bool enable() {
    refresh();
    return Rebuild::hook() == 0;
}
void disable() {
    Rebuild::unhook();
    std::lock_guard lock(mutex);
    cache.clear();
    atlas.clear();
    menu.clear();
    overrides.clear();
}
extern "C" __declspec(dllexport) BtClientApi const* BT_CALL GetBedrockThrowClientApi() {
    static constexpr BtClientApi api{sizeof(BtClientApi), 1,      add, removePresentation, lookup, addMenu,
                                     removeMenu,          refresh};
    return &api;
}
} // namespace bt::icons
