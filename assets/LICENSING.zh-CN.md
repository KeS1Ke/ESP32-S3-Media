# 许可

本仓库**自己的源码**采用 MIT 许可证，见 [`../LICENSE`](../LICENSE)。

另有三类内容**不在**这份 MIT 授权范围内，单独列在这里：

- `components/media/third_party/` 下**随仓库携带的第三方源码**——各自保留自己的宽松许可
  （全部是公有领域或 MIT 类，因此与 MIT 兼容）；
- 随固件与 SD 卡一起分发的**点阵字库**；
- **图像素材**——一张 CC BY 3.0 插画（图库占位）带署名要求、一张用户提供并授权纳入本仓库的主菜单壁纸（非 CC），另有两套是我们自己生成的、无需署名。

英文版：[`LICENSING.md`](LICENSING.md)。

## 随仓库携带的第三方源码

除注明处外均未修改。以下全部宽松且与本项目的 MIT 许可兼容；版权声明保留在各文件自身内部。

| 文件 | 许可 | 备注 |
| --- | --- | --- |
| `components/media/third_party/dr_flac.h` | 公有领域**或** MIT-0（由作者择一） | FLAC 解码器，mackron/dr_libs |
| `components/media/third_party/minimp3.h` | CC0 / 公有领域奉献 | MP3 解码器，lieff/minimp3 |
| `components/media/third_party/pngle/{pngle.c,pngle.h}` | MIT | kikuchan/pngle |
| `components/media/third_party/pngle/miniz.{c,h}` | 公有领域（Unlicense） | miniz 1.15，richgel999/miniz |
| `components/media/third_party/tjpgd/*` | ChaN 的 TJpgDec 条款：无使用限制，但**再分发源码时必须保留版权声明** | JPEG 解码器，ChaN |
| `components/media/third_party/font/font8x8_basic.h` | 公有领域 | IBM VGA 8×8 字模 |

`pngle` 自带一份 `miniz`。本工程重命名了 `tinfl`/`mz_*` 符号，使 pngle 绑定到此处随源码编译的那一份、
而不是第二份副本。这个重命名是唯一的本地修改。

## 点阵字库

| 文件 | 许可 | 备注 |
| --- | --- | --- |
| `components/media/third_party/font/title_font8x16.h` | 项目 MIT 许可 | Audio 曲名使用的原始 8×16 细体拉丁字模，未从外部字体提取。 |
| `components/media/third_party/font/jp16.bin` | 公有领域 | 东云 Gothic 16（東雲ゴシック）日文 16×16 点阵，随固件嵌入的那一份。272420 字节，与下面卡上那份**逐字节相同**。 |
| `sdcard/SYSTEM/FONT/JP16.BIN` | 公有领域 | 同一字体，拷到卡上的那一份：272420 字节，与上面嵌入的那份**逐字节相同**。字体本身与取字顺序见 `docs/媒体.md`。 |
| `sdcard/SYSTEM/FONT/UNIGBK.BIN` | 由 FatFS `cc936.c` 导出（ChaN，宽松） | 从 FatFS 的 `uni2oem` / `oem2uni` 两张表导出：Unicode ↔ GBK，174336 字节。 |
| `GBK16.FON` | **本仓库不附带** | 中文取字需要卡上有它；固件不带、也不写。 |


## 主菜单壁纸（用户提供，已授权纳入本仓库）

- 作品：`source/menu-bg.png` — 用户提供的插画（机甲立于黑洞 / 吸积盘前）。
- 来源：由设备所有者 / 指挥官提供，并**授权纳入本仓库随固件一并再分发**。**不是** Creative Commons 作品；不要为它声称 CC 许可。
- 修改：去噪 / 锐化 / 轻度 CLAHE 后 cover-crop 并转为 RGB565。横屏为 `menu-bg-320x240.rgb565`，竖屏为
  `menu-bg-240x320.rgb565`。两张嵌入图各 153600 字节。仅由 `ui_menu.c` 绑定为主菜单全屏背景。
- 旧的 `school-*.rgb565` 校园图仍仅作为**图库占位图**嵌入，继续按下方 CC BY 3.0 处理。

## 校园插画背景

- 作品：`source/school.png`，作者 Homunculus，标题 “Anime School Background”
- 来源：https://opengameart.org/content/anime-school-background
- 许可：Creative Commons Attribution 3.0 Unported（CC BY 3.0），https://creativecommons.org/licenses/by/3.0/
- 修改：缩放并转换为 RGB565。横屏为 `school-320x240.rgb565`，竖屏为 `school-240x320.rgb565`。
  两张嵌入图各 153600 字节。

以上署名与许可适用于**保留的源文件 PNG 以及两张转换后的 RGB565 图**（仍作为图库占位图嵌入；主菜单改用 `menu-bg-*`）。固件文档：`docs/构建与素材.md`。

## 菜单图标

七张菜单瓦片由 `icons/make_icons.py` 合成：一层竖向渐变、一个 iOS 风格超椭圆遮罩（圆角为瓦片边长的
22.37%，按 4 倍绘制后降采样）、一个白色字形，以及一层烘进去的投影。除 video 与 modules 字形外，
字形取自 Google 图标集里的圆角 Material Symbols：

- 作品：Material Symbols 的 `home`、`image`、`music_note`、`settings`
- 来源：https://github.com/google/material-design-icons（`png/.../materialiconsround/48dp/2x`）
- 许可：Apache License 2.0，https://github.com/google/material-design-icons/blob/master/LICENSE
- 修改：按 alpha 包围盒裁剪、重新着色为白色，再缩放放进 56 px 的瓦片里。
  产出为 `icons/icon-*.rgb565a8`（66×66，每个 13068 字节：66×66×2 字节颜色 + 66×66 字节 alpha）。
- 例外：`icons/source/video.png`（2026-10-18 加入的圆角胶片框 + 镂空播放三角）与
  `icons/source/modules.png`（随 Modules 页加入的白色三滑杆“tune”字形）是为本仓库绘制的。
  两者都不取自 Material Symbols，不含第三方素材，因此没有署名要求。

每张瓦片的渐变配色是 `icons/make_icons.py` 里的 `TILES` 表。七份位图（settings、gallery、video、
audio、camera、plans、modules）由 `components/ui/CMakeLists.txt` 用 IDF 的 `EMBED_FILES` 嵌入，并在
`ui_menu.c` 里绑定；`icon-home.rgb565a8` 保留在仓库里但未嵌入。在此之前菜单用的是 LVGL 内置的
符号字体。固件文档：`docs/构建与素材.md`。

## Audio 页：不含位图素材

v4 的 Audio 页不画任何插画：一条进度条、16 px 的位图滚动曲名行、音量滑杆。之前的 CD 播放器版有
一张 132×132 唱片与四枚 24×24 传输字形，由 `vinyl/make_vinyl.py` 程序化生成、不含任何第三方素材，
因此本来也没有署名要求。v4 页上线后这批位图再无读者，已于 2026-10-11 随脚本一起从仓库删除
（见 `docs/adr/0001-v4-ui-supersedes-cd-player.md`）；本文件不再为它们声明许可，因为固件也不再分发
它们。固件文档：`docs/构建与素材.md`。
