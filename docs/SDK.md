# C SDK、扩展入口与宿主约定

[项目首页](../README.md) · [架构](ARCHITECTURE.md) · [网络协议](PROTOCOL.md) · [进度](PROGRESS.md)

本文对应当前 **0.3.1 开发版**。0.3.0 的主要内容包扩展入口是 **Throw Pack 数据包**，客户端 C 菜单接口继续保留。服务端动态注册表 C ABI 仍是后续路线，本文不会把规划接口写成已交付符号。0.4.0 的烟雾、闪光、生物感知与内置 TaCZ 适配设计另见[0.4.0 设计规范草案](<基岩投掷 (BedrockThrow) — 烟雾、闪光、生物感知遮蔽与防腐层技术规范.md>)。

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

当前动态库还导出 `BT_SmokeOccludes(dim, ax, ay, az, bx, by, bz)`，用于现有烟团球体近似遮挡判定。该符号未纳入 `BtClientApi`，没有版本化结构或稳定 ABI 承诺。0.4.0 规划的体素烟雾、闪光与生物感知查询需要另行定义版本协商和生命周期，不能把当前导出当作新接口已交付。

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

## 3. 后续服务端 SDK 设计草案（尚未交付）

以下内容是路线草案。当前仓库尚未提供通用服务端注册、实例控制或完整宿主 ABI。0.4.0 计划先起草烟雾、闪光和生物感知查询接口，完整宿主托管与第三方 DLL 生命周期放在 0.5.0。发布前必须补上头文件、版本协商、生命周期和模拟宿主测试，不要编写依赖未交付符号的附属。

| 计划头文件 | 计划能力 |
| --- | --- |
| `sdk/include/bedrock_throw_common.h` | 平台宏、调用约定、定宽类型、向量、范围、结果码与状态 |
| `sdk/include/bedrock_throw_server_api.h` | 注册表、行为、宿主规则、范围与实例控制、持续效果 |
| `sdk/include/bedrock_throw_client_api.h` | 当前已有菜单子集；后续可扩展本地状态/订阅 |
| `sdk/examples/` | 最小宿主、测试附属和客户端订阅 |

设计方向：

- C 链接、`BT_CALL`、固定宽度整数和 `struct_size`/`api_version` 前缀；跨 DLL 不传 STL、异常和实现相关枚举。
- 服务端附属需按所有权和卸载顺序释放：停止新调用 → 注销输入/订阅 → 结算或静默清场 → 等待回调 → 释放实例数据 → 卸载定义与函数指针。
- 已提交引信不能被普通取消回滚；静默销毁只跳过生效回调；客户端输入的伤害/命中/清理范围不可获得比权威端更高的信任。
- 0.4.0 的公开 ABI 仅提供只读查询，覆盖烟雾遮挡与线段厚度、闪光状态、受影响实体和生物感知结果。烟雾射线挖洞属于内部权威交互，只接受内部适配器上报的真实弹道段，不在 0.4.0 公开 ABI 开放写入能力。接口继续使用 C 链接、定宽类型、`struct_size`/`api_version` 前缀和稳定结果码，尚未确认的能力只保留草案位置。
- TaCZ-Bedrock 适配内嵌在同一个 `BedrockThrow` 模组 DLL 内，以源码级可选适配层隔离第三方版本细节。项目不生成独立模组、DLL、清单或分发包，也不引入硬依赖。未安装、探测失败或版本不匹配时自动回退到内置扫描与原版音频处理。0.4.0 首轮按已核验的 `1.2.0-beta.3` 接口设计，不对尚未确认的 Beta 4 接口作兼容承诺。
- 完整宿主托管与通用服务端 SDK 保持独立版本边界。宿主或 TaCZ 缺失时，核心仍应加载并为缺失能力报告降级原因。

## 4. 验证边界与资料索引

客户端 C 菜单示例和 Throw Pack 源码示例是当前可依赖的开发资料。当前 `0.3.1` 的双端构建、资源回退、多人同步、独立服权限和站点检查结果以 [PROGRESS.md](PROGRESS.md) 与 [TESTING.md](TESTING.md) 为准。0.4.0 的体素烟雾、闪光震撼、生物感知、感知查询草案和内置 TaCZ 适配仍属设计规范，不代表已经交付。将这份 SDK 文档用于宿主集成前，请同时核对当前 `website/` 构建与测试记录。