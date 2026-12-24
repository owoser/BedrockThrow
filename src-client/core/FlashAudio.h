// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "state/Audio.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

class Player;

namespace bt::flashaudio {
inline constexpr float defaultRingCap = .38f;
inline constexpr float mutePoint = .72f;
inline constexpr float envelopeExponent = 1.3f;
inline constexpr float ringSlope = .85f;

inline float finiteClamp(float value, float low, float high) {
    return std::isfinite(value) ? std::clamp(value, low, high) : 0.f;
}

// Event scaling fallback. SoundEngine does not expose a mutable per-handle gain for
// handles returned by play(), so only BedrockThrow-owned event paths use this factor.
inline float environmentGain(float hearing) {
    float u = finiteClamp(hearing, 0.f, 1.f);
    if (u >= mutePoint) return 0.f;
    return std::pow(std::max(0.f, 1.f - u / mutePoint), envelopeExponent);
}

inline float ringLevel(float hearing, float cap = defaultRingCap) {
    float u = finiteClamp(hearing, 0.f, 1.f);
    return std::min(std::max(0.f, std::isfinite(cap) ? cap : 0.f), ringSlope * u);
}

inline float ringGain(float hearing, audio::Mix const& mix, float cap = defaultRingCap,
                      bool allowed = true) {
    if (!allowed) return 0.f;
    return ringLevel(hearing, cap) * audio::gain(mix, audio::Cue::Ring);
}

inline std::string lowerAscii(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

inline bool eligibleSoundName(std::string_view name) {
    auto lower = lowerAscii(name);
    if (lower.empty()) return false;
    for (std::string_view blocked : {"music", "record", "ui.", ".ui", "/ui/", "voice", "chat", "tts", "text_to_speech",
                                     "menu", "notification", "ring", "tinnitus"}) {
        if (lower.find(blocked) != std::string::npos) return false;
    }
    if (lower.starts_with("bedrock_throw."))
        return lower != "bedrock_throw.ring" && lower.find("tinnitus") == std::string::npos;
    if (lower.starts_with("tacz_3d/") || lower.starts_with("tacz_sounds/")) {
        for (std::string_view token : {"_shoot", "/shoot", ".shoot", "_silence", "/silence", "_explosion",
                                       "/explosion", "_fire", "/fire", "_hit", "/hit"}) {
            if (lower.find(token) != std::string::npos) return true;
        }
        return false;
    }
    for (std::string_view prefix : {"random.explode", "random.explosion", "random.fuse", "explosion.",
                                    "explode.", "damage.", "hit.", "attack.", "projectile.", "weapon.",
                                    "gun.", "shot.", "blast.", "grenade.", "bomb."}) {
        if (lower.starts_with(prefix)) return true;
    }
    for (std::string_view token : {".attack", ".shoot", ".explode", ".explosion", ".hurt"}) {
        if (lower.find(token) != std::string::npos) return true;
    }
    return false;
}

bool enable();
void disable();
void clear();
void setRingAllowed(bool allowed) noexcept;
void update(Player& player, std::uint32_t session, float hearing, std::uint64_t remainingMs,
            bool trigger, std::string_view event, float gainCap);
float environmentScale(audio::Cue cue) noexcept;
bool nativeHooks() noexcept;
} // namespace bt::flashaudio
