// SPDX-License-Identifier: GPL-3.0-only
#include "FlashAudio.h"
#include "Audio.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/mod/NativeMod.h"
#include "ll/api/service/TargetedBedrock.h"
#include "mc/client/game/ClientInstance.h"
#include "mc/client/sound/SoundEngine.h"
#include "mc/deps/audio/ServerSoundHandle.h"
#include "mc/deps/core/file/Path.h"
#include "mc/deps/core/math/Vec3.h"
#include "mc/world/actor/player/Player.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <limits>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace bt::flashaudio {
namespace {
std::mutex guard;
std::atomic<float> environment{1.f};
std::atomic<bool> active{false};
std::atomic<bool> ringAllowed{true};
std::atomic<bool> hooksReady{false};
thread_local unsigned hookDepth = 0;
std::uint64_t ringHandle = 0;
SoundEngine* ringEngine = nullptr;
std::uint32_t ringSession = 0;
int ringDimension = std::numeric_limits<int>::min();
std::uint64_t ringUntilMs = 0;
std::uint64_t retryAfterMs = 0;

struct DepthScope {
    DepthScope() { ++hookDepth; }
    ~DepthScope() { --hookDepth; }
    DepthScope(DepthScope const&) = delete;
    DepthScope& operator=(DepthScope const&) = delete;
};

std::uint64_t nowMs() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

SoundEngine* currentEngine() {
    auto client = ll::service::getClientInstance();
    if (!client) return nullptr;
    return client->getSoundEngine().operator->();
}

void clearHandleLocked(SoundEngine* current) {
    if (ringHandle && ringEngine && current == ringEngine) ringEngine->stop(ringHandle);
    ringHandle = 0;
    ringEngine = nullptr;
    ringUntilMs = 0;
}

void clearScopeLocked(SoundEngine* current) {
    clearHandleLocked(current);
    ringSession = 0;
    ringDimension = std::numeric_limits<int>::min();
    retryAfterMs = 0;
}

float factorFor(bool eligible) {
    return eligible && active.load(std::memory_order_acquire) ? environment.load(std::memory_order_acquire) : 1.f;
}

LL_TYPE_INSTANCE_HOOK(PlayFromMemoryHook, ll::memory::HookPriority::High, SoundEngine, &SoundEngine::playFromMemory,
                      std::uint64_t, Core::Path const& soundName, char const* data, std::uint64_t dataSize,
                      bool is3D, float minDistance, float maxDistance, float volume, float pitch,
                      bool useLegacyMaxDistance, bool isTTS) {
    bool eligible = !isTTS && eligibleSoundName(soundName.getUtf8StdString());
    float scale = hookDepth == 0 ? factorFor(eligible) : 1.f;
    DepthScope scope;
    return origin(soundName, data, dataSize, is3D, minDistance, maxDistance, volume * scale, pitch,
                  useLegacyMaxDistance, isTTS);
}

bool installHooks() {
    if (hooksReady.load(std::memory_order_acquire)) return true;
    if (PlayFromMemoryHook::hook() != 0) return false;
    hooksReady.store(true, std::memory_order_release);
    return true;
}

void uninstallHooks() {
    if (!hooksReady.exchange(false, std::memory_order_acq_rel)) return;
    PlayFromMemoryHook::unhook();
}
} // namespace

bool enable() {
    active.store(true, std::memory_order_release);
    ringAllowed.store(true, std::memory_order_release);
    environment.store(1.f, std::memory_order_release);
    bool hooked = installHooks();
    if (auto mod = ll::mod::NativeMod::current()) {
        if (hooked) {
            mod->getLogger().info(
                "BT flash audio: hook=active entry=SoundEngine::playFromMemory scope=whitelisted-combat "
                "module-events=scaled falling back untouched for ui/voice/chat/music/tts/ring and unknown memory sounds"
            );
        } else {
            mod->getLogger().warn(
                "BT flash audio: hook=unavailable; only module events are scaled, memory/TaCZ fallback keeps original volume"
            );
        }
    }
    return true;
}

void disable() {
    active.store(false, std::memory_order_release);
    environment.store(1.f, std::memory_order_release);
    ringAllowed.store(false, std::memory_order_release);
    uninstallHooks();
    auto* engine = currentEngine();
    std::lock_guard lock(guard);
    clearScopeLocked(engine);
}

void clear() {
    environment.store(1.f, std::memory_order_release);
    auto* engine = currentEngine();
    std::lock_guard lock(guard);
    clearScopeLocked(engine);
}

void setRingAllowed(bool allowed) noexcept {
    ringAllowed.store(allowed, std::memory_order_release);
    if (allowed) return;
    auto* engine = currentEngine();
    std::lock_guard lock(guard);
    clearHandleLocked(engine);
}

void update(Player& player, std::uint32_t session, float hearing, std::uint64_t remainingMs,
            bool trigger, std::string_view event, float gainCap) {
    environment.store(environmentGain(hearing), std::memory_order_release);
    if (!active.load(std::memory_order_acquire) || session == 0) {
        auto* engine = currentEngine();
        std::lock_guard lock(guard);
        clearScopeLocked(engine);
        return;
    }

    auto* engine = currentEngine();
    auto now = nowMs();
    auto dimension = static_cast<int>(player.getDimensionId());
    bool allowed = ringAllowed.load(std::memory_order_acquire);
    float level = ringLevel(hearing, gainCap);
    float volume = allowed && remainingMs > 0 && level > .0005f
                       ? level * audio::gain(audio::current(), audio::Cue::Ring)
                       : 0.f;
    bool audible = volume > .0005f;

    std::lock_guard lock(guard);
    if (ringSession != session || ringDimension != dimension) {
        clearHandleLocked(engine);
        ringSession = session;
        ringDimension = dimension;
        retryAfterMs = 0;
    }
    if (!audible) {
        clearHandleLocked(engine);
        return;
    }
    if (ringHandle && now >= ringUntilMs) clearHandleLocked(engine);
    if (!engine) return;

    bool needsPlay = trigger || !ringHandle;
    if (!needsPlay || now < retryAfterMs) return;
    if (ringHandle) clearHandleLocked(engine);

    std::string name(event.empty() ? std::string_view("bedrock_throw.ring") : event);
    DepthScope bypass;
    auto handle = engine->play(name, player.getEyePos(), volume, 1.f, std::nullopt);
    if (!handle) {
        retryAfterMs = now + 500;
        return;
    }
    ringHandle = handle;
    ringEngine = engine;
    ringUntilMs = now + std::min<std::uint64_t>(remainingMs, 120'000u);
    retryAfterMs = 0;
}


float environmentScale(audio::Cue cue) noexcept {
    if (!active.load(std::memory_order_acquire) || cue == audio::Cue::Ring || cue >= audio::Cue::Count) return 1.f;
    return environment.load(std::memory_order_acquire);
}

bool nativeHooks() noexcept { return hooksReady.load(std::memory_order_acquire); }
} // namespace bt::flashaudio
