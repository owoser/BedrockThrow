# C SDK、扩展入口与宿主约定

[项目首页](../README.md) · [架构](ARCHITECTURE.md) · [网络协议](PROTOCOL.md) · [进度](PROGRESS.md)

本文对应当前 **0.4.0 开发版**。主要内容包扩展入口是 **Throw Pack 数据包**，客户端 C 菜单接口保持兼容。服务端新增只读查询函数表 `GetBedrockThrowServerApi`。完整宿主托管、注册和写入型服务端 SDK 仍是后续路线。烟雾、闪光、生物感知与内置 TaCZ 适配的设计边界另见[0.4.0 技术规范](<基岩投掷 (BedrockThrow) — 烟雾、闪光、生物感知遮蔽与防腐层技术规范.md>)。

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

当前动态库还导出 `BT_SmokeOccludes(dim, ax, ay, az, bx, by, bz)`，用于旧烟团球体近似遮挡判定。该符号未纳入 `BtClientApi`，没有版本化结构或稳定 ABI 承诺。0.4.0 的体素烟雾、闪光与生物感知查询通过第 3 节的 `GetBedrockThrowServerApi` 提供，旧客户端菜单 ABI 不变。

## 2. 0.3.0 首选扩展入口：Throw Pack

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
- [0.2.5 → 0.3.0 迁移](../website/reference/migration.md)：版本、规则 schema 和资源迁移。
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

## 3. 0.4.0 只读服务端查询接口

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
- 完整宿主托管、第三方生命周期、注册和写入型服务端 SDK 属于 0.5.0 路线。本节的只读函数表不提供动态新增投掷物或修改服务端状态的能力。

## 感知运行时行为与已知边界

- `bt::perception::enable()` 在游戏线程安装 `Actor::canSee` 与 `Mob::$setTarget` 两个 Hook，`disable()` 先清门禁再卸载并清场。Hook 入口按 `activeFlag`、`mInitialized`、`mAdded`、`mRemoved`、`mLevel`、当前服务端 `Level` 指针、`isClientSide()`、`isInWorld()` 顺序检查，客户端、初始化中、未加入、已离场或关卡不匹配实体直接调用一次 `origin`。
- 没有烟雾、闪光或恢复中的感知状态时，两个 Hook 直接旁路。只读身份查询先检查 `hasUniqueID()`，不会对查点对象或新生实体调用 `getOrCreateUniqueID()`，也不会写入记忆、目标、观察表或追踪表。
- `Actor::canSee` 查询在记忆副本上求值，只返回当前可见性结果。它不会清理真实目标，也不会因无关坐标查点修改重获计时。
- 烟雾或视觉阻断成立时，`Mob::$setTarget` 撤销实体的实时目标并保留最后目击记忆。普通近战生物通过 `NavigationComponent::createPath` 与 `moveTo` 追踪记忆点。目标死亡或记忆过期后才清除记忆。
- 苦力怕通过 `ExplodeComponent` 熄灭已点燃引信并重置长度。末影人通过 `AngerLevelComponent` 移除对应目标的怒气项。二者属于组件级实际处理，仍需隔离服实机验收。
- 弓手与弩手的拉弓中断、女巫与唤魔者的施法完成态重置缺少可链接的 LeviLamina 26.60.14 入口。`Actor::$performRangedAttack`、`ShooterComponent::onShoot` 等符号为 `MCNAVA`/`MCNAPI`，且没有公开的 Mob 施法事件。当前降级方案为 `canSee = false` 加撤销目标，不能宣称已经重置蓄力或攻击冷却。
- 监守者过载当前只落地状态、冷却与目标过滤，没有可靠的公开 AI 听觉过载调用。末影龙与凋灵的 `bossStunScale` 已映射到控制强度和记忆追踪，实际 Boss 行为未实机验证。
- `NameTagHidden` 是只读结果标志。服务端查询不修改客户端名牌渲染，宿主或表现层需读取该标志后自行处理。
- 没有实际游戏进程或隔离服联调前，上述 Hook 生命周期、原版 AI 行为、特殊生物动作和 Boss 规则只能视为源码与隔离编译结果，不能标记为实机通过。

## 4. 验证边界与资料索引

客户端 C 菜单示例、Throw Pack 源码示例和 0.4.0 只读查询示例是当前可依赖的开发资料。当前 `0.4.0` 的双端构建、资源回退、多人同步、独立服权限、实机表现和站点检查结果以 [PROGRESS.md](PROGRESS.md) 与 [TESTING.md](TESTING.md) 为准。只读查询头文件、C/C++ 示例和独立编译已经交付，不等于原版 AI 行为、特殊生物打断或双端实机验收完成。将这份 SDK 文档用于宿主集成前，请同时核对当前构建、隔离测试记录和 `build/PerceptionContract.md`。