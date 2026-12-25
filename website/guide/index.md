# 指南概览

BedrockThrow 是面向 Minecraft 基岩版 Windows x64 的开源投掷物模组。它把“短按快投、长按蓄力、引信与脱手”做成双端共享动作，并把道具行为、显示资源与菜单字段统一描述为 **Throw Pack**。

<div class="bt-badge-row">
  <span class="bt-badge">目标版本 0.4.0</span>
  <span class="bt-badge">Windows x64</span>
  <span class="bt-badge">LeviLamina 26.60.14</span>
  <span class="bt-badge">客户端 + 独立服</span>
</div>

## 文档版本说明

本站面向 0.4.0 数据基线。属性表读取仓库的 `src-common/config/Rules.h`。安装时请核对双端模组清单中的版本号，内容包有自己的版本号。

0.4.0 使用 141 项规则和 `Hello` gen=3。客户端与独立服请使用同一批构建，旧 gen=1/gen=2 开发包不能混用。单客户端隔离测试已确认 M18 短按和蓄力投掷均可出烟。对局隔离、逐观察者隐藏和换房同步已有离线测试，多人实机范围见[构建与测试](/development/testing)。

0.3.0 引入投掷物包、目录同步和动态菜单，0.3.1 增加材质反弹、水阻、可切换烟源、底面燃烧和分场景爆炸。升级步骤参见[迁移说明](/reference/migration)。

## 适合谁

| 读者 | 推荐入口 |
| --- | --- |
| 只想在本地存档或独立服使用 | [安装与配置](/guide/install) · [玩法与操作](/guide/play) |
| 服主需要发资源和限制权限 | [安装与配置](/guide/install) · [命令与权限](/guide/commands) · [覆盖与优先级](/reference/overrides) |
| 想制作新投掷物 | [Throw Pack 入门](/guide/packs) · [第一个 Throw Pack](/development/tutorial-first-pack) |
| 想扩展模型、动画与显示 | [模型与动画工作流](/development/models) · [资源替换完整示例](/development/resources) |
| 想注册附属图标或菜单 | [客户端 C SDK](/development/sdk) |
| 正在排查同步、资源或版本问题 | [调试与日志](/guide/debug) · [FAQ](/guide/faq) |

## 工作方式

1. **输入在客户端采集**。短按、蓄力、切槽、取消与快捷菜单均由客户端进入统一动作状态机。
2. **结算在权威端发生**。本地主机的内置服和独立服执行同一套规则；独立服不信任客户端传来的伤害、库存或任意倍率。
3. **注册表同步到客户端**。`Catalog` 描述可见物品、规则默认值、菜单字段和资源元数据；Alt+B 面板由它生成。
4. **本地偏好与包配置分开**。快捷键、音量、特效质量保存在玩家本机；包启用状态保存在对应运行端（客户端本地模组或独立服），不会通过规则修改世界结算。
