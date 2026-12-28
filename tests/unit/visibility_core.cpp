// SPDX-License-Identifier: GPL-3.0-only
// Pure tests for smoke outline occlusion geometry and confirmation state.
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
        assert(fullyOccluded(small, {5.f, .5f, .5f}, [](Point, Point) { return true; }));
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
        Point const p{0.f, 64.f, 0.f};
        auto update = model.observe(1, 2, 0, 7, p, true, true, true);
        assert(!update.outlineChanged && !model.outlineHidden(1, 2));
        update = model.observe(1, 2, 0, 7, p, true, true, true);
        assert(update.outlineChanged && update.outlineHidden && model.outlineHidden(1, 2));
        update = model.observe(1, 2, 0, 7, {1.f, 64.f, 0.f}, true, true, true);
        assert(!update.outlineChanged && model.outlineHidden(1, 2));
        update = model.observe(1, 2, 0, 7, p, true, false, true);
        assert(update.outlineChanged && !update.outlineHidden && model.size() == 0);

        model.observe(1, 2, 0, 7, p, true, true, true);
        model.observe(1, 2, 0, 7, p, true, true, true);
        update = model.observe(1, 2, 1, 7, p, true, true, true);
        assert(update.outlineChanged && !update.outlineHidden && model.size() == 0);

        model.observe(1, 2, 0, 7, p, true, true, true);
        model.observe(1, 2, 0, 7, p, true, true, true);
        update = model.observe(1, 2, 0, 8, p, true, true, true);
        assert(update.outlineChanged && !update.outlineHidden && model.size() == 0);

        model.observe(1, 2, 0, 7, p, true, true, true);
        model.observe(1, 2, 0, 7, p, true, true, true);
        update = model.observe(1, 2, 0, 7, p, false, true, true);
        assert(update.outlineChanged && !update.outlineHidden && model.size() == 0);
        assert(!model.observe(1, 1, 0, 7, p, true, true, true).outlineChanged && model.size() == 0);
    }
    {
        StateModel model;
        Point const p{0.f, 0.f, 0.f};
        model.observe(1, 2, 0, 0, p, true, true, true);
        model.observe(1, 2, 0, 0, p, true, true, true);
        model.observe(1, 3, 0, 0, p, true, true, true);
        model.observe(4, 2, 0, 0, p, true, true, true);
        assert(model.outlineHidden(1, 2) && model.size() == 3);
        auto keys = model.keysForViewer(1);
        assert(keys.size() == 2);
        int drained = 0, hiddenRows = 0;
        model.drainViewer(1, [&](PairKey const&, bool wasHidden) {
            ++drained;
            if (wasHidden) ++hiddenRows;
        });
        assert(drained == 2 && hiddenRows == 1);
        assert(model.keysForViewer(1).empty() && model.size() == 1);
        int targets = 0;
        model.drainTarget(2, [&](PairKey const&, bool) { ++targets; });
        assert(targets == 1 && model.size() == 0);
        model.observe(5, 6, 0, 0, p, true, true, true);
        model.observe(5, 6, 0, 0, p, true, true, true);
        bool erasedOutline = false;
        assert(model.erasePair(5, 6, &erasedOutline) && erasedOutline);
        assert(!model.erasePair(5, 6));
        model.clear();
        assert(model.size() == 0);
    }
    std::puts("visibility outline core ok");
    return 0;
}
