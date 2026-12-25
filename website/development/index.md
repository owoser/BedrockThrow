# 开发总览

BedrockThrow 采用双端共享源码 + 独立运行适配的结构。文档站的目的不是复制源码，而是让你知道“从哪改、改完怎么验、哪些边界不能跨”。

## 仓库职责

| 路径 | 职责 |
| --- | --- |
| `src-common/config/Rules.h` | 规则字段单一定义；属性顺序、范围、默认值、步长 |
| `src-common/pack/Registry.h/.cpp` | `Catalog`、同步编码、注册表校验与发布 |
| `src-common/protocol/` | 自定义网络包与带版本通道 |
| `src-common/state/` | 动作、引信、火焰、音频等纯状态规则 |
| `src-client/core/` | 输入、预测、世界显示、音频客户端 |
| `src-client/ui/` | Alt+B 面板、属性模型、图标和菜单扩展 |
| `src-runtime/` | 本地/服务端共用运行管理、效果结算、`Scope` 作用域与 `visibility` 逐观察者出站包过滤 |
| `src-server/` | 独立服入口与玩家连接协调 |
| `tools/btpack/` | Throw Pack 解析、继承、资源生成、缓存与独立 `btpack.exe` 的源码 |
| `sdk/` | C ABI 头文件与示例 |
| `tests/` | 纯逻辑、资源和集成验收 |

## 0.4.0 数据流

```text
packs/* (pack.json + data + assets + patches)
        │
        ├─ btpack.exe validate ──► cache/preview/       （隔离校验，不生效）
        │
        ▼  host::prepare 调用 btpack.exe compile
cache/compiled/                                      （唯一活动编译结果）
  ├─ registry.json
  ├─ behavior_pack/
  └─ resource_pack/
        │
        ▼  host::prepare 部署 BP/RP 与索引
authority Catalog ──► Settings 编码同步 ──► client view Catalog
                                                 │
                                                 ├─► Alt+B 动态菜单
                                                 ├─► 动作/规则读取
                                                 └─► SDK 图标解析
```

发行归档自带单文件 `btpack.exe`，作者不需要 Python。源码仓库仅维护者可运行 `scripts/build-btpack.ps1` 构建到 `build/v30/bin/btpack.exe`，或直接运行 Python 实现做开发测试。

`/bt packs reload` 只走 `preview → sameResources → panel::reload`，资源或物品结构一旦变化就拒绝。客户端本地包需完全重启客户端；独立服只需更新服务端包并重启服务端，客户端保持同版核心并重新连接接收资源。

0.4.0 的规则表（当前 141 项）、Schema 7 迁移和编译器数据层已有离线回归。当前源码使用 `Hello` gen=3，并接入对局作用域（Scope）、逐观察者烟雾可见性/轮廓、`streamEpoch` 与每作用域默认 32 烟团；当前工作树已通过 Windows x64 release 双端编译与链接（已生成仓库内候选包 `build/scope-integration/candidate`，未写正式 Artifacts），这些新运行时的隔离实机表现仍需在[构建与测试](/development/testing)中单独记录，R6 历史基线（138 项/gen=2）不替代当前验收。离线与构建通过不等于双端实机通过。

## 修改原则

1. **规则字段只改 `Rules.h`**，然后同步双端测试和文档；不要在 UI 再写一套范围、步长或默认值。
2. **包只描述差异**。继承应复用父定义，补丁只深合并明确的目标字段，不复制整个基础资源。
3. **客户端不持有权威结论**。预测只用于表现；库存、消耗、伤害、引信与清场以服务端确认或快照为准。
4. **本机偏好与世界规则分开**。`controls.txt`、`config/packs.json` 不通过世界快照广播。
5. **版本化接口不破坏旧布局**。协议号和完整模组版本一起核验；SDK 先检查 `struct_size` 与 `api_version`。
6. **可回退**。编译失败保留上次完整目录；客户端本地包的切换、新增/删除、启停和扫描必须完全重启客户端，独立服改动重启服务端后由客户端重连接收；预览校验不改活动状态；旧规则对象持续到已有动作结束。

## 本地开发顺序

1. 先读[架构与生命周期](/development/architecture)。
2. 跟做[第一个 Throw Pack](/development/tutorial-first-pack)。
3. 修改字段或 UI 时看[属性与自动控件](/development/properties)。
4. 需要模型、动画、音效时按[模型与动画工作流](/development/models)。
5. 提交前执行[构建与测试](/development/testing)，并记录哪些是离线验证、哪些是隔离实机验证、哪些尚未验证。