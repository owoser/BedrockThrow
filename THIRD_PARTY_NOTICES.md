# 来源与许可

- 本仓双端实现、共享逻辑、项目脚本与测试由 BedrockThrow contributors 以 [GPL-3.0-only](LICENSE) 发布。[SDK 许可](sdk/LICENSE) 仅覆盖独立编写的 SDK 头文件和示例，接口提案尚未冻结。
- 文档、自有资源包、行为包、模型工程和美术素材采用 [CC BY 4.0](LICENSES/CC-BY-4.0.txt)。署名使用 BedrockThrow contributors，标明仓库 `owoser/BedrockThrow` 及所作修改。
- 四张参考图和四张物品图标由项目维护者提供并确认公开。公开副本保留原始像素，清除了附带的元数据，按定义短名归档。原文件映射见 [美术规范](docs/MODELING.md)。四件道具的模型、动画与贴图按参考图制作，物品栏图标从提供的图标裁切缩放。打火机为项目原创附件。粒子纹理和耳鸣由项目脚本生成，点火系列使用下列录音剪辑与合成。
- 构建依赖 LeviLamina 26.60.14 与 levibuildscript 0.6.2，按各自上游许可使用。Minecraft 客户端、BDS、加载器运行库、BeDD、Blockbench、辅助 Skill 以及其他模组未随仓库分发。项目不附带 TaCZ 代码、枪包或任何私有宿主资源。
- 许可正文取自 SPDX License List 的对应标识。第三方商标及第三方内容归各自权利人所有。本项目为独立社区项目。

## 声音素材

以下录音和原始素材采用 [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/)。`assets/audio/` 保留重建所用的 Freesound 高质量 MP3 预览与 Kenney OGG 文件。原录音仍按 CC0 提供。项目制作的剪辑、合成与混音中可受保护的新增部分按 CC BY 4.0 提供。

| 文件 | 作者与源页面 | 使用位置 |
| --- | --- | --- |
| 876008.mp3 | [loganzsound · Grenade with Pin Handling](https://freesound.org/people/loganzsound/sounds/876008/) | 插销、回插、握片、拉环、取出与收回 |
| 765086.mp3 | [getwecked · zippo lighter](https://freesound.org/people/getwecked/sounds/765086/) · CC0 | 开盖、滚轮、火星和合盖 |
| 259553.mp3 | [nicktermer · small metal object fall](https://freesound.org/people/nicktermer/sounds/259553/) | 金属碰撞、握片落地 |
| 67470.mp3 | [qubodup · m67_fragmentation_grenade_explosion_2.flac](https://freesound.org/people/qubodup/sounds/67470/) | M67 近爆与远爆、M84 爆响 |
| 667273.mp3 | [alegemaate · Bottle Slosh 2](https://freesound.org/people/alegemaate/sounds/667273/) | 晃动、泼洒及落水 |
| 212698.mp3 | [dasebr · Breaking a glass bottle](https://freesound.org/people/dasebr/sounds/212698/) | 瓶身破碎 |
| 181563.mp3 | [kingsrow · Fire Crackling 01.wav](https://freesound.org/people/kingsrow/sounds/181563/) | 短促点火声、瓶口轻响、铺开与地面火区 |
| 406646.mp3、406647.mp3 | tlcolbe · Blowing out a candle [第二次](https://freesound.org/people/tlcolbe/sounds/406646/) / [第三次](https://freesound.org/people/tlcolbe/sounds/406647/) | 收回燃烧瓶时吹灭的两个短音 |
| 382667.mp3 | [bbrocer · Blowing Out Lighter](https://freesound.org/people/bbrocer/sounds/382667/) | 吹灭的较长变体 |
| 211096.mp3 | [unfa · Pressure Hiss](https://freesound.org/people/unfa/sounds/211096/) | 放烟、地面火区熄灭 |
| cloth1–3、beltHandle1–2、bookPlace1–3、dropLeather | [Kenney Vleugels · RPG Audio](https://kenney.nl/assets/rpg-audio) · [原始包](https://opengameart.org/content/50-rpg-sound-effects) | 衣袖、取出、收回、碰撞和滚动 |

在仓库根目录用 Python、NumPy、Pillow 与 imageio-ffmpeg 运行以下命令。生成器使用固定随机种子，做裁切、变速、滤波、淡入淡出与叠音。挥臂和掠过加入合成气流，吹灭只用三次真人吹气录音，剪辑后削弱低频风噪并淡出，打火机使用 765086 的三段实录与 181563 的短促火声，耳鸣使用合成音。只有资源包中的 OGG 与事件定义进入双端安装包。

```powershell
python -B scripts/build_effects.py
python -B tests/check_audio.py
python -B scripts/foley.py
```

`build/listen/` 生成五组分类 WAV、打火机与吹灭各三组试听、单声道素材合集与动作试听。动作试听依次为回插、M67 蓄力投掷、放烟、闪光、吹灭与燃烧瓶破碎，部分等待时间做了压缩，游戏内另有个人音量和距离衰减。

## 烟雾逐观察者包过滤参考

`src-runtime/visibility/` 的逐观察者出站包过滤、隐藏/恢复配对与生命周期边界参考了 [Ieckseyr/HologramLib](https://github.com/Ieckseyr/HologramLib) 的 `platform/levilamina/src/view/` 与 `platform/levilamina/src/visibility/`，对应提交 `01bc85951d72c07d97bf418dcc26c34be085ed27`。仅参考并内联其 MIT 许可部分的思路；未引入上游 LGPL-3.0 `FloatingTextManager` 代码、外部库或构建前置。完整 MIT 许可与版权声明见 [LICENSES/HologramLib-MIT.txt](LICENSES/HologramLib-MIT.txt)。
