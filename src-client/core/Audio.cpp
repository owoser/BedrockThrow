// SPDX-License-Identifier: GPL-3.0-only
#include "Audio.h"
#include "FlashAudio.h"
#include "ClientWorld.h"
#include "protocol/SoundEvent.h"
#include "ll/api/mod/NativeMod.h"
#include "ll/api/service/TargetedBedrock.h"
#include "mc/deps/audio/ServerSoundHandle.h"
#include "mc/client/game/ClientInstance.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/client/sound/SoundEngine.h"
#include <cmath>
#include <mutex>
#include <string>
namespace bt::audio {
namespace {
std::mutex guard;
Mix mix = defaults;
std::vector<SoundEvent::Data> queue;
bool trace = false;
} // namespace
struct Handler final : ll::network::PacketHandlerBase<Handler, SoundEvent, ll::network::PacketSide::Client> {
    void handlePacket(NetworkIdentifier const&, NetEventCallback&, ll::network::PacketSide,
                      SoundEvent const& e) const {
        if (!e.data.valid()) return;
        std::lock_guard lock(guard);
        if (queue.size() < 128) queue.push_back(e.data);
    }
};
void apply(Mix const& v) {
    std::lock_guard lock(guard);
    mix = v;
}
Mix current() {
    std::lock_guard lock(guard);
    return mix;
}
void clear() {
    {
        std::lock_guard lock(guard);
        queue.clear();
        trace = false;
    }
    flashaudio::clear();
}
void play(Cue cue, Vec3 const& pos, float volume, float pitch, std::string_view event) {
    auto settings = current();
    auto ci = ll::service::getClientInstance();
    auto* p = ci ? ci->getLocalPlayer() : nullptr;
    volume *= gain(settings, cue);
    volume *= flashaudio::environmentScale(cue);
    if (!p || volume <= 0 || cue >= Cue::Count) return;
    if (!settings[Materials] && cue >= Cue::Stone && cue <= Cue::Soft) cue = Cue::Stone;
    auto source = pos;
    if (cue == Cue::Distant || cue == Cue::Bang) {
        // Keep the bearing inside the engine's normal 16-block attenuation radius.
        auto eye = p->getEyePos();
        auto d = pos - eye;
        float dist = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        float range = cue == Cue::Distant ? 64.f : 32.f;
        if (dist >= range) return;
        source = eye + d * (16.f / range);
        if (cue == Cue::Distant) volume *= .56f;
    }
    auto name = event.empty() ? std::string("bedrock_throw.") + bank[unsigned(cue)].name : std::string(event);
    auto handle = ci->getSoundEngine()->play(name, source, volume, pitch, std::nullopt);
    if (trace)
        ll::mod::NativeMod::current()->getLogger().info("BT audio {} gain={:.2f} handle={}", name, volume, handle);
}
void tick(Player& player, uint32_t session, bool debug) {
    if (!session) return;
    auto ci = ll::service::getClientInstance();
    if (!ci || !clientworld::usable(player, *ci)) return;
    auto dimension = int(player.getDimensionId());
    std::vector<SoundEvent::Data> batch;
    {
        std::lock_guard lock(guard);
        batch.swap(queue);
    }
    trace = debug;
    for (auto const& e : batch)
        if (e.session == session && dimension == e.dimension)
            play(e.cue, {e.x, e.y, e.z}, e.gain, e.pitch, e.soundId());
}
} // namespace bt::audio