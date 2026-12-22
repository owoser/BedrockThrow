// SPDX-License-Identifier: GPL-3.0-only
#pragma once
namespace bt::visual {
constexpr unsigned light = 1 << 10, glass = 1 << 11, sparks = 1 << 12, smoke = 1 << 13, drops = 1 << 14,
                   audio = 1 << 15, lod = 1 << 16;
constexpr unsigned defaults = light | glass | sparks | smoke | drops | audio | lod | (15u << 17) | (2u << 21);
inline int brightness(unsigned p) { return (p >> 17) & 15; }
inline int quality(unsigned p) { return (p >> 21) & 3; }
} // namespace bt::visual
