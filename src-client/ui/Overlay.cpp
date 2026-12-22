// SPDX-License-Identifier: GPL-3.0-only
#include "Overlay.h"
#include "ItemIcons.h"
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
#include <charconv>
#include <fstream>
#include "../core/Audio.h"
#include <mutex>

#include "state/FirePrefs.h"
namespace bt::overlay {
namespace {
using namespace rule;
using Color = mce::Color;
constexpr float W = 548, H = 324, left = 140, slider = 334, bar = 102, first = 74, row = 22;
constexpr int rows = 9, localPage = 6, presets = 7, firePage = 8, audioPage = 9;
constexpr float audioRow = 19;
constexpr std::array channels{"总音量",     "取出与收回", "拔销、握片与打火机", "挥臂与投掷",
                              "碰撞与滚动", "爆炸与耳鸣", "烟雾释放",           "燃烧与熄灭",
                              "液体与拉环", "近身掠过声", "区分碰撞材质"};
static_assert(channels.size() == audio::Count);
constexpr std::array options{"原版光照",     "玻璃碎片",       "火星",     "淡烟",    "燃液滴落特效",
                             "环境燃烧音效", "按距离降低特效", "光照亮度", "火焰质量"};
constexpr std::array qualities{"低", "中", "高"};
constexpr std::array names{"通用设置", "M67  破片手榴弹", "M18  烟雾弹", "M84  闪光震撼弹", "燃烧瓶",
                           "创造测试", "表现与按键",      "配置预设",    "火焰表现",        "音效设置"};
constexpr std::array hints{"管理物品消耗、作用对象和世界保护",
                           "距离、掩体和护甲共同决定最终伤害",
                           "烟雾为场景粒子，进入中心时不叠加灰屏",
                           "按距离、视角和遮挡逐人计算",
                           "区域伤害与真实方块着火可分别控制",
                           "仅有权限的创造玩家生效，测试免伤保留闪光和烟雾",
                           "仅保存在本机，不改变世界规则",
                           "应用预设后可继续调整，保存后生效",
                           "仅本机生效 · 点击调整数值，右键反向切换",
                           "仅本机生效 · 拖动调节音量，右键恢复默认"};
constexpr std::array paint{"灰白", "红色", "绿色", "紫色"};
constexpr std::array curves{"线性", "平方", "固定"};
constexpr int ink = 0xf0f3f7, muted = 0x9baeba, accent = 0x76e5bf, edge = 0x354454, base = 0x111923,
              hover = 0x273a46, orange = 0xffbc75;
constexpr int extraPage = int(names.size()), navRows = 10;
std::recursive_mutex guard;
std::shared_ptr<AbstractScene> modal;
// The engine can still draw the outgoing native dialog after scheduling a pop.
// Keep masking only its own view until the last transition releases the scene.
std::vector<std::weak_ptr<AbstractScene>> outgoing;
void retire() {
    if (modal) outgoing.emplace_back(modal);
    modal.reset();
}
ll::event::ListenerPtr render;
std::atomic<unsigned>* controls = nullptr;
Settings::Data state{};
struct Window {
    uint32_t id = 0, version = 0;
    Rules draft;
    int offset = 0;
    std::vector<icons::Entry> extra;
    std::vector<int> nav;
    std::string title(int n) const { return n >= extraPage ? extra[n - extraPage].label : names[n]; }
    std::string item(int n) const {
        if (n >= extraPage) return extra[n - extraPage].id;
        return n >= M67 && n <= Molotov ? ids[n - M67] : "";
    }
    void navigation() {
        auto previous = page >= extraPage ? item(page) : "";
        extra = icons::entries();
        nav.clear();
        if (!previous.empty()) page = M67;
        for (int n = 0; n < extraPage; n++) {
            if (visible(n)) nav.push_back(n);
            if (n == Molotov)
                for (int j = 0; j < int(extra.size()); ++j) {
                    nav.push_back(extraPage + j);
                    if (previous == extra[j].id) page = extraPage + j;
                }
        }
        offset = std::clamp(offset, 0, std::max(0, int(nav.size()) - navRows));
    }
    int page = M67, scroll = 0, drag = -1, editing = -1;
    unsigned prefs = 0;
    audio::Mix levels = audio::defaults;
    float x = -1, y = -1, scale = 0, dx = 0, dy = 0;
    bool queued = false, close = false, binding = false, dirty = false, conflict = false, down = false;
    std::string buffer, status;
    uint64_t sent = 0;
    int confirm = -1;
    bool writable() const { return state.permissions & CanWrite; }
    bool debug() const { return state.permissions & Creative; }
    bool hit(float a, float b, float w, float h) const { return x >= a && x < a + w && y >= b && y < b + h; }
    bool visible(int n) const { return (n != Debug || debug()) && (n != presets || writable()); }
    void reload() {
        draft = state.rules;
        version = state.revision;
        dirty = conflict = false;
        editing = drag = confirm = -1;
        sent = 0;
    }
    void set(Key k, float n) {
        draft[k] = n;
        dirty = true;
        status.clear();
        confirm = -1;
    }
    std::vector<Field> fieldsHere() const {
        std::vector<Field> list;
        for (auto f : fields)
            // Retain old wire fields for presets. M18 now has no personal screen effect.
            if (f.page == page && f.key != selfSmoke && f.key != creativeSmoke) list.push_back(f);
        return list;
    }
    void slide(int id) {
        float t = std::clamp((x - slider) / bar, 0.f, 1.f);
        if (page == audioPage) {
            if (id >= 0 && id < audio::FlyBy) levels[id] = int(std::round(t * 100));
            return;
        }
        auto f = fields[id];
        set(f.key, std::clamp(f.lo + std::round(t * (f.hi - f.lo) / f.step) * f.step, f.lo, f.hi));
    }
    bool finish() {
        if (editing < 0) return true;
        if (buffer.empty()) {
            editing = -1;
            return true;
        }
        auto f = fields[editing];
        float v = 0;
        auto end = buffer.data() + buffer.size();
        auto result = std::from_chars(buffer.data(), end, v);
        if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(v) || v < f.lo || v > f.hi ||
            std::abs(v / f.step - std::round(v / f.step)) > .001f) {
            status = fmt::format("范围 {:g} - {:g}   步长 {:g}", f.lo, f.hi, f.step);
            return false;
        }
        set(f.key, v);
        editing = -1;
        return true;
    }
} win;
auto keyPath() { return ll::mod::NativeMod::current()->getConfigDir() / "controls.txt"; }
auto stack(IClientInstance& ci) {
    return ci.getSceneFactory().mUseClientInstanceStack ? ci.getClientSceneStack() : ci.getMainSceneStack();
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
// Cancelling a view render also pauses its JSON UI animator. Tell only our
// focus host to exit without a transition so the scene stack can finish the pop.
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
void send(EditOp op) {
    if (!win.id || win.sent) return;
    Change pkt;
    pkt.data = {win.id, win.version, op, win.draft};
    if (op != EditOp::Refresh) {
        win.sent = millis();
        win.status = "正在等待确认…";
    }
    pkt.sendToServer();
}
void save() {
    if (win.conflict) {
        win.status = "规则已更新，请点击重新加载";
        return;
    }
    if (!win.finish()) return;
    if (win.writable() && win.dirty)
        if (auto why = win.draft.error()) {
            win.status = why;
            return;
        }
    if (win.prefs != controls->load() || win.levels != audio::current()) {
        std::error_code ec;
        std::filesystem::create_directories(keyPath().parent_path(), ec);
        std::ofstream f(keyPath());
        f << win.prefs << '\n';
        for (int n : win.levels)
            f << n << ' ';
        f.close();
        if (!f) {
            win.status = "本机设置保存失败";
            return;
        }
        *controls = win.prefs;
        audio::apply(win.levels);
        win.status = "本机设置已保存";
    }
    if (win.writable() && win.dirty)
        send(EditOp::Apply);
    else if (win.status.empty())
        win.status = "没有待保存的修改";
}
void click(bool right) {
    if (win.hit(W - 32, 0, 32, 35) || win.hit(369, 291, 66, 24)) {
        win.close = true;
        return;
    }
    if (win.sent) return;
    if (win.hit(443, 291, 92, 24)) {
        save();
        return;
    }
    if (win.hit(left, 291, 90, 24)) {
        if (win.conflict) {
            win.reload();
            win.status = "已重新加载";
            return;
        }
        win.editing = -1;
        if (win.page == localPage)
            win.prefs = (win.prefs & ~1023u) | ('B' + 768);
        else if (win.page == audioPage)
            win.levels = audio::defaults;
        else if (win.page == firePage)
            win.prefs = (win.prefs & 1023u) | visual::defaults;
        else if (win.writable())
            for (auto f : fields)
                if (f.page == win.page || (win.page == presets && (win.debug() || f.page != Debug)))
                    win.set(f.key, f.initial);
        return;
    }
    if (!win.finish()) return;
    win.binding = false;
    for (int row = 0; row < navRows && row + win.offset < int(win.nav.size()); ++row) {
        if (win.hit(6, 42 + row * 24, 123, 23)) {
            win.page = win.nav[row + win.offset];
            win.scroll = 0;
            win.status.clear();
            win.confirm = -1;
            return;
        }
    }
    if (win.page >= extraPage) return;
    if (win.page == audioPage) {
        for (int i = 0; i < audio::Count; i++) {
            if (!win.hit(left, first + i * audioRow, 385, audioRow)) continue;
            win.status.clear();
            if (right || win.x > 505)
                win.levels[i] = audio::defaults[i];
            else if (i >= audio::FlyBy)
                win.levels[i] = !win.levels[i];
            else if (win.x >= slider - 6)
                win.slide(win.drag = i);
            return;
        }
        return;
    }
    if (win.page == firePage) {
        for (int i = 0; i < rows; ++i)
            if (win.hit(left, first + i * row, 385, row - 1)) {
                if (i < 7)
                    win.prefs ^= 1u << (10 + i);
                else if (i == 7)
                    win.prefs = (win.prefs & ~(15u << 17)) |
                                unsigned(1 + (visual::brightness(win.prefs) + (right ? 13 : 0)) % 15) << 17;
                else
                    win.prefs = (win.prefs & ~(3u << 21)) |
                                unsigned((visual::quality(win.prefs) + (right ? 2 : 1)) % 3) << 21;
            }
        return;
    }
    if (win.page == localPage) {
        if (win.hit(315, first, 205, row)) win.binding = true;
        if (win.hit(left, first + row, 380, row)) win.prefs ^= 256;
        if (win.hit(left, first + 2 * row, 380, row)) win.prefs ^= 512;
        return;
    }
    if (!win.writable() || win.conflict) return;
    if (win.page == presets) {
        for (int i = 0; i < 7; ++i)
            if (win.hit(left, first + i * row, 385, row - 2)) {
                if (i == 6 && !(state.permissions & Local)) return;
                if (i < 4) {
                    auto r = preset(i);
                    for (auto f : fields)
                        if (win.debug() || f.page != Debug) win.set(f.key, r[f.key]);
                    win.status = "预设已载入，点击应用并保存";
                    return;
                }
                if (win.dirty) {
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
    auto list = win.fieldsHere();
    if (win.hit(527, first, 16, row * rows)) {
        win.scroll =
            std::clamp(int((win.y - first) / (row * rows) * list.size()), 0, std::max(0, int(list.size()) - rows));
        return;
    }
    for (int i = 0; i < rows && i + win.scroll < int(list.size()); i++) {
        auto f = list[i + win.scroll];
        float y = first + row * i;
        if (!win.hit(left, y, 385, row)) continue;
        auto k = f.key;
        if (right || win.x > 505)
            win.set(k, f.initial);
        else if (f.toggle())
            win.set(k, !win.draft[k]);
        else if (k == curve || k == tint)
            win.set(k, std::fmod(win.draft[k] + 1, f.hi + 1));
        else if (win.x >= 446) {
            win.editing = int(k);
            win.buffer.clear();
            win.status = fmt::format("输入数值 · 步长 {:g} · 回车确认", f.step);
        } else if (win.x >= slider - 6) {
            win.drag = int(k);
            win.slide(win.drag);
        }
        return;
    }
}
Color rgb(int c) { return {((c >> 16) & 255) / 255.f, ((c >> 8) & 255) / 255.f, (c & 255) / 255.f, 1.f}; }
Font* fontFor(FontHandle const& handle) {
    if (!handle.mIsDummyHandle) {
        auto repo = static_cast<Bedrock::NonOwnerPointer<FontRepository> const&>(handle.mFontRepository);
        if (repo) {
            auto& fonts =
                static_cast<std::vector<gsl::not_null<std::shared_ptr<Font>>> const&>(repo->mLoadedFonts);
            if (handle.mFontId < fonts.size()) return fonts[handle.mFontId].get().get();
        }
    }
    return static_cast<std::shared_ptr<Font> const&>(handle.mDefaultFont).get();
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
        auto col = rgb(c);
        ctx.drawText(font, rect(x, y, w, 14 * size), std::move(str), col, 1.f, align, measure, caret);
    }
    void chip(float x, float y, float w, std::string label, bool primary = false) {
        bool over = win.hit(x, y, w, 22);
        box(x, y, w, 22, primary ? (over ? 0xa0f8db : accent) : (over ? hover : edge));
        text(x, y + 6, w, label, primary ? base : ink, .95f, true);
    }
    void toggle(float y, bool on) {
        box(465, y + 5, 30, 12, on ? accent : edge);
        box(on ? 485 : 467, y + 7, 8, 8, on ? base : muted);
    }
    void icon(int i, float x, float y, float size) {
        flush();
        if (icons::draw(ctx, win.item(i), ox + x * s, oy + y * s, size * s))
            ctx.flushImages(rgb(0xffffff), 1.f, HashedString{"ui_textured"});
        else
            text(x, y + size * .24f, size, "?", muted, 1.f, true);
    }
    void draw() {
        box(-ox / s, -oy / s, W + 2 * ox / s, H + 2 * oy / s, 0x05080f, .53f);
        box(3, 4, W, H, 0x03060b, .38f);
        box(0, 0, W, H, 0x141e28, .98f);
        box(0, 0, W, 35, 0x0d151f);
        box(0, 35, 132, H - 35, base);
        box(0, 0, 4, 35, accent);
        box(132, 35, 1, H - 35, edge);
        box(133, 283, W - 133, 1, edge);
        text(14, 10, 190, "BEDROCK THROW", ink, 1.29f);
        text(150, 13, 120, "/   投掷物设置", muted, .95f);
        auto source = state.permissions & Local ? "本地世界" : "独立服务器";
        text(338, 12, 173, fmt::format("{}    /    {}", source, win.writable() ? "可编辑" : "只读"),
             win.writable() ? accent : orange, .96f, true);
        text(516, 10, 25, "X", win.hit(W - 32, 0, 32, 35) ? orange : muted, 1.2f, true);
        win.navigation();
        for (int row = 0; row < navRows && row + win.offset < int(win.nav.size()); ++row) {
            int i = win.nav[row + win.offset];
            float y = 42 + 24 * row;
            if (win.page == i || win.hit(6, y, 123, 23)) box(6, y, 120, 23, win.page == i ? 0x224239 : hover);
            if (win.page == i) box(6, y, 2, 23, accent);
            if (!win.item(i).empty())
                icon(i, 11, y + 1.5f, 20);
            else
                text(14, y + 8, 18,
                     i == 0           ? "//"
                     : i == Debug     ? "++"
                     : i == localPage ? "KB"
                     : i == audioPage ? "S"
                     : i == firePage  ? "FX"
                                      : "<>",
                     muted, .85f);
            auto label = win.title(i);
            text(36, y + 7, 90, label, win.page == i ? accent : ink,
                 i < extraPage ? .94f : std::min(.94f, 14.f / label.size()));
        }
        if (win.nav.size() > navRows) {
            float h = 24.f * navRows;
            box(128, 42, 2, h, edge);
            box(128, 42 + h * win.offset / win.nav.size(), 2, h * navRows / win.nav.size(), accent);
        }
        text(14, 291, 114, "v" BT_VERSION, muted, .9f);
        text(14, 305, 112, fmt::format("ALT + {}    /    ESC", char(win.prefs & 255)), muted, .8f);
        text(145, 44, 375, win.title(win.page), ink,
             win.page >= extraPage ? std::min(1.13f, 48.f / win.title(win.page).size()) : 1.13f);
        if (win.page < extraPage) text(145, 60, 385, hints[win.page], muted, .84f);
        if (win.page >= extraPage) {
            text(145, 60, 385, "附属投掷物 · 由附属管理设置", muted, .84f);
            box(left, first, 385, 200, base);
            icon(win.page, 295, 98, 74);
            auto id = win.item(win.page);
            text(left + 6, 193, 373, id, accent, std::min(.95f, 54.f / id.size()), true);
        } else if (win.page == localPage) {
            for (int i = 0; i < 3; ++i) {
                float y = first + row * i;
                box(left, y, 385, row - 1, win.hit(left, y, 385, row) ? hover : base);
                text(left + 6, y + 6, 180, i == 0 ? "面板快捷键" : i == 1 ? "拉环惯性摆动" : "蓄力提示");
                if (i)
                    toggle(y, win.prefs & (i == 1 ? 256 : 512));
                else
                    text(325, y + 6, 180,
                         win.binding ? "按下 A 到 Z 绑定" : fmt::format("ALT + {}", char(win.prefs & 255)), accent,
                         1, true);
            }
        } else if (win.page == audioPage) {
            auto current = audio::current();
            for (int i = 0; i < audio::Count; i++) {
                float y = first + i * audioRow;
                bool over = win.hit(left, y, 385, audioRow);
                auto value = win.levels[i];
                box(left, y, 385, audioRow - 1, over ? hover : i % 2 ? 0x192531 : 0x1d2b38);
                text(147, y + 5, 185, channels[i], value == current[i] ? ink : orange, .91f);
                if (i >= audio::FlyBy)
                    toggle(y - 1, value != 0);
                else {
                    float w = bar * value * .01f;
                    box(slider, y + 8, bar, 2, edge);
                    box(slider, y + 8, w, 2, accent);
                    box(slider + w - 2, y + 4, 4, 10, win.drag == i ? orange : ink);
                    text(447, y + 5, 52, fmt::format("{}%", value), accent, .91f, true);
                }
                text(505, y + 5, 17, "R", over ? accent : muted, .84f, true);
            }
        } else if (win.page == firePage) {
            for (int i = 0; i < rows; ++i) {
                float y = first + i * row;
                box(left, y, 385, row - 1, win.hit(left, y, 385, row) ? hover : base);
                text(left + 6, y + 6, 200, options[i]);
                if (i < 7)
                    toggle(y, win.prefs & (1u << (10 + i)));
                else
                    text(360, y + 6, 150,
                         i == 7 ? fmt::format("<   {}   >", visual::brightness(win.prefs))
                                : fmt::format("<   {}   >", qualities[visual::quality(win.prefs)]),
                         accent, 1, true);
            }
        } else if (win.page == presets) {
            constexpr std::array list{"默认平衡",
                                      "战术竞技",
                                      "硬核模式",
                                      "娱乐模式",
                                      "导出当前设置到 preset.json",
                                      "从 preset.json 导入并应用",
                                      "保存为新存档默认模板"};
            for (int i = 0; i < (state.permissions & Local ? 7 : 6); ++i) {
                float y = first + i * row;
                box(left, y, 385, row - 2, win.hit(left, y, 385, row) ? hover : base);
                text(left + 8, y + 5, 360, list[i], win.confirm == i ? orange : ink);
                text(505, y + 5, 13, ">", accent);
            }
        } else {
            auto list = win.fieldsHere();
            win.scroll = std::clamp(win.scroll, 0, std::max(0, int(list.size()) - rows));
            for (int i = 0; i < rows && i + win.scroll < int(list.size()); i++) {
                auto f = list[i + win.scroll];
                auto k = f.key;
                auto v = win.draft[k];
                float y = first + i * row;
                bool over = win.hit(left, y, 385, row);
                box(left, y, 385, row - 1, over ? hover : i % 2 ? 0x192531 : 0x1d2b38);
                text(147, y + 6, 185, f.title, v == state.rules[k] ? ink : orange, .93f);
                if (f.toggle())
                    toggle(y, v != 0);
                else if (k == curve || k == tint)
                    text(367, y + 6, 125, fmt::format("<    {}    >", k == curve ? curves[int(v)] : paint[int(v)]),
                         accent, .96f, true);
                else {
                    float x = bar * (v - f.lo) / (f.hi - f.lo);
                    box(slider, y + 10, bar, 2, edge);
                    box(slider, y + 10, x, 2, accent);
                    box(slider + x - 2, y + 6, 4, 10, win.drag == k ? orange : ink);
                    box(447, y + 3, 52, 16, win.editing == k ? 0x315647 : base);
                    text(447, y + 6, 52, win.editing == k ? win.buffer + "_" : fmt::format("{:.4g}", v), accent,
                         .93f, true);
                }
                text(505, y + 6, 17, "R", over ? accent : muted, .84f, true);
            }
            if (list.size() > rows) {
                float h = row * rows;
                box(532, first, 3, h, edge);
                box(532, first + h * win.scroll / list.size(), 3, h * rows / list.size(), accent);
            }
        }
        if (win.page < extraPage || win.conflict)
            chip(left, 292, 90, win.conflict ? "重新加载" : win.page == presets ? "全部重置" : "重置本页");
        chip(369, 292, 66, "取消");
        chip(443, 292, 92, "应用并保存", true);
        if (win.status.empty())
            text(237, 298, 130, win.dirty ? "有未保存的更改" : "滚轮翻页 · 右键重置", win.dirty ? orange : muted,
                 .8f);
        else
            text(233, 298, 134, win.status, orange,
                 std::min(.88f, 355.f / std::max(1.f, float(win.status.size()) * 10.f)));
        flush();
        ctx.flushText(0.f, std::nullopt);
    }
};
void renderFrame(ll::event::BeforeUIRenderEvent& e) {
    std::lock_guard lock(guard);
    std::erase_if(outgoing, [](auto const& weak) { return weak.expired(); });
    auto matches = [&](auto const& scene) {
        return scene && static_cast<UIScene*>(scene.get())->mScreenView.get() == &e.screenView();
    };
    for (auto const& weak : outgoing)
        if (matches(weak.lock())) {
            // Let the host screen finish its lifecycle, but keep its controls invisible.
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
    if (win.sent && millis() - win.sent > 4000) {
        win.sent = 0;
        win.status = "未收到回执，重新打开以刷新";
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
    if ((config >> n) && n < (1u << 23) && (n & 255) >= 'A' && (n & 255) <= 'Z') {
        if (n < 1024) n |= visual::defaults;
        if (visual::brightness(n) && visual::quality(n) <= 2) prefs = n;
        audio::Mix levels{};
        for (int i = 0; i < audio::Count; i++)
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
    render = ll::event::EventBus::getInstance().emplaceListener<ll::event::BeforeUIRenderEvent>(renderFrame);
    if (render) return true;
    icons::disable();
    ExitHost::unhook();
    WorldBehind::unhook();
    return false;
}
void leave() {
    std::lock_guard lock(guard);
    retire();
    win = {};
    state = {};
    icons::refresh();
}
void disable() {
    if (render) {
        ll::event::EventBus::getInstance().removeListener(render);
        render.reset();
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
    if (state.session != session) state = {};
    win.reload();
    send(EditOp::Refresh);
}
void receive(Settings::Data const& s) {
    std::lock_guard lock(guard);
    if (s.session == state.session && s.revision < state.revision) return;
    state = s;
    if (win.id != s.session) return;
    if (!win.visible(win.page)) {
        win.page = M67;
        win.scroll = 0;
        win.drag = win.editing = -1;
    }
    if (s.result != Reply::State) win.sent = 0;
    switch (s.result) {
    case Reply::State:
        if (s.revision != win.version) {
            if (win.dirty) {
                win.conflict = true;
                win.status = "配置已更改，请刷新";
            } else
                win.reload();
        }
        break;
    case Reply::Applied:
        win.reload();
        win.status = "已保存并同步";
        break;
    case Reply::Conflict:
        win.conflict = true;
        win.status = "版本冲突，请刷新";
        break;
    case Reply::Denied:
        win.reload();
        win.status = "权限不足";
        break;
    case Reply::Invalid:
        win.status = "文件或参数无效";
        break;
    case Reply::Failed:
        win.status = "写入失败，保留旧配置";
        break;
    case Reply::Exported:
        win.status = "已导出 preset.json";
        break;
    case Reply::TemplateSaved:
        win.status = "已保存默认模板";
        break;
    }
}
bool capturesInput() {
    std::lock_guard lock(guard);
    return modal || win.queued;
}
bool mouse(ll::event::MouseInputEvent& e) {
    std::lock_guard lock(guard);
    if (!modal) return false;
    auto btn = e.actionButtonId();
    if (btn != MouseAction::ActionWheel && btn != MouseAction::ActionMoveRelative) {
        win.x = e.x() * win.scale - win.dx;
        win.y = e.y() * win.scale - win.dy;
    }
    if (btn == MouseAction::ActionMove || btn == MouseAction::ActionMoveRelative) {
        if (win.drag >= 0 && win.down && (win.page == audioPage || (win.writable() && !win.conflict)) && !win.sent)
            win.slide(win.drag);
        return true;
    }
    e.cancel();
    if (btn == MouseAction::ActionWheel) {
        if (win.hit(0, 36, 132, 247)) {
            win.offset = std::clamp(win.offset + (e.buttonData() > 0 ? -1 : 1), 0,
                                    std::max(0, int(win.nav.size()) - navRows));
        } else if (win.finish())
            win.scroll = std::clamp(win.scroll + (e.buttonData() > 0 ? -2 : 2), 0,
                                    std::max(0, int(win.fieldsHere().size()) - rows));
    } else if (btn == MouseAction::ActionLeft || btn == MouseAction::ActionRight) {
        win.down = e.buttonData() != 0;
        if (win.down)
            click(btn == MouseAction::ActionRight);
        else
            win.drag = -1;
    }
    return true;
}
bool key(ll::event::KeyInputEvent& e) {
    std::lock_guard lock(guard);
    if (!modal) return false;
    e.cancel();
    if (!e.isDown()) return true;
    auto k = e.keyCode();
    if (k == VK_ESCAPE) {
        if (win.binding || win.editing >= 0) {
            win.binding = false;
            win.editing = -1;
            win.status.clear();
        } else
            win.close = true;
    } else if (win.binding && k >= 'A' && k <= 'Z') {
        win.prefs = (win.prefs & ~255u) | k;
        win.binding = false;
    } else if (win.editing >= 0) {
        if (k == VK_RETURN)
            win.finish();
        else if (k == VK_BACK && !win.buffer.empty())
            win.buffer.pop_back();
        else if (win.buffer.size() < 7) {
            if (k >= '0' && k <= '9') win.buffer += char(k);
            if (k >= VK_NUMPAD0 && k <= VK_NUMPAD9) win.buffer += char('0' + k - VK_NUMPAD0);
            if (k == VK_DECIMAL || k == VK_OEM_PERIOD) win.buffer += '.';
        }
    } else if (k == int(controls->load() & 255) && (GetKeyState(VK_MENU) & 0x8000))
        win.close = true;
    return true;
}
} // namespace bt::overlay
