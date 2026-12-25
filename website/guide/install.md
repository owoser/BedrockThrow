# 客户端与服主安装

## 运行要求

- Minecraft 基岩版 **Windows x64**。
- 匹配版本的 **LeviLamina 26.60.14** 及对应原生模组运行环境。
- 客户端与独立服必须使用同一完整 `BedrockThrow` 核心版本。Throw Pack 自身通过 `requires.bedrock_throw` 检查宿主范围，0.4.0 官方与教学包使用 `>=0.4.0 <0.5.0`。
- 正式替换前关闭游戏/服务器，并备份世界、`mods/BedrockThrow`、包源目录和配置文件。

::: info 0.4.0 验证边界
规则表（141 项）、Schema 7 迁移、编译器、默认包和教学包已有离线回归。体素烟雾、三通道闪光、生物感知、Scope/逐观察者可见性、`streamEpoch`、远距基础烟与内部 TaCZ 适配的当前工作树已通过 Windows x64 release 双端编译与链接（已生成仓库内候选包 `build/scope-integration/candidate`，未写正式 Artifacts），隔离实机联调仍未完成，实际验证范围见[构建与测试](/development/testing)。当前双端必须来自同一 0.4.0 构建（`Hello` gen=3）；旧 gen=1/gen=2 开发构建即使版本号相同也不能混搭。
:::

::: tip 两种运行方式不要混淆
**本地存档**的包由本机客户端 `mods/BedrockThrow/packs/` 提供，安装、启用、停用或扫描后必须完全重启客户端。**独立服**的包只安装在服务端，客户端只需同版核心并在重启服务端后重新连接，由服务端下发目录与资源包。
:::

## 客户端安装与本地包

1. 安装匹配的 LeviLamina 26.60.14，退出游戏，并备份已有 `mods/BedrockThrow`、目标世界和配置。
2. 将客户端 `.mcmod` 归档内容解压到 `mods/BedrockThrow/`。归档根应直接包含 DLL、清单、独立 `btpack.exe`、基础模板、默认包和 schema：

```text
mods/BedrockThrow/
├─ BedrockThrow.dll
├─ manifest.json
├─ btpack.exe
├─ btpack-LICENSE.txt
├─ base/
│  ├─ behavior_pack/
│  └─ resource_pack/
├─ packs/
│  └─ default/
│     ├─ pack.json
│     ├─ data/bedrock_throw/throwables/*.json
│     └─ assets/bedrock_throw/display/*.json
├─ schemas/
├─ behavior_packs/BedrockThrow/   # 发行归档附带的兼容部署副本
├─ resource_packs/BedrockThrow/
├─ config/
│  └─ packs.json                 # 可选
└─ cache/                        # Host 在进程启动时创建
   ├─ compiled/                  # 当前有效编译、部署缓存
   └─ preview/                   # 仅 validate 隔离编译
```

3. **本地存档要使用额外 Throw Pack 时**，把包目录或受支持的 ZIP 放到 `mods/BedrockThrow/packs/<包 ID>/`。客户端模块加载时会执行 `host::prepare()`，用归档内 `btpack.exe` 编译并缓存到 `cache/compiled`，再部署本地兼容包。
4. 本地包的**新增、删除、启用、停用、`config/packs.json` 修改或重新扫描缓存**都只在下次模组加载时生效，因此必须**完全退出并重启客户端进程**。只退出存档再重新进入世界不会重新执行客户端 `load()`，不足以生效。
5. 客户端只安装默认 `default` 包也可以连接独立服。进入世界后按 `Alt+B` 打开面板；服务端同步的投掷物会出现在注册表中并可正常投掷。
6. 本地存档规则写入 `config/worlds/<世界 ID 十六进制>.json`，本机快捷键、音量及「火焰与爆炸」偏好写入 `controls.txt`。0.4.0 配置 schema 为 7，可读取 schema 1–6 并在备份后迁移。旧 `back` 已保存值原样保留，旧 `blind`/`ringing` 在缺少新曲线字段时按旧总时长迁移。

## 独立服安装

1. 停止服务器，备份 `mods/BedrockThrow/`、目标世界目录、`world_behavior_packs.json` 与 `world_resource_packs.json`。
2. 解压服务端 `.zip`。归档顶层为 `BedrockThrow/`，包含 DLL、`btpack.exe`、`base/`、`packs/default/`、`schemas/`、`world/` 兼容包与示例索引。把 `BedrockThrow/` 作为模组目录放入服务器 `mods/BedrockThrow/`。
3. **服务端包只安装在独立服。** 把要分发的 `test` 等包放入服务端 `mods/BedrockThrow/packs/`，例如 `mods/BedrockThrow/packs/test/`。客户端不需要复制同一份 `test` 目录、资源包或 `cache/compiled`。
4. 启动或重启服务器。Host 从 `server.properties` 定位目标世界，用同版 `btpack.exe` 编译到 `mods/BedrockThrow/cache/compiled`，随后部署行为包、资源包并更新世界索引。已有其他模组条目会保留，索引修改前会备份。
5. 若服务器无法自动定位世界，可将归档 `world/behavior_packs/BedrockThrow`、`world/resource_packs/BedrockThrow` 复制到实际世界，并按 `world/world_behavior_packs.example.json`、`world/world_resource_packs.example.json` 合并 UUID 与版本。
6. 客户端只需安装**同版核心模组**，然后重新连接服务器以接收目录与资源包。已实测：**客户端仅安装默认 `default` 包时，能接收服务端 `test` 包并成功投掷。**
7. 检查服务器日志中的包编译、部署、握手与资源分发结果。独立服规则写入 `config/server.json`。

## 重启与热重载矩阵

| 变更位置与内容 | 生效方式 |
| --- | --- |
| 客户端本地包新增/删除、启用/停用、重新扫描或 `config/packs.json` 修改 | **完全重启客户端**，不是重进世界 |
| 客户端本地包的模型、贴图、动画、声音、粒子或物品集合变化 | **完全重启客户端** |
| 独立服新增/删除/启停包、修改资源或物品集合 | **只更新服务端 packs 并重启服务端**，客户端重连接收资源 |
| 独立服/本地世界的规则或菜单兼容字段小改动 | 资源树未变时，管理员可尝试 `/bt packs reload` 热重载规则 |
| `/bt packs validate` | 仅编译到 `cache/preview` 并校验，不改 `cache/compiled`、活动规则或世界 |

`default` 是官方基线包，不能禁用。`/bt packs reload` 在 `sameResources()` 发现行为包或资源包变化时会拒绝，不能用它热替换资源。

## 使用独立 btpack.exe

发行归档根目录自带独立 `btpack.exe` 与 `btpack-LICENSE.txt`，作者无需安装 Python：

```powershell
Set-Location .\mods\BedrockThrow
.\btpack.exe validate --root . --json
.\btpack.exe compile --root . --output .\cache\manual-check --json
.\btpack.exe build --pack .\packs\test --output .\test-pack.zip
```

手动输出目录用于分发与检查，不应覆盖 Host 的 `cache/compiled` 或 `cache/preview`。源码贡献者修改编译器时才需要 `scripts/build-btpack.ps1` 或 Python 开发入口。

## 包启用状态

本机（客户端本地模式或独立服）`config/packs.json`：

```json
{
  "disabled": ["test"],
  "order": ["default", "test"]
}
```

- 客户端本地修改后，必须完全重启客户端。
- 独立服修改后，重启服务端即可，客户端重连。
- `default` 不能被 `disabled` 停用。
- `order` 影响展示与解析顺序，不替代显式 `dependencies`。

禁止远程玩家通过面板和修改类命令改规则时，在运行端创建空文件 `config/disable-remote-edit`，然后重启对应进程（客户端本地或独立服）。服务器控制台仍按控制台权限处理。

## 升级前检查

- 备份 `config/`、`config/worlds/`、`config/server.json`、世界包目录与 `packs/` 源目录。
- 确认客户端与服务端核心同版，且 `btpack.exe` 与分发资源来自同一版本归档。
- 确认新包的 `requires.bedrock_throw` 与依赖满足，0.4.0 新包使用 `>=0.4.0 <0.5.0`，并检查 schema 7 迁移备份。
- 从 0.2.5 升级时，阅读[迁移说明](/reference/migration)。