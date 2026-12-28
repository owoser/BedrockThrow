// SPDX-License-Identifier: GPL-3.0-only
#include "Overlay.h"
#include "ItemIcons.h"
#include "MenuModel.h"
#include "pack/Host.h"
#include "pack/Registry.h"
#include "mc/client/gui/controls/UIControl.h"
#include "mc/client/gui/controls/VisualTree.h"
#include "protocol/Input.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/render/UIRenderEvent.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/mod/NativeMod.h"
#include "mc/client/game/IClientInstance.h"
#include "mc/client/game/IMinecraftGame.h"
#include "mc/client/gui/GuiData.h"
#include "mc/client/gui/screens/SceneFactory.h"
#include "mc/client/gui/screens/UIScene.h"
#include "mc/client/gui/screens/interfaces/ISceneStack.h"
#include "mc/client/gui/CaretMeasureData.h"
#include "mc/client/gui/Font.h"
#include "mc/client/gui/FontHandle.h"
#include "mc/client/gui/FontRepository.h"
#include "mc/client/gui/TextAlignment.h"
#include "mc/client/gui/TextMeasureData.h"
#include "mc/deps/core/math/Color.h"
#include "mc/deps/input/MouseAction.h"
#include "mc/deps/input/RectangleArea.h"
#include <Windows.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>
#include "../core/Audio.h"
#include "../core/FlashAudio.h"
#include "../core/LocalPrefs.h"
#include "../core/SmokeView.h"
#include "state/FirePrefs.h"

namespace bt::overlay {
namespace {
using namespace rule;
using Color = mce::Color;
enum class Page { General, Debug, Local, Presets, Access, Fire, Audio, Packs, Item, Extra };
constexpr float W = 720, H = 460, sideW = 216, contentX = 230, contentW = 474;
constexpr float navFirst = 74, navRow = 23, navRows = 15;
constexpr float first = 108, row = 24, rows = 12, sliderX = 476, sliderW = 106;
constexpr float valueX = 590, valueW = 58, resetX = 666;
constexpr float audioRow = 21;
constexpr int ink = 0xf0f3f7, muted = 0x9baeba, accent = 0x76e5bf, edge = 0x354454, base = 0x111923,
              hover = 0x273a46, orange = 0xffbc75, good = 0x85e6a5, bad = 0xff7d7d;
constexpr std::array channels{"总音量",     "取出与收回", "拔销、握片与打火机", "挥臂与投掷",
                              "碰撞与滚动", "爆炸与耳鸣", "烟雾释放",           "燃烧与熄灭",
                              "液体与拉环", "近身掠过声", "区分碰撞材质"};
static_assert(channels.size() == audio::Count);
constexpr std::array options{"原版光照",     "玻璃碎片",       "火星",     "淡烟",
                             "燃液滴落特效", "环境燃烧音效", "按距离降低特效", "光照亮度"};
constexpr std::array accessOptions{"特效画质", "烟雾粒子回退", "深色闪光", "关闭屏幕震颤", "关闭耳鸣"};
constexpr float accessRow = 26;
constexpr std::array qualities{"低", "中", "高"};
constexpr std::array presets{"默认平衡", "战术竞技", "硬核模式", "娱乐模式", "导出当前设置到 preset.json",
                             "从 preset.json 导入并应用", "保存为新存档默认模板"};
constexpr std::array paint{"灰白", "红色", "绿色", "紫色"};
constexpr std::array curves{"线性", "平方", "固定"};

std::recursive_mutex guard;
std::shared_ptr<AbstractScene> modal;
std::vector<std::weak_ptr<AbstractScene>> outgoing;
std::atomic<unsigned>* controls = nullptr;
Settings::Data state{};
ll::event::ListenerPtr render, hudRender;
bool hooksInstalled = false;
ChargeHud::Data charge{};
uint64_t chargeAt = 0;

struct ChargeHandler final : ll::network::PacketHandlerBase<ChargeHandler, ChargeHud, ll::network::PacketSide::Client> {
    void handlePacket(NetworkIdentifier const&, NetEventCallback&, ll::network::PacketSide,
                      ChargeHud const& packet) const {
        auto const& d = packet.data;
        std::lock_guard lock(guard);
        if (!d.action || d.session != charge.session || d.action != charge.action || d.filled > 16) return;
        charge = d;
        chargeAt = millis();
    }
};

std::shared_ptr<pack::Catalog const> emptyCatalog() {
    static auto empty = std::make_shared<pack::Catalog>();
    return empty;
}
bool sameRules(Rules const& a, Rules const& b) {
    for (auto f : fields)
        if (std::abs(a[f.key] - b[f.key]) > 1e-5f) return false;
    return true;
}
bool sameNumber(float a, float b) { return std::abs(a - b) <= 1e-4f * std::max(1.f, std::max(std::abs(a), std::abs(b))); }
void popUtf8(std::string& s) {
    while (!s.empty()) {
        auto c = static_cast<unsigned char>(s.back());
        s.pop_back();
        if ((c & 0xC0) != 0x80) break;
    }
}
std::string clipboardText() {
    std::string result;
    if (!OpenClipboard(nullptr)) return result;
    if (auto handle = GetClipboardData(CF_UNICODETEXT)) {
        if (auto text = static_cast<wchar_t const*>(GlobalLock(handle))) {
            int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
            if (n > 1) {
                result.resize(size_t(n - 1));
                WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), n - 1, nullptr, nullptr);
            }
            GlobalUnlock(handle);
        }
    }
    CloseClipboard();
    for (char& c : result)
        if (c == '\r' || c == '\n' || c == '\t') c = ' ';
    return result;
}
char asciiKey(int key) {
    if (key >= 'A' && key <= 'Z') return char(key - 'A' + 'a');
    if (key >= '0' && key <= '9') return char(key);
    if (key == VK_SPACE) return ' ';
    if (key == VK_OEM_MINUS || key == VK_SUBTRACT) return '-';
    if (key == VK_OEM_PERIOD || key == VK_DECIMAL) return '.';
    if (key == VK_OEM_PLUS || key == VK_ADD) return '+';
    if (key == VK_OEM_2) return '/';
    if (key == VK_OEM_1) return ':';
    return 0;
}
void appendSearch(std::string& target, std::string const& add) {
    constexpr size_t cap = 64;
    for (size_t i = 0; i < add.size() && target.size() < cap;) {
        unsigned char c = static_cast<unsigned char>(add[i]);
        size_t len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        if (i + len > add.size() || target.size() + len > cap) break;
        target.append(add, i, len);
        i += len;
    }
}
void appendAscii(std::string& target, char c, size_t cap = 12) {
    if (c && target.size() < cap) target.push_back(c);
}
ui::EditorField globalField(Field const& spec) {
    ui::EditorField f;
    f.key = spec.key;
    f.group = spec.page;
    f.label = spec.title;
    f.lo = spec.lo;
    f.hi = spec.hi;
    f.step = spec.step;
    f.initial = spec.initial;
    if (spec.toggle()) f.kind = ui::Control::Toggle;
    else if (spec.key == curve || spec.key == tint) f.kind = ui::Control::Choice;
    else f.kind = ui::Control::Slider;
    return f;
}
int packVisibleRows() { return 5; }
float packListFirst() { return 138; }
float packRowHeight() { return 48; }

struct Window {
    uint32_t id = 0, version = 0;
    Page page = Page::General;
    std::string selectedId, selectedExtraId;
    std::string search, status, buffer;
    int scroll = 0, navOffset = 0, dragField = -1, editing = -1, confirm = -1, packScroll = 0;
    bool dragAudio = false, queued = false, close = false, binding = false, conflict = false, down = false;
    bool searchFocus = false, sent = false, catalogDirty = false, navDirty = true, packLoaded = false;
    bool restartNeeded = false;
    unsigned prefs = 0;
    audio::Mix levels = audio::defaults;
    float x = -1, y = -1, scale = 0, dx = 0, dy = 0;
    uint64_t sentAt = 0;
    std::string pendingScope;
    std::shared_ptr<pack::Catalog const> catalog;
    std::vector<ui::ExtraEntry> extras;
    std::vector<ui::NavRow> nav;
    std::map<std::string, Rules> drafts;
    std::set<std::string> dirtyScopes;
    ui::PackConfig packConfig;
    std::string packConfigPath;

    bool hit(float a, float b, float w, float h) const { return x >= a && x < a + w && y >= b && y < b + h; }
    bool writable() const { return state.permissions & CanWrite; }
    bool debug() const { return state.permissions & Creative; }
    bool localPage() const {
        return page == Page::Local || page == Page::Access || page == Page::Fire || page == Page::Audio;
    }
    bool rulePage() const {
        return page == Page::General || page == Page::Debug || page == Page::Item || page == Page::Presets;
    }
    bool canResetAction() const { return ui::actionAvailability(rulePage(), localPage(), writable(), conflict).reset; }
    bool canSaveAction() const { return ui::actionAvailability(rulePage(), localPage(), writable(), conflict).save; }

    pack::Item const* findItem(std::string_view id) const {
        if (!catalog || id.empty()) return nullptr;
        for (auto const& item : catalog->items)
            if (item.id == id) return &item;
        return nullptr;
    }
    pack::Item const* currentItem() const { return findItem(selectedId); }
    ui::ExtraEntry const* findExtra(std::string_view id) const {
        for (auto const& e : extras)
            if (e.id == id) return &e;
        return nullptr;
    }
    std::string scope() const { return page == Page::Item ? selectedId : std::string{}; }
    bool anyDirty() const { return !dirtyScopes.empty(); }

    void syncCatalog(bool force = false) {
        auto next = pack::view();
        if (!next) next = emptyCatalog();
        if (!force && !catalogDirty && catalog.get() == next.get()) return;
        catalog = std::move(next);
        catalogDirty = false;
        navDirty = true;
        for (auto it = drafts.begin(); it != drafts.end();) {
            if (it->first.empty()) {
                ++it;
                continue;
            }
            if (dirtyScopes.contains(it->first)) {
                if (!findItem(it->first)) {
                    conflict = true;
                    status = "正在编辑的投掷物已从注册表移除";
                    ++it;
                } else {
                    ++it;
                }
            } else {
                it = drafts.erase(it);
            }
        }
        if (page == Page::Extra && !findExtra(selectedExtraId)) page = Page::General;
    }

    void addPage(Page p, std::string const& label, std::string const& id) {
        ui::NavRow r;
        r.kind = ui::NavKind::Page;
        r.page = int(p);
        r.id = id;
        r.label = label;
        r.group = "page";
        nav.push_back(std::move(r));
    }
    void ensureNavigation() {
        syncCatalog();
        extras.clear();
        for (auto const& e : icons::entries()) extras.push_back({e.id, e.label});
        if (page == Page::Extra && !findExtra(selectedExtraId)) page = Page::General;
        nav.clear();
        addPage(Page::General, "通用设置", "general");
        if (debug()) addPage(Page::Debug, "创造测试", "debug");
        auto built = ui::buildNavigation(*catalog, extras, search);
        nav.insert(nav.end(), built.begin(), built.end());
        addPage(Page::Local, "表现与按键", "local");
        if (writable()) addPage(Page::Presets, "配置预设", "presets");
        addPage(Page::Access, "画质与无障碍", "access");
        addPage(Page::Fire, "火焰与爆炸", "fire");
        addPage(Page::Audio, "音效设置", "audio");
        addPage(Page::Packs, "包管理", "packs");
        navOffset = std::clamp(navOffset, 0, std::max(0, int(nav.size()) - int(navRows)));
    }

    Rules const& baseFor(std::string const& scopeId) const {
        if (scopeId.empty()) return state.rules;
        if (auto item = findItem(scopeId)) return item->rules;
        return state.rules;
    }
    Rules& draftFor(std::string const& scopeId) {
        auto [it, inserted] = drafts.try_emplace(scopeId);
        if (inserted) it->second = baseFor(scopeId);
        return it->second;
    }
    bool dirty(std::string const& scopeId) const { return dirtyScopes.contains(scopeId); }
    void recalcDirty(std::string const& scopeId) {
        auto it = drafts.find(scopeId);
        if (it == drafts.end() || sameRules(it->second, baseFor(scopeId)))
            dirtyScopes.erase(scopeId);
        else
            dirtyScopes.insert(scopeId);
    }
    void set(Key k, float value) {
        auto scopeId = scope();
        draftFor(scopeId)[k] = value;
        recalcDirty(scopeId);
        status.clear();
        confirm = -1;
    }
    std::vector<ui::EditorField> fieldsHere() const {
        std::vector<ui::EditorField> list;
        int rulePage = -1;
        if (page == Page::General) rulePage = General;
        else if (page == Page::Debug) rulePage = Debug;
        if (rulePage >= 0) {
            for (auto const& f : fields)
                if (int(f.page) == rulePage && rule::visibleInGeneralMenu(f.key))
                    list.push_back(globalField(f));
            return list;
        }
        if (page == Page::Item)
            if (auto item = currentItem()) list = ui::editorFields(*item);
        return list;
    }
    float defaultValue(ui::EditorField const& field) const {
        if (page == Page::Item)
            if (auto item = currentItem()) return ui::defaultValue(*item, field);
        return field.initial;
    }
    void resetField(ui::EditorField const& field) {
        if (page == Page::Item)
            if (auto item = currentItem(); item && ui::lockedField(*item, field.key)) {
                status = "烟色由粒子资源定义，不能在此修改";
                return;
            }
        set(field.key, defaultValue(field));
    }
    void resetScope() {
        auto scopeId = scope();
        if (scopeId.empty()) return;
        auto item = findItem(scopeId);
        if (!item) return;
        auto& d = draftFor(scopeId);
        d = item->defaults;
        recalcDirty(scopeId);
        status.clear();
        confirm = -1;
    }
    void refreshPageValues() {
        std::vector<ui::EditorField> list;
        if (page == Page::General || page == Page::Debug) {
            list = fieldsHere();
            auto& d = draftFor("");
            for (auto const& f : list) d[f.key] = f.initial;
            recalcDirty("");
        } else if (page == Page::Item) {
            if (auto item = currentItem()) {
                auto& d = draftFor(selectedId);
                for (auto const& f : fieldsHere())
                    if (!ui::lockedField(*item, f.key)) d[f.key] = ui::defaultValue(*item, f);
                recalcDirty(selectedId);
            }
        } else if (page == Page::Presets) {
            auto& d = draftFor("");
            for (auto const& f : fields)
                if (f.page != Debug || debug()) d[f.key] = f.initial;
            recalcDirty("");
        } else if (page == Page::Local) {
            prefs = (prefs & ~1023u) | ('B' + 768);
        } else if (page == Page::Audio) {
            levels = audio::defaults;
        } else if (page == Page::Access) {
            unsigned defaults = visual::defaults;
            prefs = (prefs & ~local::accessMask) | (defaults & local::accessMask);
        } else if (page == Page::Fire) {
            constexpr unsigned fireMask = (0x7fu << 10) | (15u << 17);
            prefs = (prefs & ~fireMask) | (visual::defaults & fireMask);
        }
        editing = dragField = confirm = -1;
    }
    void refreshScope(std::string const& scopeId) {
        drafts.erase(scopeId);
        dirtyScopes.erase(scopeId);
        if (editing >= 0) editing = -1;
        if (dragField >= 0) dragField = -1;
    }
    void reload() {
        drafts.clear();
        dirtyScopes.clear();
        version = state.revision;
        conflict = false;
        sent = false;
        pendingScope.clear();
        editing = dragField = confirm = -1;
        buffer.clear();
        searchFocus = false;
        prefs = controls ? controls->load() : 0;
        levels = audio::current();
        catalogDirty = true;
    }
    void reloadCurrentFromServer() {
        drafts.clear();
        dirtyScopes.clear();
        version = state.revision;
        conflict = false;
        editing = dragField = confirm = -1;
        catalogDirty = true;
        navDirty = true;
    }
    void slideEditor(int keyId) {
        auto list = fieldsHere();
        auto found = std::find_if(list.begin(), list.end(), [&](auto const& f) { return int(f.key) == keyId; });
        if (found == list.end() || x < sliderX - 6) return;
        if (page == Page::Item)
            if (auto item = currentItem(); item && ui::lockedField(*item, found->key)) return;
        float t = std::clamp((x - sliderX) / sliderW, 0.f, 1.f);
        float value = found->lo + std::round(t * (found->hi - found->lo) / found->step) * found->step;
        set(found->key, std::clamp(value, found->lo, found->hi));
    }
    void slideAudio(int channel) {
        if (channel < 0 || channel >= audio::FlyBy) return;
        float t = std::clamp((x - sliderX) / sliderW, 0.f, 1.f);
        levels[channel] = int(std::round(t * 100));
    }
    bool finish() {
        if (editing < 0) return true;
        if (buffer.empty()) {
            editing = -1;
            return true;
        }
        auto list = fieldsHere();
        auto found = std::find_if(list.begin(), list.end(), [&](auto const& f) { return int(f.key) == editing; });
        if (found == list.end()) {
            editing = -1;
            return true;
        }
        float value = 0;
        if (!ui::parseNumber(*found, buffer, value)) {
            status = fmt::format("请输入 {:g} - {:g}，步长 {:g}", found->lo, found->hi, found->step);
            return false;
        }
        set(found->key, value);
        editing = -1;
        buffer.clear();
        return true;
    }
    void loadPackConfig() {
        packConfig = {};
        packConfigPath.clear();
        auto root = host::root();
        std::error_code ec;
        if (!root.empty()) {
            std::array candidates{root / "config" / "packs.json", root / "packs.json"};
            for (auto const& path : candidates) {
                if (!std::filesystem::exists(path, ec) || ec) continue;
                packConfigPath = path.string();
                std::ifstream in(path, std::ios::binary | std::ios::ate);
                if (in && in.tellg() >= 0 && in.tellg() <= 65536) {
                    std::string text(size_t(in.tellg()), '\0');
                    in.seekg(0);
                    in.read(text.data(), std::streamsize(text.size()));
                    if (in) ui::parsePackConfig(text, packConfig);
                }
                break;
            }
        }
        if (!packConfig.valid) {
            packConfig = {};
            packConfig.valid = true;
        }
        packLoaded = true;
    }
    void togglePack(int index) {
        loadPackConfig();
        auto packs = ui::packStates(*pack::authority(), packConfig);
        if (index < 0 || index >= int(packs.size())) return;
        auto const& p = packs[size_t(index)];
        if (p.id == "default") {
            status = "官方默认包不能停用";
            return;
        }
        bool enabled = !p.enabled;
        bool saved = host::setEnabled(p.id, enabled);
        if (!saved) {
            loadPackConfig();
            status = "保存包配置失败";
            return;
        }
        restartNeeded = true;
        loadPackConfig();
        status = enabled ? "已启用，重启客户端后生效" : "已停用，重启客户端后生效";
    }
    void rescanPacks() {
        bool scheduled = host::rescan();
        if (!scheduled) {
            status = "无法安排重新扫描，请检查 packs 与缓存目录";
            return;
        }
        restartNeeded = true;
        loadPackConfig();
        catalogDirty = true;
        status = "已安排重新扫描，重启客户端后生效";
    }
};
Window win;
auto keyPath() { return ll::mod::NativeMod::current()->getConfigDir() / "controls.txt"; }
auto stack(IClientInstance& ci) {
    return ci.getSceneFactory().mUseClientInstanceStack ? ci.getClientSceneStack() : ci.getMainSceneStack();
}
void retire() {
    if (modal) outgoing.emplace_back(modal);
    modal.reset();
}
LL_TYPE_INSTANCE_HOOK(WorldBehind, ll::memory::HookPriority::Normal, UIScene, &UIScene::$renderGameBehind, bool) {
    {
        std::lock_guard lock(guard);
        if (modal.get() == this) return true;
        for (auto const& weak : outgoing)
            if (weak.lock().get() == this) return true;
    }
    return origin();
}
LL_TYPE_INSTANCE_HOOK(ExitHost, ll::memory::HookPriority::Normal, UIScene, &UIScene::$onScreenExit, void,
                      bool popping, bool transitions, std::shared_ptr<AbstractScene> next) {
    if (popping) {
        std::lock_guard lock(guard);
        if (modal.get() == this ||
            std::ranges::any_of(outgoing, [&](auto const& scene) { return scene.lock().get() == this; }))
            transitions = false;
    }
    origin(popping, transitions, std::move(next));
}
void send(EditOp op, std::string const& scopeId = {}, bool itemScope = false) {
    if (!win.id || win.sent) return;
    Change pkt;
    pkt.data = {};
    pkt.data.session = win.id;
    pkt.data.revision = win.version;
    pkt.data.op = op;
    pkt.data.rules = (op == EditOp::Refresh || scopeId.empty()) ? (op == EditOp::Refresh ? state.rules : win.draftFor(""))
                                                                 : win.draftFor(scopeId);
    if (itemScope && op != EditOp::Refresh)
        std::memcpy(pkt.data.itemId, scopeId.data(), std::min(scopeId.size(), size_t(127)));
    if (op != EditOp::Refresh) {
        win.sent = true;
        win.sentAt = millis();
        win.pendingScope = itemScope ? scopeId : std::string{};
        win.status = "正在等待确认…";
    }
    pkt.sendToServer();
}
bool writeLocal() {
    if (win.prefs == controls->load() && win.levels == audio::current()) return true;
    std::error_code ec;
    std::filesystem::create_directories(keyPath().parent_path(), ec);
    std::ofstream f(keyPath(), std::ios::binary | std::ios::trunc);
    f << win.prefs << '\n';
    for (int n : win.levels) f << n << ' ';
    f.close();
    if (!f) {
        win.status = "本机设置保存失败";
        return false;
    }
    *controls = win.prefs;
    audio::apply(win.levels);
    return true;
}
void save() {
    if (!win.canSaveAction()) {
        if (win.rulePage() && !win.writable()) win.status = "当前为只读权限";
        else if (win.conflict) win.status = "配置已更新，请先点击重新加载";
        return;
    }
    if (win.rulePage() && win.conflict) {
        win.status = "配置已更新，请先点击重新加载";
        return;
    }
    if (!win.finish()) return;
    win.searchFocus = false;
    bool localChanged = win.prefs != controls->load() || win.levels != audio::current();
    auto scopeId = win.scope();
    bool rulesDirty = win.rulePage() && win.dirty(scopeId);
    if (rulesDirty) {
        if (!win.writable()) {
            win.status = "只读权限，无法保存规则修改";
            return;
        }
        auto const& draft = win.draftFor(scopeId);
        if (auto why = draft.error()) {
            win.status = why;
            return;
        }
        if (!writeLocal()) return;
        send(EditOp::Apply, scopeId, win.page == Page::Item);
        return;
    }
    if (!writeLocal()) return;
    if (win.localPage()) win.status = localChanged ? "本机设置已保存" : "没有需要保存的本机修改";
    else win.status = "没有待保存的修改";
}
void click(bool right) {
    if (!win.finish()) return;
    if (win.hit(W - 34, 0, 34, 36)) {
        win.close = true;
        return;
    }
    if (win.sent) return;
    if (win.hit(contentX, H - 32, 132, 24)) {
        if (!win.canResetAction()) {
            win.status = "当前为只读权限";
            return;
        }
        if (win.conflict) {
            win.reloadCurrentFromServer();
            win.status = "已重新加载";
            return;
        }
        if (win.page == Page::Packs) {
            win.rescanPacks();
            return;
        }
        if (win.page == Page::Extra) {
            win.page = Page::General;
            win.status.clear();
            return;
        }
        win.refreshPageValues();
        return;
    }
    if (win.hit(W - 206, H - 32, 78, 24)) {
        win.close = true;
        return;
    }
    if (win.hit(W - 120, H - 32, 108, 24)) {
        if (win.canSaveAction()) save();
        return;
    }
    if (win.hit(10, 42, 198, 24)) {
        win.searchFocus = true;
        win.editing = -1;
        win.binding = false;
        if (win.search.size() && win.hit(188, 42, 20, 24)) {
            win.search.clear();
            win.navOffset = 0;
            win.navDirty = true;
        }
        return;
    }
    win.searchFocus = false;
    win.binding = false;
    win.editing = -1;
    win.dragField = -1;
    win.ensureNavigation();
    if (win.hit(0, navFirst, sideW, navRows * navRow)) {
        int row = int((win.y - navFirst) / navRow);
        int index = win.navOffset + row;
        if (index >= 0 && index < int(win.nav.size())) {
            auto const& entry = win.nav[size_t(index)];
            if (entry.kind == ui::NavKind::Page) {
                win.page = static_cast<Page>(entry.page);
                win.scroll = 0;
                win.status.clear();
                win.confirm = -1;
            } else if (entry.kind == ui::NavKind::Item) {
                win.page = Page::Item;
                win.selectedId = entry.id;
                win.scroll = 0;
                win.status.clear();
                win.confirm = -1;
            } else if (entry.kind == ui::NavKind::Extra) {
                win.page = Page::Extra;
                win.selectedExtraId = entry.id;
                win.scroll = 0;
                win.status.clear();
                win.confirm = -1;
            }
        }
        return;
    }
    if (win.page == Page::Audio) {
        for (int i = 0; i < audio::Count; ++i) {
            float y = first + i * audioRow;
            if (!win.hit(contentX, y, contentW, audioRow)) continue;
            win.status.clear();
            if (right || win.x >= resetX)
                win.levels[i] = audio::defaults[i];
            else if (i >= audio::FlyBy)
                win.levels[i] = !win.levels[i];
            else if (win.x >= sliderX - 6) {
                win.dragField = i;
                win.dragAudio = true;
                win.slideAudio(i);
            }
            return;
        }
        return;
    }
    if (win.page == Page::Fire) {
        for (int i = 0; i < 8; ++i) {
            float y = first + i * row;
            if (!win.hit(contentX, y, contentW, row - 1)) continue;
            win.status.clear();
            if (i < 7) {
                unsigned bit = 10u + unsigned(i);
                if (right)
                    win.prefs = (win.prefs & ~(1u << bit)) | (visual::defaults & (1u << bit));
                else
                    win.prefs ^= 1u << bit;
            } else {
                unsigned cur = unsigned(visual::brightness(win.prefs));
                unsigned next = right ? 15u : 1u + (cur + 1u) % 15u;
                win.prefs = (win.prefs & ~(15u << 17)) | (next << 17);
            }
            return;
        }
        return;
    }
    if (win.page == Page::Access) {
        for (int i = 0; i < 5; ++i) {
            float y = first + i * accessRow;
            if (!win.hit(contentX, y, contentW, accessRow - 1)) continue;
            win.status.clear();
            if (i == 0) {
                unsigned cur = unsigned(visual::quality(win.prefs));
                unsigned next = right ? 2u : (cur + 1u) % 3u;
                win.prefs = (win.prefs & ~(3u << 21)) | (next << 21);
            } else {
                unsigned bit = i == 1   ? local::smokeParticlesOnly
                               : i == 2 ? local::flashDark
                               : i == 3 ? local::flashNoShake
                                        : local::flashNoRing;
                if (right)
                    win.prefs &= ~bit;
                else
                    win.prefs ^= bit;
            }
            return;
        }
        return;
    }
    if (win.page == Page::Local) {
        if (win.hit(contentX, first, contentW, row)) {
            win.binding = true;
            return;
        }
        if (win.hit(contentX, first + row, contentW, row)) {
            win.prefs ^= 256;
            return;
        }
        if (win.hit(contentX, first + 2 * row, contentW, row)) {
            win.prefs ^= 512;
            return;
        }
        return;
    }
    if (win.page == Page::Packs) {
        if (win.hit(contentX, 104, 150, 24)) {
            win.rescanPacks();
            return;
        }
        win.loadPackConfig();
        auto packs = ui::packStates(*pack::authority(), win.packConfig);
        for (int i = 0; i < packVisibleRows() && i + win.packScroll < int(packs.size()); ++i) {
            float y = packListFirst() + i * packRowHeight();
            if (win.hit(contentX, y + 3, contentW, packRowHeight() - 6)) {
                win.togglePack(i + win.packScroll);
                return;
            }
        }
        return;
    }
    if (win.page == Page::Presets) {
        if (!win.writable() || win.conflict) return;
        for (int i = 0; i < 7; ++i) {
            float y = first + i * row;
            if (!win.hit(contentX, y, contentW, row - 2)) continue;
            if (i == 6 && !(state.permissions & Local)) return;
            if (i < 4) {
                auto r = preset(i);
                for (auto f : fields)
                    if (f.page != Debug || win.debug()) win.set(f.key, r[f.key]);
                win.status = "预设已载入，点击应用并保存";
                return;
            }
            if (win.dirty("")) {
                win.status = "请先保存或取消当前修改";
                return;
            }
            if (win.confirm != i) {
                win.confirm = i;
                win.status = "再次点击该行确认操作";
                return;
            }
            win.confirm = -1;
            send(i == 4 ? EditOp::Export : i == 5 ? EditOp::Import : EditOp::Template);
            return;
        }
        return;
    }
    if (win.page != Page::General && win.page != Page::Debug && win.page != Page::Item) return;
    auto list = win.fieldsHere();
    int visible = int(rows);
    if (list.empty()) return;
    win.scroll = std::clamp(win.scroll, 0, std::max(0, int(list.size()) - visible));
    if (win.hit(W - 22, first, 18, row * rows)) {
        win.scroll = std::clamp(int((win.y - first) / (row * rows) * list.size()), 0, std::max(0, int(list.size()) - visible));
        return;
    }
    if (!win.writable() || win.conflict) {
        win.status = "当前为只读权限";
        return;
    }
    for (int i = 0; i < visible && i + win.scroll < int(list.size()); ++i) {
        auto const& f = list[size_t(i + win.scroll)];
        float y = first + row * i;
        if (!win.hit(contentX, y, contentW, row - 1)) continue;
        win.status.clear();
        if (win.page == Page::Item)
            if (auto item = win.currentItem(); item && ui::lockedField(*item, f.key)) {
                win.status = "烟色由粒子资源定义，不能在此修改";
                return;
            }
        if (right || win.x >= resetX) {
            win.resetField(f);
            return;
        }
        if (f.toggle()) {
            win.set(f.key, win.draftFor(win.scope())[f.key] >= .5f ? 0.f : 1.f);
        } else if (f.choice()) {
            win.set(f.key, ui::stepValue(f, win.draftFor(win.scope())[f.key], 1));
        } else if (f.kind == ui::Control::Number) {
            win.editing = int(f.key);
            win.buffer.clear();
            win.status = fmt::format("输入数值 · 步长 {:g} · 回车确认", f.step);
        } else if (win.x >= valueX && win.x < resetX - 4) {
            win.editing = int(f.key);
            win.buffer.clear();
            win.status = fmt::format("输入数值 · 步长 {:g} · 回车确认", f.step);
        } else if (win.x >= sliderX - 6) {
            win.dragField = int(f.key);
            win.dragAudio = false;
            win.slideEditor(win.dragField);
        }
        return;
    }
}
Color rgb(int c) { return {((c >> 16) & 255) / 255.f, ((c >> 8) & 255) / 255.f, (c & 255) / 255.f, 1.f}; }
Font* fontFor(FontHandle const& handle) {
    if (!handle.mIsDummyHandle) {
        auto repo = static_cast<Bedrock::NonOwnerPointer<FontRepository> const&>(handle.mFontRepository);
        if (repo) {
            auto& fonts = static_cast<std::vector<gsl::not_null<std::shared_ptr<Font>>> const&>(repo->mLoadedFonts);
            if (handle.mFontId < fonts.size()) return fonts[handle.mFontId].get().get();
        }
    }
    return static_cast<std::shared_ptr<Font> const&>(handle.mDefaultFont).get();
}
std::string itemLabel(pack::Item const& item) { return item.name.empty() ? item.id : item.name; }
std::string pageTitle() {
    switch (win.page) {
    case Page::General: return "通用设置";
    case Page::Debug: return "创造测试";
    case Page::Local: return "表现与按键";
    case Page::Presets: return "配置预设";
    case Page::Access: return "画质与无障碍";
    case Page::Fire: return "火焰与爆炸";
    case Page::Audio: return "音效设置";
    case Page::Packs: return "Throw Pack 包管理";
    case Page::Item: {
        if (auto item = win.currentItem()) return itemLabel(*item);
        return "投掷物";
    }
    case Page::Extra: {
        if (auto extra = win.findExtra(win.selectedExtraId)) return extra->label;
        return "附属菜单";
    }
    }
    return "投掷物设置";
}
std::string pageHint() {
    switch (win.page) {
    case Page::General:
        return win.writable() ? "管理物品消耗、作用对象和世界保护" : "只读视图 · 当前连接不能修改世界规则";
    case Page::Debug:
        return win.writable() ? "仅对当前有权限的创造玩家生效" : "只读视图 · 当前连接不能修改测试选项";
    case Page::Local: return "仅保存在本机，不改变世界规则";
    case Page::Presets: return "载入预设后继续调整，保存后生效";
    case Page::Access: return "仅本机生效 · 画质、粒子回退与闪光无障碍";
    case Page::Fire: return "仅本机生效 · 点击调整，右键恢复默认";
    case Page::Audio: return "仅本机生效 · 拖动调音量，右键恢复默认";
    case Page::Packs: return "管理本机包目录、启用状态与重新扫描";
    case Page::Item:
        return win.writable() ? "由注册表生成 · 修改只写入当前投掷物" : "只读视图 · 当前连接不能修改此投掷物";
    case Page::Extra: return "附属通过客户端 SDK 注册的扩展菜单";
    }
    return {};
}
std::string pageGlyph(Page p) {
    switch (p) {
    case Page::General: return "//";
    case Page::Debug: return "++";
    case Page::Local: return "KB";
    case Page::Presets: return "PS";
    case Page::Access: return "A11Y";
    case Page::Fire: return "FX";
    case Page::Audio: return "S";
    case Page::Packs: return "PK";
    default: return "<>";
    }
}
std::string displayValue(ui::EditorField const& field, float v) {
    if (field.choice()) {
        if (field.key == smokeFollow) return v >= .5f ? "跟随弹体" : "固定爆点";
        if (field.key == curve) {
            int i = std::clamp(int(std::lround(v)), 0, int(curves.size()) - 1);
            return curves[size_t(i)];
        }
        if (field.key == tint || field.control.find("color") != std::string::npos) {
            int i = std::clamp(int(std::lround(v)), 0, int(paint.size()) - 1);
            return paint[size_t(i)];
        }
    }
    return ui::formatNumber(v);
}
int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
bool parseHexColor(std::string_view text, int& output) {
    if (text.size() != 4 && text.size() != 5 && text.size() != 7 && text.size() != 9) return false;
    if (text[0] != '#') return false;
    for (size_t i = 1; i < text.size(); ++i)
        if (hexDigit(text[i]) < 0) return false;
    auto pair = [&](size_t at) { return hexDigit(text[at]) * 16 + hexDigit(text[at + 1]); };
    if (text.size() == 4 || text.size() == 5) {
        int r = hexDigit(text[1]), g = hexDigit(text[2]), b = hexDigit(text[3]);
        output = (r * 17 << 16) | (g * 17 << 8) | (b * 17);
    } else {
        output = (pair(1) << 16) | (pair(3) << 8) | pair(5);
    }
    return true;
}

struct Canvas {
    MinecraftUIRenderContext& ctx;
    Font& font;
    float s, ox, oy;
    RectangleArea rect(float x, float y, float w, float h) const {
        return {ox + x * s, ox + (x + w) * s, oy + y * s, oy + (y + h) * s};
    }
    void box(float x, float y, float w, float h, int c, float alpha = 1) {
        if (w > 0 && h > 0) ctx.fillRectangle(rect(x, y, w, h), rgb(c), alpha);
    }
    void flush() { ctx.flushImages(rgb(0xffffff), 1.f, HashedString{"ui_fillColor"}); }
    void text(float x, float y, float w, std::string str, int c = ink, float size = 1, bool center = false) {
        auto align = center ? ::ui::TextAlignment::Center : ::ui::TextAlignment::Left;
        TextMeasureData measure{size * s, 0.f, false, false, false, align};
        CaretMeasureData caret{-1, false};
        ctx.drawText(font, rect(x, y, w, 15 * size), std::move(str), rgb(c), 1.f, align, measure, caret);
    }
    std::string tooltip{};
    float tipY = 0;

    // Measure using the same font and UI scale as drawText. Split only between UTF-8 code points.
    size_t prefix(std::string const& label, float width, float size, std::string const& suffix = {}) {
        auto fits = [&](std::string const& part) {
            return ctx.getLineLength(font, part, size * s, false) <= width * s;
        };
        if (fits(label)) return label.size();
        size_t lo = 0, hi = label.size();
        while (lo + 1 < hi) {
            size_t mid = (lo + hi) / 2;
            while (mid > lo && (static_cast<unsigned char>(label[mid]) & 0xc0) == 0x80) --mid;
            if (mid == lo) break;
            if (fits(label.substr(0, mid) + suffix)) lo = mid;
            else hi = mid;
        }
        return lo;
    }
    void label(float x, float y, float width, std::string value, int color, float size, bool center = false) {
        auto n = prefix(value, width, size, "…");
        if (n < value.size()) {
            if (win.hit(x, y - 4, width, 20)) {
                tooltip = value;
                tipY = y;
            }
            value = value.substr(0, n) + "…";
        }
        text(x, y, width, std::move(value), color, size, center);
    }
    void drawTooltip() {
        if (tooltip.empty()) return;
        std::vector<std::string> lines;
        while (!tooltip.empty()) {
            size_t n = prefix(tooltip, contentW - 16, .9f);
            if (!n) break;
            lines.push_back(tooltip.substr(0, n));
            tooltip.erase(0, n);
        }
        float height = 14.f * lines.size() + 8;
        float y = tipY > H / 2 ? tipY - height - 6 : tipY + 18;
        box(contentX, y, contentW, height, edge);
        box(contentX + 1, y + 1, contentW - 2, height - 2, base);
        for (auto const& line : lines) {
            text(contentX + 8, y + 4, contentW - 16, line, ink, .9f);
            y += 14;
        }
        flush();
        ctx.flushText(0.f, std::nullopt);
    }
    void chip(float x, float y, float w, std::string label, bool primary = false, float h = 22, bool enabled = true) {
        bool over = enabled && win.hit(x, y, w, h);
        int fill = !enabled ? 0x18232d : primary ? (over ? 0xa0f8db : accent) : (over ? hover : edge);
        box(x, y, w, h, fill);
        text(x, y + (h - 12) * .5f, w, std::move(label), !enabled ? muted : primary ? base : ink, .92f, true);
    }
    void toggle(float x, float y, bool on, bool enabled = true) {
        box(x, y + 2, 30, 12, on ? (enabled ? accent : 0x365e57) : edge);
        box(on ? x + 20 : x + 2, y + 4, 8, 8, on ? (enabled ? base : 0xa8c1bb) : muted);
    }
    void icon(std::string const& id, float x, float y, float side) {
        flush();
        if (!icons::draw(ctx, id, ox + x * s, oy + y * s, side * s))
            box(x, y, side, side, hover);
        ctx.flushImages(rgb(0xffffff), 1.f, HashedString{"ui_textured"});
    }
    void drawShell() {
        box(-ox / s, -oy / s, W + 2 * ox / s, H + 2 * oy / s, 0x05080f, .55f);
        box(3, 4, W, H, 0x03060b, .4f);
        box(0, 0, W, H, 0x141e28, .98f);
        box(0, 0, W, 35, 0x0d151f);
        box(0, 35, sideW, H - 35, base);
        box(0, 0, 4, 35, accent);
        box(sideW, 0, 1, H, edge);
        box(0, 35, W, 1, edge);
        box(0, H - 40, W, 1, edge);
        text(14, 10, 196, "BEDROCK THROW", ink, 1.24f);
        label(contentX, 11, W - 300 - contentX - 8, pageTitle(), ink, 1.03f);
        auto source = state.permissions & Local ? "本地世界" : "独立服务器";
        auto mode = win.writable() ? "可编辑" : "只读";
        text(W - 300, 12, 260, fmt::format("{}  /  {}", source, mode), win.writable() ? accent : orange, .9f, true);
        text(W - 34, 9, 26, "X", win.hit(W - 34, 0, 34, 35) ? orange : muted, 1.08f, true);
    }
    void drawSidebar() {
        win.ensureNavigation();
        box(10, 42, 198, 24, win.searchFocus ? 0x263e4b : 0x0d151f);
        box(10, 65, 198, 1, win.searchFocus ? accent : edge);
        if (win.search.empty())
            text(18, 48, 166, "搜索名称 / ID / 包", muted, .87f);
        else
            label(18, 48, 166, win.search, ink, .9f);
        if (!win.search.empty()) text(188, 48, 16, "x", win.hit(188, 42, 20, 24) ? orange : muted, .85f, true);
        for (int i = 0; i < int(navRows) && i + win.navOffset < int(win.nav.size()); ++i) {
            auto const& entry = win.nav[size_t(i + win.navOffset)];
            float y = navFirst + i * navRow;
            bool over = win.hit(0, y, sideW, navRow);
            bool active = (entry.kind == ui::NavKind::Page && win.page == static_cast<Page>(entry.page)) ||
                          (entry.kind == ui::NavKind::Item && win.page == Page::Item && win.selectedId == entry.id) ||
                          (entry.kind == ui::NavKind::Extra && win.page == Page::Extra && win.selectedExtraId == entry.id);
            if (entry.kind == ui::NavKind::Header) {
                label(14, y + 6, 186, fmt::format("{}  ·  {}", entry.label, entry.count), accent, .76f);
                box(14, y + navRow - 2, 188, 1, 0x243442, .75f);
                continue;
            }
            if (active || over) box(6, y + 1, 198, navRow - 2, active ? 0x224239 : hover);
            if (active) box(6, y + 1, 2, navRow - 2, accent);
            if (entry.kind == ui::NavKind::Page) {
                auto p = static_cast<Page>(entry.page);
                text(14, y + 6, 24, pageGlyph(p), active ? accent : muted, .78f);
                label(39, y + 5, 160, entry.label, active ? accent : ink, .89f);
            } else if (entry.kind == ui::NavKind::Item) {
                std::string id = entry.id;
                icon(id, 12, y + 2, 19);
                label(38, y + 5, 160, entry.label, active ? accent : ink, .88f);
                if (win.dirty(id)) box(199, y + 9, 4, 4, orange);
            } else {
                icon(entry.id, 12, y + 2, 19);
                label(38, y + 5, 160, entry.label, active ? accent : ink, .88f);
            }
        }
        if (win.nav.size() > size_t(navRows)) {
            float h = navRows * navRow;
            box(sideW - 8, navFirst, 3, h, edge);
            float th = std::max(20.f, h * navRows / win.nav.size());
            box(sideW - 8, navFirst + (h - th) * win.navOffset / std::max(1.f, float(win.nav.size() - navRows)), 3, th,
                accent);
        }
        text(12, 426, 194, "v" BT_VERSION, muted, .86f);
        text(12, 441, 194, fmt::format("ALT + {}  /  ESC 关闭", char(win.prefs & 255)), muted, .78f);
    }
    void drawHeaderHint() {
        box(0, 35, W, 1, edge);
        label(contentX, 44, contentW, pageTitle(), ink, 1.13f);
        label(contentX, 64, contentW, pageHint(), muted, .84f);
        box(contentX, 88, contentW, 1, 0x2b3c49);
    }
    void drawFields() {
        drawHeaderHint();
        auto list = win.fieldsHere();
        if (win.page == Page::Item && !win.currentItem()) {
            box(contentX, first, contentW, 190, base);
            text(contentX + 16, first + 28, contentW - 32, "该项已不在当前注册表中", orange, 1.f, true);
            text(contentX + 16, first + 52, contentW - 32, "等待服务端同步或重新选择投掷物", muted, .88f, true);
            return;
        }
        if (list.empty()) {
            box(contentX, first, contentW, 160, base);
            text(contentX + 16, first + 34, contentW - 32, "此页没有可编辑属性", muted, 1.f, true);
            return;
        }
        win.scroll = std::clamp(win.scroll, 0, std::max(0, int(list.size()) - int(rows)));
        auto scopeId = win.scope();
        auto const& pristine = win.baseFor(scopeId);
        auto draftIt = win.drafts.find(scopeId);
        auto* item = win.page == Page::Item ? win.currentItem() : nullptr;
        auto colorStatus = item ? ui::smokeColorStatus(*item) : ui::SmokeColorStatus{};
        bool pageEditable = win.writable() && !win.conflict;
        for (int i = 0; i < int(rows) && i + win.scroll < int(list.size()); ++i) {
            auto const& f = list[size_t(i + win.scroll)];
            float v = draftIt == win.drafts.end() ? pristine[f.key] : draftIt->second[f.key];
            bool changed = !sameNumber(v, pristine[f.key]);
            bool locked = item && ui::lockedField(*item, f.key);
            bool interactive = pageEditable && !locked;
            bool customColor = locked && f.key == tint && colorStatus.particle;
            std::string valueText = displayValue(f, v);
            if (customColor)
                valueText = colorStatus.custom ? fmt::format("自定义色 {}", colorStatus.value) : "粒子定义色";
            float y = first + i * row;
            int absolute = i + win.scroll;
            if (absolute > 0 && list[size_t(absolute - 1)].group != f.group)
                box(contentX, y - 1, contentW, 1, edge);
            bool over = interactive && win.hit(contentX, y, contentW, row - 1);
            box(contentX, y, contentW, row - 1, over ? hover : i % 2 ? 0x192531 : 0x1c2a37);
            float labelRight = f.toggle() ? 588.f : sliderX;
            label(contentX + 8, y + 6, labelRight - contentX - 16, f.label, changed ? orange : ink, .9f);
            int stateColor = interactive ? accent : muted;
            if (f.toggle()) {
                text(588, y + 6, 36, v >= .5f ? "开" : "关", v >= .5f ? stateColor : muted, .87f, true);
                toggle(630, y + 4, v >= .5f, interactive);
            } else if (f.choice()) {
                box(sliderX, y + 3, 184, 16, interactive ? 0x111a24 : base);
                if (interactive)
                    text(sliderX, y + 6, 184, fmt::format("<   {}   >", valueText), accent, .91f, true);
                else {
                    int swatch = 0;
                    if (customColor && colorStatus.custom && parseHexColor(colorStatus.value, swatch))
                        box(sliderX + 24, y + 6, 10, 10, swatch);
                    text(sliderX, y + 6, 184, valueText, customColor ? accent : muted, customColor ? .86f : .89f, true);
                }
            } else if (f.kind == ui::Control::Number) {
                box(sliderX, y + 3, 184, 16, win.editing == int(f.key) ? 0x315647 : base);
                auto label = win.editing == int(f.key) ? win.buffer + "_" : valueText;
                text(sliderX, y + 6, 184, label, stateColor, .92f, true);
            } else {
                float t = std::clamp((v - f.lo) / std::max(1e-6f, f.hi - f.lo), 0.f, 1.f);
                box(sliderX, y + 11, sliderW, 2, edge);
                box(sliderX, y + 11, sliderW * t, 2, interactive ? accent : 0x476c67);
                if (interactive) box(sliderX + sliderW * t - 2, y + 7, 4, 10, win.dragField == int(f.key) ? orange : ink);
                box(valueX, y + 3, valueW, 16, win.editing == int(f.key) ? 0x315647 : base);
                auto label = win.editing == int(f.key) ? win.buffer + "_" : valueText;
                text(valueX, y + 6, valueW, label, stateColor, .9f, true);
            }
            if (interactive) text(resetX, y + 6, 28, "R", over ? accent : muted, .82f, true);
        }
        if (list.size() > rows) {
            float h = row * rows;
            box(W - 16, first, 3, h, edge);
            float th = std::max(18.f, h * rows / list.size());
            float ty = first + (h - th) * win.scroll / std::max(1.f, float(list.size() - rows));
            box(W - 16, ty, 3, th, accent);
        }
    }
    void drawAudio() {
        drawHeaderHint();
        auto current = audio::current();
        for (int i = 0; i < audio::Count; ++i) {
            float y = first + i * audioRow;
            bool over = win.hit(contentX, y, contentW, audioRow);
            auto val = win.levels[i];
            box(contentX, y, contentW, audioRow - 1, over ? hover : i % 2 ? 0x192531 : 0x1c2a37);
            text(contentX + 8, y + 5, 190, channels[i], val == current[i] ? ink : orange, .88f);
            if (i >= audio::FlyBy) {
                text(580, y + 5, 44, val ? "开" : "关", val ? accent : muted, .85f, true);
                toggle(630, y + 3, val != 0);
            } else {
                float w = sliderW * std::clamp(val, 0, 100) * .01f;
                box(sliderX, y + 9, sliderW, 2, edge);
                box(sliderX, y + 9, w, 2, accent);
                box(sliderX + w - 2, y + 5, 4, 10, win.dragAudio && win.dragField == i ? orange : ink);
                text(valueX, y + 5, 58, fmt::format("{}%", val), accent, .88f, true);
            }
            text(resetX, y + 5, 28, "R", over ? accent : muted, .8f, true);
        }
    }
    void drawFire() {
        drawHeaderHint();
        for (int i = 0; i < 8; ++i) {
            float y = first + i * row;
            bool over = win.hit(contentX, y, contentW, row - 1);
            box(contentX, y, contentW, row - 1, over ? hover : i % 2 ? 0x192531 : 0x1c2a37);
            text(contentX + 8, y + 6, 300, options[i], ink, .9f);
            if (i < 7) {
                bool on = win.prefs & (1u << (10 + i));
                text(580, y + 6, 44, on ? "开" : "关", on ? accent : muted, .86f, true);
                toggle(630, y + 4, on);
            } else {
                text(sliderX, y + 6, 184, fmt::format("<   {}   >", visual::brightness(win.prefs)), accent, .9f, true);
            }
            text(resetX, y + 6, 28, "R", over ? accent : muted, .8f, true);
        }
    }
    void drawAccess() {
        drawHeaderHint();
        auto smoke = smokeview::status();
        for (int i = 0; i < 5; ++i) {
            float y = first + i * accessRow;
            bool over = win.hit(contentX, y, contentW, accessRow - 1);
            box(contentX, y, contentW, accessRow - 1, over ? hover : i % 2 ? 0x192531 : 0x1c2a37);
            text(contentX + 8, y + 7, 280, accessOptions[i], ink, .9f);
            if (i == 0) {
                int q = std::clamp(visual::quality(win.prefs), 0, 2);
                text(sliderX, y + 7, 184, fmt::format("<   {}   >", qualities[size_t(q)]), accent, .9f, true);
            } else {
                bool on = false;
                if (i == 1) on = local::particlesOnly(win.prefs);
                else if (i == 2) on = local::darkFlash(win.prefs);
                else if (i == 3) on = local::noShake(win.prefs);
                else on = local::noRing(win.prefs);
                text(580, y + 7, 44, on ? "开" : "关", on ? accent : muted, .86f, true);
                toggle(630, y + 5, on);
            }
            text(resetX, y + 7, 28, "R", over ? accent : muted, .8f, true);
        }
        float note = first + 5 * accessRow + 4;
        auto const* smokeMode = smoke.fallback || smoke.particlesOnly ? "标准粒子模式" : "体素混合";
        text(contentX + 4, note, contentW - 8,
             fmt::format("烟雾：{} · 烟团 {} · 采样 {}", smokeMode, smoke.volumes, smoke.samples), muted, .82f);
        auto const* flashAudio = flashaudio::nativeHooks() ? "内存战斗音已接管 · 其余保持原音量"
                                                           : "内存战斗音未接管 · 仅本模组音效生效";
        text(contentX + 4, note + 16, contentW - 8, fmt::format("闪光音频：{}", flashAudio), muted, .82f);
        text(contentX + 4, note + 32, contentW - 8, "画质与无障碍仅保存在本机 controls.txt，震颤仅作用于屏幕边缘。",
             muted, .8f);
    }
    void drawLocal() {
        drawHeaderHint();
        static constexpr std::array labels{"面板快捷键", "拉环惯性摆动", "蓄力提示"};
        for (int i = 0; i < 3; ++i) {
            float y = first + i * row;
            bool over = win.hit(contentX, y, contentW, row - 1);
            box(contentX, y, contentW, row - 1, over ? hover : i % 2 ? 0x192531 : 0x1c2a37);
            text(contentX + 8, y + 6, 210, labels[i], ink, .9f);
            if (i == 0)
                text(470, y + 6, 190, win.binding ? "按下 A 到 Z 绑定" : fmt::format("ALT + {}", char(win.prefs & 255)),
                     accent, .9f, true);
            else
                toggle(630, y + 4, win.prefs & (i == 1 ? 256u : 512u));
            text(resetX, y + 6, 28, "R", over ? accent : muted, .8f, true);
        }
        text(contentX + 4, first + 4 * row, contentW - 8, "快捷键和表现选项仅保存在本机 controls.txt，不写入世界规则。", muted, .84f);
    }
    void drawPresets() {
        drawHeaderHint();
        for (int i = 0; i < 7; ++i) {
            float y = first + i * row;
            bool over = win.hit(contentX, y, contentW, row - 2);
            box(contentX, y, contentW, row - 2, over ? hover : i % 2 ? 0x192531 : 0x1c2a37);
            text(contentX + 10, y + 6, contentW - 55, presets[i], win.confirm == i ? orange : ink, .9f);
            text(W - 38, y + 6, 20, ">", accent, .9f, true);
        }
    }
    void drawPacks() {
        drawHeaderHint();
        win.syncCatalog();
        if (!win.packLoaded) win.loadPackConfig();
        chip(contentX, 104, 150, "重新扫描包目录", false, 24);
        auto localPacks = pack::authority();
        auto note = win.restartNeeded
                        ? "已更改包配置，重启客户端后生效"
                        : (!localPacks->warnings.empty()
                               ? fmt::format("本机操作 · 编译警告 {} 条", localPacks->warnings.size())
                               : "仅本机 · 重启客户端后生效");
        text(contentX + 160, 110, contentW - 160, note, win.restartNeeded ? orange : muted, .8f);
        auto packs = ui::packStates(*pack::authority(), win.packConfig);
        win.packScroll = std::clamp(win.packScroll, 0, std::max(0, int(packs.size()) - packVisibleRows()));
        if (packs.empty()) {
            box(contentX, packListFirst(), contentW, 150, base);
            text(contentX + 12, packListFirst() + 42, contentW - 24, "未发现已编译的 Throw Pack", muted, .95f, true);
            return;
        }
        for (int i = 0; i < packVisibleRows() && i + win.packScroll < int(packs.size()); ++i) {
            auto const& p = packs[size_t(i + win.packScroll)];
            float y = packListFirst() + i * packRowHeight();
            bool over = win.hit(contentX, y + 3, contentW, packRowHeight() - 6);
            box(contentX, y + 3, contentW, packRowHeight() - 6, over ? hover : i % 2 ? 0x192531 : 0x1c2a37);
            if (over) box(contentX, y + 3, 2, packRowHeight() - 6, accent);
            std::string sub = p.id;
            if (!p.version.empty()) sub += "  v" + p.version;
            label(contentX + 10, y + 8, 300, p.name, p.enabled ? ink : muted, .95f);
            label(contentX + 10, y + 26, 310, p.description.empty() ? sub : p.description, muted, .78f);
            if (p.id == "default")
                chip(contentX + contentW - 128, y + 12, 118, "内置包", true);
            else
                chip(contentX + contentW - 128, y + 12, 118, p.enabled ? "已启用" : "已停用", p.enabled);
        }
        if (packs.size() > size_t(packVisibleRows())) {
            float h = packRowHeight() * packVisibleRows();
            box(W - 16, packListFirst(), 3, h, edge);
            float th = std::max(20.f, h * packVisibleRows() / packs.size());
            float ty = packListFirst() + (h - th) * win.packScroll / std::max(1.f, float(packs.size() - packVisibleRows()));
            box(W - 16, ty, 3, th, accent);
        }
    }
    void drawExtra() {
        drawHeaderHint();
        auto extra = win.findExtra(win.selectedExtraId);
        box(contentX, first, contentW, 210, base);
        if (!extra) {
            text(contentX + 12, first + 40, contentW - 24, "该附属菜单项已注销", muted, .95f, true);
            return;
        }
        icon(extra->id, contentX + (contentW - 72) * .5f, first + 24, 72);
        label(contentX + 12, first + 112, contentW - 24, extra->label, accent, 1.12f, true);
        label(contentX + 12, first + 136, contentW - 24, extra->id, muted, .84f, true);
        text(contentX + 12, first + 164, contentW - 24, "由附属模组提供图标与条目；保留现有 C SDK 行为", muted, .82f, true);
    }
    void drawFooter() {
        bool localDirty = win.prefs != controls->load() || win.levels != audio::current();
        bool canReset = win.canResetAction();
        bool canSave = win.canSaveAction();
        std::string resetLabel = win.conflict              ? "重新加载"
                                 : win.page == Page::Packs     ? "重新扫描"
                                 : win.page == Page::Extra     ? "返回通用"
                                 : win.page == Page::Presets   ? "恢复默认规则"
                                 : win.page == Page::Item      ? "重置本物品"
                                                               : "重置本页";
        std::string saveLabel = win.conflict                    ? "请先重新加载"
                                : win.rulePage() && !win.writable() ? "只读模式"
                                : win.page == Page::Packs           ? "仅本机操作"
                                : win.page == Page::Extra           ? "无保存项"
                                                                    : "应用并保存";
        chip(contentX, H - 32, 132, resetLabel, false, 22, canReset);
        chip(W - 206, H - 32, 78, "关闭");
        chip(W - 120, H - 32, 108, saveLabel, canSave, 24, canSave);
        auto scopeId = win.scope();
        bool changed = win.rulePage() && win.dirty(scopeId);
        std::string status = win.status;
        int color = orange;
        if (status.empty()) {
            if (win.conflict) {
                status = "存在冲突，先重新加载";
                color = bad;
            } else if (win.rulePage() && !win.writable()) {
                status = "只读模式 · 仅可查看";
                color = muted;
            } else if (changed) {
                status = win.page == Page::Item ? "本物品有未保存修改" : "有未保存的修改";
            } else if (localDirty) {
                status = "本机设置未保存";
            } else if (win.page == Page::Packs) {
                status = "本机包操作即时写入配置";
                color = muted;
            } else if (win.page == Page::Extra) {
                status = "由附属模组提供";
                color = muted;
            } else if (win.localPage()) {
                status = "点击或拖动调整 · 右键重置";
                color = muted;
            } else {
                status = "滚轮翻页 · 右键重置";
                color = muted;
            }
        }
        label(contentX + 139, H - 26, 139, status, color, .77f, true);
    }
    void draw() {
        drawShell();
        drawSidebar();
        switch (win.page) {
        case Page::General:
        case Page::Debug:
        case Page::Item: drawFields(); break;
        case Page::Local: drawLocal(); break;
        case Page::Presets: drawPresets(); break;
        case Page::Access: drawAccess(); break;
        case Page::Fire: drawFire(); break;
        case Page::Audio: drawAudio(); break;
        case Page::Packs: drawPacks(); break;
        case Page::Extra: drawExtra(); break;
        }
        drawFooter();
        flush();
        ctx.flushText(0.f, std::nullopt);
        drawTooltip();
    }
};
void drawCharge(ll::event::AfterUIRenderEvent& e) {
    std::lock_guard lock(guard);
    if (!chargeAt || millis() - chargeAt > 350 || modal || win.queued) return;
    auto& view = e.screenView();
    auto& ctx = e.uiRenderContext();
    if (view.getScreenName() != "hud_screen" || ctx.mClient.getTopScreenName() != "hud_screen") return;
    auto handle = ctx.mClient.getMinecraftGame_DEPRECATED().getFontRepository()->getFontFromFontType("default");
    auto* font = fontFor(handle);
    if (!font) return;
    glm::vec2 size = view.mSize;
    std::string line = "§e" + std::string(charge.filled, '|') + "§8" + std::string(16 - charge.filled, '|');
    if (charge.fuseTicksLeft) line += fmt::format("  §c{:.1f}s", charge.fuseTicksLeft / 20.f);
    // Leave the hotbar item-name popup and the survival status rows clear.
    Canvas{ctx, *font, 1.f, 0, 0}.text(0, size.y - 59, size.x, std::move(line), ink, 1.f, true);
    ctx.flushText(0.f, std::nullopt);
}
void renderFrame(ll::event::BeforeUIRenderEvent& e) {
    std::lock_guard lock(guard);
    std::erase_if(outgoing, [](auto const& weak) { return weak.expired(); });
    auto matches = [&](auto const& scene) {
        return scene && static_cast<UIScene*>(scene.get())->mScreenView.get() == &e.screenView();
    };
    for (auto const& weak : outgoing)
        if (matches(weak.lock())) {
            auto& view = e.screenView();
            if (auto* tree = view.mVisualTree.get(); tree && tree->mRootControl) {
                tree->mRootControl->mPropagateAlpha = true;
                tree->mRootControl->mAlpha = 0.f;
            }
            for (auto const& control : *view.mRenderableControls)
                if (control) control->mAlpha = 0.f;
            return;
        }
    if (!win.queued && !modal) return;
    auto& ctx = e.uiRenderContext();
    auto& ci = ctx.mClient;
    if (win.queued) {
        win.queued = false;
        if (!ci.getLocalPlayer()) return;
        modal = ci.getSceneFactory().createCommonDialogInfoScreen("BedrockThrow", "");
        if (!modal) return;
        stack(ci)->pushScreen(modal, false);
        return;
    }
    if (!modal) return;
    bool ownView = matches(modal);
    if (ownView) e.cancel();
    if (stack(ci)->getTopScene() != modal.get()) {
        if (win.scale > 0 && std::ranges::none_of(stack(ci)->getScreenStackView(), [](auto const& entry) {
                return entry.mScene.get() == modal.get();
            })) {
            retire();
            win = {};
        }
        return;
    }
    if (!ownView) return;
    auto* view = &e.screenView();
    if (win.close) {
        stack(ci)->schedulePopScreen(1);
        retire();
        win = {};
        return;
    }
    if (win.sent && millis() - win.sentAt > 4000) {
        win.sent = false;
        win.status = "未收到回执，可检查连接后重试";
    }
    glm::vec2 size = view->mSize;
    float scale = std::min(size.x / (W + 36), size.y / (H + 30));
    if (!(scale > 0)) return;
    float x = (size.x - W * scale) * .5f, y = (size.y - H * scale) * .5f;
    win.scale = ci.getGuiData()->mInvGuiScale / scale;
    win.dx = x / scale;
    win.dy = y / scale;
    auto handle = ci.getMinecraftGame_DEPRECATED().getFontRepository()->getFontFromFontType("default");
    if (auto* font = fontFor(handle)) Canvas{ctx, *font, scale, x, y}.draw();
}
} // namespace

void load(std::atomic<unsigned>& prefs) {
    controls = &prefs;
    unsigned n;
    std::ifstream config(keyPath());
    if ((config >> n) && (n & 255) >= 'A' && (n & 255) <= 'Z') {
        if (n < 1024) n |= visual::defaults;
        if (local::valid(n)) prefs = n;
        audio::Mix levels{};
        for (int i = 0; i < audio::Count; ++i)
            if (!(config >> levels[i]) || levels[i] < 0 || levels[i] > (i >= audio::FlyBy ? 1 : 100)) return;
        audio::apply(levels);
    }
}
bool enable() {
    if (WorldBehind::hook() != 0) return false;
    if (ExitHost::hook() != 0) {
        WorldBehind::unhook();
        return false;
    }
    if (!icons::enable()) {
        ExitHost::unhook();
        WorldBehind::unhook();
        return false;
    }
    hooksInstalled = true;
    render = ll::event::EventBus::getInstance().emplaceListener<ll::event::BeforeUIRenderEvent>(renderFrame);
    hudRender = ll::event::EventBus::getInstance().emplaceListener<ll::event::AfterUIRenderEvent>(drawCharge);
    if (render && hudRender) return true;
    disable();
    return false;
}
void trackCharge(uint32_t session, uint32_t action) {
    std::lock_guard lock(guard);
    charge = {session, action, 0, 0};
    chargeAt = 0;
}
void leave() {
    std::lock_guard lock(guard);
    trackCharge(0, 0);
    retire();
    win = {};
    state = {};
    icons::refresh();
}
void disable() {
    for (auto* listener : {&render, &hudRender}) {
        if (*listener) ll::event::EventBus::getInstance().removeListener(*listener);
        listener->reset();
    }
    if (hooksInstalled) {
        hooksInstalled = false;
        icons::disable();
        ExitHost::unhook();
        WorldBehind::unhook();
    }
    leave();
}
void open(uint32_t session) {
    std::lock_guard lock(guard);
    if (modal || win.queued) return;
    win = {};
    win.id = session;
    win.prefs = controls->load();
    win.levels = audio::current();
    win.queued = true;
    win.catalog = pack::view();
    win.catalogDirty = true;
    if (state.session != session) state = {};
    win.reload();
    win.ensureNavigation();
    send(EditOp::Refresh);
}
void receive(Settings::Data const& s) {
    std::lock_guard lock(guard);
    if (s.session == state.session && s.revision < state.revision) return;
    state = s;
    win.catalogDirty = true;
    win.navDirty = true;
    if (win.id != s.session) return;
    win.syncCatalog(true);
    if (win.page == Page::Debug && !win.debug()) win.page = Page::General;
    if (win.page == Page::Presets && !win.writable()) win.page = Page::General;
    if (win.page == Page::Item && !win.currentItem()) win.page = Page::General;
    switch (s.result) {
    case Reply::State:
        if (s.revision != win.version) {
            if (win.anyDirty()) {
                win.conflict = true;
                win.status = "配置已更改，请重新加载";
            } else {
                win.reloadCurrentFromServer();
                win.status.clear();
            }
        } else if (!win.anyDirty()) {
            win.reloadCurrentFromServer();
        }
        break;
    case Reply::Applied:
        win.sent = false;
        win.refreshScope(win.pendingScope);
        win.pendingScope.clear();
        win.version = s.revision;
        win.conflict = false;
        win.status = "已保存并同步";
        win.catalogDirty = true;
        win.navDirty = true;
        break;
    case Reply::Conflict:
        win.sent = false;
        win.conflict = true;
        win.status = "版本冲突，请重新加载";
        break;
    case Reply::Denied:
        win.sent = false;
        win.refreshScope(win.pendingScope);
        win.pendingScope.clear();
        win.status = "权限不足";
        break;
    case Reply::Invalid:
        win.sent = false;
        win.status = "文件或参数无效，保留当前修改";
        break;
    case Reply::Failed:
        win.sent = false;
        win.status = "写入失败，保留当前修改";
        break;
    case Reply::Exported:
        win.sent = false;
        win.status = "已导出 preset.json";
        break;
    case Reply::TemplateSaved:
        win.sent = false;
        win.status = "已保存为新存档默认模板";
        break;
    }
}
bool capturesInput() {
    std::lock_guard lock(guard);
    return modal || win.queued;
}
bool mouse(ll::event::MouseInputEvent& e) {
    std::lock_guard lock(guard);
    if (win.queued) {
        e.cancel();
        return true;
    }
    if (!modal) return false;
    auto btn = e.actionButtonId();
    if (btn != MouseAction::ActionWheel && btn != MouseAction::ActionMoveRelative) {
        win.x = e.x() * win.scale - win.dx;
        win.y = e.y() * win.scale - win.dy;
    }
    if (btn == MouseAction::ActionMove || btn == MouseAction::ActionMoveRelative) {
        if (win.dragField >= 0 && win.down && !win.sent) {
            if (win.dragAudio)
                win.slideAudio(win.dragField);
            else if (win.writable() && !win.conflict)
                win.slideEditor(win.dragField);
        }
        return true;
    }
    e.cancel();
    if (btn == MouseAction::ActionWheel) {
        if (win.hit(0, navFirst, sideW, navRows * navRow)) {
            win.ensureNavigation();
            win.navOffset = std::clamp(win.navOffset + (e.buttonData() > 0 ? -1 : 1), 0,
                                        std::max(0, int(win.nav.size()) - int(navRows)));
        } else if (win.page == Page::Packs) {
            win.loadPackConfig();
            auto packs = ui::packStates(*pack::authority(), win.packConfig);
            win.packScroll = std::clamp(win.packScroll + (e.buttonData() > 0 ? -1 : 1), 0,
                                        std::max(0, int(packs.size()) - packVisibleRows()));
        } else if (win.finish()) {
            auto count = int(win.fieldsHere().size());
            win.scroll = std::clamp(win.scroll + (e.buttonData() > 0 ? -2 : 2), 0,
                                    std::max(0, count - int(rows)));
        }
    } else if (btn == MouseAction::ActionLeft || btn == MouseAction::ActionRight) {
        win.down = e.buttonData() != 0;
        if (win.down)
            click(btn == MouseAction::ActionRight);
        else {
            win.dragField = -1;
            win.dragAudio = false;
        }
    }
    return true;
}
bool key(ll::event::KeyInputEvent& e) {
    std::lock_guard lock(guard);
    if (win.queued) {
        e.cancel();
        return true;
    }
    if (!modal) return false;
    e.cancel();
    if (!e.isDown()) return true;
    auto k = e.keyCode();
    if (k == int(controls->load() & 255) && (GetKeyState(VK_MENU) & 0x8000)) {
        win.close = true;
        return true;
    }
    auto ctrl = GetKeyState(VK_CONTROL) & 0x8000;
    if (win.searchFocus) {
        if (k == VK_ESCAPE) {
            win.searchFocus = false;
        } else if (k == VK_RETURN || k == VK_TAB) {
            win.searchFocus = false;
        } else if (k == VK_BACK) {
            popUtf8(win.search);
            win.navOffset = 0;
            win.navDirty = true;
        } else if (ctrl && k == 'V') {
            appendSearch(win.search, clipboardText());
            win.navOffset = 0;
            win.navDirty = true;
        } else if (auto c = asciiKey(k)) {
            appendSearch(win.search, std::string(1, c));
            win.navOffset = 0;
            win.navDirty = true;
        }
        return true;
    }
    if (win.binding) {
        if (k == VK_ESCAPE) {
            win.binding = false;
            win.status.clear();
        } else if (k >= 'A' && k <= 'Z') {
            win.prefs = (win.prefs & ~255u) | unsigned(k);
            win.binding = false;
        }
        return true;
    }
    if (win.editing >= 0) {
        if (k == VK_ESCAPE) {
            win.editing = -1;
            win.buffer.clear();
            win.status.clear();
        } else if (k == VK_RETURN) {
            win.finish();
        } else if (k == VK_BACK) {
            if (!win.buffer.empty()) win.buffer.pop_back();
        } else if (ctrl && k == 'V') {
            for (char c : clipboardText())
                if ((c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+') appendAscii(win.buffer, c, 12);
        } else if (auto c = asciiKey(k)) {
            if ((c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+') appendAscii(win.buffer, c, 12);
        }
        return true;
    }
    if (k == VK_ESCAPE) {
        win.close = true;
        return true;
    }
    if (k == int(controls->load() & 255) && (GetKeyState(VK_MENU) & 0x8000)) win.close = true;
    return true;
}
} // namespace bt::overlay



