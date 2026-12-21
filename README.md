# 基岩投掷 · BedrockThrow

面向 Minecraft 基岩版 Windows x64 的双端投掷物模组。目标是让玩家在独立生存服和竞技服使用同一套投掷操作，让服主和附属作者通过公开接口扩展玩法。

> **M67 开发原型 · 2026-12-21**
> 双端 0.1.0，行为包和资源包 0.1.20。当前可在隔离测试服使用 M67。其他三种道具、扩展 SDK 和完整伤害规则仍在开发计划中。

![M67 三视图](docs/m67.png)

## 本地构建和试投

使用 Windows x64、Visual Studio 2022 C++ 工具、clang-cl、xmake 和 PowerShell 7。双端依赖 LeviLamina 26.60.14，本轮验证客户端 1.26.60.05、BDS 1.26.60.6。首次构建需要联网获取依赖。

```powershell
pwsh -NoProfile -File scripts/build.ps1
clang++ -std=c++20 -Isrc-common tests/unit/action.cpp -o build/action.exe
.\build\action.exe
python tests/check_assets.py
python tests/check_shell.py
```

构建后自动打包到仓库旁的 `../Artifacts/BedrockThrow/`。可用 `-OutputRoot` 改目录。编译中间文件留在 `build/`。仅重新打包已有 DLL 和资源时可运行 `pwsh -NoProfile -File scripts/package.ps1`。同版本重建会更新对应文件。

1. 双端从同一提交构建。客户端包位于 `client/BedrockThrow-client-v0.1.0.mcmod`，根目录是客户端 DLL 与清单。手动安装可将包内文件解压到客户端 `mods/BedrockThrow/`。服务端解压 `server/BedrockThrow-server-v0.1.0.zip`，把其中的 `BedrockThrow/` 放入服务端 `mods/`。
2. 将服务端压缩包 `world/` 下的两个包目录合并进测试世界。参考同目录的 `*.example.json`，避免覆盖其他包。在世界的 `world_behavior_packs.json`、`world_resource_packs.json` 数组中分别追加对应清单的 `header.uuid` 和 `header.version`，字段名为 `pack_id`、`version`。保留原有条目，启用服务端资源包分发。
3. 客户端加入后接受资源包。在允许命令的测试世界运行 `/give @s bedrock_throw:m67_frag 8`。左键快投或长按蓄力，准备完成后可按 R。创造模式免消耗。
4. 若其他资源包也修改原版第一人称手臂渲染或持物动画，先独立加载本项目排查冲突。当前只验证本地玩家动作，未验证其他玩家视角的完整动画同步。

## 项目目标

- **完全开源，单一仓库**。在 `owoser/BedrockThrow` 维护客户端、服务端、共享代码、可分发资源及源工程、C SDK、示例和测试。SDK 随同一标签打包，不设第二个仓库。
- **独立运行**。正式玩法要求安装同版本的双端模组。生存模式不依赖 TaCZ、BedrockOps、账号服务或授权服务器。
- **四种道具**。M67 破片手榴弹、M18 烟雾弹、M84 闪光弹和燃烧瓶。先用 M67 验证从输入到结算的完整流程。
- **统一操作**。短按左键快投，长按蓄力，松开投出。有保险的道具可在准备完成后按 R 提前开始倒计时。燃烧瓶忽略 R。
- **统一扩展接口**。内置和附属道具共用注册表。宿主通过 C 接口接管规则和 HUD，投掷物仍由服务端模拟。

## 阅读顺序

| 想了解的内容 | 文档 |
| --- | --- |
| 一次投掷如何从按键走到生效，出现异常如何处理 | [技术规范](docs/TECHNICAL_SPEC.md) |
| 目录、双端职责、资源归属、可选 TaCZ 桥接 | [架构与构建](docs/ARCHITECTURE.md) |
| 握手、动作确认、实体同步、重连与清场 | [网络协议](docs/PROTOCOL.md) |
| 宿主托管、附属注册、版本与安全卸载 | [C SDK](docs/SDK.md) |
| 模型、骨骼、动画、手持表现与素材验收 | [美术规范](docs/MODELING.md) |
| 第一阶段如何判定完成，后续如何回归 | [测试计划](docs/TESTING.md) |
| 开源范围、仓库组织、版本和发布前检查 | [仓库与发行](docs/REPOSITORY.md) |
| 已定方案、待确认项和阶段目标 | [进度与决策](docs/PROGRESS.md) |

双端和脚本采用 [GPL-3.0-only](LICENSE)，独立 SDK 头文件及示例采用 [MIT](sdk/LICENSE)，原创美术与文档采用 [CC BY 4.0](LICENSES/CC-BY-4.0.txt)。详见[来源与许可](THIRD_PARTY_NOTICES.md)。
