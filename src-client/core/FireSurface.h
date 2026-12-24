// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "state/Fire.h"
#include <array>
#include <span>
#include <tuple>

namespace bt::fireview::surface {
using firezone::Cell;
using firezone::Pos;
constexpr unsigned period = 10;
constexpr unsigned budget = 112;
constexpr unsigned absent = firezone::capacity;

// Store only the positive axes of a surface. Each shared edge / corner has one owner.
struct Links {
    unsigned u = absent, v = absent, diagonal = absent, foot = absent;
};
inline std::vector<Links> connect(std::span<Cell const> cells) {
    std::map<std::tuple<Pos, int, int>, unsigned> index;
    std::vector<Links> links(cells.size());
    for (unsigned i = 0; i < cells.size(); ++i) {
        auto c = cells[i];
        if (c.face != firezone::falling) index.emplace(std::tuple{c.pos(), c.face, c.height}, i);
    }
    for (unsigned i = 0; i < cells.size(); ++i) {
        auto c = cells[i];
        if (c.face == firezone::falling) continue;
        auto lookup = [&](Pos pos) {
            auto it = index.find({pos, c.face, c.height});
            return it == index.end() ? absent : it->second;
        };
        // XZ on horizontal faces, XY on Z walls, ZY on X walls.
        int u = c.face >= 4 ? 3 : 5, v = c.face < 2 ? 3 : 1;
        auto p = c.pos();
        links[i] = {lookup(p.step(u)), lookup(p.step(v)), lookup(p.step(u).step(v))};
        // Streams end when they reach a floor. A full-height open voxel
        // below the last wall patch may contain only a lit floor face.
        if (c.face >= 2 && !c.height && lookup(p.step(0)) == absent) {
            auto floor = index.find({p.step(0), firezone::floorFace, 0});
            if (floor != index.end()) links[i].foot = floor->second;
        }
    }
    return links;
}

inline bool due(unsigned age, unsigned start, unsigned seed, bool snapshot) {
    return age >= start && (age == start || snapshot || (age - start + seed) % period == 0);
}

// Shift by half a block only into a lit neighbour. At distance a shared
// corner patch replaces two edge patches. Never cut across an L-shaped void.
template <class Visible, class Paint>
void join(Links links, unsigned face, int quality, Visible visible, Paint paint) {
    bool u = links.u != absent && visible(links.u);
    bool v = links.v != absent && visible(links.v);
    auto offset = [&](bool alongU, bool alongV) {
        paint(Pos{int(alongU && face < 4), int(alongV && face >= 2),
                  int((alongU && face >= 4) || (alongV && face < 2))});
    };
    if (u && v && links.diagonal != absent && visible(links.diagonal)) {
        offset(true, true);
        if (quality < 2) return;
    }
    if (u) offset(true, false);
    if (v) offset(false, true);
}

// Defer secondary effects until every area has had a chance to draw its base.
template <class T> struct Layer {
    std::array<T, budget> entries;
    unsigned count = 0;
    void add(T value) {
        if (count < budget) entries[count++] = value;
    }
    template <class Emit> void flush(unsigned& remaining, Emit emit) const {
        unsigned n = std::min(remaining, count);
        for (unsigned i = 0; i < n; ++i)
            emit(entries[i]);
        remaining -= n;
    }
};
} // namespace bt::fireview::surface
