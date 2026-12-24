// SPDX-License-Identifier: GPL-3.0-only
#include "protocol/Flash.h"
#include <cassert>
#include <cstdio>
#include <type_traits>

int main() {
    using namespace bt::flash;
    static_assert(sizeof(FlashSnapshot::Channel) == 8);
    static_assert(sizeof(FlashSnapshot::Data) == 120);
    static_assert(offsetof(FlashSnapshot::Data, dimension) == 16);
    static_assert(offsetof(FlashSnapshot::Data, tinnitusEvent) == 56);
    static_assert(std::is_trivially_copyable_v<FlashSnapshot::Data>);
    static_assert(FlashSnapshot::CustomPacketId != FlashQuery::CustomPacketId);
    static_assert(FlashSnapshot::Side == ll::network::PacketSide::Client);
    static_assert(FlashQuery::Side == ll::network::PacketSide::Server);

    FlashSnapshot::Data data;
    assert(!data.valid());
    data.session = 3;
    data.revision = 9;
    data.serverTick = 1234;
    data.dimension = -7;
    data.channels[Visual] = {.75f, 1000, 2000};
    data.setTinnitus("bedrock_throw.ring", .5f);
    assert(data.valid());
    assert(data.tinnitus() == "bedrock_throw.ring");
    assert((data.tinnitusFlags & CustomTinnitusEvent) != 0);
    assert(data.tinnitusGain == .5f);

    data.setTinnitus("bad sound\nname", 9.f);
    assert(data.valid());
    assert(data.tinnitus() == "badsoundname");
    assert(data.tinnitusGain == 4.f);

    auto clear = FlashSnapshot::Data{};
    clear.session = 3;
    clear.revision = 10;
    clear.dimension = 4;
    clear.flags = ClearSnapshot;
    assert(clear.valid());

    auto invalid = data;
    invalid.channels[Visual].intensity = 1.1f;
    assert(!invalid.valid());
    invalid = data;
    invalid.channels[Visual].holdMs = MaxPhaseMs + 1;
    assert(!invalid.valid());
    invalid = data;
    invalid.tinnitusEvent.fill('a');
    assert(!invalid.valid());
    invalid = data;
    invalid.tinnitusFlags = 2;
    assert(!invalid.valid());

    FlashQuery::Data query;
    assert(!query.valid());
    query.session = 3;
    query.revision = 9;
    assert(query.valid());
    assert(sizeof(query) == 8);

    std::puts("PASS: flash snapshot/query channel IDs, padding-free layout, bounds and tinnitus payload");
    return 0;
}
