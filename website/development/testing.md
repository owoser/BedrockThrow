# 构建与测试

## 构建完整安装包

仓库维护者在 Windows x64 上准备 Visual Studio 2022、clang-cl、xmake、PowerShell 7、Python 3.11+ 和 PyInstaller。在仓库根目录运行以下命令，生成与同一份源码匹配的编译器和双端安装包。

```powershell
python -m pip install pyinstaller
pwsh -NoProfile -File scripts/build.ps1
python -B -m unittest discover -s tests -p "test_*.py"
python -B tests/check_distribution.py ../Artifacts/BedrockThrow/client/BedrockThrow-client-v0.4.0.mcmod ../Artifacts/BedrockThrow/server/BedrockThrow-server-v0.4.0.zip
```

安装包已附带独立编译器。制作内容包时无需安装上述开发环境。

## 离线单元测试

纯逻辑单元通常不加载游戏，可用本机 `clang++` 编译仓库测试。示例（仅测试逻辑，不替代正式构建）：

```powershell
foreach ($test in 'action','rules','fire','audio') {
    clang++ -std=c++20 -Isrc-common "tests/unit/$test.cpp" -o "build/$test.exe"
    & "./build/$test.exe"
}
```

资源与壳层检查：

```powershell
python -B tests/check_assets.py
python -B tests/check_items.py
python -B tests/check_shell.py
python -B tests/check_audio.py
```

这些脚本验证小图、行为包/资源包 JSON、声音、模型连接和脚本一致性。需要 Python 3、Pillow、NumPy 与 imageio-ffmpeg（声音测试）；具体依赖查看当前脚本的导入语句。

## Throw Pack 测试

已安装归档在模组根目录直接运行独立 `btpack.exe`；源码仓库构建出的同版工具位于 `build/v30/bin/btpack.exe`（由 `scripts/build-btpack.ps1` 生成）：

```powershell
.\build\v30\bin\btpack.exe validate --root . --json
.\build\v30\bin\btpack.exe compile --root . --output build\btpack-output --json
```

发布作者无需 Python；只有维护编译器源码或在仓库运行 Python 单元测试时才使用 `python -B -m tools.btpack` / `python -B -m unittest`。不要在生产目录原地写入 Host 的 `cache/compiled` 或 `cache/preview`。重点验证：

- 64 项上限与容量错误。
- `extends`、非法父 ID/飞行 ID、依赖版本、ZIP 安全展开。
- 字段规范化、越界/步长错误、通用/Debug 防篡改。
- 141 项规则与 `Rules.h`/`schemas/rules.json`/`item.schema.json` 同步，默认值与边界均对齐步长；`smokeActive` 默认 32 且显式旧值保留，3 项 `General` 全局可见性开关默认 1 且不可被包修改。
- Schema 1–6 旧配置、旧小半径闪光弹、继承与补丁迁移通过，Schema 7 显式冲突值被拒绝。
- 64 物品各含 141 项规则（564 字节规则数组）时仍满足 256 KiB 目录快照上限，第 65 件被拒绝。
- 资源生成回写 `smoke_particle` / `sounds`、图标与声音路径。
- 编译失败不替换上次完整输出。
- 行为包/资源包 manifest 内容版本指纹为 16 位安全分段，模块与依赖版本同步，规则单改不误改资源版本。
- 未指定烟色的 M18 保持 `smoke_particle=""` 且可切换 `tint`；显式颜色/粒子会锁定预设并显示真实状态。
- 示例包 `examples/packs/test` 的钴蓝贴图、固定粒子与 `M18 + 蓝色染料` 配方，与不含配方/自定义 PNG 的 `create` 脚手架可区分。
- `/bt packs validate` 只写 `cache/preview`；`/bt packs reload` 在资源变化时拒绝热重载。

## UI 模型测试

正式回归用例位于 `tests/unit/menu.cpp`。它直接包含生产 `pack/Registry.h` 与 `MenuModel.h`，链接生产 `src-client/ui/MenuModel.cpp`，不需要私有 stub 或游戏运行时；`-DBT_UNIT_TEST` 选择 `Settings.h` 的纯 C++ 布局。

```powershell
$json = Split-Path (Split-Path (Get-ChildItem "$env:LOCALAPPDATA\.xmake\packages\n\nlohmann_json" -Recurse -Filter json.hpp | Select-Object -First 1).FullName -Parent) -Parent
clang++ -std=c++20 -Wall -Wextra -Wpedantic -Werror -DBT_UNIT_TEST -Isrc-common -Isrc-client/ui -I. -I"$json" tests/unit/menu.cpp src-client/ui/MenuModel.cpp -o build/v30/ui/menu-unit.exe
.\build\v30\ui\menu-unit.exe
```

覆盖：模块字段合并与过滤、数字解析与步长校验、开关/枚举步进、包分组与搜索、`packs.json` 解析与默认包保护、烟色锁与只读操作。注意这些是编辑器模型测试，不等同于游戏内点击验证或全量集成编译。

## 正式构建

仓库构建脚本按顺序编译两端并校验清单、资源与归档：

```powershell
pwsh -NoProfile -File scripts/build.ps1
```

可用 `-OutputRoot` 指定输出目录。按当前项目约束，日常开发会话未经授权不得直接运行正式构建、部署或发布；使用隔离环境并遵循仓库根 `AGENTS.md`。

## 手工验收清单

| 范围 | 必须验证 |
| --- | --- |
| 菜单 | Alt+B 打开/关闭、搜索中英文/粘贴、分组滚动、每 kind 字段显示、控件范围 |
| 保存 | 全局与 itemId 分开提交、冲突/拒绝/失败提示、重启保持 |
| 图标 | 内置、自定义 display、SDK 附属菜单项同时存在 |
| 包管理 | `default` 不可停用；客户端本地包切换/新增/删除/扫描均完全重启客户端；独立服只更新服务端包并重启，客户端重连；validate 不改 compiled，reload 仅规则热重载 |
| 资源 | 自定义烟色粒子、声音映射、模型与透明排序 |
| 玩法 | 本地与独立服动作、库存消耗、伤害/免伤、清场与重连；穿烟攻击保持允许 |
| 作用域与可见性 | 默认世界 0 与非零作用域隔离、玩家/生物/观众绑定与销毁不复用；同作用域 9 点烟雾全遮挡连续 2 刻后按 `smokeHidePlayers`/`smokeHideMobs`/`smokeHideOutlines` 隐藏实体/轮廓、`pvpHideName` 控制烟外 PvP 名牌、跨作用域不可见；换房/切维度 `streamEpoch` 递增并丢弃旧流 |
| 远距烟雾 | 所有画质共享 56 格可见距离，远距基础核心样本不占细节预算且不因画质消失，进入浓烟不叠整屏灰幕 |
| 性能 | 64 项目录加载、菜单滚动、粒子上限、实例清理 |

## 0.4.0 当前验证边界

当前源码（141 项规则/gen=3，Scope、可见性、`streamEpoch`、远距基础核心烟）与 R6 历史基线（`92a3a70`，138 项/gen=2）分开记录：

- 规则数据层：`Rules.h`、`rules.json`、编译器内嵌字段与公开 schema 已同步 141 项；`smokeActive` 默认 32 与显式旧值保留、3 个全局可见性开关、gen=3 旧代际拒绝以及尺寸（`Rules` 564、`Settings` 前缀 588、`Change::Data` 704）有对应数据/单测断言。
- Scope/可见性：新增 `scope_runtime`、`visibility_core`、`visibility_runtime`、`packet_visibility*`、`smoke_scope` 等离线单测文件；结果须在最终稳定树上运行后另记账，不能仅凭存在计为通过。
- 构建与实机：`build/scope-integration/compile-server-5.log` 与 `compile-client-4.log` 记录当前工作树 Windows x64 release 双端编译与链接通过（已生成仓库内候选包 `build/scope-integration/candidate`，未写正式 Artifacts）。R6 记录的体素烟雾/闪光/感知/TaCZ 实机范围不覆盖当前 Scope、可见性、流代际与远距核心烟；这些当前均按未测处理，未启动隔离实机。

上述数据层测试不替代双端构建、客户端实机、独立服联调和性能采样。

## 报告纪律

在变更说明中明确区分：**纯逻辑测试通过**、**完整编译通过**、**资源校验通过**、**隔离实机验证通过**、**生产部署/发布**。未验证项目写“未测”，不要用较小范围的通过替代更大范围结论。