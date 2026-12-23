# C SDK 函数表参考

完整教程与生命周期见[客户端 C SDK](/development/sdk)。这里给出接口速查与边界。

## 导出符号

```c
typedef const BtClientApi* (BT_CALL* GetBedrockThrowClientApiFn)(void);
```

模块：`BedrockThrow.dll`。函数表版本：`api_version = 1`。调用前检查 `struct_size >= sizeof(BtClientApi)` 且版本完全匹配；不匹配视为不可用，不尝试猜测布局。

## 函数定义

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

## 参数约定

- `item_id`：`<namespace>:<path>`，最多 127 字节，不允许控制字符与 `..`。
- `icon_key`：可选 `item_texture.json` Key；`NULL` 表示使用物品当前图标。
- `path`：输出资源路径，不含 `.png`/`.tga` 扩展名；调用方负责缓冲和生命周期。
- `display_name`：UTF-8，非空、最多 96 字节，不能包含换行/制表符。
- 所有调用须在客户端游戏线程；核心在注册时复制字符串。

## Catalog 运行时 API（C++ 内部）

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

## 附属菜单与图标优先级

1. 内置/包物品优先走注册表 `id` 与资源中的 `display.icon`。
2. SDK `register_presentation` 提供可选的图集 Key 覆盖；用于外部物品或特殊图标。
3. SDK `register_menu_entry` 生成“SDK 附属”分组项，保留独立标签和展示，不强制映射成可编辑规则页。
4. 注销菜单后移除对应 UI 展示缓存；重新注册可以恢复。