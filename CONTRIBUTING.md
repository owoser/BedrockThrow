# 参与 BedrockThrow

制作投掷物请先看[附属包教程](https://owoser.github.io/BedrockThrow/development/tutorial-first-pack.html)。修改模组本体时，在同一个仓库构建客户端和独立服。

## 代码与资源

| 目录 | 职责 |
| --- | --- |
| `src-common/`、`src-runtime/` | 规则、协议、物理、权威结算和内容加载 |
| `src-client/`、`src-server/` | 客户端输入与表现、独立服和内置服生命周期 |
| `packs/default/`、`examples/packs/` | 四件官方定义和三份教学包 |
| `assets/blockbench/`、`behavior_pack/`、`resource_pack/` | 模型源文件、行为和资源模板 |
| `sdk/`、`schemas/`、`tools/btpack/` | C 接口、字段约束与内容编译器 |
| `scripts/`、`tests/`、`docs/`、`website/` | 构建、测试、技术约定和在线文档源文件 |

## 构建与回归

Windows x64 需要 Visual Studio 2022 C++ 工具链、clang-cl、xmake、PowerShell 7、Python 3.11+ 和 PyInstaller。双端使用相同的 `version.lua`，编译基线为 LeviLamina 26.60.14。发布标签采用 `v<版本>`。

```powershell
pwsh -NoProfile -File scripts/build.ps1
python -B -m unittest discover -s tests -p "test_*.py"
$artifacts = "../Artifacts/BedrockThrow"
$client = "$artifacts/client/BedrockThrow-client-v1.0.1.mcmod"
python -B tests/check_distribution.py $client "$artifacts/server/BedrockThrow-server-v1.0.1.zip"
python -B scripts/package-developer.py --client $client --output build/BedrockThrow-developer-v1.0.1.zip
```

开发包脚本从同版客户端提取工具和许可，拒绝覆盖已有 ZIP。提交前检查变更、依赖、资源来源与许可，排除个人配置、凭据、存档及编译产物。涉及玩法与表现时请说明离线回归和实机验证各覆盖了哪些场景。

[架构](docs/ARCHITECTURE.md) · [玩法规范](docs/TECHNICAL_SPEC.md) · [网络协议](docs/PROTOCOL.md) · [美术工作流](docs/MODELING.md) · [回归清单](docs/TESTING.md)
