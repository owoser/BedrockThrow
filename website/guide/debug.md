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
| 独立服用不了 | 双端完整版本、能力握手 | 两端版本相同且会话已建立 |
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

1. **握手**：检查两端完整版本、协议版本、会话 ID 和连接状态。
2. **注册表修订**：确认客户端收到对应 `registryRevision`；`cache/preview` 中的预览结果不会自动发布到客户端，必须通过合法的规则热重载，或完全重启客户端/重启服务端并由客户端重新连接。
3. **设置回执**：`EditOp::Apply` 被拒绝时会返回具体 `Reply`：`Conflict`（修订冲突）、`Denied`（权限不足）、`Invalid`（字段非法）、`Failed`（写入失败）。客户端失败时保留草稿。
4. **动作与效果**：检查动作号、输入序号、会话、范围与 epoch；清场后旧动作或旧实例回包应被忽略。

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

报告问题时附：客户端/服务端版本、LeviLamina 版本、运行方式（本地/独立服）、`/bt debug` 摘要、`registry.json` 相关条目（移除私有路径）、复现步骤、Alt+B 状态栏文本与相关日志时间范围。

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