# C SDK 设计与宿主约定

[项目首页](../README.md) · [网络协议](PROTOCOL.md) · [仓库与许可](REPOSITORY.md)

## 0.2.5 可用的客户端菜单接口

从 `BedrockThrow.dll` 取出 `GetBedrockThrowClientApi` 并调用，检查 `api_version == 1` 和 `struct_size` 后再使用函数表。参考 [C 头文件](../sdk/include/bedrock_throw_client_api.h) 与[雪球条目示例](../sdk/examples/menu.c)。示例展示挂接函数，编写 LeviLamina 附属时还需提供模组入口、清单和统一内存分配支持，声明对 BedrockThrow 的依赖，在启用时注册、停用前注销。所有调用都在客户端游戏线程执行。

| 函数 | 行为 |
| --- | --- |
| `resolve_item_icon(id, path, capacity)` | 进入世界后可查询已有物品，无需预注册。成功时输出无扩展名的资源路径。建议给出 256 字节缓冲区，容量含结尾的零字节。 |
| `register_presentation(id, key)` | 可选。传空指针或空串时读取物品默认图标。也可传当前资源包的图集键或 `textures/` 下的路径。 |
| `register_menu_entry(id, name)` | 在四件内置道具下方插入条目，展示名称、图标和物品 ID。条目多时将鼠标放到左栏滚动。 |
| `unregister_menu_entry(id)`、`unregister_presentation(id)` | 前者单独移除条目。后者注销已注册的表现，同时清理其菜单条目和图标缓存。 |
| `refresh_item_icons()` | 使解析缓存失效。资源栈重建、退出世界也会自动失效。 |

图标来自默认物品堆的图标键和变体帧，按当前资源栈查找 `textures/item_texture.json`。缺少图标时面板显示问号。解析到路径不保证对应纹理已成功加载。接口复制 UTF-8 输入，使用带命名空间的物品 ID，ID 和键各最多 127 字节，显示名最多 96 字节。表现和菜单分别最多 128 条。重复 ID 或尝试覆盖内置项返回 `BT_DUPLICATE`，其余错误码见头文件。附属负责管理自身的资源、投掷逻辑和参数，这套接口只处理图标和菜单展示。

## 后续设计草案

下文描述目标能力。除上列接口外，服务端注册表、规则托管、输入、HUD 和效果订阅尚未交付。

## 1. 文件与发现

| 计划文件 | 内容 |
| --- | --- |
| `sdk/include/bedrock_throw_common.h` | 平台宏、调用约定、定宽类型、向量、范围、结果码、状态 |
| `sdk/include/bedrock_throw_server_api.h` | 注册表、行为、宿主规则、范围与实例控制、持续效果 |
| `sdk/include/bedrock_throw_client_api.h` | 本地状态、输入、HUD、表现注册、效果订阅 |
| `sdk/examples/` | 独立宿主、测试附属、客户端订阅三个最小消费者 |

模组对外只导出本端查询入口。约定保留初稿的无参入口，返回只读函数表。以下 C11 片段用于展示前缀能力校验，真实头文件需另行实现。示例只检查调用者实际使用的字段。

```c
#include <stddef.h>
#include <stdint.h>
#if defined(_WIN32)
#define BT_CALL __cdecl
#else
#define BT_CALL
#endif
#ifdef __cplusplus
extern "C" {
#endif
typedef struct BtServerApi {
    uint32_t struct_size;
    uint32_t api_version;
    int32_t (BT_CALL *has_throwable)(const char *def_id, uint8_t *out_found);
} BtServerApi;
typedef const BtServerApi *(BT_CALL *GetBedrockThrowServerApiFn)(void);
const BtServerApi *BT_CALL GetBedrockThrowServerApi(void);
static inline int bt_can_query(const BtServerApi *api) {
    return api && api->struct_size >=
        offsetof(BtServerApi, has_throwable) + sizeof(api->has_throwable)
        && api->api_version == 1u && api->has_throwable != NULL;
}
#ifdef __cplusplus
}
#endif
```

客户端入口为 `GetBedrockThrowClientApi`。宿主在启用时获取已加载模块和对应导出，先校验公共前缀，再检查所需字段和函数指针。缺模块、缺符号、字段不足、版本不兼容时返回能力不可用，宿主仍可启动。禁止把函数指针保存到提供者卸载之后。

## 2. ABI 约束

- 导出与回调采用 C 链接和 `BT_CALL`。固定宽度整数，标志用 `uint8_t`，状态和错误码用 `int32_t`，向量使用三个 32 位浮点数。跨 DLL 不传 STL、C++ 对象、异常、位域或实现相关宽度的枚举。
- 函数表、可扩展的输入输出结构、宿主适配器和行为表以 `struct_size` 与 `api_version` 开头。简单值类型布局单独固定。兼容扩展只追加字段，新版只写调用者声明的空间。接口重排、改签名或改变语义须升 ABI 版本。
- 输入字符串为调用期间有效的 UTF-8，注册时复制。定义 ID 建议最多 63 个 ASCII 字节，不含结尾零。输出字符串由调用方提供缓冲区和容量。内存由分配方释放。
- 函数返回状态，数据通过输出参数返回。旧稿混用的“未找到”和“调用失败”分开表示。至少覆盖成功、无效参数、版本不匹配、重复注册、未找到、容量不足、规则拒绝、已提交、忙碌、线程错误及能力缺失。
- 游戏状态变更只在本端游戏线程执行。回调期间的注销、清场和二次生成进入延后队列。不得持锁调用第三方。异常不得跨过 C 边界。
- `sdk/` 的消费者不需要链接核心导入库。可选 TaCZ 桥接使用上游 SDK 的方式另见 [架构](ARCHITECTURE.md)。

## 3. 服务端职责

| 接口组 | 拟提供的能力 | 不变量 |
| --- | --- | --- |
| 宿主绑定 | `set_host_adapter`、`set_survival_defaults_enabled` | 一个有效宿主拥有规则写权限，其他订阅者只读。替换需先解除旧绑定 |
| 注册表 | `register_throwable`、`unregister_throwable`、`has_throwable` | 内置与附属同路径，拒绝重复 ID 或无效定义，注册表变化通知客户端 |
| 玩家动作 | `is_throw_action_active`、`cancel_active_throw`、`get_throw_action` | 已温雷的普通取消返回已提交，不能熄灭引信 |
| 实例 | `spawn_throwable`、`get_instance`、`detonate_instance`、`destroy_instance` | 生成返回独立 ID，主动生效与静默销毁分开，终态只执行一次 |
| 清理 | `clear_active_in_scope`、`clear_active_by_owner`、`clear_active_by_team`、`clear_active_in_dimension` | 接受范围与原因，默认静默。对局清理不得影响同维度其他对局 |
| 持续效果 | `register_smoke_volume`、`remove_smoke_volume`、`is_los_blocked_by_smoke`、`emit_custom_effect` | 绑定范围、来源和寿命。效果标签用于路由，不能由客户端直接触发伤害 |

`BtHostRuleAdapter` 在开始与提交前调用 `can_throw`，提交时查询一次 `should_consume`，按目标调用 `modify_effect`。回调输出先检查有限性再限制到允许区间。实际结算后发送 `on_throw`、`on_bounce`、`on_detonate`、`on_blind_applied` 和 `on_damage_applied` 等对应事件。伤害统计使用实际扣减值，助攻按效果 ID 和目标去重。

对局和队伍由宿主分配稳定标识。动作提交时保存所属范围、代次、来源玩家和队伍快照，玩家离线后仍可归属。跨对局对象不参与查询或结算。默认模式无队伍信息时，队伍清理返回能力缺失。

## 4. 附属生命周期

`BtThrowableDef` 包括定义 ID、资源键、起手与出手标记、蓄力阈值与满蓄力时长、速度范围、碰撞参数、引信模式、效果半径和持续时间。是否有插销、是否可温雷、是否撞击触发分别定义。不可温雷的道具拒绝启动手内计时。定时型使用同一截止时刻，避免同时维护两套温雷上限。

`BtThrowableBehavior` 提供 `on_create`、`on_tick`、`on_impact`、`on_detonate`、`on_destroy`。注册级 `user_data` 与实例级 `instance_data` 分开。附属创建和释放自己的实例数据，核心仅保存不透明指针。静默销毁跳过生效回调，但成功创建的实例必须恰好收到一次销毁回调。

卸载顺序为停止新调用 → 注销输入及效果订阅 → 结束所属动作和实例 → 等待在途回调返回 → 释放实例数据 → 移除定义和函数指针 → 允许 DLL 卸载。仍在回调中时返回忙碌或延后完成。宿主主动退出前先静默清场，再调用 `set_host_adapter(NULL)`。提供者卸载需先通知消费者撤销缓存。

## 5. 客户端职责

| 接口 | 行为 |
| --- | --- |
| `get_local_state` | 返回动作号、定义、动作阶段、引信状态、进度、两个显示标志、剩余模拟时间、闪光和耳鸣状态 |
| `set_builtin_hud_enabled` | 让渡蓄力条和倒计时，不关闭受击反馈，也不改变服务端判定 |
| `set_input_enabled`、`cancel_local_throw` | 禁用新输入或撤回可取消的预测，不能删除已提交动作 |
| `trigger_quick_throw` | 走普通请求和库存校验，不接受任意蓄力倍率 |
| `set_flash_effect_scale` | 调整允许范围内的舒适表现，不修改规则时长和统计 |
| `register_presentation`、`unregister_presentation` | 当前支持图标选择，将来可扩展动画与握手回退策略 |
| `register_custom_effect_handler`、`unregister_custom_effect_handler` | 按定义和订阅句柄管理事件，卸载后不再回调 |

首个测试附属建议做无伤害的彩色标记烟团，覆盖注册、生成、效果同步、视线查询和带活跃实例卸载。初版只承诺按定义注册表现和效果处理，通用底层渲染接口留待有实际扩展需求时评估。
