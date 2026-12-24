// SPDX-License-Identifier: GPL-3.0-only
#include "state/Flash.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string_view>

static bool near(float a, float b, float eps = 0.002f) { return std::abs(a - b) <= eps; }

int main() {
    using namespace bt::flash;
    Config cfg;
    State state;
    Exposure full;
    full.strength = {1.f, 1.f, 1.f};
    assert(apply(state, full, cfg, 100));
    auto atStart = sample(state, 100);
    assert(near(atStart.channels[Visual].intensity, 1.f));
    assert(atStart.channels[Visual].holdRemaining == 36);
    assert(atStart.channels[Visual].recoverRemaining == 40);
    assert(atStart.channels[Hearing].holdRemaining == 40);
    assert(atStart.channels[Hearing].recoverRemaining == 70);
    assert(atStart.channels[Concuss].holdRemaining == 20);
    assert(atStart.channels[Concuss].recoverRemaining == 40);

    auto atHoldEnd = sample(state, 135);
    assert(near(atHoldEnd.channels[Visual].intensity, 1.f));
    auto atFadeStart = sample(state, 136);
    assert(near(atFadeStart.channels[Visual].intensity, 1.f));
    auto inFade = sample(state, 137);
    assert(inFade.channels[Visual].intensity < 1.f && inFade.channels[Visual].intensity > .99f);
    auto midFade = sample(state, 156);
    assert(near(midFade.channels[Visual].intensity, .5f, .01f));
    assert(sample(state, 176).channels[Visual].intensity == 0.f);

    State merged;
    assert(apply(merged, full, cfg, 100));
    auto baseRevision = merged.revision;
    assert(apply(merged, full, cfg, 140));
    assert(merged.revision > baseRevision);
    auto visual = sample(merged, 140).channels[Visual];
    assert(near(visual.intensity, 1.f));
    assert(visual.holdRemaining == 36 && visual.recoverRemaining == 14);
    assert(sample(merged, 185).channels[Visual].intensity > 0.f);
    assert(sample(merged, 190).channels[Visual].intensity == 0.f);
    auto hearing = sample(merged, 140).channels[Hearing];
    assert(hearing.holdRemaining == 40 && hearing.recoverRemaining == 50);
    assert(sample(merged, 230).channels[Hearing].intensity == 0.f);

    State independent;
    Exposure visualOnly;
    visualOnly.strength[Visual] = .5f;
    assert(apply(independent, visualOnly, cfg, 0));
    auto weak = sample(independent, 0).channels[Visual];
    assert(near(weak.intensity, .5f));
    assert(weak.holdRemaining == 18 && weak.recoverRemaining == 20);
    assert(sample(independent, 0).channels[Hearing].intensity == 0.f);
    assert(sample(independent, 0).channels[Concuss].intensity == 0.f);

    Config uncapped = cfg;
    uncapped.concussCap = 0.f;
    State concuss;
    Exposure cOnly;
    cOnly.strength[Concuss] = 1.f;
    assert(apply(concuss, cOnly, uncapped, 0));
    assert(apply(concuss, cOnly, uncapped, 30));
    assert(sample(concuss, 30).channels[Concuss].holdRemaining == 20);
    assert(sample(concuss, 90).channels[Concuss].intensity == 0.f);

    Received received;
    Incoming first;
    first.session = 7;
    first.revision = 10;
    first.dimension = 1;
    first.tinnitusGain = .6f;
    first.customTinnitus = true;
    first.tinnitusEvent[0] = 'b';
    first.tinnitusEvent[1] = 't';
    first.tinnitusEvent[2] = '.';
    first.tinnitusEvent[3] = 'r';
    first.tinnitusEvent[4] = 'i';
    first.tinnitusEvent[5] = 'n';
    first.tinnitusEvent[6] = 'g';
    first.channels[Visual] = {.8f, 100, 200};
    first.channels[Hearing] = {.6f, 50, 150};
    assert(accept(received, first, 1000));
    assert(received.session == 7 && received.revision == 10 && received.dimension == 1);
    assert(received.customTinnitus && std::string_view(received.tinnitusEvent.data()) == "bt.ring");
    assert(near(intensity(received, Visual, 1100), .8f));
    assert(near(intensity(received, Visual, 1200), .4f, .01f));
    assert(intensity(received, Visual, 1300) == 0.f);

    Incoming stale = first;
    stale.revision = 10;
    assert(!accept(received, stale, 2000));
    Incoming old = first;
    old.revision = 9;
    assert(!accept(received, old, 2000));

    Incoming clear;
    clear.session = 7;
    clear.revision = 11;
    clear.dimension = 2;
    clear.clear = true;
    assert(accept(received, clear, 2000));
    assert(received.dimension == 2 && !received.customTinnitus && received.tinnitusGain == 0.f);
    assert(intensity(received, Visual, 2000) == 0.f);

    Incoming reconnected;
    reconnected.session = 8;
    reconnected.revision = 1;
    reconnected.dimension = 0;
    reconnected.channels[Hearing] = {1.f, 10, 10};
    assert(accept(received, reconnected, 3000));
    assert(received.session == 8 && received.revision == 1 && near(intensity(received, Hearing, 3000), 1.f));

    // Client cleared its local state on respawn/dimension change but kept the
    // last accepted revision. A stale query reply at that revision is rejected,
    // while a fresh server revision revives presentation for a live state.
    Received clearedLocally;
    clearedLocally.session = 7;
    clearedLocally.revision = 11;
    Incoming staleQueryReply;
    staleQueryReply.session = 7;
    staleQueryReply.revision = 11;
    staleQueryReply.channels[Visual] = {.9f, 20, 20};
    assert(!accept(clearedLocally, staleQueryReply, 4000));
    Incoming freshQueryReply = staleQueryReply;
    freshQueryReply.revision = 12;
    assert(accept(clearedLocally, freshQueryReply, 4000));
    assert(near(intensity(clearedLocally, Visual, 4000), .9f));

    clearReceived(received);
    assert(received.session == 0 && received.revision == 0 && !received.customTinnitus);
    std::puts("PASS: flash envelopes, caps, independent channels, client revision, clear and reconnect reset");
    return 0;
}
