![BedrockThrow 基岩投掷](website/public/brand/banner.jpg)

# BedrockThrow · 基岩投掷

[![Release](https://img.shields.io/github/v/release/owoser/BedrockThrow)](https://github.com/owoser/BedrockThrow/releases/latest)
[![License](https://img.shields.io/badge/core-GPL--3.0--only-526334)](LICENSE)
![Platform](https://img.shields.io/badge/Windows-x64-364252)

在 Minecraft 基岩版里快投、蓄力、温雷，或用烟雾掩护队友。单机存档由本机结算，联机时服主统一管理伤害、物理和效果。

**[在线文档](https://owoser.github.io/BedrockThrow/)** · [下载安装包](https://github.com/owoser/BedrockThrow/releases/latest) · [操作指南](https://owoser.github.io/BedrockThrow/guide/play.html) · [制作附属包](https://owoser.github.io/BedrockThrow/development/tutorial-first-pack.html)

## 安装

支持 Windows x64，使用 LeviLamina 正式版 `>=26.60.14 <26.61.0`。

**客户端**使用 LeviLauncher 导入 [客户端 .mcmod](https://github.com/owoser/BedrockThrow/releases/download/v1.0.1/BedrockThrow-client-v1.0.1.mcmod)，或在启动器模组目录收录后搜索 BedrockThrow 安装。

**独立服**在已配置游戏和加载器的服务端目录执行

```powershell
lip install github.com/owoser/BedrockThrow
```

独立服也可以从 [Release](https://github.com/owoser/BedrockThrow/releases/latest) 下载服务端 ZIP 并解压到 `mods/`。联机双方使用同版核心，服务端附属包由服主安装。详见[安装与权限](https://owoser.github.io/BedrockThrow/guide/install.html)。

## 开始投掷

在创造背包的装备分类中找到投掷物。**左键短按快投，长按蓄力，松开出手**。准备好后按 `R` 可提前启动支持温雷的道具。按 `Alt+B` 打开设置面板。

| 投掷物 | 玩法 |
| --- | --- |
| M67 破片手榴弹 | 掩体、距离与护甲影响伤害，爆炸可驱散局部烟雾 |
| M18 烟雾弹 | 可随罐体放烟或固定烟源，支持地形遮挡和穿行扰动 |
| M84 闪光震撼弹 | 视觉、听觉和震荡分别结算，朝向影响闪光强度 |
| 燃烧瓶 | 撞击破碎，火焰沿地面、墙面与顶面铺开，落水熄灭 |

![投掷物设置面板](website/public/images/control-panel.png)

## 扩展

小游戏宿主可用 [Match API](https://owoser.github.io/BedrockThrow/development/sdk.html#受管对局) 管理每回合的投掷权限、队伍、出生保护和快捷栏，在伤害回调中识别具体投掷物。联机时请让客户端和独立服都使用 **1.0.1**。普通存档无需配置对局。

复制[教学包](examples/packs)即可开始制作新物品、规则补丁和外观覆盖。开发者 ZIP 包含独立 `btpack.exe`、示例、字段定义和快速说明。四件[官方道具](packs/default)也使用相同的包格式。

- [属性查询](https://owoser.github.io/BedrockThrow/reference/properties.html) · [模型与动画](https://owoser.github.io/BedrockThrow/development/models.html)
- [C SDK 与对局接口](docs/SDK.md) · [构建与贡献](CONTRIBUTING.md) · [反馈问题](https://github.com/owoser/BedrockThrow/issues)

## 许可

核心、测试与脚本采用 [GPL-3.0-only](LICENSE)，[SDK](sdk/LICENSE) 采用 MIT。文档、自有模型、美术与资源采用 [CC BY 4.0](LICENSES/CC-BY-4.0.txt)。第三方内容见[来源和许可声明](THIRD_PARTY_NOTICES.md)。
