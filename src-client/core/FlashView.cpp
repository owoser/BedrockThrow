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

std::uint64_t nowMs() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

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

void drawOverlay(ll::event::AfterUIRenderEvent& event) {
    if (!live.load(std::memory_order_acquire)) return;
    auto& view = event.screenView();
    auto& ctx = event.uiRenderContext();
    if (view.getScreenName() != "hud_screen" || ctx.mClient.getTopScreenName() != "hud_screen") return;

    auto now = nowMs();
    float visual = 0.f;
    {
        std::lock_guard lock(guard);
        visual = bt::flash::intensity(received, bt::flash::Visual, now);
    }
    auto look = frame(visual, prefDark.load(std::memory_order_acquire));
    if (look.fillAlpha <= 0.f && look.vignetteAlpha <= 0.f) return;

    glm::vec2 size = view.mSize;
    float width = size.x, height = size.y;
    if (!(width > 0.f) || !(height > 0.f)) return;
    Color fill = look.dark ? Color{.012f, .018f, .030f, 1.f} : Color{1.f, 1.f, 1.f, 1.f};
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
