# 命令与权限

本页区分 **Throw Pack 编译器 CLI**、**原版测试命令** 与 **`/bt` 运行中管理命令**。三者的权限和写入边界不同。

## Throw Pack 编译器 CLI

客户端 `.mcmod` 与服务端 `.zip` 的模组目录根都附带独立的 **`btpack.exe`** 与 `btpack-LICENSE.txt`，包作者无需安装 Python。在 PowerShell 中先进入包含 `btpack.exe` 的模组目录：

```powershell
Set-Location .\mods\BedrockThrow
.\btpack.exe validate --root . --json
.\btpack.exe compile --root . --output .\cache\manual-check --json
.\btpack.exe inspect --root . --json
.\btpack.exe create --root . --id test --name "测试投掷包" --from bedrock_throw:m18_smoke
.\btpack.exe build --pack .\packs\test --output .\test-pack.zip
```

`btpack.exe` 是从同一份 `tools/btpack` 源码构建的单文件程序。`--root` 默认指向当前工作目录；冻结版不带参数时默认使用可执行文件所在目录。手动示例把输出写到 `cache/manual-check`，避开宿主保留的 `cache/preview` 与 `cache/compiled`。

| 子命令 | 作用 | 写入 |
| --- | --- | --- |
| `compile` | 解析全部包、继承与补丁，生成 BP/RP 与 `registry.json` | 仅写指定输出目录；失败保留上次完整结果 |
| `build --pack DIR --output FILE.zip` | 把单个包发布为可分发 ZIP；不传 `--pack` 时等同编译 | 仅写指定归档 |
| `validate` | 只校验输入与规则，不生成包文件 | 不写 |
| `inspect` | 输出包与物品元数据摘要 | 不写 |
| `create` | 创建 `test:blue_smoke` 脚手架，可用 `--from` 指定继承物品 | 写新包目录；默认拒绝覆盖，不生成示例配方和自定义贴图 |

常用选项：`--base` 指定基础 BP/RP 模板根，`--cache` 指定内容缓存，`--host-version` 覆盖宿主版本检测，`--json` 输出机器可读摘要，`--quiet` 抑制非错误输出。

::: tip 源码维护者
仓库 `examples/packs/test` 是完整的钴蓝烟雾弹示例，含自制图标/实体贴图、蓝色粒子与 `M18 烟雾弹 + 蓝色染料` 配方。`create` 生成的脚手架只复用 M18 官方贴图，不含这两张 PNG 和配方，二者不要混为一谈。只有修改编译器或运行仓库单元测试时才需要直接使用 `python -B -m tools.btpack ...`。
:::

::: tip 自动化的退出码
成功为 `0`；校验或输入错误为非零。自动化流水线应同时检查退出码与诊断文本，不要只解析 `--json` 中的 `ok`。
:::

## 游戏内原版命令

用于测试内置道具：

```text
/give @s bedrock_throw:m67_frag 8
/give @s bedrock_throw:m18_smoke 8
/give @s bedrock_throw:m84_flash 8
/give @s bedrock_throw:molotov 8
```

| 命令 | 权限要求 | 说明 |
| --- | --- | --- |
| `/give` | 游戏内管理员或创造权限 | 仅测试获取，不替代包的库存规则 |
| `/effect` | 游戏内管理员或指令权限 | 用于验证状态效果与清理行为 |
| `/summon bedrock_throw:*_flight` | 管理员 | 只建议在隔离测试世界使用，可能缺少归属与清场上下文 |

## /bt 游戏内管理命令

`/bt` 由服务端注册并在执行时复核操作者权限与远程编辑开关。

| 命令 | 权限 | 作用 |
| --- | --- | --- |
| `/bt` | 所有玩家 | 显示帮助及当前包、物品、警告数量 |
| `/bt packs list` | 所有玩家 | 列出已加载包、版本、名称与物品数 |
| `/bt packs info <id>` | 所有玩家 | 查看包名称、版本、说明、作者和物品数 |
| `/bt items list` | 所有玩家 | 列出已加载物品 ID、名称、类别与触发方式 |
| `/bt items info <id>` | 所有玩家 | 查看飞行 ID、所属包、物理/效果摘要、粒子与音效覆盖数 |
| `/bt packs validate` | 管理员或控制台；玩家需允许编辑 | 仅在 `MOD/cache/preview` 隔离编译并校验，不改已编译缓存、活动目录或世界 |
| `/bt packs reload` | 管理员或控制台；玩家需允许编辑 | 先隔离校验并比较资源，再仅热重载规则并同步在线玩家 |
| `/bt give <id> [count]` | 允许编辑的管理员玩家 | 给执行命令的在线玩家发放 1–64 件已加载物品 |
| `/bt debug` | 管理员或控制台 | 输出协议版本、`authority()` / `view()` 数量、包与警告数量 |

### validate 与 reload 的真实边界

```text
/bt packs validate
  → host::validate() → 编译到 MOD/cache/preview
  → 不修改 MOD/cache/compiled、活动注册表、规则文件或世界包目录

/bt packs reload
  → host::validate()
  → host::sameResources() 比较 preview 与 compiled 的 behavior_pack / resource_pack
  → 资源一致时才调用 panel::reload()
  → 加载 preview 规则、兼容性检查、迁移/清理规则并同步在线玩家
```

- `validate` 失败不会改动当前有效注册表；`reload` 在任一步失败都会保留当前注册表、规则与世界配置。
- `reload` 仅用于规则/菜单字段兼容的热更新。`sameResources()` 发现行为包或资源包内容变化时会拒绝，包括新增/删除物品、模型、贴图、动画、声音、粒子和物品集合变化。
- **客户端本地包**的新增、删除、启停、扫描或资源变化需要**完全退出并重启客户端**，重进世界不够。
- **独立服**只需更新服务端 `mods/BedrockThrow/packs/` 并重启服务端；客户端保持同版核心并重新连接即可接收目录与资源，不需要在客户端手工安装该包。
- `default` 是基线包，不能停用。玩家执行修改类命令需要 OP 或足够指令权限，并服从 `config/disable-remote-edit`。

## 面板操作与权限

- **本地世界**：房主可编辑规则；创造测试入口还对创造权限开放。
- **独立服**：默认可写入口仅授予 OP，且可通过 `config/disable-remote-edit` 关闭远程编辑。
- **普通访客**：可查看规则与本机表现选项，但不能修改世界结算规则。
- **测试免伤**：属于当前连接会话，不写入世界规则，也不向其他玩家广播。

## 权限与配置轨迹

```text
本地世界: 房主会话 ──► 内置服 Panel ──► config/worlds/<hex>.json + controls.txt
独立服:   OP 客户端 ──► 服务端 Panel ──► config/server.json
游客:     只接收状态 ──► Alt+B 本机表现 ──► controls.txt
```

0.4.0 世界规则文件使用 schema 7；读取 schema 1–6 时按迁移规则转换，写入前会保留旧文件备份。旧 `back` 保存值继续保留，旧 `blind`/`ringing` 会映射到 0.4.0 曲线字段。快捷键、音量及「火焰与爆炸」偏好仍在 `controls.txt`。

## 编译器诊断与排错

常见非零原因包括：包 ID 非法、缺少 `pack.json`、ZIP 路径逃逸、未知 `kind`、未声明的继承目标、修改全局/Debug 规则、菜单字段 Key 与 kind 不匹配、超出 64 个物品上限、资源模板缺失。先运行 `.\btpack.exe validate --root . --json`，再对照[调试与日志](/guide/debug)。