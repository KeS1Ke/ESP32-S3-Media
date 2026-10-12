# 许可

本仓库**自己的源码**采用 MIT 许可证，见 [`../LICENSE`](../LICENSE)。

另有四类内容**不在**这份 MIT 授权范围内，单独列在这里：

- `components/media/third_party/` 下**随仓库携带的第三方源码**——各自保留自己的宽松许可
  （全部是公有领域或 MIT 类，因此与 MIT 兼容）；
- Camera UVC 路径**计划拉取的 ESP 组件注册表依赖**（当前未进树；启用时由 `idf_component.yml` 拉取）——见下节；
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


## 计划中的 Camera 组件（ESP 组件注册表）

已于 **2026-10-12** 对照 [ESP Component Registry](https://components.espressif.com/) 核对。
这些组件**未以源码形式 vendoring 进本仓库**；版本钉在 `components/camera/idf_component.yml`
（`usb_host_uvc ^2.6.0`、`esp_new_jpeg ^1.0.2`），camera 组件进入构建图时由 IDF 组件管理器拉取。
设计稿里原先写的「Apache-2.0，需核对」不能当作两个包的最终结论——二者许可不同。

| 组件 | 注册表许可 | 与本项目 MIT 的兼容性 |
| --- | --- | --- |
| [`espressif/usb_host_uvc`](https://components.espressif.com/components/espressif/usb_host_uvc)（如 v2.6.0） | **Apache-2.0** | 在保留版权与 NOTICE 义务的前提下兼容。 |
| [`espressif/esp_new_jpeg`](https://components.espressif.com/components/espressif/esp_new_jpeg)（如 v1.0.2） | **ESPRESSIF MIT License**（产品限定）——**不是** Apache-2.0，也**不是**无限制的通用 MIT | 仅在用于 **Espressif Systems 产品**时免费；所有副本或实质性部分须保留版权与许可声明。对本 BOX-3 固件（ESP32-S3）可用。**不要**把它写成无限制的 Apache-2.0 或通用 MIT。 |

树内 JPEG 解码回退仍是 `components/media/third_party/tjpgd/` 下 ChaN 的 TJpgDec（见上表）；该路径不拉取 `esp_new_jpeg`。

固件文档：[`docs/摄像头.md`](../docs/摄像头.md)、[`docs/板级.md`](../docs/板级.md#摄像头与-dock)。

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

四张菜单瓦片由 `icons/make_icons.py` 合成：一层竖向渐变、一个 iOS 风格超椭圆遮罩（圆角为瓦片边长的
22.37%，按 4 倍绘制后降采样）、一个白色字形，以及一层烘进去的投影。字形取自 Google 图标集里的
圆角 Material Symbols：

- 作品：Material Symbols 的 `home`、`image`、`music_note`、`settings`
- 来源：https://github.com/google/material-design-icons（`png/.../materialiconsround/48dp/2x`）
- 许可：Apache License 2.0，https://github.com/google/material-design-icons/blob/master/LICENSE
- 修改：按 alpha 包围盒裁剪、重新着色为白色，再缩放放进 56 px 的瓦片里。
  产出为 `icons/icon-*.rgb565a8`（66×66，每个 13068 字节：66×66×2 字节颜色 + 66×66 字节 alpha）。

每张瓦片的渐变配色是 `icons/make_icons.py` 里的 `TILES` 表。四份位图由
`components/ui/CMakeLists.txt` 用 IDF 的 `EMBED_FILES` 嵌入，并在 `ui_menu.c` 里绑定；
在此之前菜单用的是 LVGL 内置的符号字体。固件文档：`docs/构建与素材.md`。

## Audio 页：唱片与传输图标

**不含任何第三方素材。** `vinyl/make_vinyl.py` 自己画出 132×132 的唱片与四枚 24×24 的传输字形
（同心沟槽、一条柔和的高光带、渐变中心 label、轴孔；字形是解析式圆角形状在超采样网格上光栅化）。
产出为 `vinyl/disc-132.rgb565a8` 与 `vinyl/disc-132-cyan.rgb565a8`（各 52272 字节，只有烘进位图的
中心 label 颜色不同，好让页面跟随 Settings 的强调色开关），以及
`vinyl/transport-{prev,play,pause,next}.rgb565a8`（各 1728 字节）。既然没有从外部作品复制任何东西，
就不需要署名，也没有许可文件适用；脚本本身即是该素材的权威来源。

同一批生成器在宿主构建里镜像为 `simulator/gen_assets.py`。固件文档：`docs/构建与素材.md`。
