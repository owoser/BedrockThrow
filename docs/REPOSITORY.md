# 单仓开源与发行规划

[项目首页](../README.md) · [架构与构建](ARCHITECTURE.md) · [开发进度](PROGRESS.md)

## 1. 仓库边界

已确定完全开源、一个 GitHub 仓库。仓库为 `owoser/BedrockThrow`，默认分支 `main`。客户端、服务端、共享代码、同一模组内的 TaCZ 可选适配层、SDK、示例、可公开资源和构建工具都在同一提交中维护。项目无商业激活、许可证服务器或专有构建步骤。公开 SDK 包从同一提交生成。

| 内容 | 处理方式 |
| --- | --- |
| 自研源代码、默认配置、示例、非敏感测试夹具 | 同仓提交，公开环境可执行基础构建和离线测试 |
| 自有模型源工程、贴图、动画、音频以及导出资源 | 记录作者、来源和许可，运行资源须可从公开内容复验 |
| 上游 SDK、引擎文件、运行库及其他模组资源 | 默认按固定版本在构建或运行时取得，单独核对再分发范围，不直接复制整包 |
| 未获许可的外部素材、内部原稿 | 保留在本机，公开构建不依赖。需要公开的内容转换为许可明确的版本 |
| 本地 Skill、项目索引、机器配置、编译缓存、部署备份 | 排除出 Git 与打包清单。共享的项目说明和可复用脚本可提交 |
| 私有宿主源码、凭据、真实测试数据、服务日志 | 不进入仓库、测试夹具、工作流输出或发行包。公开示例使用独立模拟宿主 |

首个提交前编写忽略规则，覆盖 `素材/`、本机 `.agents/skills/`、本机配置、AOCI 运行记录、构建和部署目录。AOCI 正式卷和项目治理文件随仓库提交，使用 `.aoci/.gitignore` 限制可跟踪文件。公开内容采用明确清单，初次提交检查暂存区及历史。根目录工作区不初始化 Git。维护者如启用 AOCI，仅使用本项目的 `aoci_bedrockthrow`，不复用其他项目的索引或收据。

## 2. 分层许可

| 范围 | 许可 | 目的 |
| --- | --- | --- |
| 双端核心、共享实现、模组内 TaCZ 适配层、项目脚本 | `GPL-3.0-only` | 分发修改版时维持实现源码开放，便于与现有开源联动生态协作 |
| 独立编写的公开 SDK 头文件与最小示例 | `MIT` | 降低第三方参考、编译和复用接口定义的门槛 |
| 自有且有权授权的模型、贴图、动画、音频和文档 | `CC-BY-4.0` | 允许署名复用，保留作者信息 |

许可正文与署名见[来源清单](../THIRD_PARTY_NOTICES.md)。第三方内容按自身条款记录，无法授权的内容替换或排除。SDK 的许可只覆盖相应文件，不能代替对组合分发方式的审查。

逐观察者出站包过滤、隐藏/恢复配对与生命周期实现参考了 [Ieckseyr/HologramLib](https://github.com/Ieckseyr/HologramLib) 的 `platform/levilamina/src/view/` 与 `platform/levilamina/src/visibility/`（提交 `01bc85951d72c07d97bf418dcc26c34be085ed27`）中 MIT 许可的部分。仅参考并内联其思路，不引入上游 LGPL-3.0 `FloatingTextManager`、外部库或构建前置；MIT 许可与版权声明保存在 [LICENSES/HologramLib-MIT.txt](../LICENSES/HologramLib-MIT.txt)，并列入 `THIRD_PARTY_NOTICES.md`。

初次核对所用上游材料如下。正式打包时按锁定的实际依赖复核。

- `LiteLDev/LeviLamina@v26.60.14` 的 `README.md`、`COPYING`、`COPYING.LESSER` 和 `xmake.lua`。区分公开部分、目标运行数据和实际带入包中的文件。
- `MRUIAW/TACZ-Bedrock@v1.2.0-beta.3` 的 `README.md`、`LICENSE`、`docs/API-SDK.md` 和 `xmake.lua`。区分代码与默认枪包素材。项目不附带 TaCZ 的默认枪包、贴图或音效。
- `Ieckseyr/HologramLib@01bc859` 的 `platform/levilamina/src/view/`、`visibility/` 与相关许可声明。仅参考 MIT 部分的可见性思路并保留许可文本；不引入 LGPL 的 `FloatingTextManager` 或上游构建依赖。

## 3. 协作与检查

建议短分支开发，通过合并请求进入 `main`。改动协议、公共头文件或素材时，同步提交对应文档、兼容测试或来源记录。每次合并优先检查以下内容。

1. 从干净目录构建基础双端和纯逻辑测试，确认无需私有仓库与本机参考文件。
2. 使用 C11 与 C++20 各编译一次 SDK 最小消费者（含客户端菜单、服务端只读查询与 Scope v1），验证布局、导出和旧版前缀兼容；验证状态与实机边界分开记录。
3. 校验清单、资源依赖、命名空间、动画引用、资源修订和双端完整版本。0.4.0 的 TaCZ 适配随本体构建另跑有依赖、缺依赖与版本不匹配路径，不生成独立分发包。
4. 检查包清单、第三方声明、凭据与个人路径。真实客户端和 BDS 单独在隔离环境验证，不能用自动构建代替。
5. 维护变更记录、已知问题和迁移说明。兼容性变更写明受影响的端、协议、ABI 或资源。

## 4. 版本和包

`version.lua` 为完整模组版本的唯一来源，建议首个里程碑为 `0.1.0`，标签使用 `v0.1.0`。客户端、服务端、清单与 SDK 归档共享同一完整版本。协议版本、ABI 版本、资源包数字版本和注册表修订单独维护，并在打包时生成兼容矩阵。不得手工维护两份共享源码。

| 拟定产物（并非 0.4.0 全部已生成） | 内容 |
| --- | --- |
| `client/BedrockThrow-client-v<version>.mcmod` | 客户端模组、清单和必要的客户端配置 |
| `server/BedrockThrow-server-v<version>.zip` | 服务端模组、清单、行为包、配套资源包和世界引用样例 |
| `BedrockThrow-<version>-sdk.zip` | 公共 C 头文件、示例、接口文档与适用许可 |
| `BedrockThrow-<version>-source.zip` | 与构建对应的源码、构建脚本、公开资源源文件和依赖说明 |
| `SHA256SUMS` | 本次所有归档的校验和 |

表中是拟定的包系列，不代表每个版本都会生成全部归档。0.4.0 当前实际生成的是 `../Artifacts/BedrockThrow/` 下的 `client/BedrockThrow-client-v0.4.0.mcmod`、`server/BedrockThrow-server-v0.4.0.zip`、`developer-v0.4.0/`、`BedrockThrow-developer-v0.4.0.zip` 与 `tutorial/v0.4.0/`。`BedrockThrow-0.4.0-sdk.zip`、`BedrockThrow-0.4.0-source.zip` 与通用 `SHA256SUMS` 仍是后续拟定产物，当前未交付。根校验清单为 `../Artifacts/BedrockThrow/SHA256-v0.4.0.txt`，教程清单为 `../Artifacts/BedrockThrow/tutorial/v0.4.0/SHA256-v0.4.0.txt`。

0.4.0 的 TaCZ 适配随 `BedrockThrow` 本体交付，不新增独立模组、DLL、清单或分发包，也不把 TaCZ 代码、枪包、贴图或音效打入本仓发行包。未安装 TaCZ 或版本不匹配时继续启用内置能力并记录降级原因。首轮只按已核验的 `1.2.0-beta.3` 接口设计，不对尚未确认的 Beta 4 接口作兼容承诺。完整设计见[0.4.0 设计规范草案](<基岩投掷 (BedrockThrow) — 烟雾、闪光、生物感知遮蔽与防腐层技术规范.md>)。源归档需检查可直接取得的资源内容，避免仅包含外部存储指针。发行说明列出双端精确版本、资源安装位置、兼容组合、变更和已知限制。仓库创建、首次公开推送和正式发行是不同操作。当前仅公开开发原型，未正式发行。

精简开发者包由仓库脚本复现。脚本每次从当前工作树读取 `version.lua`、`schemas/`、`examples/packs/`、`LICENSES/`、根 `LICENSE` 与 `THIRD_PARTY_NOTICES.md`，并从 `--client` 指定的客户端 mcmod 取 `btpack.exe` 与 `btpack-LICENSE.txt`。复现与客户端同版的交付包时，必须在版本一致、内容匹配的干净检出中运行，混合工作树的结果只能作本地验证。包内 `LICENSES/GPL-3.0-only.txt` 当前取自根 `LICENSE`。脚本校验客户端 `manifest.json` 的 `name=BedrockThrow`、`platform=client` 与版本一致，并要求清单及两个 btpack 条目各唯一。归档仅含 `btpack.exe`、`快速开始.txt`、`schemas/` 4 个文件、`examples/packs/` 12 个 JSON/必要贴图及 `LICENSES/` 4 个许可/声明，不包含网站、截图、整仓文档、源码、SDK 或默认资源包；输出已存在时拒绝覆盖。

在仓库根目录执行。`scripts/build.ps1` 生成的客户端包位于相对路径 `../Artifacts/BedrockThrow/client/`；以下命令只生成新的 `build/` 包，不写入 Artifacts。若目标 ZIP 已存在，脚本会直接拒绝，请换一个新输出路径。

```powershell
python -B ./scripts/package-developer.py --client ../Artifacts/BedrockThrow/client/BedrockThrow-client-v0.4.0.mcmod --output build/BedrockThrow-developer-v0.4.0.zip
```
