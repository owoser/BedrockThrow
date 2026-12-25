# 许可与来源

BedrockThrow 的代码、SDK、原创美术与文档采用分层许可。再分发或修改前请核对对应文件的头部与仓库 `LICENSES/`、`THIRD_PARTY_NOTICES.md`。

## 许可矩阵

| 对象 | 许可 | 说明 |
| --- | --- | --- |
| 双端与共享 C++ 源码、脚本 | **GPL-3.0-only** | 仓库根 `LICENSE`；修改与分发遵循 GPL 义务 |
| `sdk/include/` 与 SDK 示例 | **MIT** | 独立 C 头文件与最小示例；允许商业和闭源集成，保留版权/许可声明 |
| 原创美术、贴图、模型与文档 | **CC BY 4.0** | 署名、提供许可链接、标注是否修改；见 `LICENSES/CC-BY-4.0.txt` |
| 第三方素材与参考 | 以各自声明为准 | 记录于 `THIRD_PARTY_NOTICES.md`，不要重新许可为项目原创 |

## 公开内容边界

- 仓库公开客户端、资源包和包模板不得包含私有服务器源码、用户密钥、测试激活码、玩家皮肤或本机绝对路径。
- 维护者确认可公开的参考图/图标副本放在 `assets/references` 与 `assets/icons`；原始本地文件和私有工程不进入公开包。
- 公开 Throw Pack 应使用自己的命名空间，不能把未授权素材打包进资源包。
- 文档站中的示例 JSON 与代码用于教学，按 CC BY 4.0；引用外部仓库时保留其原许可与来源。

## 署名建议

再分发资源或文档时保留类似说明：

```text
BedrockThrow — 原创美术与文档采用 CC BY 4.0；C++ 核心采用 GPL-3.0-only；SDK 头文件采用 MIT。
来源：BedrockThrow 项目。
```

若修改了美术或文档，请注明“已修改”，并链接到对应许可文本。商业或闭源使用 SDK 时仍须保留 MIT 版权与许可声明；若同时集成 GPL 核心代码，则整体分发仍受 GPL-3.0-only 约束。

## 第三方与上游致谢

- 双端构建依赖 LeviLamina `26.60.14` 与 levibuildscript `0.6.2`，按各自上游许可使用；Minecraft、Mojang、LeviLamina 等名称归其各自权利人所有，本项目不声称官方关联或背书。
- 逐观察者出站包过滤、隐藏/恢复配对与生命周期实现参考了 [Ieckseyr/HologramLib](https://github.com/Ieckseyr/HologramLib) 的 `platform/levilamina/src/view/` 与 `visibility/` 中 MIT 许可部分（参考提交 `01bc85951d72c07d97bf418dcc26c34be085ed27`）。MIT 版权与许可全文见仓库 `LICENSES/HologramLib-MIT.txt`，不引入其 LGPL `FloatingTextManager` 或上游构建前置。
- 声音素材来源、CC0 作者与 CC BY 4.0 署名见 `THIRD_PARTY_NOTICES.md` 与仓库根来源说明；完整第三方列表以仓库根 `THIRD_PARTY_NOTICES.md` 为准。