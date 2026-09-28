# BOX3 菜单固件

ESP-IDF 5.5.5 与 LVGL 9.2.0 在正点原子 ESP32-S3-BOX3 上跑的一块可旋转菜单。上电进入无文字主菜单，四个图标分别打开 Home、Gallery、Audio、Settings。屏幕随 SC7A20H 的重力方向在横屏、竖屏及各自的反向之间切换。

`main/main.c` 只做启动：`board_init()`、`media_start()`、`ui_start()`。

```mermaid
flowchart LR
  app["app_main"] --> board["board：I2C、AW9523、LCD"]
  board --> media["media 任务：SD、解码、喇叭"]
  media --> ui["lvgl 任务：页面、触摸、转屏"]
```

## 文档

一级是本页，说明固件做什么、从哪份文档读、怎样编译烧录。二级按功能分册，每册只讲一件事。

| 级别 | 文档 | 内容 |
| --- | --- | --- |
| 一级 | 本页 | 启动链、文档地图、编译烧录 |
| 二级 | [框架](docs/框架.md) | 分层、模块归属、接口契约、新增功能块步骤 |
| 二级 | [板级](docs/板级.md) | I²C、AW9523、引脚、上电顺序 |
| 二级 | [显示与旋转](docs/显示与旋转.md) | ST7789、触摸映射、重力方向 |
| 二级 | [界面](docs/界面.md) | 主菜单和四个页面的布局与操作 |
| 二级 | [媒体](docs/媒体.md) | SD 目录、图片、文本、视频、音乐、字库（含待修复清单） |
| 二级 | [构建与素材](docs/构建与素材.md) | 芯片配置、分区、嵌入图片、许可、验收 |

芯片和板卡手册放在本地工作区的 `instruction/`，属于参考资料，不随本仓库提交。摄像头 GC0308 与麦克风 ES7210 的资料也在那里；当前启动链包含显示、触摸、加速度、存储卡和喇叭。

## 编译和烧录

开发板的串口是 COM11。在 ESP-IDF 5.5.5 的 PowerShell 环境里进入本目录：

```powershell
idf.py --no-ccache build
idf.py --no-ccache -p COM11 flash monitor
```

LVGL 版本钉在 `main/idf_component.yml`。两张校园插画已经放在 `assets/`，构建时不用重新下载。第一次构建会安装 LVGL 组件。目标芯片、分区和烧录后要看的日志见 [构建与素材](docs/构建与素材.md)。
