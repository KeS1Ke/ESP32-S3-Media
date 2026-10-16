# BOX3 菜单固件

[English](README.md) · **中文**

ESP-IDF 5.5.5 与 LVGL 9.2.0 在正点原子 ESP32-S3-BOX3 上跑的一块可旋转菜单。上电进入无文字主菜单，五个图标分别打开 Home、Gallery、Audio、Camera、Plans。设置在 Home 里。屏幕随 SC7A20H 的重力方向在横屏、竖屏及各自的反向之间切换。Home 里可以给设备配网；Plans 读取 OpenCode Go 用量。

| Audio | 主菜单 | Gallery |
| --- | --- | --- |
| ![Audio 页](docs/images/audio-landscape.png) | ![主菜单](docs/images/menu-landscape.png) | ![Gallery 页](docs/images/gallery-landscape.png) |

| Home | Plans |
| --- | --- |
| ![Home 页](docs/images/home-landscape.png) | ![Plans 页](docs/images/plans-landscape.png) |

竖屏（240×320）：

| 主菜单 | Audio |
| --- | --- |
| ![竖屏主菜单](docs/images/menu-portrait.png) | ![竖屏 Audio](docs/images/audio-portrait.png) |

> 图按当前界面排版，用固件自带的壁纸、图标和校园插画合成，再按 **2 倍最近邻**放大。主菜单是五枚图标；Gallery 为整屏画面；Home 含自动旋转；Plans 为 OpenCode Go。

`main/main.c` 依次启动板级、设置存储、Wi-Fi、媒体任务、用量监控和界面：`board_init()`、`settings_store_init()`、`wifi_init()`、`media_start()`、`plan_monitor_start()`、`ui_start()`。

```mermaid
flowchart LR
  app["app_main"] --> board["board_init"]
  board --> set["settings_store_init"]
  set --> wifi["wifi_init"]
  wifi --> media["media_start"]
  media --> plan["plan_monitor_start"]
  plan --> ui["ui_start"]
```

## 文档

一级是本页，说明固件做什么、从哪份文档读、怎样编译烧录。二级按功能分册，每册只讲一件事。**每份分册都有中英两版**——第一个链接是中文原文，第二个是英文译本。

| 级别 | 文档 | 内容 |
| --- | --- | --- |
| 一级 | 本页 · [English](README.md) | 启动链、文档地图、编译烧录 |
| 二级 | [框架](docs/框架.md) · [English](docs/en/framework.md) | 分层、模块归属、接口契约、新增功能块步骤 |
| 二级 | [板级](docs/板级.md) · [English](docs/en/board.md) | I²C、AW9523、引脚、上电顺序 |
| 二级 | [显示与旋转](docs/显示与旋转.md) · [English](docs/en/display-and-rotation.md) | ST7789、触摸映射、重力方向 |
| 二级 | [界面](docs/界面.md) · [English](docs/en/ui.md) | 主菜单和各功能页的布局与操作，含 Camera、Plans、Wi-Fi |
| 二级 | [媒体](docs/媒体.md) · [English](docs/en/media.md) | SD 目录、图片、文本、视频、音乐、字库（含历史缺陷复核） |
| 二级 | [配网](docs/配网.md) · [English](docs/en/provisioning.md) | 设备端扫描与密码键盘；套餐 API Key 扫码网页 |
| 二级 | [用量](docs/用量.md) · [English](docs/en/usage.md) | OpenCode Go 密钥与 Rolling / Weekly / Monthly |
| 二级 | [摄像头](docs/摄像头.md) · [English](docs/en/camera.md) | GC0308 预览与拍照 |
| 二级 | [器件](docs/器件.md) · [English](docs/en/components.md) | 各器件手册摘要：型号、总线与地址、寄存器与时序要点、与固件对应、手册缺口 |
| 二级 | [构建与素材](docs/构建与素材.md) · [English](docs/en/build-and-assets.md) | 芯片配置、分区、嵌入图片、许可、验收 |
| 二级 | [烧录与验收](docs/烧录与验收.md) · [English](docs/en/flashing-and-acceptance.md) | 首次烧录 / 擦除重烧 / 失败恢复 / 上电验收清单与记录模板（已实机验证 2026-10-07） |

芯片和板卡手册放在本地工作区的 `instruction/`，属于参考资料，不随本仓库提交；其要点已整理进 [器件](docs/器件.md)。ES7210 已接入可开关的离线语音模块，默认不采集。GC0308 已接入，进入 Camera 页时由媒体任务打开，不在 `app_main` 里同步初始化。启动链在显示、触摸、加速度、存储卡和喇叭之外，还包含设置存储、Wi-Fi 和用量监控。

## 编译和烧录

开发板的串口是 COM11（有板期间记下的口）。在 ESP-IDF 5.5.5 的 PowerShell 环境里进入本目录：

```powershell
idf.py --no-ccache build
idf.py --no-ccache -p COM11 flash monitor
```

LVGL 版本钉在 `main/idf_component.yml`。两张校园插画已经放在 `assets/`，构建时不用重新下载。第一次构建会安装 LVGL 组件。目标芯片、分区和烧录后要看的日志见 [构建与素材](docs/构建与素材.md)；首次烧录、擦除重烧和失败恢复见 [烧录与验收](docs/烧录与验收.md)。

本仓库标"实机／实测"的数据分两批采集：2026-09-27～09-30 与 2026-10-07，两批都有开发板在手。

## 许可

固件自身源码采用 **MIT**，见 [`LICENSE`](LICENSE)。

有两类内容不在该授权范围内，单独记在 [`assets/LICENSING.md`](assets/LICENSING.md)
（中文版 [`assets/LICENSING.zh-CN.md`](assets/LICENSING.zh-CN.md)）：

- `components/media/third_party/` 下随仓库携带的第三方解码器与点阵字库——各自保留自己的宽松许可
  （公有领域或 MIT 类，因此都与 MIT 兼容）；
- 图像素材。校园插画是 **CC BY 3.0、带署名要求**；菜单图标取自 Apache-2.0 的 Material Symbols。
  Audio 页不含位图素材（v4 精简页；旧 CD 播放器版的唱片与传输图标已于 2026-10-11 删除）。

## 离线语音控制

Home → Voice control 开启麦克风，可说“播放、暂停、下一首、上一首”。默认关闭；见[使用、模型烧录与验收范围](docs/语音控制.md)。

## 手机 Wi-Fi 控制

Home → Phone control 开启后，手机打开设备显示的地址并输入配对码，即可控制播放、音量、语音开关及快门。可继续使用手机热点，需热点允许本机访问客户端；见[连接步骤与验收范围](docs/手机控制.md)。

模块内存释放与必须保留的共享服务见[资源生命周期](docs/资源生命周期.md)。
