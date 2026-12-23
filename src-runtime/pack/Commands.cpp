// SPDX-License-Identifier: GPL-3.0-only
#include "Commands.h"
#include "Panel.h"
#include "pack/Host.h"
#include "pack/Registry.h"
#include "ll/api/command/CommandHandle.h"
#include "ll/api/command/CommandRegistrar.h"
#include "ll/api/command/Optional.h"
#include "ll/api/mod/NativeMod.h"
#include "mc/server/commands/CommandOrigin.h"
#include "mc/server/commands/CommandOutput.h"
#include "mc/server/commands/CommandPermissionLevel.h"
#include "mc/world/actor/player/Inventory.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/level/Level.h"
#include <algorithm>
#include <string>

namespace bt::commands::detail {
// Public fields with external linkage are required by LeviLamina's PFR-based command reflection.
struct PackInfoArgs {
    std::string id;
};
struct ItemInfoArgs {
    std::string id;
};
struct GiveArgs {
    std::string id;
    ll::command::Optional<int> count;
};
} // namespace bt::commands::detail

namespace bt::commands {
namespace {
using detail::GiveArgs;
using detail::ItemInfoArgs;
using detail::PackInfoArgs;

std::shared_ptr<pack::Catalog const> currentCatalog() {
    auto authority = pack::authority();
    if (authority && authority->items.empty()) {
        auto view = pack::view();
        if (view && !view->items.empty()) return view;
    }
    return authority;
}
Player* asPlayer(CommandOrigin const& origin) {
    auto* actor = origin.getEntity();
    return actor && actor->isPlayer() ? static_cast<Player*>(actor) : nullptr;
}
bool isConsole(CommandOrigin const& origin) {
    auto type = origin.getOriginType();
    return !origin.getEntity() && (type == CommandOriginType::DedicatedServer || type == CommandOriginType::DevConsole) &&
           origin.getPermissionsLevel() >= CommandPermissionLevel::GameDirectors;
}
bool requireAdmin(CommandOrigin const& origin, CommandOutput& out, bool edits = false) {
    if (isConsole(origin)) return true;
    auto* player = asPlayer(origin);
    if (!player) {
        out.error("此指令需要管理员或服务器控制台权限");
        return false;
    }
#ifdef BT_CLIENT
    if (player->mIsHostingPlayer) return true;
#endif
    bool privileged = player->isOperator() || player->getCommandPermissionLevel() >= CommandPermissionLevel::GameDirectors;
    if (!privileged) {
        out.error("此指令需要管理员（OP）权限");
        return false;
    }
    if (edits && !panel::editor(*player)) {
        out.error("服务器已关闭远程编辑，拒绝修改类指令");
        return false;
    }
    return true;
}
std::string packLine(pack::Info const& info, pack::Catalog const& catalog) {
    size_t count = std::count_if(catalog.items.begin(), catalog.items.end(),
                                 [&](auto const& item) { return item.pack == info.id; });
    return fmt::format("§e{} §7v{} §f{} §7({} 件物品)", info.id, info.version, info.name, count);
}
std::string itemLine(pack::Item const& item) {
    static constexpr char const* kinds[]{"frag", "smoke", "flash", "bottle", "unknown"};
    size_t index = unsigned(item.kind) < 4 ? size_t(item.kind) : 4;
    auto trigger = item.trigger.empty() ? (item.kind == Bottle ? "impact" : "timer") : item.trigger;
    return fmt::format("§e{} §f{} §7[{} / {}]", item.id, item.name.empty() ? item.id : item.name, kinds[index],
                       trigger);
}
std::string shortened(std::string text, size_t limit = 512) {
    if (text.size() <= limit) return text;
    text.resize(limit - 3);
    text += "...";
    return text;
}
void status(CommandOrigin const&, CommandOutput& out) {
    out.success("§6BedrockThrow {} Throw Pack", BT_VERSION);
    out.success("§e/bt packs list|info|validate|reload");
    out.success("§e/bt items list|info");
    out.success("§e/bt give <id> [count]");
    out.success("§e/bt debug");
    if (auto current = currentCatalog())
        out.success("§7已加载 {} 个包，{} 件投掷物，{} 条警告", current->packs.size(), current->items.size(),
                    current->warnings.size());
}
void packsList(CommandOrigin const&, CommandOutput& out) {
    auto current = currentCatalog();
    if (!current || current->packs.empty()) return out.error("尚未加载可用注册表");
    for (auto const& info : current->packs) out.success("{}", packLine(info, *current));
}
void packsInfo(CommandOrigin const&, CommandOutput& out, PackInfoArgs const& args) {
    auto current = currentCatalog();
    if (!current) return out.error("尚未加载可用注册表");
    auto it = std::find_if(current->packs.begin(), current->packs.end(),
                          [&](auto const& info) { return info.id == args.id; });
    if (it == current->packs.end()) return out.error("未知包：{}", args.id);
    out.success("§6{}", it->id);
    out.success("§f名称：{}", it->name);
    out.success("§7版本：{}", it->version);
    if (!it->description.empty()) out.success("§7说明：{}", it->description);
    if (!it->authors.empty()) {
        std::string names;
        for (auto const& author : it->authors) {
            if (!names.empty()) names += ", ";
            names += author;
        }
        out.success("§7作者：{}", names);
    }
    size_t count = std::count_if(current->items.begin(), current->items.end(),
                                 [&](auto const& item) { return item.pack == it->id; });
    out.success("§7物品：{} 件", count);
}
void packsValidate(CommandOrigin const& origin, CommandOutput& out) {
    if (!requireAdmin(origin, out, true)) return;
    if (!host::validate())
        return out.error("包校验失败；活动世界与前次有效结果均未改动，请查看服务端日志");
    pack::Catalog loaded;
    std::string error;
    auto preview = host::root() / "cache" / "preview" / "registry.json";
    if (!pack::loadFile(preview, loaded, &error))
        return out.error("注册表校验失败：{}", error.empty() ? "未知错误" : error);
    out.success("§a校验通过（仅预览，不生效）：{} 个包，{} 件物品，{} 条警告", loaded.packs.size(), loaded.items.size(),
                loaded.warnings.size());
    for (size_t i = 0; i < std::min<size_t>(loaded.warnings.size(), 8); ++i)
        out.success("§e警告 §7{}", loaded.warnings[i]);
    if (loaded.warnings.size() > 8) out.success("§7另有 {} 条警告，请查看日志", loaded.warnings.size() - 8);
}
void packsReload(CommandOrigin const& origin, CommandOutput& out) {
    if (!requireAdmin(origin, out, true)) return;
    if (!host::validate())
        return out.error("重载前校验失败；当前注册表与规则保持不变，请查看服务端日志");
    if (!host::sameResources())
        return out.error("检测到资源或行为包内容变更；禁止热重载资源，请重启客户端或独立服");
    if (!panel::reload())
        return out.error("规则重载失败；当前注册表与规则保持不变，请查看服务端日志");
    auto current = currentCatalog();
    out.success("§a已重载规则并保留权威目录：{} 个包，{} 件物品", current->packs.size(), current->items.size());
    if (auto* level = origin.getLevel()) {
        level->forEachPlayer([&](Player& player) {
            if (auto session = panel::sessionOf(player)) panel::sync(player, session);
            return true;
        });
    }
}
void itemsList(CommandOrigin const&, CommandOutput& out) {
    auto current = currentCatalog();
    if (!current || current->items.empty()) return out.error("尚未加载可用注册表");
    for (auto const& item : current->items) out.success("{}", itemLine(item));
}
void itemsInfo(CommandOrigin const&, CommandOutput& out, ItemInfoArgs const& args) {
    auto current = currentCatalog();
    if (!current) return out.error("尚未加载可用注册表");
    auto* item = pack::find(*current, args.id);
    if (!item) return out.error("未知投掷物：{}", args.id);
    out.success("{}", itemLine(*item));
    out.success("§7飞行实体：{}，所属包：{}", item->flight, item->pack);
    out.success("§7物理：{}", shortened(item->physics.dump(-1, ' ', false)));
    out.success("§7效果：{}", shortened(item->effects.dump(-1, ' ', false)));
    if (!item->smokeParticle.empty()) out.success("§7烟雾粒子：{}", item->smokeParticle);
    out.success("§7音效覆盖：{}，菜单字段：{}", item->sounds.size(), item->fields.size());
}
void give(CommandOrigin const& origin, CommandOutput& out, GiveArgs const& args) {
    if (!requireAdmin(origin, out, true)) return;
    auto* player = asPlayer(origin);
    if (!player) return out.error("give 只能由游戏内玩家执行；控制台请使用原版 give");
    auto current = currentCatalog();
    if (!current) return out.error("尚未加载可用注册表");
    auto* item = pack::find(*current, args.id);
    if (!item) return out.error("未知投掷物：{}", args.id);
    int count = args.count.has_value() ? args.count.get() : 1;
    if (count < 1 || count > 64) return out.error("数量必须在 1 到 64 之间");
    ItemStack stack;
    stack.reinit(item->id, count, 0);
    if (stack.isNull() || stack.getTypeName() != item->id)
        return out.error("无法创建物品 {}；请确认资源与行为包已加载", item->id);
    auto& inventory = player->getInventory();
    if (!inventory.canAdd(stack)) return out.error("背包空间不足");
    if (!inventory.add(stack)) return out.error("发放物品失败：背包空间不足");
    player->sendInventory(true);
    out.success("§a已给予 {} × {}", item->id, count);
}
void debug(CommandOrigin const& origin, CommandOutput& out) {
    if (!requireAdmin(origin, out)) return;
    auto authority = pack::authority();
    auto view = pack::view();
    out.success("§6BedrockThrow 调试信息");
    out.success("§7- 协议：{}，注册表 authority={} / view={}", BT_VERSION, authority ? authority->items.size() : 0,
                view ? view->items.size() : 0);
    if (authority) out.success("§7- 包：{}，警告：{}", authority->packs.size(), authority->warnings.size());
    out.success("§7- 包根：MOD/packs，编译输出：MOD/cache/compiled");
}
} // namespace

void setup() {
    // LL owns and clears CommandHandle instances with each server command
    // registry. Do not cache a "registered" state or any LL reference here.
    auto& registrar = ll::command::CommandRegistrar::getServerInstance();
    auto& command = registrar.getOrCreateCommand("bt", "BedrockThrow 投掷包与物品管理", CommandPermissionLevel::Any);
    command.overload().execute(&status);
    command.overload().text("packs").text("list").execute(&packsList);
    command.overload<PackInfoArgs>().text("packs").text("info").required("id").execute(&packsInfo);
    command.overload().text("packs").text("validate").execute(&packsValidate);
    command.overload().text("packs").text("reload").execute(&packsReload);
    command.overload().text("items").text("list").execute(&itemsList);
    command.overload<ItemInfoArgs>().text("items").text("info").required("id").execute(&itemsInfo);
    command.overload<GiveArgs>().text("give").required("id").optional("count").execute(&give);
    command.overload().text("debug").execute(&debug);
}
} // namespace bt::commands