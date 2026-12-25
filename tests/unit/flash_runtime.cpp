// SPDX-License-Identifier: MIT
// Drives the real src-runtime/Flash.cpp with minimal engine, panel and packet
// stubs. Engine objects that cannot be represented faithfully (real block
// storage, player attributes and packet transport) are isolated in this file;
// the filtering, occlusion, query admission, revision and cleanup algorithms
// under test are the production functions included below.
#include "../../src-runtime/Flash.h"
#include "../../src-common/protocol/Flash.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

class Level;

struct CapturedPacket {
    bt::flash::FlashSnapshot packet;
    ActorUniqueID player;
};

namespace test_state {
inline std::vector<CapturedPacket> packets;
inline std::vector<std::string> warnings;
inline int smokeCalls = 0;
inline float smokeThickness = 0.f;
inline int modifierAdds = 0;
inline int modifierRemoves = 0;
inline Level* serviceLevel = nullptr;
} // namespace test_state

namespace mce {
struct UUID {
    std::uint64_t a = 0, b = 0;
    constexpr UUID() = default;
    constexpr UUID(std::uint64_t first, std::uint64_t second) : a(first), b(second) {}
    bool operator==(UUID const& other) const = default;
};
} // namespace mce

namespace SharedTypes::v1_26_20 {
enum class MaterialType : unsigned {
    Air,
    Stone,
    Glass,
    Ice,
    Grate,
    Leaves,
    Water,
    Lava,
    Fire,
    Bubble,
    Portal,
};
}

struct BlockMaterial {
    SharedTypes::v1_26_20::MaterialType mType = SharedTypes::v1_26_20::MaterialType::Air;
};

struct Block {
    bool air = true;
    bool solid = false;
    SharedTypes::v1_26_20::MaterialType material = SharedTypes::v1_26_20::MaterialType::Air;
    std::string name;

    static Block airBlock() { return {}; }
    static Block solidBlock(std::string type = "minecraft:stone") {
        Block value;
        value.air = false;
        value.solid = true;
        value.material = SharedTypes::v1_26_20::MaterialType::Stone;
        value.name = std::move(type);
        return value;
    }
    static Block glassBlock(std::string type = "minecraft:glass") {
        Block value;
        value.air = false;
        value.material = SharedTypes::v1_26_20::MaterialType::Glass;
        value.name = std::move(type);
        return value;
    }
    bool isAir() const { return air; }
    BlockMaterial getMaterial() const { return {material}; }
    std::string const& getTypeName() const { return name; }
};

struct AABB {
    Vec3 min{}, max{};
    AABB() = default;
    AABB(Vec3 lo, Vec3 hi) : min(lo), max(hi) {}
};

struct NetworkIdentifier {
    std::uint64_t value = 0;
    bool operator==(NetworkIdentifier const&) const = default;
};
template <>
struct std::hash<NetworkIdentifier> {
    std::size_t operator()(NetworkIdentifier const& id) const noexcept { return std::hash<std::uint64_t>{}(id.value); }
};

namespace AttributeModifierOperation {
enum Type { OperationMultiplyBase };
}
namespace AttributeOperands {
enum Type { OperandCurrent };
}

struct AttributeModifier {
    mce::UUID id;
    std::string name;
    float amount = 0.f;
    int operation = 0;
    int operand = 0;
    bool update = false;
    AttributeModifier(mce::UUID idValue, char const* nameValue, float amountValue,
                      AttributeModifierOperation::Type operationValue, AttributeOperands::Type operandValue,
                      bool updateValue)
        : id(idValue), name(nameValue ? nameValue : ""), amount(amountValue), operation(operationValue),
          operand(operandValue), update(updateValue) {}
};

struct AttributeContext {};
class AttributeInstance {
  public:
    std::vector<std::shared_ptr<AttributeModifier>> modifiers;
    void addModifier(std::shared_ptr<AttributeModifier> modifier, AttributeContext const&) {
        ++test_state::modifierAdds;
        modifiers.push_back(std::move(modifier));
    }
    bool removeModifier(mce::UUID const& id, AttributeContext const&) {
        ++test_state::modifierRemoves;
        auto old = modifiers.size();
        std::erase_if(modifiers, [&](auto const& modifier) { return modifier && modifier->id == id; });
        return modifiers.size() != old;
    }
};
struct AttributeInstanceHolder {
    AttributeInstance* mPtr = nullptr;
};
struct MutableAttributeWithContext {
    std::shared_ptr<AttributeInstanceHolder> mInstance;
    std::shared_ptr<AttributeContext> mContext;
};
namespace SharedAttributes {
inline constexpr int MovementSpeed = 0;
inline int MOVEMENT_SPEED() { return MovementSpeed; }
} // namespace SharedAttributes

enum class ActorType { Other, WitherBoss, Dragon };
struct ActorCategory {
    enum Type : unsigned { Mob = 1u, Player = 2u };
};

class Actor {
  public:
    ActorUniqueID id{};
    int dimension = 0;
    Vec3 position{};
    Vec3 eye{};
    Vec3 view{1.f, 0.f, 0.f};
    bool alive = true;
    bool spectator = false;
    bool creative = false;
    bool removed = false;
    unsigned categories = 0;
    ActorType type = ActorType::Other;
    std::vector<std::string> tags;
    AttributeInstance attributeInstance;
    MutableAttributeWithContext attribute;

    Actor() {
        attribute.mInstance = std::make_shared<AttributeInstanceHolder>();
        attribute.mInstance->mPtr = &attributeInstance;
        attribute.mContext = std::make_shared<AttributeContext>();
    }
    virtual ~Actor() = default;
    virtual bool isPlayer() const { return false; }
    bool isAlive() const { return alive; }
    bool isSpectator() const { return spectator; }
    bool isCreative() const { return creative; }
    ActorUniqueID getOrCreateUniqueID() const { return id; }
    int getDimensionId() const { return dimension; }
    Vec3 getEyePos() const { return eye; }
    Vec3 getViewVector(float) const { return view; }
    Vec3 getFeetPos() const { return position; }
    ActorType getEntityTypeId() const { return type; }
    bool hasCategory(ActorCategory::Type category) const { return (categories & category) != 0; }
    MutableAttributeWithContext getMutableAttribute(int) const { return attribute; }
    std::vector<std::string> getTags() const { return tags; }
    bool hasTag(std::string_view tag) const {
        return std::any_of(tags.begin(), tags.end(), [&](auto const& value) { return value == tag; });
    }
};

class Player : public Actor {
  public:
    NetworkIdentifier network{};
    std::uint32_t session = 0;
    bool isPlayer() const override { return true; }
    NetworkIdentifier getNetworkIdentifier() const { return network; }
};

struct BlockPos {
    int x = 0, y = 0, z = 0;
    BlockPos() = default;
    BlockPos(int xValue, int yValue, int zValue) : x(xValue), y(yValue), z(zValue) {}
};

class BlockSource {
  public:
    bool hasChunks = true;
    std::map<std::tuple<int, int, int>, Block> blocks;
    std::vector<Actor*> entities;
    Block air{};

    void setBlock(int x, int y, int z, Block block) { blocks[{x, y, z}] = std::move(block); }
    bool hasChunksAt(BlockPos const&, int, bool) const { return hasChunks; }
    Block const& getBlock(BlockPos const& pos) const {
        auto found = blocks.find({pos.x, pos.y, pos.z});
        return found == blocks.end() ? air : found->second;
    }
    bool isSolidBlockingBlock(BlockPos const& pos) const {
        auto const& block = getBlock(pos);
        return !block.air && block.solid;
    }
    std::vector<Actor*> getEntities(AABB const& box) const {
        std::vector<Actor*> out;
        for (auto* actor : entities) {
            if (!actor) continue;
            auto const& p = actor->position;
            if (p.x >= box.min.x && p.x <= box.max.x && p.y >= box.min.y && p.y <= box.max.y && p.z >= box.min.z &&
                p.z <= box.max.z)
                out.push_back(actor);
        }
        return out;
    }
};

class Dimension {
  public:
    explicit Dimension(BlockSource& source, int value) : region(source), dimension(value) {}
    BlockSource& getBlockSourceFromMainChunkSource() { return region; }
    int getDimensionId() const { return dimension; }

  private:
    BlockSource& region;
    int dimension = 0;
};

class Level {
  public:
    bool clientSide = false;
    std::vector<std::unique_ptr<Player>> players;
    std::vector<std::unique_ptr<Actor>> mobs;

    bool isClientSide() const { return clientSide; }
    template <class F>
    void forEachPlayer(F&& callback) const {
        for (auto const& player : players)
            if (!callback(*player)) break;
    }
    Player* getPlayer(ActorUniqueID id) const {
        for (auto const& player : players)
            if (player->id == id) return player.get();
        return nullptr;
    }
    Actor* fetchEntity(ActorUniqueID id, bool) const {
        for (auto const& player : players)
            if (player->id == id && !player->removed) return player.get();
        for (auto const& mob : mobs)
            if (mob->id == id && !mob->removed) return mob.get();
        return nullptr;
    }
    Player& addPlayer(ActorUniqueID idValue, std::uint32_t session, Vec3 position, Vec3 eye, Vec3 view,
                      int dimension = 0, NetworkIdentifier network = {}) {
        auto player = std::make_unique<Player>();
        player->id = idValue;
        player->session = session;
        player->network = network;
        player->position = position;
        player->eye = eye;
        player->view = view;
        player->dimension = dimension;
        auto* raw = player.get();
        players.push_back(std::move(player));
        return *raw;
    }
    Actor& addMob(ActorUniqueID idValue, Vec3 position, Vec3 eye, Vec3 view, int dimension = 0,
                  ActorType type = ActorType::Other, bool mobCategory = true) {
        auto mob = std::make_unique<Actor>();
        mob->id = idValue;
        mob->position = position;
        mob->eye = eye;
        mob->view = view;
        mob->dimension = dimension;
        mob->type = type;
        if (mobCategory) mob->categories |= ActorCategory::Mob;
        auto* raw = mob.get();
        mobs.push_back(std::move(mob));
        return *raw;
    }
};

namespace ll::mod {
struct Logger {
    template <class... Args>
    void warn(std::string_view message, Args&&...) {
        test_state::warnings.emplace_back(message);
    }
    template <class... Args>
    void info(std::string_view, Args&&...) {}
    template <class... Args>
    void debug(std::string_view, Args&&...) {}
};
class NativeMod {
  public:
    static NativeMod* current() { return currentPtr; }
    Logger& getLogger() { return logger; }
    inline static NativeMod* currentPtr = nullptr;

  private:
    Logger logger;
};
} // namespace ll::mod

namespace ll::service {
inline Level* getLevel() { return test_state::serviceLevel; }
}

namespace bt::panel {
inline std::uint32_t sessionOf(Player& player) { return player.session; }
}

namespace bt::smoke {
inline float thickness(int, Vec3 const&, Vec3 const&) {
    ++test_state::smokeCalls;
    return test_state::smokeThickness;
}
}

namespace bt::pack {
struct Item {
    Kind kind = Flash;
    nlohmann::json effects;
};
}
namespace bt::effects {
struct Payload {
    pack::Item def;
    Rules rules;
    ActorUniqueID owner;
    bool debug = false;
    bool inHand = false;
};
}

struct NetEventCallback {};
namespace ll::network {
template <class Derived, class Packet, PacketSide Side>
struct PacketHandlerBase {};
}

namespace bt::scope {
inline bool managedRoom = false, friendly = false, allowed = true;
inline bool managed(std::uint64_t) { return managedRoom; }
inline bool mayAffect(std::uint64_t, std::int64_t, std::int64_t, bool* ally) {
    *ally = friendly;
    return allowed;
}
}
#include "../../src-runtime/Flash.cpp"

namespace bt::flash::test {
void captureSnapshot(FlashSnapshot const& packet, Player& player) {
    test_state::packets.push_back(CapturedPacket{packet, player.getOrCreateUniqueID()});
}
} // namespace bt::flash::test

namespace bt::flash {
struct World {
    Level level;
    BlockSource region;
    Dimension dimension{region, 0};
    World() { test_state::serviceLevel = &level; }
    ~World() {
        test_state::serviceLevel = &level;
        uninstallMessages();
        test_state::serviceLevel = nullptr;
    }
};

void begin(World& world) {
    test_state::serviceLevel = &world.level;
    uninstallMessages();
    test_state::serviceLevel = &world.level;
    installMessages();
    test_state::packets.clear();
    test_state::warnings.clear();
    test_state::smokeCalls = 0;
    test_state::smokeThickness = 0.f;
    test_state::modifierAdds = 0;
    test_state::modifierRemoves = 0;
}

Player& addPlayer(World& world, std::int64_t id, std::uint32_t session, Vec3 position, Vec3 eye, Vec3 view,
                  bool visible = true, NetworkIdentifier network = {}) {
    auto& player = world.level.addPlayer(ActorUniqueID{id}, session, position, eye, view, 0, network);
    if (visible) world.region.entities.push_back(&player);
    return player;
}

bool hasModifier(Actor& actor, mce::UUID const& id) {
    return std::any_of(actor.attributeInstance.modifiers.begin(), actor.attributeInstance.modifiers.end(),
                       [&](auto const& modifier) { return modifier && modifier->id == id; });
}

void addExternalModifier(Actor& actor) {
    auto modifier = std::make_shared<AttributeModifier>(mce::UUID{0x1234, 0x5678}, "external", -.1f,
                                                        AttributeModifierOperation::OperationMultiplyBase,
                                                        AttributeOperands::OperandCurrent, false);
    actor.attributeInstance.addModifier(std::move(modifier), *actor.attribute.mContext);
}

bool near(float a, float b, float eps = 1e-4f) { return std::abs(a - b) <= eps; }

std::optional<Sample> current(World&, ActorUniqueID id, Tick now) {
    Status status{};
    if (!query(id, status, now)) return std::nullopt;
    return status.sample;
}

void testOcclusionStartCell() {
    Config cfg;
    cfg.glassVisual = .5f;
    cfg.glassHearing = .25f;
    cfg.glassConcuss = .1f;
    BlockSource region;
    Vec3 from{0.5f, 0.5f, 0.5f};
    Vec3 to{2.5f, 0.5f, 0.5f};

    auto open = traceOcclusion(region, cfg, from, to);
    assert(near(open.visual, 1.f) && near(open.hearing, 1.f) && near(open.concuss, 1.f));

    region.setBlock(0, 0, 0, Block::solidBlock());
    auto solidStart = traceOcclusion(region, cfg, from, to);
    assert(solidStart.visual == 0.f && solidStart.hearing == 0.f && solidStart.concuss == 0.f);

    region.setBlock(0, 0, 0, Block::glassBlock());
    auto glassStart = traceOcclusion(region, cfg, from, to);
    assert(near(glassStart.visual, .5f) && near(glassStart.hearing, .25f) && near(glassStart.concuss, .1f));

    region.setBlock(0, 0, 0, Block::airBlock());
    region.setBlock(1, 0, 0, Block::solidBlock());
    auto solidMiddle = traceOcclusion(region, cfg, from, to);
    assert(solidMiddle.visual == 0.f && solidMiddle.hearing == 0.f && solidMiddle.concuss == 0.f);
}

void testEligibilityAndChannels() {
    {
        World world;
        begin(world);
        Rules rules;
        auto options = optionsFromRules(rules, Flash);
        Vec3 origin{1.5f, 1.5f, 0.f};
        auto& target = addPlayer(world, 101, 5, {0.5f, 1.5f, 0.f}, {0.5f, 1.5f, 0.f}, {1.f, 0.f, 0.f});
        addExternalModifier(target);
        assert(trigger(world.level, world.dimension, origin, ActorUniqueID{999}, rules, options, 100));
        auto sample = current(world, target.id, 100);
        assert(sample && sample->channels[Visual].intensity > 0.f && sample->channels[Hearing].intensity > 0.f &&
               sample->channels[Concuss].intensity > 0.f);
        assert(hasModifier(target, SlowModifierId) && hasModifier(target, mce::UUID{0x1234, 0x5678}));

        test_state::packets.clear();
        tick(world.level, 100000);
        assert(size() == 0);
        assert(!hasModifier(target, SlowModifierId) && hasModifier(target, mce::UUID{0x1234, 0x5678}));
        assert(!test_state::packets.empty());
        assert((test_state::packets.back().packet.data.flags & ClearSnapshot) != 0);
    }

    {
        World world;
        begin(world);
        Rules rules;
        auto options = optionsFromRules(rules, Flash);
        Vec3 origin{0.f, 1.f, 0.f};
        auto& owner = addPlayer(world, 111, 1, {100.f, 1.f, 0.f}, {100.f, 1.f, 0.f}, {-1.f, 0.f, 0.f}, false);
        auto& target = addPlayer(world, 112, 2, {1.f, 1.f, 0.f}, {1.f, 1.f, 0.f}, {-1.f, 0.f, 0.f});

        rules[selfFlash] = 0;
        assert(!trigger(world.level, world.dimension, origin, target.id, rules, options, 100));
        assert(size() == 0);
        rules[selfFlash] = 1;
        assert(trigger(world.level, world.dimension, origin, target.id, rules, options, 100));
        assert(size() == 1);
        clear();

        target.creative = true;
        rules[creativeFlash] = 0;
        assert(!trigger(world.level, world.dimension, origin, owner.id, rules, options, 100));
        rules[creativeFlash] = 1;
        rules[affectCreative] = 0;
        assert(!trigger(world.level, world.dimension, origin, owner.id, rules, options, 100));
        rules[affectCreative] = 1;
        assert(trigger(world.level, world.dimension, origin, owner.id, rules, options, 100));
        assert(size() == 1);
        clear();

        target.creative = false;
        owner.tags = {"bt_team:red"};
        target.tags = {"bt_team:red"};
        rules[team] = 0;
        assert(!trigger(world.level, world.dimension, origin, owner.id, rules, options, 100));
        bt::scope::managedRoom = true;
        auto managedOptions = options;
        managedOptions.allyControlScale = 0.f;
        assert(trigger(world.level, world.dimension, origin, owner.id, rules, managedOptions, 100));
        clear();
        bt::scope::friendly = true;
        assert(!trigger(world.level, world.dimension, origin, owner.id, rules, managedOptions, 100));
        bt::scope::friendly = false;
        bt::scope::allowed = false;
        assert(!trigger(world.level, world.dimension, origin, owner.id, rules, options, 100));
        bt::scope::allowed = true;
        bt::scope::managedRoom = false;
        rules[team] = 1;
        assert(trigger(world.level, world.dimension, origin, owner.id, rules, options, 100));
        assert(size() == 1);
        clear();
        target.tags.clear();
        target.alive = false;
        owner.tags.clear();

        auto& mob = world.level.addMob(ActorUniqueID{113}, {1.f, 1.f, 0.f}, {1.f, 1.f, 0.f}, {-1.f, 0.f, 0.f});
        world.region.entities.push_back(&mob);
        rules[mobs] = 0;
        assert(!trigger(world.level, world.dimension, origin, owner.id, rules, options, 100));
        rules[mobs] = 1;
        assert(trigger(world.level, world.dimension, origin, owner.id, rules, options, 100));
        assert(size() == 1);
    }

    {
        World world;
        begin(world);
        Rules rules;
        auto options = optionsFromRules(rules, Flash);
        Vec3 origin{0.f, 1.f, 0.f};
        auto& target = addPlayer(world, 121, 3, {1.f, 1.f, 0.f}, {1.f, 1.f, 0.f}, {-1.f, 0.f, 0.f});
        options.visual = false;
        options.hearing = true;
        options.concuss = false;
        assert(trigger(world.level, world.dimension, origin, ActorUniqueID{999}, rules, options, 100));
        auto sample = current(world, target.id, 100);
        assert(sample && sample->channels[Visual].intensity == 0.f && sample->channels[Hearing].intensity > 0.f &&
               sample->channels[Concuss].intensity == 0.f);
        clear();
        options.visual = true;
        options.hearing = false;
        options.concuss = true;
        assert(trigger(world.level, world.dimension, origin, ActorUniqueID{999}, rules, options, 100));
        sample = current(world, target.id, 100);
        assert(sample && sample->channels[Visual].intensity > 0.f && sample->channels[Hearing].intensity == 0.f &&
               sample->channels[Concuss].intensity > 0.f);
        clear();
    }

    {
        World world;
        begin(world);
        Rules rules;
        auto options = optionsFromRules(rules, Flash);
        Vec3 origin{0.f, 1.f, 0.f};
        auto& target = addPlayer(world, 131, 4, {1.f, 1.f, 0.f}, {1.f, 1.f, 0.f}, {-1.f, 0.f, 0.f});
        assert(trigger(world.level, world.dimension, origin, ActorUniqueID{999}, rules, options, 100));
        auto clearSample = current(world, target.id, 100);
        assert(clearSample);
        clear();
        test_state::smokeThickness = 1.f;
        options.config.smokeFlashScale = .25f;
        assert(trigger(world.level, world.dimension, origin, ActorUniqueID{999}, rules, options, 100));
        auto smokeSample = current(world, target.id, 100);
        assert(smokeSample);
        assert(near(smokeSample->channels[Visual].intensity, clearSample->channels[Visual].intensity * .25f));
        assert(near(smokeSample->channels[Hearing].intensity, clearSample->channels[Hearing].intensity));
        assert(near(smokeSample->channels[Concuss].intensity, clearSample->channels[Concuss].intensity));
        assert(test_state::smokeCalls > 0);
    }

    {
        World world;
        begin(world);
        Rules rules;
        auto options = optionsFromRules(rules, Flash);
        options.config.glassVisual = .5f;
        options.config.glassHearing = .25f;
        options.config.glassConcuss = .1f;
        Vec3 origin{0.5f, 1.5f, 0.5f};
        auto& target =
            addPlayer(world, 141, 6, {2.5f, 1.5f, 0.5f}, {2.5f, 1.5f, 0.5f}, {-1.f, 0.f, 0.f});
        assert(trigger(world.level, world.dimension, origin, ActorUniqueID{999}, rules, options, 100));
        auto baseline = current(world, target.id, 100);
        assert(baseline);
        clear();
        world.region.setBlock(1, 1, 0, Block::glassBlock());
        assert(trigger(world.level, world.dimension, origin, ActorUniqueID{999}, rules, options, 100));
        auto glass = current(world, target.id, 100);
        assert(glass);
        assert(near(glass->channels[Visual].intensity, baseline->channels[Visual].intensity * .5f));
        assert(near(glass->channels[Hearing].intensity, baseline->channels[Hearing].intensity * .25f));
        assert(near(glass->channels[Concuss].intensity, baseline->channels[Concuss].intensity * .1f));
    }

    {
        World world;
        begin(world);
        Rules rules;
        rules[mobs] = 1;
        auto options = optionsFromRules(rules, Flash);
        Vec3 origin{0.f, 1.f, 0.f};
        auto& boss = world.level.addMob(ActorUniqueID{151}, {1.f, 1.f, 0.f}, {1.f, 1.f, 0.f}, {-1.f, 0.f, 0.f},
                                       0, ActorType::Dragon);
        world.region.entities.push_back(&boss);
        rules[bossStunScale] = 0;
        assert(trigger(world.level, world.dimension, origin, ActorUniqueID{999}, rules, options, 100));
        auto sample = current(world, boss.id, 100);
        assert(sample && sample->channels[Visual].intensity > 0.f && sample->channels[Hearing].intensity > 0.f &&
               sample->channels[Concuss].intensity == 0.f);
        clear();
        rules[bossStunScale] = 50;
        assert(trigger(world.level, world.dimension, origin, ActorUniqueID{999}, rules, options, 100));
        sample = current(world, boss.id, 100);
        assert(sample && sample->channels[Concuss].intensity > 0.f);
    }
}

void testLifecycleCleanup() {
    World world;
    begin(world);
    Rules rules;
    auto options = optionsFromRules(rules, Flash);
    Vec3 origin{0.f, 1.f, 0.f};
    auto& dead = addPlayer(world, 201, 7, {1.f, 1.f, 0.f}, {1.f, 1.f, 0.f}, {-1.f, 0.f, 0.f});
    auto& moved = addPlayer(world, 202, 8, {2.f, 1.f, 0.f}, {2.f, 1.f, 0.f}, {-1.f, 0.f, 0.f});
    auto& reconnected = addPlayer(world, 203, 9, {3.f, 1.f, 0.f}, {3.f, 1.f, 0.f}, {-1.f, 0.f, 0.f});
    addExternalModifier(dead);
    addExternalModifier(moved);
    addExternalModifier(reconnected);
    assert(trigger(world.level, world.dimension, origin, ActorUniqueID{999}, rules, options, 100));
    assert(size() == 3);
    assert(hasModifier(dead, SlowModifierId) && hasModifier(moved, SlowModifierId) &&
           hasModifier(reconnected, SlowModifierId));
    test_state::packets.clear();
    dead.alive = false;
    moved.dimension = 1;
    reconnected.session = 99;
    tick(world.level, 101);
    assert(size() == 0);
    assert(!hasModifier(dead, SlowModifierId) && !hasModifier(moved, SlowModifierId) &&
           !hasModifier(reconnected, SlowModifierId));
    assert(hasModifier(dead, mce::UUID{0x1234, 0x5678}) &&
           hasModifier(moved, mce::UUID{0x1234, 0x5678}) &&
           hasModifier(reconnected, mce::UUID{0x1234, 0x5678}));
    assert(test_state::packets.size() >= 3);
    std::vector<std::int64_t> cleared;
    for (auto const& packet : test_state::packets) {
        assert((packet.packet.data.flags & ClearSnapshot) != 0);
        cleared.push_back(packet.player.rawID);
    }
    for (auto id : {201, 202, 203})
        assert(std::find(cleared.begin(), cleared.end(), id) != cleared.end());
}

void testForgetClearUninstall() {
    World world;
    begin(world);
    Rules rules;
    auto options = optionsFromRules(rules, Flash);
    Vec3 origin{0.f, 1.f, 0.f};
    auto& player = addPlayer(world, 301, 11, {1.f, 1.f, 0.f}, {1.f, 1.f, 0.f}, {-1.f, 0.f, 0.f});
    assert(trigger(world.level, world.dimension, origin, ActorUniqueID{999}, rules, options, 100));
    assert(size() == 1 && hasModifier(player, SlowModifierId));
    test_state::packets.clear();
    assert(forget(player.id));
    assert(size() == 0 && !hasModifier(player, SlowModifierId));
    assert(!test_state::packets.empty() && (test_state::packets.back().packet.data.flags & ClearSnapshot));
    assert(!forget(player.id));

    assert(trigger(world.level, world.dimension, origin, ActorUniqueID{999}, rules, options, 100));
    assert(admitQuery(player.network, std::chrono::steady_clock::time_point{}, 11, 1));
    test_state::packets.clear();
    clear();
    assert(size() == 0 && !hasModifier(player, SlowModifierId));
    assert(!test_state::packets.empty() && (test_state::packets.back().packet.data.flags & ClearSnapshot));
    {
        std::lock_guard guard(queryLock);
        assert(pendingQueries.empty());
    }

    assert(trigger(world.level, world.dimension, origin, ActorUniqueID{999}, rules, options, 100));
    uninstallMessages();
    assert(size() == 0 && !hasModifier(player, SlowModifierId));
    FlashQuery query{};
    query.data.session = 11;
    query.data.revision = 1;
    QueryHandler handler;
    NetEventCallback callback;
    handler.handlePacket(player.network, callback, ll::network::PacketSide::Server, query);
    {
        std::lock_guard guard(queryLock);
        assert(pendingQueries.empty());
    }
    installMessages();
}

void testQueryAdmissionAndDrain() {
    World world;
    begin(world);
    clear();
    using namespace std::chrono_literals;
    auto start = std::chrono::steady_clock::time_point{} + 1000ms;
    NetworkIdentifier first{1};
    assert(admitQuery(first, start, 10, 1));
    assert(!admitQuery(first, start + 249ms, 10, 2));
    assert(admitQuery(first, start + 250ms, 10, 3));
    clear();

    for (int i = 0; i < 64; ++i)
        assert(admitQuery(NetworkIdentifier{static_cast<std::uint64_t>(i + 10)}, start, 10, 1));
    assert(!admitQuery(NetworkIdentifier{1000}, start, 10, 1));
    {
        std::lock_guard guard(queryLock);
        assert(pendingQueries.size() == 64);
    }
    tick(world.level, 1);
    {
        std::lock_guard guard(queryLock);
        assert(pendingQueries.size() == 32);
    }
    tick(world.level, 2);
    {
        std::lock_guard guard(queryLock);
        assert(pendingQueries.empty());
    }

    clear();
    FlashQuery packet{};
    packet.data.session = 7;
    packet.data.revision = 1;
    QueryHandler handler;
    NetEventCallback callback;
    NetworkIdentifier handlerNetwork{9};
    handler.handlePacket(handlerNetwork, callback, ll::network::PacketSide::Server, packet);
    handler.handlePacket(handlerNetwork, callback, ll::network::PacketSide::Server, packet);
    {
        std::lock_guard guard(queryLock);
        assert(pendingQueries.size() == 1);
    }
    packet.data.session = 0;
    handler.handlePacket(NetworkIdentifier{10}, callback, ll::network::PacketSide::Server, packet);
    {
        std::lock_guard guard(queryLock);
        assert(pendingQueries.size() == 1);
    }
    clear();
}

void testQueryRevisionAndExpiry() {
    World world;
    begin(world);
    Rules rules;
    auto options = optionsFromRules(rules, Flash);
    Vec3 origin{0.f, 1.f, 0.f};
    auto& player = addPlayer(world, 401, 44, {1.f, 1.f, 0.f}, {1.f, 1.f, 0.f}, {-1.f, 0.f, 0.f}, true,
                             NetworkIdentifier{404});
    assert(trigger(world.level, world.dimension, origin, ActorUniqueID{999}, rules, options, 100));
    Status before{};
    assert(query(player.id, before, 100) && before.revision != 0);
    auto oldRevision = before.revision;
    test_state::packets.clear();
    assert(admitQuery(player.network, std::chrono::steady_clock::time_point{}, 44, oldRevision));
    tick(world.level, 101);
    assert(test_state::packets.size() == 1);
    auto const& snapshot = test_state::packets.back().packet.data;
    assert((snapshot.flags & ClearSnapshot) == 0);
    assert(snapshot.revision > oldRevision && snapshot.session == 44 && snapshot.dimension == 0 && snapshot.valid());

    using namespace std::chrono_literals;
    test_state::packets.clear();
    auto later = std::chrono::steady_clock::time_point{} + 10s;
    assert(admitQuery(player.network, later, 44, oldRevision));
    tick(world.level, 100000);
    assert(size() == 0);
    assert(!current(world, player.id, 100000));
    assert(!test_state::packets.empty());
    for (auto const& packet : test_state::packets)
        assert((packet.packet.data.flags & ClearSnapshot) != 0);
}

void testInvalidSnapshotAndTinnitusClear() {
    World world;
    begin(world);
    auto& player = world.level.addPlayer(ActorUniqueID{501}, 55, {0, 0, 0}, {0, 0, 0}, {1, 0, 0});

    Record invalid;
    invalid.dimension = 0;
    invalid.state.channels[Visual] = ChannelEnvelope{1.f, 10, 20, 20};
    invalid.state.channels[Hearing] = ChannelEnvelope{.8f, 10, 20, 20};
    invalid.tinnitusGain = (std::numeric_limits<float>::quiet_NaN)();
    test_state::packets.clear();
    test_state::warnings.clear();
    sendSnapshot(player, invalid, 10);
    assert(test_state::warnings.size() == 1);
    assert(test_state::packets.size() == 1);
    auto const& fallback = test_state::packets.back().packet.data;
    assert((fallback.flags & ClearSnapshot) != 0 && fallback.revision != 0 && fallback.valid());
    assert(fallback.channels[Visual].intensity == 0.f);

    Record visualOnly;
    visualOnly.dimension = 0;
    visualOnly.state.revision = 3;
    visualOnly.state.channels[Visual] = ChannelEnvelope{1.f, 10, 20, 20};
    visualOnly.tinnitusGain = 2.5f;
    visualOnly.customTinnitus = true;
    visualOnly.tinnitusEvent.fill(0);
    visualOnly.tinnitusEvent[0] = 'b';
    visualOnly.tinnitusEvent[1] = 't';
    visualOnly.tinnitusEvent[2] = ':';
    visualOnly.tinnitusEvent[3] = 'r';
    visualOnly.tinnitusEvent[4] = 'i';
    visualOnly.tinnitusEvent[5] = 'n';
    visualOnly.tinnitusEvent[6] = 'g';
    test_state::packets.clear();
    sendSnapshot(player, visualOnly, 10);
    assert(test_state::packets.size() == 1);
    auto const& clearedTinnitus = test_state::packets.back().packet.data;
    assert(clearedTinnitus.flags == 0 && clearedTinnitus.tinnitusGain == 0.f &&
           clearedTinnitus.tinnitusFlags == 0 && clearedTinnitus.tinnitus().empty() && clearedTinnitus.valid());

    Record withHearing = visualOnly;
    withHearing.state.channels[Hearing] = ChannelEnvelope{.8f, 10, 20, 20};
    test_state::packets.clear();
    sendSnapshot(player, withHearing, 10);
    assert(test_state::packets.size() == 1);
    auto const& kept = test_state::packets.back().packet.data;
    assert(kept.flags == 0 && near(kept.tinnitusGain, 2.5f) &&
           (kept.tinnitusFlags & CustomTinnitusEvent) != 0 && kept.tinnitus() == "bt:ring" && kept.valid());
}

void testNormalizeUsesEffectiveRules() {
    bt::effects::Payload payload;
    payload.def.kind = Flash;
    payload.def.effects = {
        {"flash", {{"enabled", true}, {"radius", 2.f}, {"hold", 9.f}, {"fade", 9.f}, {"walls", false}, {"back", 80}}},
        {"tinnitus",
         {{"enabled", true}, {"radius", 2.f}, {"hold", 9.f}, {"recover", 9.f}, {"gain", .75f},
          {"event", "custom:ring"}}},
    };
    payload.rules[rule::flashRadius] = 12.f;
    payload.rules[rule::flashFullRadius] = 5.f;
    payload.rules[rule::flashConcussRadius] = 7.f;
    payload.rules[rule::blindHold] = 1.2f;
    payload.rules[rule::blindFade] = 1.8f;
    payload.rules[rule::deafHold] = 2.2f;
    payload.rules[rule::deafRecover] = 3.3f;
    payload.rules[rule::walls] = 1.f;
    payload.rules[rule::back] = 25.f;
    auto opt = normalize(payload);
    assert(opt.visual && opt.hearing && opt.concuss);
    assert(near(opt.config.maxRadius, 12.f) && near(opt.config.visualRadius, 12.f) &&
           near(opt.config.hearingRadius, 12.f));
    assert(near(opt.config.fullRadius, 5.f) && near(opt.config.concussRadius, 7.f));
    assert(near(opt.config.visualHold, 1.2f) && near(opt.config.visualRecover, 1.8f));
    assert(near(opt.config.hearingHold, 2.2f) && near(opt.config.hearingRecover, 3.3f));
    assert(opt.config.walls && near(opt.config.backScale, .25f));
    assert(near(opt.tinnitusGain, .75f) && opt.customTinnitus);
    assert(std::string_view(opt.tinnitusEvent.data()) == "custom:ring");

    payload.def.effects = {{"flash", false}, {"tinnitus", false}, {"particle", true}, {"sound", true}};
    auto switches = normalize(payload);
    assert(!switches.visual && !switches.hearing && switches.concuss && !switches.customTinnitus &&
           near(switches.tinnitusGain, .38f));
}

void testPerEntityRulesStayBound() {
    World world;
    begin(world);
    auto& first = world.level.addMob(ActorUniqueID{601}, {1.f, 1.f, 0.f}, {1.f, 1.f, 0.f}, {-1.f, 0.f, 0.f});
    auto& second = world.level.addMob(ActorUniqueID{602}, {101.f, 1.f, 0.f}, {101.f, 1.f, 0.f}, {-1.f, 0.f, 0.f});
    world.region.entities.push_back(&first);
    world.region.entities.push_back(&second);

    Rules a;
    a[rule::mobs] = 1.f;
    a[rule::flashRadius] = 4.f;
    a[rule::flashFullRadius] = 2.f;
    a[rule::flashConcussRadius] = 2.f;
    a[rule::blindHold] = .6f;
    a[rule::perceptionVision] = 70.f;
    Rules b = a;
    b[rule::blindHold] = 1.4f;
    b[rule::perceptionVision] = 130.f;
    assert(trigger(world.level, world.dimension, {0.f, 1.f, 0.f}, ActorUniqueID{998}, a, optionsFromRules(a, Flash), 100));
    assert(trigger(world.level, world.dimension, {100.f, 1.f, 0.f}, ActorUniqueID{998}, b,
                   optionsFromRules(b, Flash), 100));

    tick(world.level, 100);
    std::array<ActorUniqueID, 1> window{};
    assert(affectedMobs(window) == 1);
    auto initial = window[0];
    assert(affectedMobs(window) == 1 && window[0] != initial);
    assert((window[0] == first.id || window[0] == second.id) && (initial == first.id || initial == second.id));

    Status firstStatus{};
    Status secondStatus{};
    assert(query(first.id, firstStatus, 100) && query(second.id, secondStatus, 100));
    assert(near(firstStatus.rules[rule::blindHold], .6f) && near(firstStatus.rules[rule::perceptionVision], 70.f));
    assert(near(secondStatus.rules[rule::blindHold], 1.4f) && near(secondStatus.rules[rule::perceptionVision], 130.f));

    Rules c = b;
    c[rule::blindHold] = 2.5f;
    c[rule::perceptionVision] = 150.f;
    assert(trigger(world.level, world.dimension, {101.f, 1.f, 0.f}, ActorUniqueID{998}, c,
                   optionsFromRules(c, Flash), 101));
    assert(query(first.id, firstStatus, 101));
    assert(near(firstStatus.rules[rule::blindHold], .6f) && near(firstStatus.rules[rule::perceptionVision], 70.f));
    assert(query(second.id, secondStatus, 101));
    assert(near(secondStatus.rules[rule::blindHold], 2.5f) && near(secondStatus.rules[rule::perceptionVision], 150.f));
    Rules hearingOnly = a;
    hearingOnly[rule::perceptionHearing] = 25.f;
    auto opt = optionsFromRules(hearingOnly, Flash);
    opt.visual = opt.concuss = false;
    assert(trigger(world.level, world.dimension, {101.f, 1.f, 0.f}, ActorUniqueID{998}, hearingOnly, opt, 102));
    assert(query(second.id, secondStatus, 102));
    assert(near(secondStatus.policies[Visual].visionWeight, 1.5f));
    assert(near(secondStatus.policies[Hearing].hearingWeight, .25f));
    assert(near(secondStatus.policies[Concuss].visionWeight, 1.5f) && secondStatus.concussAge == 1);
}

} // namespace bt::flash

int main() {
    ll::mod::NativeMod mod;
    ll::mod::NativeMod::currentPtr = &mod;
    bt::flash::testOcclusionStartCell();
    bt::flash::testEligibilityAndChannels();
    bt::flash::testLifecycleCleanup();
    bt::flash::testForgetClearUninstall();
    bt::flash::testQueryAdmissionAndDrain();
    bt::flash::testQueryRevisionAndExpiry();
    bt::flash::testInvalidSnapshotAndTinnitusClear();
    bt::flash::testNormalizeUsesEffectiveRules();
    bt::flash::testPerEntityRulesStayBound();
    std::puts("PASS: Flash runtime occlusion, eligibility, slow cleanup, query limits, revisions, invalid snapshots, tinnitus clear, Rules authority and per-entity source");
    return 0;
}
