# BOX3 菜单固件

[English](README.md) · **中文**

ESP-IDF 5.5.5 与 LVGL 9.2.0 在正点原子 ESP32-S3-BOX3 上跑的一块可旋转菜单。上电进入无文字主菜单，四个图标分别打开 Home、Gallery、Audio、Settings。设计中还有第五个 **Camera** 页（经 BOX-3-DOCK 的 UVC 预览），见 [摄像头](docs/摄像头.md)；HAL 正在落地，完整 UX 尚未验收。屏幕随 SC7A20H 的重力方向在横屏、竖屏及各自的反向之间切换。

| Audio（CD 唱片播放器） | 主菜单 | Gallery |
| --- | --- | --- |
| ![Audio 页](docs/images/audio-landscape.png) | ![主菜单](docs/images/menu-landscape.png) | ![Gallery 页](docs/images/gallery-landscape.png) |

| Home | Settings |
| --- | --- |
| ![Home 页](docs/images/home-landscape.png) | ![Settings 页](docs/images/settings-landscape.png) |

竖屏（240×320，唱片在上、元信息在下）：

| 主菜单 | Audio |
| --- | --- |
| ![竖屏主菜单](docs/images/menu-portrait.png) | ![竖屏 Audio](docs/images/audio-portrait.png) |

> 截图由宿主模拟器（`simulator/`）产出：它编译的是**真实的** `components/ui` 与真实解码器，只把板级、SD 与音频输出换成主机实现，所以画面与实机一致。原图 320×240 与 240×320，这里按 **2 倍最近邻**放大，像素未被插值。

`main/main.c` 只做启动：`board_init()`、`media_start()`、`ui_start()`。

```mermaid
flowchart LR
  app["app_main"] --> board["board：I2C、AW9523、LCD"]
  board --> media["media 任务：SD、解码、喇叭"]
  media --> ui["lvgl 任务：页面、触摸、转屏"]
```

## 文档

一级是本页，说明固件做什么、从哪份文档读、怎样编译烧录。二级按功能分册，每册只讲一件事。**每份分册都有中英两版**——第一个链接是中文原文，第二个是英文译本。

| 级别 | 文档 | 内容 |
| --- | --- | --- |
| 一级 | 本页 · [English](README.md) | 启动链、文档地图、编译烧录 |
| 二级 | [框架](docs/框架.md) · [English](docs/en/framework.md) | 分层、模块归属、接口契约、新增功能块步骤 |
| 二级 | [板级](docs/板级.md) · [English](docs/en/board.md) | I²C、AW9523、引脚、上电顺序 |
| 二级 | [显示与旋转](docs/显示与旋转.md) · [English](docs/en/display-and-rotation.md) | ST7789、触摸映射、重力方向 |
| 二级 | [界面](docs/界面.md) · [English](docs/en/ui.md) | 主菜单与各页布局与操作（含 Camera 交叉链接） |
| 二级 | [摄像头](docs/摄像头.md) · [English](docs/en/camera.md) | Camera 页约定：UVC 预览、按键、DCIM 存盘、图库第二根（HAL 落地中；UX 尚未验收） |
| 二级 | [媒体](docs/媒体.md) · [English](docs/en/media.md) | SD 目录、图片、文本、视频、音乐、字库（含历史缺陷复核） |
| 二级 | [器件](docs/器件.md) · [English](docs/en/components.md) | 各器件手册摘要：型号、总线与地址、寄存器与时序要点、与固件对应、手册缺口 |
| 二级 | [构建与素材](docs/构建与素材.md) · [English](docs/en/build-and-assets.md) | 芯片配置、分区、嵌入图片、许可、验收 |
| 二级 | [烧录与验收](docs/烧录与验收.md) · [English](docs/en/flashing-and-acceptance.md) | 首次烧录 / 擦除重烧 / 失败恢复 / 上电验收清单与记录模板（已实机验证 2026-10-07） |

芯片和板卡手册放在本地工作区的 `instruction/`，属于参考资料，不随本仓库提交；其要点已整理进 [器件](docs/器件.md)。其中 GC0308 摄像头模组资料仅作**对照参考**（并非 BOX-3 本机取景路径，也未进启动链）。计划中的摄像头路径是 **经 BOX-3-DOCK USB-A 的 UVC**，不是 GC0308 / `esp32-camera`——见 [摄像头](docs/摄像头.md) 与 [板级 · 摄像头与 DOCK](docs/板级.md#摄像头与-dock)。麦克风 ES7210 同样未进当前启动链。今日启动链覆盖显示、触摸、加速度、存储卡和喇叭。

## 编译和烧录

开发板的串口是 COM11（有板期间记下的口）。在 ESP-IDF 5.5.5 的 PowerShell 环境里进入本目录：

```powershell
idf.py --no-ccache build
idf.py --no-ccache -p COM11 flash monitor
```

LVGL 版本钉在 `main/idf_component.yml`。两张校园插画已经放在 `assets/`，构建时不用重新下载。第一次构建会安装 LVGL 组件。目标芯片、分区和烧录后要看的日志见 [构建与素材](docs/构建与素材.md)；首次烧录、擦除重烧和失败恢复见 [烧录与验收](docs/烧录与验收.md)。

本仓库标"实机／实测"的数据分两批采集：2026-09-27～09-30 与 2026-10-07，两批都有开发板在手。

## 没有硬件也能跑

[`simulator/`](simulator/README.md) 在主机上编出同一套界面：它编译的是**真实的** `components/ui`
与真实图片/文本/音频解码器，只替换板级、SD 卡与音频输出。它把画面渲染成 320×240 的窗口、用 HTTP 提供，
上面那些截图就是这么来的。

```powershell
cd simulator
python gen_assets.py            # 素材 -> host_assets.c
python seed_sdcard.py           # 造一张虚拟 SD 卡
cmd /c build_sim.bat            # MSVC；首次约 3 分钟，之后十几秒
python web\sim_server.py --port 8731
```

`simulator/README.md` 明确写了它能验什么、**不能**验什么——media 任务的并发、AVI 播放、SD/FatFS
与 I²C/SPI 时序都在"不能"那一列，那些必须上板。它的编译产物与示例 SD 卡都不入库
（里面的示例音乐不属于本项目，不便再分发）。

## 许可

固件自身源码采用 **MIT**，见 [`LICENSE`](LICENSE)。

有两类内容不在该授权范围内，单独记在 [`assets/LICENSING.md`](assets/LICENSING.md)
（中文版 [`assets/LICENSING.zh-CN.md`](assets/LICENSING.zh-CN.md)）：

- `components/media/third_party/` 下随仓库携带的第三方解码器与点阵字库——各自保留自己的宽松许可
  （公有领域或 MIT 类，因此都与 MIT 兼容）；
- 图像素材。校园插画是 **CC BY 3.0、带署名要求**；菜单图标取自 Apache-2.0 的 Material Symbols；
  唱片与传输图标由 `assets/` 下的脚本生成。

启用 Camera UVC 路径时还会拉取组件注册表依赖，许可同记在上述文件（`usb_host_uvc` 为 Apache-2.0；
`esp_new_jpeg` 为 Espressif MIT、产品限定——已于 2026-10-12 核对）。
