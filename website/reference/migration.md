# 从 0.2.5 迁移到 0.3.0

0.3.0 的核心目标是把“固定四件 + 附属 SDK”扩展为可编译、可继承、可同步的 Throw Pack，同时保留 0.2.5 已验证玩法。以下步骤以发布包真实状态为准；迁移前先备份。

## 1. 备份与版本决策

需要备份：

- 客户端与服务端 `mods/BedrockThrow/`；
- 世界行为包、资源包及 `world_behavior_packs.json` / `world_resource_packs.json`；
- 模组 `config/`（含 `controls.txt`、`presets.json`/`preset.json`、`default.json`、`packs.json`）；
- 任何本地包源目录或 Blockbench 工程。

确认计划升级的客户端与独立服核心模组都在 0.3.0，并确认服务端包满足 `requires.bedrock_throw`。客户端本地使用的包只安装在客户端；独立服包只安装在服务端并下发。0.3.0 核心不能和 0.2.5 混跑。

## 2. 网络与协议变化

| 0.2.5 | 0.3.0 |
| --- | --- |
| 固定四件物品 | `Catalog` 支持最多 64 个物品定义 |
| `Settings` 仅含全局规则 | 增加 `registryRevision` 与有界目录快照 |
| `Change::Data` 无 item 目标 | 末尾增加 `char itemId[128]{}`；空串为全局 |
| 仅内置四件固定页 | Alt+B 按 `Catalog` 生成物品页、分组搜索、字段与控件 |
| SDK 图标/菜单 v1 | v1 ABI 保持；附属菜单在面板中继续展示 |

升级时双端核心模组需一起替换。服务端遇到旧客户端应拒绝继续进入需要握手的玩法，而不是忽略新增字段继续结算。独立服客户端不需要安装服务端 Throw Pack，重新连接即可接收新目录与资源。

## 3. 世界规则与存档

- 0.3.0 写入规则 schema 5（`rules` + `items`）；可读取 schema 1–4，迁移写入前保留旧文件备份。不要手工把旧 JSON 改写成未知 schema。
- 本地世界规则位于 `config/worlds/<世界 ID 十六进制>.json`，独立服位于 `config/server.json`；全局规则与物品级规则分别保存，由 `itemId` 区分，不会覆盖其他物品。
- `controls.txt` 仍保存本机快捷键、火焰表现和音量；升级不会把它广播为世界规则。
- 旧 M18 的 `selfSmoke` / `creativeSmoke` 在协议/存档中保留但 UI 隐藏；不要依赖其新语义作为已实装效果。
- 新 `config/packs.json` 默认禁用列表为空、顺序以 `default` 开头；首次运行可自动创建，若已有该文件则保留。

## 4. 包与资源迁移

0.2.5 的行为包/资源包可直接作为 `default` 基础模板，但 0.3.0 编译器会生成或覆盖其基础产物。请：

1. 保留原 `behavior_pack/` 与 `resource_pack/` 作为 `--base` 模板，而不是在输出目录里手工叠加。
2. 把自定义内容整理到 `packs/<id>/pack.json`、`data/<ns>/throwables/` 与 `assets/<ns>/`。
3. 自定义物品使用自己的命名空间与飞行 ID；不要继续引用 `bedrock_throw:*_flight` 内置飞行 ID。
4. 重新编译：

```powershell
Set-Location <MOD>
.\btpack.exe validate --root . --json
.\btpack.exe compile --root . --output .\cache\manual-migration --json
```

5. 检查输出 `registry.json` 与资源文件，再由 host 编译到 `MOD/cache/compiled/`。客户端本地包资源或物品集合有变化时完全重启客户端；独立服只更新服务端包并重启服务端，客户端用同版核心重新连接接收资源。只有规则兼容更新且资源树未变时才可使用 `/bt packs reload`。
6. 检查两个清单的内容版本指纹是否一致：资源/行为包改变时应同步为 16 位安全分段 `[0, 4 + (high16 % 65531), low16]`。不要手工编辑 `registry.json` 或清单版本来伪造 `flight`、`smoke_particle`、`sounds`。

## 5. Alt+B 行为变化

- 原固定通用/创造/表现/预设/火焰/音效页保留。
- 投掷物页改由注册表生成，每件物品按 `kind` 映射模块，`menu.fields` 决定顺序/标签/控件。
- 编辑单个物品时按钮提交 `itemId`，状态提示冲突/拒绝/失败；旧版“整份全局规则覆盖”不再是唯一路径。
- 新增“包管理”页显示启用状态与编译警告数，支持本机启停和重扫。
- SDK 附属条目继续显示在独立分组，不再混在固定物品页内。

## 6. 安装与工具变化

- 客户端与服务端归档根目录附带独立 `btpack.exe` 与 `btpack-LICENSE.txt`，作者无需安装 Python。
- 客户端 `.mcmod` 解压内容保留 `base/`、`packs/default`、`schemas/` 与兼容部署副本；服务端 `.zip` 以 `BedrockThrow/` 为顶层，并带 `world/` 兼容包与示例索引。
- 独立服只安装服务端包；客户端不需要复制服务端 `packs/test` 或资源。客户端只保持同版核心并重新连接。实测仅安装 `default` 的客户端可接收服务端 `test` 并投掷。
- `default` 是基线包，不能禁用。客户端本地包启停、新增/删除或重扫后必须**完全重启客户端**；独立服改动后重启服务端。
- Host 只把 `cache/preview` 用于隔离校验，活动结果始终来自 `cache/compiled`。

## 7. SDK 与附属

- `BtClientApi` v1 保持结构长度、版本与既有函数语义不变。
- 附属若只注册图标/菜单，无需修改；若自己解析物品列表，应逐步改为读取目录/同步后的视图。
- 重新确认 `icon_key` 与 `display` 资源的优先级；重编译资源包后刷新图标缓存。

## 8. 回归检查

```text
[ ] 双端核心完整版本、协议号与资源修订一致；独立服包仅在服务端更新并重启，客户端重连接收
[ ] 旧存档规则成功读取并通过 schema 迁移
[ ] 默认四件规则、伤害、引信、爆炸/烟/闪光/火焰未回归
[ ] 自定义包继承、补丁、显示、声音和烟色粒子生效
[ ] Alt+B 搜索、分组、字段控件、itemId 保存与冲突提示正常
[ ] controls.txt 的快捷键/音量/火焰偏好升级后仍可读取
[ ] 客户端本地包停用/重扫在完全重启客户端后生效；独立服改动重启服务端后由客户端重连接收，失败不会清空上次有效注册表
[ ] /bt packs validate 只写 cache/preview；资源变更时 reload 被拒绝，本地包重启客户端或独立服重启服务端后生效
[ ] SDK 附属菜单与图标仍能注册、查询、刷新与注销
```

迁移过程中遇到旧配置无法读取，先保留原文件并记录错误字段；不要用默认值覆盖旧文件试图“修好”。