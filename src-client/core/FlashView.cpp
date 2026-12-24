// SPDX-License-Identifier: GPL-3.0-only
#include "FlashView.h"
#include "FlashAudio.h"
#include "ClientWorld.h"
#include "protocol/Flash.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/render/UIRenderEvent.h"
#include "ll/api/service/TargetedBedrock.h"
#include "mc/client/game/ClientInstance.h"
#include "mc/deps/core/math/Color.h"
#include "mc/deps/core/string/HashedString.h"
#include "mc/deps/input/RectangleArea.h"
#include "mc/world/actor/player/Player.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <limits>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace bt::flashview {
namespace {
using Color = mce::Color;
constexpr std::size_t maxPending = 32;
constexpr float vignetteBands = 5.f;
constexpr float vignetteDepth = .09f;

struct Pending {
    std::uint64_t generation = 0;
    std::uint64_t arrivalMs = 0;
    bt::flash::FlashSnapshot::Data data;
};

std::mutex guard;
std::deque<Pending> pending;
bt::flash::Received received;
std::atomic<bool> live{false};
std::atomic<bool> prefDark{false};
std::atomic<bool> prefNoShake{false};
std::atomic<bool> prefNoRing{false};
std::atomic<std::uint64_t> generation{1};
ll::event::ListenerPtr overlayListener;
std::uint64_t activeGeneration = 1;
std::uint32_t activeSession = 0;
int activeDimension = 0;
bool initialized = false;
bool wasAlive = true;

std::uint64_t nowMicros() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

std::uint64_t nowMs() { return nowMicros() / 1000; }

void bumpGenerationLocked() {
    ++activeGeneration;
    if (!activeGeneration) activeGeneration = 1;
    generation.store(activeGeneration, std::memory_order_release);
}

void clearReceivedLocked(bool resetIdentity) {
    received.state = bt::flash::State{};
    received.tinnitusGain = 0.f;
    received.customTinnitus = false;
    received.tinnitusEvent.fill(0);
    if (resetIdentity) received = bt::flash::Received{};
}

bt::flash::Incoming convert(bt::flash::FlashSnapshot::Data const& data) {
    bt::flash::Incoming incoming;
    incoming.session = data.session;
    incoming.revision = data.revision;
    incoming.dimension = data.dimension;
    incoming.clear = (data.flags & bt::flash::ClearSnapshot) != 0;
    incoming.tinnitusGain = data.tinnitusGain;
    incoming.customTinnitus = (data.tinnitusFlags & bt::flash::CustomTinnitusEvent) != 0;
    if (incoming.customTinnitus) {
        auto text = data.tinnitus();
        std::size_t count = std::min(text.size(), incoming.tinnitusEvent.size() - 1);
        std::copy_n(text.begin(), count, incoming.tinnitusEvent.begin());
        incoming.tinnitusEvent.back() = '\0';
    }
    for (unsigned i = 0; i < bt::flash::ChannelCount; ++i) {
        incoming.channels[i].intensity = data.channels[i].intensity;
        incoming.channels[i].hold = data.channels[i].holdMs;
        incoming.channels[i].recover = data.channels[i].recoverMs;
    }
    return incoming;
}

void sendQuery(std::uint32_t session, std::uint32_t revision) {
    if (!session) return;
    bt::flash::FlashQuery packet;
    packet.data.session = session;
    packet.data.revision = revision;
    packet.sendToServer();
}

std::string ringEventFor(bt::flash::Received const& value) {
    if (!value.customTinnitus) return "bedrock_throw.ring";
    std::size_t n = 0;
    while (n < value.tinnitusEvent.size() && value.tinnitusEvent[n]) ++n;
    if (!n) return "bedrock_throw.ring";
    return std::string(value.tinnitusEvent.data(), n);
}

struct Handler final : ll::network::PacketHandlerBase<Handler, bt::flash::FlashSnapshot, ll::network::PacketSide::Client> {
    void handlePacket(NetworkIdentifier const&, NetEventCallback&, ll::network::PacketSide,
                      bt::flash::FlashSnapshot const& packet) const {
        if (!live.load(std::memory_order_acquire) || !packet.data.valid()) return;
        Pending next;
        next.generation = generation.load(std::memory_order_acquire);
        next.arrivalMs = nowMs();
        next.data = packet.data;
        std::lock_guard lock(guard);
        if (pending.size() >= maxPending) pending.pop_front();
        pending.push_back(next);
    }
};

void fillBand(MinecraftUIRenderContext& ctx, float width, float height, float x0, float x1, float y0, float y1,
              Color color, float alpha) {
    x0 = std::clamp(x0, 0.f, width);
    x1 = std::clamp(x1, 0.f, width);
    y0 = std::clamp(y0, 0.f, height);
    y1 = std::clamp(y1, 0.f, height);
    if (x1 - x0 < .25f || y1 - y0 < .25f || alpha <= .002f) return;
    ctx.fillRectangle(RectangleArea{x0, x1, y0, y1}, color, alpha);
}

// LeviLamina 26.60.14 exposes UI rectangles but no supported client camera
// shake hook. Keep the effect in the HUD frame so aim and player rotation stay
// untouched; the authoritative Concuss envelope supplies every fade step.
void drawScreenShake(MinecraftUIRenderContext& ctx, float width, float height, ShakeFrame const& shake) {
    if (!shake || width <= 2.f || height <= 2.f) return;
    float strength = unit(shake.strength);
    float unitSize = std::min(width, height);
    float bodyCap = std::max(2.f, unitSize * .055f);
    float edgeCap = std::max(2.f, unitSize * maxShakeEdgeFraction);
    float body = std::clamp(unitSize * (.008f + .022f * strength), 1.5f, bodyCap);
    float dx = unitSize * maxShakeAmplitude * .105f * std::clamp(shake.jitterX, -1.f, 1.f);
    float dy = unitSize * maxShakeAmplitude * .085f * std::clamp(shake.jitterY, -1.f, 1.f);
    float left = std::clamp(body + dx, 1.5f, edgeCap);
    float right = std::clamp(body - dx, 1.5f, edgeCap);
    float top = std::clamp(body + dy, 1.5f, edgeCap);
    float bottom = std::clamp(body - dy, 1.5f, edgeCap);

    Color shadow{.012f, .018f, .028f, 1.f};
    float shadowAlpha = .05f + .25f * strength;
    fillBand(ctx, width, height, 0.f, left, 0.f, height, shadow, shadowAlpha);
    fillBand(ctx, width, height, width - right, width, 0.f, height, shadow, shadowAlpha);
    fillBand(ctx, width, height, 0.f, width, 0.f, top, shadow, shadowAlpha);
    fillBand(ctx, width, height, 0.f, width, height - bottom, height, shadow, shadowAlpha);

    // Thin counter-moving highlight bands stay inside the dark frame. They make
    // the screen-edge shudder readable on dark scenes without touching the HUD
    // centre or crosshair.
    float glint = std::max(1.5f, body * .28f);
    float slideX = std::clamp(dx, -width * .04f, width * .04f);
    float slideY = std::clamp(dy, -height * .04f, height * .04f);
    float x0 = std::max(0.f, slideX);
    float x1 = std::min(width, width + slideX);
    float y0 = std::max(0.f, slideY);
    float y1 = std::min(height, height + slideY);
    Color glintColor{.88f, .94f, 1.f, 1.f};
    float glintAlpha = .035f + .10f * strength;
    fillBand(ctx, width, height, x0, x1, top - glint, top, glintColor, glintAlpha);
    fillBand(ctx, width, height, x0, x1, height - bottom, height - bottom + glint, glintColor, glintAlpha);
    fillBand(ctx, width, height, left - glint, left, y0, y1, glintColor, glintAlpha);
    fillBand(ctx, width, height, width - right, width - right + glint, y0, y1, glintColor, glintAlpha);
}

void drawOverlay(ll::event::AfterUIRenderEvent& event) {
    if (!live.load(std::memory_order_acquire)) return;
    auto& view = event.screenView();
    auto& ctx = event.uiRenderContext();
    if (view.getScreenName() != "hud_screen" || ctx.mClient.getTopScreenName() != "hud_screen") return;

    auto frameNow = nowMicros();
    auto now = frameNow / 1000;
    float visual = 0.f;
    float concuss = 0.f;
    {
        std::lock_guard lock(guard);
        visual = bt::flash::intensity(received, bt::flash::Visual, now);
        concuss = bt::flash::intensity(received, bt::flash::Concuss, now);
    }
    auto look = frame(visual, prefDark.load(std::memory_order_acquire));
    auto shake = shakeFrame(concuss, prefNoShake.load(std::memory_order_acquire), frameNow);
    if (look.fillAlpha <= .002f && look.vignetteAlpha <= .002f && !shake) return;

    glm::vec2 size = view.mSize;
    float width = size.x, height = size.y;
    if (!(width > 0.f) || !(height > 0.f)) return;
    Color fill = look.dark ? Color{.012f, .018f, .030f, 1.f} : Color{1.f, 1.f, 1.f, 1.f};
    if (look.fillAlpha > .002f)
        ctx.fillRectangle(RectangleArea{0.f, width, 0.f, height}, fill, look.fillAlpha);
    if (look.vignetteAlpha > .002f) {
        float depth = std::min(width, height) * vignetteDepth;
        float step = depth / vignetteBands;
        Color edge{0.f, 0.f, 0.f, 1.f};
        for (unsigned i = 0; i < static_cast<unsigned>(vignetteBands); ++i) {
            float offset = step * static_cast<float>(i);
            float alpha = look.vignetteAlpha * (1.f - .16f * static_cast<float>(i));
            ctx.fillRectangle(RectangleArea{0.f, width, offset, offset + step}, edge, alpha);
            ctx.fillRectangle(RectangleArea{0.f, width, height - offset - step, height - offset}, edge, alpha);
            ctx.fillRectangle(RectangleArea{offset, offset + step, 0.f, height}, edge, alpha);
            ctx.fillRectangle(RectangleArea{width - offset - step, width - offset, 0.f, height}, edge, alpha);
        }
    }
    drawScreenShake(ctx, width, height, shake);
    ctx.flushImages(Color{1.f, 1.f, 1.f, 1.f}, 1.f, HashedString{"ui_fillColor"});
}

bool filterScope(bt::flash::FlashSnapshot::Data const& data, std::uint32_t session, int dimension) {
    return data.session == session && data.dimension == dimension;
}
} // namespace

bool enable() {
    if (live.load(std::memory_order_acquire)) return true;
    if (!flashaudio::enable()) return false;
    flashaudio::setRingAllowed(!prefNoRing.load(std::memory_order_acquire));
    live.store(true, std::memory_order_release);
    overlayListener = ll::event::EventBus::getInstance().emplaceListener<ll::event::AfterUIRenderEvent>(drawOverlay);
    if (!overlayListener) {
        live.store(false, std::memory_order_release);
        flashaudio::disable();
        return false;
    }
    return true;
}

void disable() {
    if (!live.exchange(false, std::memory_order_acq_rel)) return;
    if (overlayListener) {
        ll::event::EventBus::getInstance().removeListener(overlayListener);
        overlayListener.reset();
    }
    clear();
    flashaudio::disable();
}

void clear() {
    {
        std::lock_guard lock(guard);
        bumpGenerationLocked();
        pending.clear();
        received = bt::flash::Received{};
        activeSession = 0;
        activeDimension = 0;
        initialized = false;
        wasAlive = true;
    }
    flashaudio::clear();
}

void prefs(bool dark, bool noShake, bool noRing) {
    prefDark.store(dark, std::memory_order_release);
    prefNoShake.store(noShake, std::memory_order_release);
    prefNoRing.store(noRing, std::memory_order_release);
    flashaudio::setRingAllowed(!noRing);
}

void tick(Player& player, std::uint32_t session) {
    if (!live.load(std::memory_order_acquire)) return;
    auto now = nowMs();
    int dimension = 0;
    bool alive = false;
    if (session) {
        auto ci = ll::service::getClientInstance();
        if (!ci || !clientworld::usable(player, *ci)) return;
        dimension = static_cast<int>(player.getDimensionId());
        alive = player.isAlive();
    }
    bool query = false;
    std::uint32_t queryRevision = 0;
    bool triggerRing = false;
    std::string ringEvent = "bedrock_throw.ring";
    float ringCap = 0.f;
    float hearing = 0.f;
    std::uint64_t hearingRemaining = 0;

    std::vector<Pending> batch;
    {
        std::lock_guard lock(guard);
        if (!alive) {
            if (initialized || wasAlive) {
                bumpGenerationLocked();
                pending.clear();
                clearReceivedLocked(true);
                initialized = false;
                wasAlive = false;
            }
            if (!session) {
                clearReceivedLocked(true);
                activeSession = 0;
                activeDimension = 0;
            }
        } else {
            if (!activeSession) {
                activeSession = session;
                activeDimension = dimension;
                initialized = true;
                wasAlive = true;
                query = true;
                queryRevision = received.revision;
            } else if (activeSession != session) {
                bumpGenerationLocked();
                pending.clear();
                clearReceivedLocked(true);
                activeSession = session;
                activeDimension = dimension;
                initialized = true;
                wasAlive = true;
                query = true;
                queryRevision = 0;
            } else if (!initialized || activeDimension != dimension) {
                bumpGenerationLocked();
                pending.clear();
                clearReceivedLocked(true);
                activeDimension = dimension;
                initialized = true;
                wasAlive = true;
                query = true;
                queryRevision = 0;
            } else if (!wasAlive) {
                wasAlive = true;
                query = true;
                queryRevision = 0;
            }

            for (auto const& item : pending) {
                if (item.generation == activeGeneration) batch.push_back(item);
            }
            pending.clear();

            for (auto const& item : batch) {
                if (!filterScope(item.data, activeSession, activeDimension) || !item.data.valid()) continue;
                auto incoming = convert(item.data);
                auto at = item.arrivalMs;
                auto before = bt::flash::sample(received.state, at);
                float oldHearing = before.channels[bt::flash::Hearing].intensity;
                auto oldHearingRemaining = remainingMs(before.channels[bt::flash::Hearing]);
                if (!bt::flash::accept(received, incoming, at)) continue;
                auto after = bt::flash::sample(received.state, at);
                if (!incoming.clear) {
                    auto const& heard = after.channels[bt::flash::Hearing];
                    triggerRing = triggerRing ||
                                  newEpisode(oldHearing, oldHearingRemaining, heard.intensity, remainingMs(heard));
                }
            }
            auto current = bt::flash::sample(received.state, now);
            hearing = current.channels[bt::flash::Hearing].intensity;
            hearingRemaining = remainingMs(current.channels[bt::flash::Hearing]);
            ringCap = received.tinnitusGain;
            ringEvent = ringEventFor(received);
        }
    }

    if (query) sendQuery(session, queryRevision);
    if (!alive) {
        flashaudio::clear();
        return;
    }
    flashaudio::update(player, session, hearing, hearingRemaining, triggerRing, ringEvent, ringCap);
}
} // namespace bt::flashview
