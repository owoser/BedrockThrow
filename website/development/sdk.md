# 客户端 C SDK

`BedrockThrow` 通过一个版本化 C 函数表向附属 DLL 提供有限的客户端集成能力。头文件位于 `sdk/include/bedrock_throw_client_api.h`，示例位于 `sdk/examples/menu.c`。消费者不需要链接核心导入库，也不传递引擎对象。

## 发现与校验

```c
typedef const BtClientApi* (BT_CALL* GetBedrockThrowClientApiFn)(void);
```

1. 在已加载的 `BedrockThrow.dll` 中查找 `GetBedrockThrowClientApi`。
2. 调用函数表获取指针。
3. 先检查 `api->api_version == 1`，再检查 `api->struct_size >= sizeof(BtClientApi)`。
4. 所有调用都在客户端游戏线程；UTF-8 字符串在注册时由核心复制，显示路径输出由调用方提供缓冲区。
5. 释放/卸载前按逆序注销自己注册的菜单与展示。

## v1 函数表

| 函数 | 作用 | 返回值 / 缓冲 |
| --- | --- | --- |
| `register_presentation(item_id, icon_key)` | 注册或覆盖一个物品的图标展示 | `BT_OK`、`BT_INVALID`、`BT_DUPLICATE`、`BT_CAPACITY` |
| `unregister_presentation(item_id)` | 注销展示覆盖 | `BT_OK`、`BT_NOT_FOUND`、`BT_INVALID` |
| `resolve_item_icon(item_id, path, capacity)` | 解析图标资源路径，输出不含扩展名 | 缓冲区足够返回 `BT_OK`，否则 `BT_CAPACITY` |
| `register_menu_entry(item_id, display_name)` | 在 Alt+B 面板增加 SDK 附属菜单项 | 上限、重复与文本合法性受核心校验 |
| `unregister_menu_entry(item_id)` | 移除 SDK 菜单项并清理缓存 | `BT_OK` 或 `BT_NOT_FOUND` |
| `refresh_item_icons()` | 资源包重建后刷新图标缓存 | 无返回 |

### 返回码

| 值 | 名称 | 含义 |
| --- | --- | --- |
| 0 | `BT_OK` | 成功 |
| 1 | `BT_INVALID` | 空指针、格式非法、长度超限或文本含控制字符 |
| 2 | `BT_DUPLICATE` | ID 已被占用或同一 SDK 重复注册 |
| 3 | `BT_NOT_FOUND` | 未找到注册项 |
| 4 | `BT_CAPACITY` | 注册数量或输出缓冲区不足 |
| 5 | `BT_UNAVAILABLE` | 当前没有可用的客户端/玩家上下文 |

## 生命周期示例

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

## 与注册表菜单的关系

- `Catalog.items` 生成数据驱动的投掷物页，支持规则编辑和 `itemId` 保存。
- SDK 菜单项作为“SDK 附属”分组保留，显示图标、显示名和稳定 ID，不伪造可写规则字段。
- 自定义物品若通过 Throw Pack 注册且资源正确，面板直接解析其 item/icon；SDK 的 `icon_key` 覆盖仅用于附属展示，不会修改服务端规则。
- 图标路径必须位于允许的 `textures/` 根下，拒绝目录穿越、非法字符与超长字符串。资源重载触发缓存失效；必要时消费者可调用刷新函数。

## ABI 维护规则

- 新能力追加字段并提升 `api_version` / `struct_size`；不要改变既有函数指针顺序或语义。
- 核心不把调用方字符串指针留到调用返回之后。
- 调用方回调/注销期间不得重入核心写锁；核心采用延后执行或明确忙状态。
- 让 `resolve_item_icon` 输出使用“无扩展名资源路径”约定；不要要求消费者理解内部纹理对象。