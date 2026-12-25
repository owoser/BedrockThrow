# C SDK、扩展入口与宿主约定

[项目首页](../README.md) · [架构](ARCHITECTURE.md) · [网络协议](PROTOCOL.md) · [回归清单](TESTING.md)

新增投掷物优先使用 Throw Pack。原生插件通过 `GetBedrockThrowClientApi` 注册菜单，通过 `GetBedrockThrowServerApi` 读取感知状态，通过 `GetBedrockThrowScopeApi` 管理对局成员，通过 `GetBedrockThrowMatchApi` 管理对局权限与结算。参见[玩法规范](TECHNICAL_SPEC.md)。

## 1. 当前可用的客户端菜单接口

从 `BedrockThrow.dll` 获取 `GetBedrockThrowClientApi`，先检查 `api_version == 1` 和 `struct_size`，再按实际声明空间读取函数表。参考 [客户端 C 头文件](../sdk/include/bedrock_throw_client_api.h) 与 [雪球条目示例](../sdk/examples/menu.c)。示例展示如何挂接函数；完整 VL 附属仍需提供模组入口、清单、统一内存分配和依赖声明，启用时注册，停用前注销。所有调用都在客户端游戏线程执行。

| 函数 | 行为 |
| --- | --- |
| `resolve_item_icon(id, path, capacity)` | 进入世界后查询已存在物品的图标资源路径，无需预注册。成功输出无扩展名路径，建议 256 字节缓冲区并含结尾零。 |
| `register_presentation(id, key)` | 可选。空指针或空串使用默认图标；否则指定图集键或 `textures/` 路径。 |
| `register_menu_entry(id, name)` | 在已加载物品下方加入条目，展示名称、图标和物品 ID；条目多时左栏可滚动。 |
| `unregister_menu_entry(id)`、`unregister_presentation(id)` | 单独移除菜单条目，或移除表现并清理对应菜单与图标缓存。 |
| `refresh_item_icons()` | 使图标解析缓存失效；资源栈重建和退出世界也会自动处理。 |

接口复制 UTF-8 输入，ID/键最长 127 字节，显示名最长 96 字节，表现与菜单条目各最多 128 条。重复 ID 或覆盖内置条目返回 `BT_DUPLICATE`，其他错误码见头文件。图标解析依赖当前资源栈的 `textures/item_texture.json`。解析到路径不代表纹理已被引擎成功加载。这个 C 接口只负责图标与菜单展示，不授予玩法注册、伤害或存档权限。

当前动态库还导出 `BT_SmokeOccludes(dim, ax, ay, az, bx, by, bz)`，用于旧烟团球体近似遮挡判定。该符号未纳入 `BtClientApi`，没有版本化结构或稳定 ABI 承诺。体素烟雾、闪光与生物感知查询通过第 3 节的 `GetBedrockThrowServerApi` 提供，对局 scope 通过第 4 节的 `GetBedrockThrowScopeApi` 提供，旧客户端菜单 ABI 不变。

## 2. Throw Pack 扩展

数据包位于 `packs/<包 ID>/`，由 `tools/btpack` 编译为 `behavior_pack/`、`resource_pack/` 和 `registry.json`。官方四件位于 `packs/default/`；自定义包通过 `pack.json` 声明依赖与宿主版本区间，在 `data/<namespace>/throwables/` 定义物品，在 `assets/<namespace>/` 提供显示资源，在 `patches/` 对已有定义做受限深合并。

```powershell
python -B -m tools.btpack create --root . --id test --name "测试投掷包" --from bedrock_throw:m18_smoke
python -B -m tools.btpack validate --root . --json
python -B -m tools.btpack compile --root . --output build/btpack-test
```

入口和资料：

- [Throw Pack 入门](../website/guide/packs.md)：`pack.json`、目录结构、继承和包启用。
- [第一个 Throw Pack：蓝色烟雾弹](../website/development/tutorial-first-pack.md)：从脚手架到菜单属性字段的完整教程。
- [属性与自动控件](../website/development/properties.md)：75 个实际规则字段、步骤、范围与菜单路径解析。
- [覆盖、补丁与冲突](../website/reference/overrides.md)：补丁目标、允许覆盖分支和冲突优先级。
- [文档站源码](../website/index.md)：VitePress 导航、本地构建与检查入口。

### 数据与权限契约

| 项目 | 当前约定 |
| --- | --- |
| 物品 ID | 命名空间:键，最多 127 ASCII 字符；默认包使用 `bedrock_throw` 命名空间 |
| 飞行 ID | 每个物品独立；默认四件保留 `m67_flight`、`m18_flight`、`m84_flight`、`molotov_flight`，自定义默认生成 `<key>_flight` |
| `kind` | `frag`、`smoke`、`flash`、`bottle`；决定规则页和缺省效果预设 |
| 触发 | `timer`、`impact`、`rest`；动作与清场仍由权威端控制 |
| 物理 | `gravity`、`drag`、`bounce`、`friction`、`speed`，有限值并检查范围 |
| 效果 | 可组合 `damage`、`explosion`、`smoke`、`flash`、`tinnitus`、`fire_area`、`status_effect`、`particle`、`sound`、`light`、`knockback` |
| 规则 | 包不能改写全局/Debug 字段；每物品只允许本页字段；菜单可编辑参数运行时只读有效 `Rules` |
| 资源 | 编译器生成/校验粒子和声音映射；`smoke_particle`、`sounds` 可回写到规范物品；禁止本机绝对路径和秘密 |
| 容量 | 64 件物品、256 KiB 目录快照、256 个菜单字段、128 个声音映射、有界字符串和数值 |

运行时注册表快照通过 `Settings` 发送，客户端只读 `pack::view()`；服务端 `pack::authority()` 决定结算。`/bt` 命令的修改入口要求管理员/本机房主并服从服务器远程编辑开关。详细边界见 [架构](ARCHITECTURE.md) 和 [协议](PROTOCOL.md)。

## 3. 只读服务端查询接口

服务端 `BedrockThrow.dll` 导出 `GetBedrockThrowServerApi`。调用方先检查 `api_version == BT_SERVER_API_VERSION` 和 `struct_size >= sizeof(BtServerApi)`，再读取四个查询函数。公共头文件位于 [bedrock_throw_common.h](../sdk/include/bedrock_throw_common.h) 与 [bedrock_throw_server_api.h](../sdk/include/bedrock_throw_server_api.h)，可编译的 C11 与 C++20 示例位于 [sdk/examples/perception.c](../sdk/examples/perception.c) 和 [sdk/examples/perception.cpp](../sdk/examples/perception.cpp)。

| 函数 | 返回内容与用途 |
| --- | --- |
| `query_smoke_line` | 沿给定世界线段累加当前权威烟雾厚度，并按阈值输出 `occluded`。`min_thickness = 0` 使用默认 1 格等效厚度。 |
| `query_flash` | 查询指定实体的视觉、听觉、震荡三通道强度与剩余阶段，只读取 M84 状态。 |
| `query_perception` | 对观察者与目标执行一次只读感知求值，组合当前烟雾、闪光、接触感知和规则。 |
| `query_perception_snapshot` | 读取最近一次成功评估的观察者快照，并校验模块、世界、实体存活和维度。 |

请求、结果和函数表均以 `struct_size` 与 `api_version` 开头。结构过小、版本不符、空指针、保留字段非法或实体 ID 非法时返回 `BT_INVALID`。`query_perception` 与 `query_perception_snapshot` 在感知模块未启用或当前没有权威世界时返回 `BT_UNAVAILABLE`；`query_smoke_line` 与 `query_flash` 在当前没有权威世界时返回 `BT_UNAVAILABLE`，不检查感知模块开关。模块可用但没有有效状态或快照时返回 `BT_NOT_FOUND`。函数表为 `BT_CALL`、C 链接、固定宽度类型，不跨 DLL 传递 STL 对象、异常或实现相关枚举。

约束与边界：

- 四个函数只读，必须在游戏线程调用。它们不会写入烟雾、闪光、规则、生物目标或感知记忆。
- 实体 ID 使用 `uint64_t` 承载完整 `ActorUniqueID` 原始位模式，允许真实玩家使用负数 `rawID`。零值和 `ActorUniqueID::INVALID_ID()` 对应位模式会被拒绝。
- `query_smoke_line` 拒绝负维度、非有限坐标、世界边界外坐标、零长度或近零长度线段、负阈值。查询结果不会挖开烟团或触发新效果。
- `query_perception` 要求模块已启用、观察者与目标为不同且存活的同维度实体。它基于记忆副本求值，不向记忆提交新状态，也不改变实体当前目标。
- `query_perception_snapshot` 在感知模块停用或当前没有权威世界时返回 `BT_UNAVAILABLE`；模块可用但没有有效快照、观察者死亡或换维度时返回 `BT_NOT_FOUND`。有目标时还校验目标存活且与观察者同维度。
- 默认情况下 `now = 0` 使用 `bt::perception::now()` 返回的权威服务端刻，与 `Effects` 和 `Flash` 共用同一 tick；非零时使用调用方指定刻。不要改用 `Level::getCurrentTick()` 的历史 tick 代替。
- `query_smoke_line` 与 `query_flash` 不检查 `bt::perception::enabled()`；整体停用 BedrockThrow 后宿主不应继续调用该 DLL 的查询入口。
- 旧 `GetBedrockThrowClientApi` 的 56 字节布局、函数顺序和菜单语义保持不变。新服务端头文件共享公共返回码和 `BT_CALL` 定义，不引入引擎类型或写入能力。
- 受管对局使用第 5 节的独立函数表。本节的只读函数表不提供动态新增投掷物或修改服务端状态的能力。

## 感知运行时行为与已知边界

- `bt::perception::enable()` 在游戏线程安装 `Actor::canSee` 与 `Mob::$setTarget` 两个 Hook，`disable()` 先清门禁再卸载并清场。Hook 入口按 `activeFlag`、`mInitialized`、`mAdded`、`mRemoved`、`mLevel`、当前服务端 `Level` 指针、`isClientSide()`、`isInWorld()` 顺序检查，客户端、初始化中、未加入、已离场或关卡不匹配实体直接调用一次 `origin`。
- 没有烟雾、闪光或恢复中的感知状态时，两个 Hook 直接旁路。只读身份查询先检查 `hasUniqueID()`，不会对查点对象或新生实体调用 `getOrCreateUniqueID()`，也不会写入记忆、目标、观察表或追踪表。
- `Actor::canSee` 查询在记忆副本上求值，只返回当前可见性结果。它不会清理真实目标，也不会因无关坐标查点修改重获计时。
- 烟雾或视觉阻断成立时，`Mob::$setTarget` 撤销实体的实时目标并保留最后目击记忆。普通近战生物通过 `NavigationComponent::createPath` 与 `moveTo` 追踪记忆点。目标死亡或记忆过期后才清除记忆。
- 苦力怕通过 `ExplodeComponent` 熄灭已点燃引信并重置长度。末影人通过 `AngerLevelComponent` 移除对应目标的怒气项。二者属于组件级实际处理，仍需隔离服实机验收。
- 弓手与弩手的拉弓中断、女巫与唤魔者的施法完成态重置缺少可链接的 LeviLamina 26.60.14 入口。`Actor::$performRangedAttack`、`ShooterComponent::onShoot` 等符号为 `MCNAVA`/`MCNAPI`，且没有公开的 Mob 施法事件。当前降级方案为 `canSee = false` 加撤销目标，不能宣称已经重置蓄力或攻击冷却。
- 监守者过载当前只落地状态、冷却与目标过滤，没有可靠的公开 AI 听觉过载调用。末影龙与凋灵的 `bossStunScale` 已映射到控制强度和记忆追踪，实际 Boss 行为未实机验证。
- `NameTagHidden` 是只读结果标志。服务端查询不修改客户端名牌渲染，宿主或表现层需读取该标志后自行处理。

## 4. 对局 scope 与多对局服务端 SDK

服务端 `BedrockThrow.dll` 另行导出 `GetBedrockThrowScopeApi`。公共头文件为 [bedrock_throw_scope_api.h](../sdk/include/bedrock_throw_scope_api.h)，可编译 C11 示例为 [scope.c](../sdk/examples/scope.c)。这张表管理多个彼此隔离的对局范围、玩家/生物绑定、只接收观战关系、范围统计与按范围查询。原有 `GetBedrockThrowServerApi` 四个只读函数保持原布局和语义不变。

### 范围与代际

- `scope_id = 0` 表示默认世界，`alive(0)` 始终成立。调用方不需要为默认世界创建对局。
- `create_scope` 返回非零 `scope_id`。同一进程生命周期内非零代际永不复用，`clear()` 或销毁后也不会重新发放旧编号。
- `destroy_scope` 立即使该代际失效并清除全部成员绑定。持有旧 `scope_id` 的烟雾不再跟随玩家，`query_smoke_line` 返回 `BT_NOT_FOUND`。
- `bind_player` 与 `bind_mob` 把一个真实 `ActorUniqueID.rawID` 绑定到存活对局。负数 raw ID 合法，`0` 和 `-1` 拒绝，已绑定实体再次绑定返回 `BT_DUPLICATE`。
- `spectate` 只建立接收者关系，观战者不会获得投掷输入、命中或伤害结算权限。`unbind` 解除玩家、生物或观战绑定。
- 所有函数只能在权威服务端游戏线程调用。玩家断线与重连会由服务端入口清理旧绑定，维度切换不会重建 `Level`，因此不会误清已绑玩家。只有真正替换世界或停服时才清空全部范围。
- `query_hidden` 调用 `bt::visibility::hidden`，`query_outline` 独立调用 `bt::visibility::outlineHidden`。跨 scope 查询直接返回 `hidden = 1` 和 `outline_visible = 0`，不会调用可见性状态来泄露目标是否存在，也不会显示目标轮廓。

### 函数表

| 函数 | 说明 |
| --- | --- |
| `create_scope` | 创建非零唯一代际，结果写入 `BtScopeCreateResult.scope_id`。 |
| `destroy_scope` | 销毁对局并使旧代际与全部成员绑定失效。 |
| `bind_player` / `bind_mob` | 将玩家或生物绑定到存活对局。 |
| `spectate` | 绑定只接收观战者。 |
| `unbind` | 解除指定 actor 的任意绑定。 |
| `stats` | 返回全局 scope 数、玩家数、生物数、观战数与活跃烟雾总数 `active_smoke`。C++ `bt::scope::Stats` 还提供按 scope 排列的 `byScope` 明细。 |
| `query_scope_stats` | 返回指定 scope 的玩家、生物、观战和活跃烟雾数量，`scope_id = 0` 可查询默认世界。活跃烟雾按有效烟雾团计数，不按体素格计数。 |
| `query_smoke_line` | 按指定 scope 查询线段烟雾厚度和遮挡，`min_thickness = 0` 使用 1 格等效阈值。 |
| `query_hidden` / `query_outline` | 分别读取实体隐藏判定与独立轮廓隐藏判定，结果结构同时返回 `hidden` 与 `outline_visible`。 |

函数表和结构体均以 `struct_size`、`api_version` 开头。调用方先检查 `api_version == BT_SCOPE_API_VERSION` 且 `struct_size >= sizeof(BtScopeApi)`，再访问表项。新能力只追加在表尾，已有函数顺序不变。

### C 调用示例

```c
#include "bedrock_throw_scope_api.h"

int run_match(const BtScopeApi* api, int64_t player, int64_t mob, int64_t spectator) {
    if (!api || api->api_version != BT_SCOPE_API_VERSION || api->struct_size < sizeof(*api)) return 0;

    BtScopeRequest request = {sizeof(request), BT_SCOPE_API_VERSION};
    BtScopeCreateResult created = {sizeof(created), BT_SCOPE_API_VERSION, 0};
    if (api->create_scope(&request, &created) != BT_OK) return 0;
    BtScopeIdRequest cleanup = {sizeof(cleanup), BT_SCOPE_API_VERSION, created.scope_id};

    BtScopeActorRequest bind = {sizeof(bind), BT_SCOPE_API_VERSION, created.scope_id, player};
    if (api->bind_player(&bind) != BT_OK) goto cleanup;
    bind.actor_id = mob;
    if (api->bind_mob(&bind) != BT_OK) goto cleanup;
    bind.actor_id = spectator;
    if (api->spectate(&bind) != BT_OK) goto cleanup;

    BtScopeCountResult counts = {sizeof(counts), BT_SCOPE_API_VERSION, 0, 0, 0, 0, 0};
    if (api->query_scope_stats(&cleanup, &counts) != BT_OK) goto cleanup;
    if (counts.players != 1 || counts.mobs != 1 || counts.spectators != 1) goto cleanup;

    BtScopeVisibilityRequest visible = {sizeof(visible), BT_SCOPE_API_VERSION, player, mob};
    BtScopeVisibilityResult decision = {sizeof(decision), BT_SCOPE_API_VERSION, 0, 0, {0, 0}};
    if (api->query_outline(&visible, &decision) == BT_OK) {
        /* decision.outline_visible is the independent outline switch */
    }

    api->destroy_scope(&cleanup);
    return 1;

cleanup:
    api->destroy_scope(&cleanup);
    return 0;
}
```

示例会在任何失败分支销毁已创建 scope。真实宿主还必须在停服和世界替换时停止发送旧 scope 的烟雾和状态，并清理自己持有的旧 scope 编号。

## 5. 受管对局

服务端附加接口 [GetBedrockThrowMatchApi](../sdk/include/bedrock_throw_match_api.h) 自核心 1.0.1 提供，独立版本为 1。参看 [C11 示例](../sdk/examples/match.c) 与[在线函数表](https://owoser.github.io/BedrockThrow/reference/api.html#受管对局接口)。调用前检查导出、版本和表长。接口缺失时宿主应关闭对局投掷物。只在游戏线程调用。

1. 先用 Scope API 创建非零作用域，立即调用 `manage`，再绑定玩家和观战者。每局或每回合结束销毁作用域。
2. `configure_actor` 指定队号、权限位和从零开始的快捷栏下标。队号 0 代表个人模式。参战者按需开放投掷、被命中及友伤，保护期关闭被命中权限。队伍与友伤由宿主管理，忽略旧 `bt_team:` 标签。存活时撤权或改槽会取消准备，已温雷的消耗不退。若宿主希望死亡掉雷，应保留绑定，让权威端先观察到死亡。
3. `status` 返回会话准备状态、动作占用状态与当前绑定的累计消耗量。用本次绑定的计数差值结算，出手后 520 ms 内仍忙，等 `busy == 0` 再换栈。物品必须由 `has_item` 确认。受管投掷始终消耗物品，不点燃地形。
4. 只在伤害回调内调用 `damage_item` 获取匹配的投掷来源。死亡、复活或退出前调用 `reset_actor` 清除闪光，另行撤销权限和解绑。已出手的投掷物保留对局归属。原绑定仍在时可结算死亡后的命中，解绑后不能再用该来源对原房成员造成伤害。回合结束销毁作用域，下一次推进清理飞行物和火区。

## 6. 集成验证

使用 [C 和 C++ 示例](../sdk/examples)检查接口版本、结构体大小和错误返回。联机行为按[回归清单](TESTING.md)分别验证。
