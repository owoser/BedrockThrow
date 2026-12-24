// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "state/FirePrefs.h"

namespace bt::local {
// Local-only controls.txt bits. Bits 0..22 keep their shipped meaning.
inline constexpr unsigned smokeParticlesOnly = 1u << 23;
inline constexpr unsigned flashDark = 1u << 24;
inline constexpr unsigned flashNoShake = 1u << 25;
inline constexpr unsigned flashNoRing = 1u << 26;
inline constexpr unsigned knownMask = (1u << 27) - 1;

inline constexpr unsigned accessMask =
    (3u << 21) | smokeParticlesOnly | flashDark | flashNoShake | flashNoRing;

inline int quality(unsigned prefs) { return visual::quality(prefs); }
inline bool particlesOnly(unsigned prefs) { return (prefs & smokeParticlesOnly) != 0; }
inline bool darkFlash(unsigned prefs) { return (prefs & flashDark) != 0; }
inline bool noShake(unsigned prefs) { return (prefs & flashNoShake) != 0; }
inline bool noRing(unsigned prefs) { return (prefs & flashNoRing) != 0; }

inline bool valid(unsigned prefs) {
    unsigned key = prefs & 255u;
    return (prefs & ~knownMask) == 0 && key >= 'A' && key <= 'Z' && visual::brightness(prefs) >= 1 &&
           visual::quality(prefs) <= 2;
}
} // namespace bt::local
