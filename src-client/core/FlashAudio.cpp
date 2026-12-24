// SPDX-License-Identifier: GPL-3.0-only
#include "FlashAudio.h"
#include "Audio.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/mod/NativeMod.h"
#include "ll/api/service/TargetedBedrock.h"
#include "mc/client/game/ClientInstance.h"
#include "mc/client/sound/SoundEngine.h"
#include "mc/deps/audio/PlaySoundOptions.h"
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

using PlayNamedMember = std::uint64_t (SoundEngine::*)(
    std::string const&, Vec3 const&, float, float, std::optional<ServerSoundHandle>);
using PlayOptionsMember = std::uint64_t (SoundEngine::*)(PlaySoundOptions);
using PlayMemoryMember = std::uint64_t (SoundEngine::*)(
    Core::Path const&, char const*, std::uint64_t, bool, float, float, float, float, bool, bool);

LL_TYPE_INSTANCE_HOOK(PlayNamedHook, ll::memory::HookPriority::High, SoundEngine,
                      static_cast<PlayNamedMember>(&SoundEngine::$play), std::uint64_t, std::string const& name,
                      Vec3 const& pos, float volume, float pitch, std::optional<ServerSoundHandle> serverSoundHandle) {
    float scale = hookDepth == 0 ? factorFor(eligibleSoundName(name)) : 1.f;
    DepthScope scope;
    return origin(name, pos, volume * scale, pitch, serverSoundHandle);
}

LL_TYPE_INSTANCE_HOOK(PlayOptionsHook, ll::memory::HookPriority::High, SoundEngine,
                      static_cast<PlayOptionsMember>(&SoundEngine::$play), std::uint64_t, PlaySoundOptions options) {
    if (hookDepth == 0) {
        options.mVolume = static_cast<float>(options.mVolume) * factorFor(eligibleSoundName(options.mName.get()));
    }
    DepthScope scope;
    return origin(options);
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
    if (PlayNamedHook::hook() != 0) return false;
    if (PlayOptionsHook::hook() != 0) {
        PlayNamedHook::unhook();
        return false;
    }
    if (PlayFromMemoryHook::hook() != 0) {
        PlayOptionsHook::unhook();
        PlayNamedHook::unhook();
        return false;
    }
    hooksReady.store(true, std::memory_order_release);
    return true;
}

void uninstallHooks() {
    if (!hooksReady.exchange(false, std::memory_order_acq_rel)) return;
    PlayFromMemoryHook::unhook();
    PlayOptionsHook::unhook();
    PlayNamedHook::unhook();
}
} // namespace

bool enable() {
    active.store(true, std::memory_order_release);
    ringAllowed.store(true, std::memory_order_release);
    environment.store(1.f, std::memory_order_release);
    if (!installHooks()) {
        if (auto mod = ll::mod::NativeMod::current())
            mod->getLogger().warn("BT flash audio hooks unavailable; native/adapter sounds keep original volume");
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

bool nativeHooks() noexcept { return hooksReady.load(std::memory_order_acquire); }
} // namespace bt::flashaudio
