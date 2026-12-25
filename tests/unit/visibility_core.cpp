// SPDX-License-Identifier: GPL-3.0-only
// Pure unit tests for the visibility occlusion geometry and confirmation state
// machine. Engine, packets and smoke runtime are covered by visibility_runtime.
#include "../../src-runtime/visibility/Occlusion.h"
#include "../../src-runtime/visibility/VisibilityState.h"
#include <cassert>
#include <cmath>
#include <cstdio>

int main() {
    using namespace bt::visibility;
    {
        Box box{{-0.6f, 0.f, -0.6f}, {0.6f, 1.8f, 0.6f}};
        assert(valid(box));
        auto samples = samplePoints(box);
        assert(samples.size() == 9);
        int minCorner = 0, maxCorner = 0, center = 0;
        for (auto const& p : samples) {
            if (p.x == -0.6f && p.y == 0.f && p.z == -0.6f) ++minCorner;
            if (p.x == 0.6f && p.y == 1.8f && p.z == 0.6f) ++maxCorner;
            if (p.x == 0.f && p.y == 0.9f && p.z == 0.f) ++center;
        }
        assert(minCorner == 1 && maxCorner == 1 && center == 1);
        Box invalid{{0.f, 2.f, 0.f}, {0.f, 1.f, 0.f}};
        assert(!valid(invalid));
    }
    {
        Box box{{2.f, 2.f, 2.f}, {4.f, 4.f, 4.f}};
        assert(segmentIntersectsBox({0.f, 3.f, 3.f}, {6.f, 3.f, 3.f}, box));
        assert(!segmentIntersectsBox({0.f, 1.f, 3.f}, {6.f, 1.f, 3.f}, box));
        assert(segmentIntersectsBox({3.f, 3.f, 3.f}, {3.f, 3.f, 3.f}, box));
        assert(!segmentIntersectsBox({0.f, 1.f, 1.f}, {1.f, 1.f, 1.f}, box));
        assert(segmentIntersectsBox({6.f, 3.f, 3.f}, {0.f, 3.f, 3.f}, box));
    }
    {
        Box small{{0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}};
        auto f = fullyOccluded(small, {5.f, .5f, .5f}, [](Point, Point) { return true; });
        assert(f);
        int calls = 0;
        auto exposed = fullyOccluded(small, {5.f, .5f, .5f}, [&](Point, Point to) {
            ++calls;
            return !(to.y == 1.f && to.x == 1.f);
        });
        assert(!exposed && calls >= 1);
    }
    {
        assert(occlusionThreshold(1000) == 1.f);
        assert(occlusionThreshold(250) == .25f);
        assert(occlusionThreshold(8000) == 8.f);
        assert(occlusionThreshold(100) == 1.f);
        assert(smokeCoverLoad(2.f, 4.f, 2.f) == 1.f);
        assert(std::abs(smokeCoverLoad(1.f, 2.f, 1.5f) - .75f) < 1e-5f);
        assert(smokeCoverLoad(0.f, 1.f, 1.f) == 0.f);
        assert(smokeCoverLoad(1.f, 1.f, 0.f) == 0.f);
        assert(smokeCoverLoad(3.f, 2.f, 5.f) == 1.f);
    }
    {
        StateModel model;
        Point const p0{0.f, 0.f, 0.f};
        auto u = model.observe(1, 2, 0, 0, p0, true, false, true, true);
        assert(!u.entityChanged && !u.outlineChanged);
        assert(model.size() == 0);
        u = model.observe(1, 2, 0, 0, p0, true, true, true, true);
        assert(!u.entityChanged && !u.entityHidden && !u.outlineChanged && !u.outlineHidden);
        assert(model.size() == 1 && !model.hidden(1, 2) && !model.outlineHidden(1, 2));
        u = model.observe(1, 2, 0, 0, p0, true, true, true, true);
        assert(u.entityChanged && u.entityHidden && u.outlineChanged && u.outlineHidden);
        assert(model.hidden(1, 2) && model.outlineHidden(1, 2) && model.hiddenCount() == 1);
        u = model.observe(1, 2, 0, 0, p0, true, true, true, true);
        assert(!u.entityChanged && !u.outlineChanged);
        u = model.observe(1, 2, 0, 0, p0, true, false, true, true);
        assert(u.entityChanged && !u.entityHidden && u.outlineChanged && !u.outlineHidden);
        assert(!model.hidden(1, 2) && model.size() == 0);
    }
    {
        // Entity and outline switches are independent.
        StateModel model;
        Point const p0{0.f, 0.f, 0.f};
        model.observe(1, 2, 0, 0, p0, true, true, false, true);
        auto u = model.observe(1, 2, 0, 0, p0, true, true, false, true);
        assert(!u.entityChanged && !u.entityHidden);
        assert(u.outlineChanged && u.outlineHidden);
        assert(!model.hidden(1, 2) && model.outlineHidden(1, 2));
        u = model.observe(1, 2, 0, 0, p0, true, true, true, false);
        assert(u.entityChanged && u.entityHidden);
        assert(u.outlineChanged && !u.outlineHidden);
        assert(model.hidden(1, 2) && !model.outlineHidden(1, 2));
        u = model.observe(1, 2, 0, 0, p0, true, true, false, false);
        assert(u.entityChanged && !u.entityHidden && !u.outlineHidden);
        assert(model.size() == 0);
    }
    {
        StateModel model;
        Point const p0{0.f, 64.f, 0.f};
        model.observe(1, 2, 0, 7, p0, true, true, true, true);
        auto u = model.observe(1, 2, 0, 7, p0, true, true, true, true);
        assert(u.entityChanged && u.entityHidden);
        u = model.observe(1, 2, 0, 7, {1.f, 64.f, 0.f}, true, true, true, true);
        assert(!u.entityChanged && model.hidden(1, 2));
        u = model.observe(1, 2, 0, 7, {20.f, 64.f, 0.f}, true, true, true, true);
        assert(u.entityChanged && !u.entityHidden && model.size() == 0);

        model.observe(1, 2, 0, 7, p0, true, true, true, true);
        model.observe(1, 2, 0, 7, p0, true, true, true, true);
        u = model.observe(1, 2, 1, 7, p0, true, true, true, true);
        assert(u.entityChanged && !u.entityHidden && model.size() == 0);

        model.observe(1, 2, 0, 7, p0, true, true, true, true);
        model.observe(1, 2, 0, 7, p0, true, true, true, true);
        u = model.observe(1, 2, 0, 8, p0, true, true, true, true);
        assert(u.entityChanged && !u.entityHidden && model.size() == 0);

        model.observe(1, 2, 0, 7, p0, true, true, true, true);
        model.observe(1, 2, 0, 7, p0, true, true, true, true);
        u = model.observe(1, 2, 0, 7, p0, false, true, true, true);
        assert(u.entityChanged && !u.entityHidden && model.size() == 0);
        assert(model.observe(1, 1, 0, 7, p0, true, true, true, true).entityChanged == false && model.size() == 0);
    }
    {
        StateModel model;
        Point const p0{0.f, 0.f, 0.f};
        model.observe(1, 2, 0, 0, p0, true, true, true, true);
        model.observe(1, 2, 0, 0, p0, true, true, true, true);
        model.observe(1, 3, 0, 0, p0, true, true, true, true);
        model.observe(4, 2, 0, 0, p0, true, true, true, true);
        assert(model.hiddenCount() == 1);
        auto keys = model.keysForViewer(1);
        assert(keys.size() == 2);
        int drained = 0, hiddenRows = 0;
        model.drainViewer(1, [&](PairKey const&, bool wasHidden) {
            ++drained;
            if (wasHidden) ++hiddenRows;
        });
        assert(drained == 2 && hiddenRows == 1);
        assert(model.keysForViewer(1).empty());
        assert(model.size() == 1);
        int targets = 0;
        model.drainTarget(2, [&](PairKey const&, bool) { ++targets; });
        assert(targets == 1 && model.size() == 0);
        model.observe(5, 6, 0, 0, p0, true, true, true, true);
        model.observe(5, 6, 0, 0, p0, true, true, true, true);
        bool erasedWasHidden = false, erasedOutline = false;
        assert(model.erasePair(5, 6, &erasedWasHidden, &erasedOutline) && erasedWasHidden && erasedOutline);
        assert(!model.erasePair(5, 6));
        model.clear();
        assert(model.size() == 0 && model.hiddenCount() == 0);
    }
    std::puts("visibility core ok");
    return 0;
}