# C SDK 函数表参考

完整教程与生命周期见 [C SDK 开发指南](/development/sdk)。本页列出客户端菜单、服务端作用域和受管对局接口。

## 客户端菜单 API

### 导出符号

```c
typedef const BtClientApi* (BT_CALL* GetBedrockThrowClientApiFn)(void);
```

模块：`BedrockThrow.dll`。函数表版本：`api_version = 1`。调用前检查 `struct_size >= sizeof(BtClientApi)` 且版本完全匹配；不匹配视为不可用，不尝试猜测布局。

### 函数定义

```c
typedef struct BtClientApi {
    uint32_t struct_size, api_version;
    int32_t (BT_CALL* register_presentation)(const char* item_id, const char* icon_key);
    int32_t (BT_CALL* unregister_presentation)(const char* item_id);
    int32_t (BT_CALL* resolve_item_icon)(const char* item_id, char* path, uint32_t capacity);
    int32_t (BT_CALL* register_menu_entry)(const char* item_id, const char* display_name);
    int32_t (BT_CALL* unregister_menu_entry)(const char* item_id);
    void    (BT_CALL* refresh_item_icons)(void);
} BtClientApi;
```

| 返回值 | 值 | 常见原因 |
| --- | ---: | --- |
| `BT_OK` | 0 | 成功 |
| `BT_INVALID` | 1 | 无效 ID、非法路径字符、超长、空指针或控制字符 |
| `BT_DUPLICATE` | 2 | 同一 ID 重复注册或已被核心占用 |
| `BT_NOT_FOUND` | 3 | 注销/解析不到条目 |
| `BT_CAPACITY` | 4 | 条目数或输出缓冲区不足 |
| `BT_UNAVAILABLE` | 5 | 当前没有可用的客户端/玩家上下文 |

### 参数约定

- `item_id`：`<namespace>:<path>`，最多 127 字节，不允许控制字符与 `..`。
- `icon_key`：可选 `item_texture.json` Key；`NULL` 表示使用物品当前图标。
- `path`：输出资源路径，不含 `.png`/`.tga` 扩展名；调用方负责缓冲和生命周期。
- `display_name`：UTF-8，非空、最多 96 字节，不能包含换行/制表符。
- 所有调用须在客户端游戏线程；核心在注册时复制字符串。

### Catalog 运行时 API（C++ 内部）

```cpp
namespace bt::pack {
std::shared_ptr<Catalog const> authority();
std::shared_ptr<Catalog const> view();
Item const* find(Catalog const&, std::string_view id);
void clearView();
void receive(Settings::Data const&);
}
```

- `authority()` 在权威端读写；`view()` 在客户端只读。
- 两个函数在未加载时都返回非空的空目录。
- `find` 返回借用指针；调用者只能在当前快照生命周期内使用。

### 附属菜单与图标优先级

1. 内置/包物品优先走注册表 `id` 与资源中的 `display.icon`。
2. SDK `register_presentation` 提供可选的图集 Key 覆盖；用于外部物品或特殊图标。
3. SDK `register_menu_entry` 生成“SDK 附属”分组项，保留独立标签和展示，不强制映射成可编辑规则页。
4. 注销菜单后移除对应 UI 展示缓存；重新注册可以恢复。

## 服务端对局 scope API

头文件为 `sdk/include/bedrock_throw_scope_api.h`，版本为 `BT_SCOPE_API_VERSION = 1`。原有 `GetBedrockThrowServerApi` 与 `BtServerApi` 保持不变。新表只在末尾追加函数，调用方仍须检查 `api_version` 和 `struct_size`。

### 导出符号

```c
typedef const BtScopeApi*(BT_CALL* GetBedrockThrowScopeApiFn)(void);
```

### 函数定义

```c
typedef struct BtScopeApi {
    uint32_t struct_size;
    uint32_t api_version;
    int32_t (BT_CALL* create_scope)(const BtScopeRequest*, BtScopeCreateResult*);
    int32_t (BT_CALL* destroy_scope)(const BtScopeIdRequest*);
    int32_t (BT_CALL* bind_player)(const BtScopeActorRequest*);
    int32_t (BT_CALL* bind_mob)(const BtScopeActorRequest*);
    int32_t (BT_CALL* spectate)(const BtScopeActorRequest*);
    int32_t (BT_CALL* unbind)(const BtScopeUnbindRequest*);
    int32_t (BT_CALL* stats)(const BtScopeRequest*, BtScopeStats*);
    int32_t (BT_CALL* query_smoke_line)(const BtScopeSmokeLineRequest*, BtScopeSmokeLineResult*);
    int32_t (BT_CALL* query_hidden)(const BtScopeVisibilityRequest*, BtScopeVisibilityResult*);
    int32_t (BT_CALL* query_outline)(const BtScopeVisibilityRequest*, BtScopeVisibilityResult*);
    int32_t (BT_CALL* query_scope_stats)(const BtScopeIdRequest*, BtScopeCountResult*);
} BtScopeApi;
```

### 范围与成员语义

- `scope_id = 0` 是默认世界，始终存活。`create_scope` 返回的非零代际在本进程内不会复用。
- `destroy_scope` 清除成员并使旧代际失效。旧 scope 的烟雾不会继续跟随玩家，旧编号查询返回 `BT_NOT_FOUND`。
- `bind_player` 与 `bind_mob` 只接受存活非零 scope 和有效 `int64_t` raw ID。负数 raw ID 可用，`0` 与 `-1` 拒绝，重复绑定返回 `BT_DUPLICATE`。
- `spectate` 只授予接收能力。`unbind` 清除任意角色绑定。
- 维度切换保留同一个世界和成员绑定。停服、世界替换、玩家断开与重连会清理绑定。
- 所有函数都必须在权威服务端游戏线程调用。

### 统计结构

```c
typedef struct BtScopeStats {
    uint32_t struct_size, api_version;
    uint64_t scopes, players, mobs, spectators, active_smoke;
} BtScopeStats;

typedef struct BtScopeCountResult {
    uint32_t struct_size, api_version;
    uint64_t scope_id, players, mobs, spectators, active_smoke;
} BtScopeCountResult;
```

`stats` 返回全局总数和活跃烟雾总数。`query_scope_stats` 返回一个 scope 的明细，`scope_id = 0` 可查询默认世界。`active_smoke` 按当前有效烟雾团数量计数。

### 可见性与轮廓结果

```c
typedef struct BtScopeVisibilityResult {
    uint32_t struct_size, api_version;
    uint8_t hidden;
    uint8_t outline_visible;
    uint8_t reserved[2];
} BtScopeVisibilityResult;
```

同一作用域的烟雾不移除玩家与生物，`query_hidden` 返回 `hidden = 0`。`query_outline` 使用独立的 `bt::visibility::outlineHidden` 开关，`outline_visible = 0` 表示轮廓必须隐藏。跨 scope 查询固定返回 `hidden = 1`、`outline_visible = 0`，并且不读取目标的可见性状态，避免暴露目标是否存在。

### 最小调用示例

```c
const BtScopeApi* api = load_verified_scope_api();
BtScopeRequest request = {sizeof(request), BT_SCOPE_API_VERSION};
BtScopeCreateResult created = {sizeof(created), BT_SCOPE_API_VERSION, 0};
if (api && api->create_scope(&request, &created) == BT_OK) {
    BtScopeActorRequest player = {sizeof(player), BT_SCOPE_API_VERSION, created.scope_id, player_raw_id};
    api->bind_player(&player);

    BtScopeIdRequest stats_request = {sizeof(stats_request), BT_SCOPE_API_VERSION, created.scope_id};
    BtScopeCountResult stats = {sizeof(stats), BT_SCOPE_API_VERSION, 0, 0, 0, 0, 0};
    api->query_scope_stats(&stats_request, &stats);

    BtScopeIdRequest destroy = {sizeof(destroy), BT_SCOPE_API_VERSION, created.scope_id};
    api->destroy_scope(&destroy);
}
```

更多调用顺序和错误清理见 [C SDK 开发指南](/development/sdk#服务端对局-scope-sdk) 与 `sdk/examples/scope.c`。

## 受管对局接口

[头文件](https://github.com/owoser/BedrockThrow/blob/v1.0.2/sdk/include/bedrock_throw_match_api.h) · [接入步骤](../development/sdk.md#受管对局)

`GetBedrockThrowMatchApi` 自核心 1.0.1 提供。Windows x64 下 `BT_MATCH_API_VERSION = 1`，`BtMatchApi` 为 56 字节，`BtMatchStatus` 为 24 字节。使用头文件中的 `sizeof` 和版本常量校验。实体标识使用有符号 64 位 `ActorUniqueID.rawID`，所有接口限权威游戏线程。

| 调用 | 约定 |
| --- | --- |
| `manage(scope)` | 在首次绑定前托管新建非零房间。成功后重复调用返回成功。默认世界、无效房间和已有成员的未托管房间返回 `BT_INVALID` |
| `configure_actor(scope, actor, team, flags, slot)` | 覆盖当前队号、权限位和 0–8 快捷栏下标。未绑定、观众、未知位或非法下标返回 `BT_INVALID` |
| `reset_actor(scope, actor)` | 清除闪光状态与玩家收势保护，不改权限、绑定或已扣数量。绑定不匹配返回 `BT_NOT_FOUND` |
| `status(actor, out)` | 先初始化 `BtMatchStatus` 的 `struct_size`、`api_version`。头部错误返回 `BT_INVALID`，找不到玩家返回 `BT_NOT_FOUND` |
| `has_item(id)` | 传完整物品 ID，权威目录有该条目时返回 `BT_OK`，否则返回 `BT_NOT_FOUND` |
| `damage_item(target, owner, out, capacity)` | 仅匹配受管投掷物的同步受伤回调，输出以零结尾的 ID。来源、目标不匹配或缓冲区不足返回 `BT_NOT_FOUND`，建议容量 256 字节 |

队号 0 代表个人模式。相同非零队号为队友，友伤由投掷者的权限位决定。受管对局忽略 `bt_team:` 标签，仍按物品规则计算伤害、范围、队友闪光倍率及自伤。受管投掷始终扣除物品，不炸方块，不点燃地形，不附加原版持续着火，火区内仍有周期伤害。

| 权限位 | 数值 | 含义 |
| --- | --- | --- |
| `BT_CAN_THROW` | 1 | 玩家可从指定槽位投掷 |
| `BT_TARGETABLE` | 2 | 可被伤害、击退和闪光命中。出生保护期间移除此位 |
| `BT_FRIENDLY_FIRE` | 4 | 允许影响同队可命中的成员 |

`ready` 表示会话已握手且全局投掷开关开启。它不代表当前槽位有权限。`busy` 包括准备、持有和出手后 520 毫秒的收势，技能冷却单独计算。`consumed` 是本次绑定内累计消耗件数，温雷成功时或未温雷出手时计一次。所有函数只在返回 `BT_OK` 时读取输出。
