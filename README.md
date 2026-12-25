![BedrockThrow 基岩投掷](website/public/brand/banner.jpg)

# 基岩投掷 · BedrockThrow

面向 Minecraft 基岩版 Windows x64 的双端投掷物模组。内置四件道具以 **Throw Pack** 提供，客户端、独立服、规则编辑和资源生成共用同一套声明。

> **开发版 0.4.0 · 2026-12-25**
>
> 双端核心版本必须一致。当前 0.4.0 源码使用 **141 项规则**与 **Hello 协议 gen=3**，并加入对局作用域（Scope）、逐观察者烟雾可见性/轮廓与烟雾流代际隔离。当前工作树已通过 Windows x64 release 双端编译与链接（已生成仓库内候选包 `build/scope-integration/candidate`，未写正式 Artifacts、未实机）；R6 隔离实机记录对应历史提交 `92a3a70`（当时的 138 项规则与 gen=2 握手），不替代当前工作树的验收结论；本轮能力范围、实机边界与未完成项以[测试记录](docs/TESTING.md)和[进度记录](docs/PROGRESS.md)为准。

## 怎么玩

本地游戏只需安装客户端包，进入存档后按 **Alt+B** 打开游戏内设置。本地/局域网世界由房主的内置服务端结算，独立服由服务端决定库存、计时、碰撞、伤害和规则。普通访客可以查看权威规则并调整自己的音量、快捷键及「火焰与爆炸」偏好。

![游戏内投掷物设置](docs/control-panel.png)

左键短按快投，长按蓄力，松开投出。默认可温雷道具在准备完成后按 R 启动引信；燃烧瓶撞击方块后生效。创造免消耗，生存每次消耗一件。燃烧瓶自动使用左手打火机，快投约 0.65 秒，完整点火约 0.85 秒，打火机不占副手栏。

| 物品 | 测试命令 | 工作台无序配方 |
| --- | --- | --- |
| M67 破片手榴弹 | `/give @s bedrock_throw:m67_frag 8` | 铁锭、火药、燧石 |
| M18 烟雾弹 | `/give @s bedrock_throw:m18_smoke 8` | 铁锭、营火、白色染料 |
| M84 闪光震撼弹 | `/give @s bedrock_throw:m84_flash 8` | 铁锭、荧石粉、红石粉 |
| 燃烧瓶 | `/give @s bedrock_throw:molotov 8` | 玻璃瓶、煤炭、线 |

## Throw Pack 0.4.0

默认四件道具位于 `packs/default/data/bedrock_throw/throwables/`，资源引用位于 `packs/default/assets/bedrock_throw/display/`。自定义包放在 `packs/<包 ID>/`，继承已有定义后只需写差异，也可以编写独立定义。

- 每件物品有真实物品 ID 与独立飞行 ID；`kind` 只能是 `frag`、`smoke`、`flash`、`bottle`，用来说明基础页面和默认效果预设。
- 声明包含 `rules`、`physics`、`trigger` 和可组合的 `effects`。效果键包括 `damage`、`explosion`、`smoke`、`flash`、`tinnitus`、`fire_area`、`status_effect`、`particle`、`sound`、`light`、`knockback`。
- 0.4.0 规范规则共 141 项，保留旧 89 项顺序后追加体素烟雾、烟雾挖洞与穿行、M67 驱散、M84 三通道、玻璃衰减、通用 `Perception` 感知参数，以及 3 项全局烟雾可见性开关。`Perception` 允许包与物品菜单配置；`smokeHidePlayers`、`smokeHideMobs`、`smokeHideOutlines` 属于 `General` 全局权威开关，默认均为 1，包不能改写，Alt+B 的通用设置页可调整。纯本机画质与无障碍选项不进入权威规则。
- 运行时按真实物品 ID 查询注册表，飞行实体按定义中的 `flight` 生成。动作开始时保存物品定义与有效规则快照，后续规则更改只影响新动作。
- 可在 Alt+B 调整的规则字段在运行时只读权威有效规则；颜色、独立粒子、声音事件和状态效果等非规则字段保存在物品效果配置中。
- 物品里的全局/Debug 规则不能改写；测试免伤仍是当前连接的个人状态，不进入包定义或世界配置。`smokeHidePlayers`、`smokeHideMobs`、`smokeHideOutlines` 分别控制烟雾中玩家实体、生物实体与轮廓的隐藏，现有 `pvpHideName` 继续控制烟外 PvP 名牌；隐藏不阻断穿烟攻击、伤害或弹道。
- 物品总数上限 64，注册表网络快照上限 256 KiB，单件菜单字段上限 256，物品声音映射上限 128。禁止本机绝对路径、密钥和个人数据进入公开包。

M67、M18、M84 的反弹系数分别为 0.24、0.12、0.18，摩擦分别为 0.38、0.48、0.42。三者入水减速，默认水下碰底不反弹。官方 M18 默认跟随弹体放烟，可在 Alt+B 切到固定爆点；`smokeActive` 默认值调整为 **32（每作用域活跃烟团上限）**，旧存档或旧包显式写入的 8 等值原样保留。客户端烟雾按有效体素采样：每个可见烟团有独立于画质预算的确定性核心样本作为远距基础烟，所有画质共享 56 格可见距离，画质只改变细节层密度；贴近眼位的核心样本被避让，避免进入烟团时变成全屏灰幕。M84 背对最低强度默认 12%，按整数百分比配置。M67 按地面、空中和水下切换粒子。燃烧瓶可附着方块底面，撞击伤害仍独立于 M67。完整字段与示例见[投掷物包参考](website/reference/packs.md)。

## 声音、动作与燃烧瓶

**Alt+B → 音效设置** 可调整总音量和八组音量、近身掠过声与碰撞材质差异。设置保存在本机，加入独立服同样适用。默认总音量、爆炸与耳鸣为 100%，烟雾为 65%，燃烧与熄灭为 60%，其余五组为 20%。

动作、冲刺、切槽和半途取消沿用 0.2.5 时序：按住蓄力并后收，松开挥出，切槽时送回插销；燃烧瓶未点燃时合盖，已点燃后吹灭。回插约 0.60 秒，吹灭约 0.70 秒，正式投出后的挥臂与收势共 0.52 秒，并与服务端冷却取较长者。

燃烧瓶默认横向半径 4 格、上溅 2 格、下流 8 格、持续 10 秒；瓶口火焰、瓶内液面、场景火光和客户端火区光照均按物品定义与本地表现设置运行。Alt+B 的燃烧瓶页调整权威规则，火焰与爆炸页只修改本机渲染、原版光照开关和音效。

## 运行中命令

`/bt` 由服务端注册并在每次执行时复核会话、权限与远程编辑开关。修改类参数在配置禁止远程编辑时会被拒绝。

| 命令 | 权限 | 行为 |
| --- | --- | --- |
| `/bt` | 所有玩家 | 显示帮助及当前包、物品、警告数量 |
| `/bt packs list` | 所有玩家 | 列出已加载包、版本、名称与物品数 |
| `/bt packs info <id>` | 所有玩家 | 显示包名称、版本、说明、作者和物品数 |
| `/bt packs validate` | 管理员或控制台（玩家需允许编辑） | 仅在 `cache/preview` 离线编译并校验，不修改已编译缓存或活动世界 |
| `/bt packs reload` | 管理员或控制台（玩家需允许编辑） | 先执行离线校验和资源一致性检查，再仅重载规则并同步在线玩家 |
| `/bt items list` | 所有玩家 | 列出已加载物品 ID、名称、类别与触发方式 |
| `/bt items info <id>` | 所有玩家 | 显示飞行 ID、所属包、物理与效果摘要、粒子及音效覆盖数 |
| `/bt give <id> [count]` | 已允许编辑的管理员玩家 | 给执行命令的在线玩家发放 1–64 件已加载物品 |
| `/bt debug` | 管理员或控制台 | 输出协议版本、authority/view 数量、包与警告数量 |

`packs reload` 只接受规则/菜单可热更新的变更。若 `host::sameResources()` 发现行为包或资源包内容变化，命令会拒绝热重载；增删物品、模型、贴图、声音等资源后，本地游玩需要重启客户端。独立服只需在服务端安装投掷物包并重启服务端，同版客户端重新连接并接受资源下载。`validate` 失败或 `panel::reload()` 拒绝时会保留原有有效注册表和规则。

## 文档站与示例

仓库内提供 VitePress 中文文档站，源码在 `website/`，包含安装、操作、命令、属性表、第一个 Throw Pack 教程、架构、调试、协议与迁移说明。

```powershell
cd website
npm ci
npm run dev       # 本地预览
npm run check     # 重新生成属性数据、构建并运行站点检查
```

常用入口：

- [文档首页](website/index.md)
- [Throw Pack 入门](website/guide/packs.md)
- [第一个 Throw Pack：蓝色烟雾弹](website/development/tutorial-first-pack.md)
- [属性与自动控件](website/development/properties.md)
- [覆盖、补丁与优先级](website/reference/overrides.md)
- [0.3.1 → 0.4.0 迁移与历史升级](website/reference/migration.md)

可运行示例包括：官方 `packs/default` 四件完整定义、`python -m tools.btpack create` 生成的 `test:blue_smoke` 脚手架，以及 [客户端菜单接口示例](sdk/examples/menu.c)。[完整示例](examples/packs/README.md)还提供独立贴图、合成配方、属性补丁及资源覆盖包。

## 编译器 CLI

Python 3 标准库即可编译与检查数据包，命令均在仓库根目录执行：

```powershell
python -B -m tools.btpack compile --root . --output build/btpack-default
python -B -m tools.btpack validate --root . --json
python -B -m tools.btpack inspect --root . --json
python -B -m tools.btpack create --root . --id test --name "测试投掷包" --from bedrock_throw:m18_smoke
```

`compile` 输出 `registry.json`、`behavior_pack/` 和 `resource_pack/`；失败不会把未完成结果冒充成功结果。编译器负责继承、深合并、规则字段校验、资源生成、声音映射回写和烟色粒子生成。详见[存档格式与限制](website/reference/packs.md)。

## 安装与配置

1. 安装匹配的 LeviLamina 26.60.14，退出游戏或停服并备份世界、`mods/BedrockThrow`、包源目录与配置。
2. 将客户端归档解压到 `mods/BedrockThrow/`，保留 DLL、清单、`base/` 模板、`packs/` 与可选 `config/packs.json`。客户端启动时编译并缓存本机投掷物包。
3. 独立服安装同版本服务端，将内容包放在服务端 `mods/BedrockThrow/packs/`。启动时自动合并到目标世界，客户端连接时接受资源下载。
4. 本地存档配置写入 `config/worlds/<世界 ID 十六进制>.json`，独立服写入 `config/server.json`。0.4.0 配置 schema 为 7，可读取旧 schema 1–6，写入前备份。旧 `back`、显式 `smokeActive` 等已保存值保留，旧 `blind`/`ringing` 在缺少新曲线字段时按旧总时长迁移；旧配置缺少 `smokeHidePlayers`、`smokeHideMobs`、`smokeHideOutlines` 时补默认值 1。全局规则、每件物品规则、预设在 `Alt+B` 中编辑；音效、快捷键及「火焰与爆炸」偏好保存在本机。
5. 服主可创建 `mods/BedrockThrow/config/disable-remote-edit` 禁止玩家通过面板和修改类命令改规则；控制台仍按服务器权限处理。

## 本地构建与离线检查

构建依赖 Windows x64、Visual Studio 2022 C++ 工具、clang-cl、xmake、PowerShell 7、Python 3.11+ 与 PyInstaller。构建脚本按顺序编译客户端与服务端，归档位于仓库旁的 `../Artifacts/BedrockThrow/`；可用 `-OutputRoot` 指定输出。不要用未完成的构建产物覆盖线上环境。

```powershell
python -m pip install pyinstaller
pwsh -NoProfile -File scripts/build.ps1
python -B -m unittest discover -s tests -p "test_*.py"
foreach ($test in 'action','rules','fire','audio') {
    clang++ -std=c++20 -Isrc-common "tests/unit/$test.cpp" -o "build/$test.exe"
    & "./build/$test.exe"
}
python -B tests/check_assets.py
python -B tests/check_items.py
python -B tests/check_shell.py
python -B tests/check_audio.py
```

发行包检查使用 `python -B tests/check_distribution.py <客户端.mcmod> <服务端.zip>`。更多检查见[测试记录](docs/TESTING.md)。

## 项目目标与阅读顺序

- **完全开源，单一仓库**：双端、共享代码、Throw Pack 工具、公开 SDK、资源源工程与文档共同版本管理。
- **独立运行**：生存与竞技场景不依赖 TaCZ、BedrockOps、授权服务或私有服务端。
- **数据驱动**：官方四件与附属包使用同一加载和校验路径，规则编辑实时作用于新动作。
- **可验证扩展**：任何注册表、资源与协议变化都必须保留旧有效结果、明确拒绝原因并具备回退路径。

| 想了解的内容 | 文档 |
| --- | --- |
| 模块责任、注册表快照、物理与热重载边界 | [架构与构建](docs/ARCHITECTURE.md) |
| 当前线格式、校验边界与同步语义 | [网络协议](docs/PROTOCOL.md) |
| 客户端 C 接口、Throw Pack 入口和示例 | [C SDK 与扩展](docs/SDK.md) |
| 当前设计与证据边界 | [进度与决策](docs/PROGRESS.md) |
| 实机与隔离服验证范围 | [测试计划](docs/TESTING.md) |
| 美术、动画与模型工作流 | [美术规范](docs/MODELING.md) |
| 仓库、版本与发行约定 | [仓库与发行](docs/REPOSITORY.md) |

双端和脚本采用 [GPL-3.0-only](LICENSE)，独立 SDK 头文件及示例采用 [MIT](sdk/LICENSE)，原创美术与文档采用 [CC BY 4.0](LICENSES/CC-BY-4.0.txt)。逐观察者出站包过滤、隐藏/恢复配对与生命周期实现参考了 [Ieckseyr/HologramLib](https://github.com/Ieckseyr/HologramLib) 的 MIT 许可部分，完整声明见[LICENSES/HologramLib-MIT.txt](LICENSES/HologramLib-MIT.txt)，其余第三方来源与许可见[来源与许可](THIRD_PARTY_NOTICES.md)。
