# 调试与日志

BedrockThrow 的问题通常分为四层：**版本与握手、编译与注册表、资源显示、玩法同步**。先确认问题属于哪一层，再选择命令，避免把“规则热重载”误用于资源变更。

## 1. 快速分层检查

| 现象 | 先检查 | 期望 |
| --- | --- | --- |
| 面板打不开 | 客户端 DLL、LeviLamina 版本、按键焦点 | 进入世界后 `Alt+B` 能打开原生场景 |
| 物品页缺失 | `pack::view()`、`cache/compiled/registry.json`、`menu.visible` | 注册表有物品且 `visible` 为真 |
| 属性编辑后立即回退 | 版本冲突或权限不足 | 状态栏显示已保存并同步；否则保留草稿并提示原因 |
| 图标/模型/声音缺失 | 资源包、`display`、`item_texture.json`、资源版本 | 来源端资源已编译；本地客户端已重启，或独立服已重启且客户端已重连 |
| 修改资源后 `/bt packs reload` 被拒绝 | `sameResources()` 结果或新增/删除物品 | 这是预期行为，资源变更不能热重载 |
| 独立服用不了 | 双端 0.4.0 是否同一构建（gen=3）、活跃会话、目录是否已发布 | 两端同构建完成握手，`Settings` 为 `published` 且 `viewItems>0` |
| 手持投掷物无自定义手模、左键仍原版 | 活跃会话与实际来源、`Settings` 是否 `published`、`viewItems` | 无活跃会话或可用目录时这是预期失败隔离；只有 `session` 非零且 `viewItems>0` 仍如此才按缺陷排查 |
| 伤害不一致 | 规则快照、创造/生存、测试保护 | 对照服务端当前权威配置与目标身份 |

## 2. Alt+B 面板诊断

- 左上角 `vX.Y.Z` 显示客户端基线。
- 顶部标明“本地世界 / 独立服务器”和“可编辑 / 只读”。
- 属性行变为橙色表示与权威快照或本机已保存值不同；侧栏圆点表示该物品有未保存草稿。
- 保存后状态先显示“正在等待确认…”。超过 4 秒未收到回执会提示检查连接，不会伪造保存成功。
- 版本冲突时按钮变成“重新加载”；先放弃本地草稿再改，避免覆盖其他管理员更新。

## 3. 包管理页诊断

`Alt+B → 包管理` 展示当前 `Catalog.packs`、启用状态和编译警告数量：

- **停用 / 启用**：写入当前端的 `config/packs.json`。客户端本地包改动需要**完全重启客户端**，重进世界不够；独立服改动需要重启服务端。`default` 不能停用。
- **重新扫描包目录**：调用 `host::rescan()` 删除 `compiled.inputs` / `preview.inputs` 缓存标记。客户端 `host::prepare()` 只在模组进程加载时调用，因此需要**完全重启客户端**；独立服需要重启服务端，客户端随后重连。重进世界不会触发客户端重新编译。
- **警告条数**：读取编译结果中的 `warnings`。编译失败不会清空上次有效注册表，具体原因见服务端/客户端日志。

## 4. 离线工具与测试

发行包附带独立 `btpack.exe`，无需作者安装 Python：

```powershell
Set-Location .\mods\BedrockThrow
.\btpack.exe validate --root . --json
.\btpack.exe compile --root . --output .\cache\manual-check --json
.\btpack.exe inspect --root . --json
```

仓库贡献者修改源码后，可运行已有离线检查：

```powershell
python -B tests/check_assets.py
python -B tests/check_items.py
python -B tests/check_shell.py
python -B tests/check_audio.py
.\build\v30\bin\btpack.exe validate --root . --json
```

这些检查不等同于游戏内验收。更多测试命令见[构建与测试](/development/testing)。

## 5. 网络与同步日志

可在测试进程启动环境中设置 `BT_SMOKE_DEBUG=1`，客户端会输出 `BT input debug` 握手/同步日志；同时对照服务端 `BT protocol` 日志。该变量仅用于诊断，不代表实机验收。

1. **握手链**：客户端应依次看到 `BT input debug lifecycle kind=begin ... request=<非零>`、`BT protocol gen=3 server greeting 0.4.0`、`greeting offer result=acked serial=<challenge> request=<同一请求>`；服务端应看到 `BT protocol gen=3 client acknowledged 0.4.0`；收到 Confirm 后客户端出现 `greeting confirmation result=staged`（重复 Confirm 为 `duplicate`，同来源更新会话可为 `renewed`）以及非零 `BT input debug promotion result=<session>`。Greeting/Ack 使用每连接 `challenge`，Confirm 和后续包使用服务端派生的绑定 `session`，两者不同。客户端只绑定实际 Confirm 来源，`localEqSource` 仅作诊断。
2. **握手失败**：缺少 `gen=3` 日志时先核对两端是否为同一 0.4.0 构建，旧 gen=1（8 字节 `Hello`）与 gen=2（12 字节 `Hello`）不能混搭当前 gen=3（12 字节）。`wrong_request`、`stale_request`、`no_request` 表示包不属于当前 join；`wrong_source`、`retired`、`superseded` 不会建立或替换当前会话。`promotion result=0` 表示尚未进入关卡或没有有效确认。不要手动复用旧会话或注入字段。
3. **目录同步**：会话激活后应出现 `BT input debug settings result=true reason=published ... viewItems>0`。早于激活的 Settings 会记录 `reason=pending_session_not_active`，随后由 `Change(op=Refresh)` 自动补拉：约 500ms 首次、之后约每 2s、最多 8 次，可用 `BT input debug resync` 核对。持续空目录时检查 `stale_revision`、`invalid_catalog`、`incomplete_catalog`、`invalid_rules` 与宿主端包编译/资源；`cache/preview` 中的预览结果不会自动发布到客户端，必须通过合法的规则热重载，或完全重启客户端/重启服务端并由客户端重新连接。
4. **恢复流程**：退出世界后重新进入（本地）或断开后重新连接（独立服）会生成新的 `requestId`、清理旧视图并重建会话。独立服未在 200 Tick 内完成 Ack 会移除连接并断开；内置服不因该超时断开房主，但同样必须完成 gen=3 握手。若已超时断开，先确认两端为同一构建再重连。
5. **失败隔离**：无活跃会话或可用目录时，不显示 BedrockThrow 手持/飞行模型，左键保持原版；只有活跃会话且选中可用投掷物时才显示模型、取消左键并发 `Request`。若日志已有非零 `session` 和 `viewItems>0` 而模型与左键仍相反，记录 `BT input debug click result=... detail=... session=... viewItems=... holding=...` 与完整握手链作为缺陷证据。
6. **设置回执**：`EditOp::Apply` 被拒绝时会返回具体 `Reply`：`Conflict`（修订冲突）、`Denied`（权限不足）、`Invalid`（字段非法）、`Failed`（写入失败）。客户端失败时保留草稿。
7. **动作与效果**：检查动作号、输入序号、会话、作用域与 epoch；清场后旧动作或旧实例回包应被忽略。
8. **烟雾换房与可见性**：同会话切维度或作用域变化时，四种下行烟雾头（Snapshot/Delta/Event/Remove）的 `streamEpoch` 应递增；客户端丢弃旧代际包并清空烟雾副本与名牌目标。若烟中实体/轮廓未按预期隐藏，先核对 Alt+B 通用设置的 `smokeHidePlayers`/`smokeHideMobs`/`smokeHideOutlines`（默认 1）、`aiCover` 与 `occlusionMilli`，并确认观察者/目标同作用域同维度；现有 `pvpHideName` 只控制烟外 PvP 名牌，隐藏不阻断穿烟攻击。

::: warning 客户端预测不是结算证据
权威结果以服务端回复、修正快照和下一状态为准。测试伤害、消耗、引信和清场时同时查看服务端日志。
:::

## 6. 资源与版本排错

- 先看 `cache/preview/registry.json` 或手动 `btpack.exe compile` 输出中的 `display`、`sounds`、`smoke_particle`。
- 模型、贴图、动画、声音、粒子或物品集合变化后，`/bt packs reload` 会因 `host::sameResources()` 不一致而拒绝。客户端本地包必须**完全重启客户端**；独立服只需更新服务端包并重启服务端，客户端保持同版核心并重新连接即可接收资源。
- 独立服调试时不要把 `test` 包手工复制到客户端。只安装默认包的客户端也能接收服务端 `test` 并投掷；若不能，先查服务端分发、版本握手与客户端重连，而不是要求玩家安装同份包。
- 检查 `behavior_pack/manifest.json` 与 `resource_pack/manifest.json`：内容有变化时二者会同步为相同的 `[0, safeHi16, low16]` 版本指纹；若两包 UUID/模块/依赖版本不一致，应先重编译。
- 若资源仍显示旧内容，检查资源包堆叠顺序与连接是否已重连。不要在仅改规则时都重启；只有规则灰度才优先使用兼容的热重载。
- 未指定颜色的 M18 会让 `smoke_particle` 保持空串，`tint` 可在灰白、红、绿、紫之间切换。若烟色行已经显示“自定义色 #RRGGBB”或“粒子定义色”，说明包提供了 `effects.smoke.color` 或显式粒子，预设切换会被锁定，这是真实状态。

## 7. 提交问题的最小信息

报告问题时附：客户端/服务端版本与构建来源、LeviLamina 版本、运行方式（本地/独立服）、`/bt debug` 摘要、`registry.json` 相关条目（移除私有路径）、复现步骤、Alt+B 状态栏文本与相关日志时间范围。涉及握手或同步时，额外附 `BT protocol gen=3` 与 `BT input debug` 中 `lifecycle`、`greeting`、`confirmation`、`promotion`、`settings`、`resync`、`click` 的关键行，说明是否本地世界、是否重进或重连，以及是否混用过旧 0.4.0 gen=1/gen=2 包。

## 8. 游戏内 /bt 命令

| 命令 | 关键行为 |
| --- | --- |
| `/bt`、`/bt packs list`、`/bt packs info <id>` | 读取当前已加载目录，不写文件 |
| `/bt items list`、`/bt items info <id>` | 查看物品 ID、飞行 ID、规则/效果摘要、粒子与声音字段 |
| `/bt packs validate` | 仅写 `MOD/cache/preview` 做隔离编译和校验；不修改 `cache/compiled`、活动注册表、规则或世界 |
| `/bt packs reload` | 先隔离校验，再用 `sameResources()` 确认行为/资源内容一致，之后只热重载规则并同步玩家；资源变更会被拒绝 |
| `/bt give <id> [count]` | 允许编辑的管理员给在线玩家发放 1–64 件物品 |
| `/bt debug` | 输出协议版本、`authority()` / `view()` 数量、包/警告数量与缓存根 |

`validate` 失败或 `reload` 被拒绝时，当前注册表、规则文件和活动世界都保持不变。新增/删除物品及资源更新时，客户端本地包需完全重启客户端；独立服更新服务端并重启服务端，客户端重新连接接收资源。