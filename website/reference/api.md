# C SDK 函数表参考

完整教程与生命周期见 [C SDK 开发指南](/development/sdk)。本文同时列出客户端菜单表和服务端对局 scope 表的接口速查与边界。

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

`query_hidden` 把结果字段填入 `hidden` 对应判定。`query_outline` 使用独立的 `bt::visibility::outlineHidden` 开关，`outline_visible = 0` 表示轮廓必须隐藏。跨 scope 查询固定返回 `hidden = 1`、`outline_visible = 0`，并且不读取目标的可见性状态，避免暴露目标是否存在。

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
