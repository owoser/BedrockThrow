# C SDK 开发指南

`BedrockThrow.dll` 提供两套彼此独立的版本化 C 函数表。客户端菜单表用于附属界面，服务端对局表用于多对局范围、成员绑定、统计与范围查询。消费者不需要链接核心导入库，也不传递引擎对象。

## 客户端菜单 SDK

`BedrockThrow` 通过 `GetBedrockThrowClientApi` 向客户端附属 DLL 提供有限的菜单集成能力。头文件位于 `sdk/include/bedrock_throw_client_api.h`，示例位于 `sdk/examples/menu.c`。

### 发现与校验

```c
typedef const BtClientApi* (BT_CALL* GetBedrockThrowClientApiFn)(void);
```

1. 在已加载的 `BedrockThrow.dll` 中查找 `GetBedrockThrowClientApi`。
2. 调用函数表获取指针。
3. 先检查 `api->api_version == 1`，再检查 `api->struct_size >= sizeof(BtClientApi)`。
4. 所有调用都在客户端游戏线程；UTF-8 字符串在注册时由核心复制，显示路径输出由调用方提供缓冲区。
5. 释放/卸载前按逆序注销自己注册的菜单与展示。

### v1 函数表

| 函数 | 作用 | 返回值 / 缓冲 |
| --- | --- | --- |
| `register_presentation(item_id, icon_key)` | 注册或覆盖一个物品的图标展示 | `BT_OK`、`BT_INVALID`、`BT_DUPLICATE`、`BT_CAPACITY` |
| `unregister_presentation(item_id)` | 注销展示覆盖 | `BT_OK`、`BT_NOT_FOUND`、`BT_INVALID` |
| `resolve_item_icon(item_id, path, capacity)` | 解析图标资源路径，输出不含扩展名 | 缓冲区足够返回 `BT_OK`，否则 `BT_CAPACITY` |
| `register_menu_entry(item_id, display_name)` | 在 Alt+B 面板增加 SDK 附属菜单项 | 上限、重复与文本合法性受核心校验 |
| `unregister_menu_entry(item_id)` | 移除 SDK 菜单项并清理缓存 | `BT_OK` 或 `BT_NOT_FOUND` |
| `refresh_item_icons()` | 资源包重建后刷新图标缓存 | 无返回 |

#### 返回码

| 值 | 名称 | 含义 |
| --- | --- | --- |
| 0 | `BT_OK` | 成功 |
| 1 | `BT_INVALID` | 空指针、格式非法、长度超限或文本含控制字符 |
| 2 | `BT_DUPLICATE` | ID 已被占用或同一 SDK 重复注册 |
| 3 | `BT_NOT_FOUND` | 未找到注册项 |
| 4 | `BT_CAPACITY` | 注册数量或输出缓冲区不足 |
| 5 | `BT_UNAVAILABLE` | 当前没有可用的客户端/玩家上下文 |

### 生命周期示例

```c
static const char item_id[] = "minecraft:snowball";
static const BtClientApi* api;

int extension_load(void) {
    api = query_verified_api();
    if (!api) return 0;
    if (api->register_presentation(item_id, NULL) != BT_OK) return 0;
    if (api->register_menu_entry(item_id, "Snowball") != BT_OK) {
        api->unregister_presentation(item_id);
        return 0;
    }
    return 1;
}

void extension_unload(void) {
    if (!api) return;
    api->unregister_menu_entry(item_id);
    api->unregister_presentation(item_id);
}
```

### 与注册表菜单的关系

- `Catalog.items` 生成数据驱动的投掷物页，支持规则编辑和 `itemId` 保存。
- SDK 菜单项作为“SDK 附属”分组保留，显示图标、显示名和稳定 ID，不伪造可写规则字段。
- 自定义物品若通过 Throw Pack 注册且资源正确，面板直接解析其 item/icon；SDK 的 `icon_key` 覆盖仅用于附属展示，不会修改服务端规则。
- 图标路径必须位于允许的 `textures/` 根下，拒绝目录穿越、非法字符与超长字符串。资源重载触发缓存失效；必要时消费者可调用刷新函数。

### ABI 维护规则

- 新能力追加字段并提升 `api_version` / `struct_size`；不要改变既有函数指针顺序或语义。
- 核心不把调用方字符串指针留到调用返回之后。
- 调用方回调/注销期间不得重入核心写锁；核心采用延后执行或明确忙状态。
- 让 `resolve_item_icon` 输出使用“无扩展名资源路径”约定；不要要求消费者理解内部纹理对象。

## 服务端对局 scope SDK

服务端对局表通过 `GetBedrockThrowScopeApi` 导出，头文件位于 `sdk/include/bedrock_throw_scope_api.h`，C11 示例位于 `sdk/examples/scope.c`。它与原有只读查询表 `GetBedrockThrowServerApi` 相互独立，不改变只读表的四个函数。

### 发现与版本校验

```c
typedef const BtScopeApi*(BT_CALL* GetBedrockThrowScopeApiFn)(void);
```

1. 在已加载的 `BedrockThrow.dll` 中查找 `GetBedrockThrowScopeApi`。
2. 调用函数表并检查 `api->api_version == BT_SCOPE_API_VERSION`。
3. 检查 `api->struct_size >= sizeof(BtScopeApi)`，再访问函数。新能力只追加在表尾，旧函数指针顺序保持不变。
4. 所有调用都在权威服务端游戏线程执行，调用方传入真实 `ActorUniqueID.rawID`。负数 raw ID 合法，`0` 和 `-1` 拒绝。

### 对局生命周期

- `scope_id = 0` 是默认世界，不需要创建或销毁。
- `create_scope` 创建非零代际。非零 scope 编号在进程生命周期内唯一，销毁或清场后不会复用旧编号。
- `bind_player` 与 `bind_mob` 将实体绑定到存活 scope。重复绑定返回 `BT_DUPLICATE`，必须先 `unbind` 或销毁所属 scope。
- `spectate` 只登记接收者，不允许观战者发送投掷输入或参与伤害结算。
- `destroy_scope` 清除该 scope 的全部成员并使旧编号失效。持有旧 scope 的烟雾不再跟人，重新使用旧编号的查询返回 `BT_NOT_FOUND`。
- 服务器停服、世界替换和玩家断开/重连会清理绑定。切换维度仍使用同一个 `Level`，不会误清游戏内已绑玩家。
- `query_hidden` 与 `query_outline` 分别调用独立的实体隐藏和轮廓隐藏判定。跨 scope 查询固定返回目标隐藏且轮廓不可见，也不会触发目标存在性查询。

### 统计与范围查询

`stats` 返回全局 scope 数、玩家数、生物数、观战数和活跃烟雾总数。`query_scope_stats` 返回指定 scope 的明细。活跃烟雾按当前有效的烟雾团数量统计，`scope_id = 0` 可查询默认世界。

`query_smoke_line` 只读取请求 scope 的烟雾。`min_thickness = 0` 使用默认 1 格等效厚度。`query_hidden` 与 `query_outline` 的结果同时给出 `hidden` 和 `outline_visible`，但轮廓可见性来自独立开关，不再从实体隐藏状态反推。

### 完整 C 示例

```c
#include "bedrock_throw_scope_api.h"
#ifdef _WIN32
#include <windows.h>
#endif

static const BtScopeApi* load_scope_api(void) {
#ifdef _WIN32
    HMODULE module = GetModuleHandleW(L"BedrockThrow.dll");
    if (!module) return NULL;
    GetBedrockThrowScopeApiFn load =
        (GetBedrockThrowScopeApiFn)GetProcAddress(module, "GetBedrockThrowScopeApi");
    const BtScopeApi* api = load ? load() : NULL;
    return api && api->api_version == BT_SCOPE_API_VERSION && api->struct_size >= sizeof(*api) ? api : NULL;
#else
    return NULL;
#endif
}

int create_match(const BtScopeApi* api, int64_t player_id, int64_t mob_id, int64_t spectator_id,
                 uint64_t* out_scope) {
    if (!api || !out_scope) return 0;
    BtScopeRequest request = {sizeof(request), BT_SCOPE_API_VERSION};
    BtScopeCreateResult created = {sizeof(created), BT_SCOPE_API_VERSION, 0};
    if (api->create_scope(&request, &created) != BT_OK) return 0;
    BtScopeIdRequest cleanup = {sizeof(cleanup), BT_SCOPE_API_VERSION, created.scope_id};

    BtScopeActorRequest member = {sizeof(member), BT_SCOPE_API_VERSION, created.scope_id, player_id};
    if (api->bind_player(&member) != BT_OK) goto cleanup;
    member.actor_id = mob_id;
    if (api->bind_mob(&member) != BT_OK) goto cleanup;
    member.actor_id = spectator_id;
    if (api->spectate(&member) != BT_OK) goto cleanup;

    BtScopeIdRequest query = {sizeof(query), BT_SCOPE_API_VERSION, created.scope_id};
    BtScopeCountResult counts = {sizeof(counts), BT_SCOPE_API_VERSION, 0, 0, 0, 0, 0};
    if (api->query_scope_stats(&query, &counts) != BT_OK) goto cleanup;
    if (counts.players != 1 || counts.mobs != 1 || counts.spectators != 1) goto cleanup;

    *out_scope = created.scope_id;
    return 1;

cleanup:
    api->destroy_scope(&cleanup);
    return 0;
}

void destroy_match(const BtScopeApi* api, uint64_t scope_id) {
    if (!api || !scope_id) return;
    BtScopeIdRequest request = {sizeof(request), BT_SCOPE_API_VERSION, scope_id};
    api->destroy_scope(&request);
}
```

上面的创建函数在任何失败分支都会销毁已创建 scope。生产宿主仍应在停服和世界替换时调用 `destroy_match`，并清除自己持有的旧 scope 编号。更多字段和函数签名见 [SDK 函数表参考](/reference/api#服务端对局-scope-api)。
