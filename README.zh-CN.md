# BOX3 菜单固件

[English](README.md) · **中文**

**DSH 任务完成提醒：** 可与 [reminder-dsh](https://github.com/KeS1Ke/reminder-dsh) 通过 Wi-Fi 联动。将设备连接电脑热点或同一局域网，在 **Setting → Phone control → Address mode** 查看地址及六位码，再到电脑 DSH **设置 → 通知 → ESP32 Wi-Fi 完成提醒** 点击 **配对并启用**、**发送测试提醒**。任务成功完成后显示会话标题、最终回复摘录并播放两声提示音。至少启用一个媒体模块并调高媒体音量；提示音不需要 SD 卡文件。设备重启或重开 Phone control 后需重新配对，此配对会话供电脑或手机中的一个使用。实机屏幕、Wi-Fi 延迟与扬声器仍待验收。

**2026-10-22 手机控制更新：** 已实现扫码自动配对、手机启停摄像头、页面/媒体/设置/Wi-Fi/模块遥控、浏览器音频转换和电脑视频转码工具。ESP-IDF 5.5.5 构建与宿主测试通过，真机验收待完成。见[手机控制说明](docs/手机控制.md)。

基于 ESP-IDF 5.5.5 与 LVGL 9.2.0 的正点原子 ESP32-S3-BOX3 固件。七个图块分别打开 **Setting、Gallery、Video、Audio、Camera、Plans、Modules**，屏幕随 SC7A20H 的重力方向在横屏、竖屏及各自的反向之间切换。

## 当前功能

| 页面 | 功能 |
| --- | --- |
| Setting | 设备端 Wi-Fi 配网、旋转设置、语音开关；手机控制支持 **Scan QR** 扫码与 **Address mode** 地址模式 |
| Gallery | SD 卡图片全屏浏览 |
| Video | AVI/MJPEG + PCM16 或 MP3 音轨；K1/K2 音量、K0 短按暂停/继续、长按 K0 + K1/K2 选片；动态音频缓冲与过期帧跳过 |
| Audio | SD 音乐播放、切歌与音量控制 |
| Camera | GC0308 预览与拍照 |
| Plans | OpenCode Go 用量；订阅密钥在已配对的手机端配置 |
| Modules | 模块开关与 `Restart now`；关闭的图块从菜单隐藏，对应启动步骤在下次重启后跳过 |

**最近验证：2026-10-19（Modules 构建）。** COM11 已写入并校验四个镜像；正常启动到 `Menu ready: modules=0x3f`，ES8311 扬声器就绪。另一次全模块关闭的验证构建在打印 `Wi-Fi skipped`、`Media skipped`、`Plan monitor skipped` 后仍正常进入菜单，`Menu ready` 时 PSRAM 多出约 225 KiB。两次抓取期间 SD 卡未挂载（当前无卡）。Modules 页开关与 `Restart now` 仍需实机触摸验收；视频帧率、声音连续性与音画误差未重测；离线语音仍在排查。详见[当前状态](STATE.md)与[媒体调度](docs/媒体.md)。

## 早期界面预览

下列合成图早于当前七格菜单和 Setting/扫码更新，仅作旧版布局参考，不代表当前固件截图。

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

> 合成图使用固件自带素材，按 **2 倍最近邻**放大。当前版本尚未采集新的设备截图。

`main/main.c` 先报告启动资源，再依次启动板级、设置存储、Wi-Fi、媒体任务、用量监控、语音控制、手机控制和界面；其中 Wi-Fi、媒体任务和用量监控按保存的模块掩码决定是否启动，其余步骤始终执行。

```mermaid
flowchart LR
  app["app_main"] --> guard["resource_guard_boot_report"]
  guard --> board["board_init"]
  board --> set["settings_store_init / settings_store_load"]
  set --> wifi["wifi_init — Setting 或 Plans 开启"]
  wifi --> media["media_start — 任一媒体模块开启"]
  media --> plan["plan_monitor_start — Plans 开启"]
  plan --> voice["voice_control_init"]
  voice --> remote["remote_control_init"]
  remote --> ui["ui_start"]
```

## 文档

一级是本页，说明固件做什么、从哪份文档读、怎样编译烧录。二级按功能分册，每册只讲一件事。**每份分册都有中英两版**——第一个链接是中文原文，第二个是英文译本。

| 级别 | 文档 | 内容 |
| --- | --- | --- |
| 一级 | 本页 · [English](README.md) | 启动链、文档地图、编译烧录 |
| 二级 | [框架](docs/框架.md) · [English](docs/en/framework.md) | 分层、模块归属、接口契约、新增功能块步骤 |
| 二级 | [板级](docs/板级.md) · [English](docs/en/board.md) | I²C、AW9523、引脚、上电顺序 |
| 二级 | [显示与旋转](docs/显示与旋转.md) · [English](docs/en/display-and-rotation.md) | ST7789、触摸映射、重力方向 |
| 二级 | [界面](docs/界面.md) · [English](docs/en/ui.md) | 主菜单和各功能页的布局与操作，含 Camera、Plans、Modules、Wi-Fi |
| 二级 | [媒体](docs/媒体.md) · [English](docs/en/media.md) | SD 目录、图片、文本、视频、音乐、字库（含历史缺陷复核） |
| 二级 | [配网](docs/配网.md) · [English](docs/en/provisioning.md) | 设备端扫描与密码键盘；旧密钥网页已退役（410），密钥在手机控制页 |
| 二级 | [手机控制](docs/手机控制.md) · [English](docs/en/mobile-control.md) | 配对令牌与媒体/语音/拍照指令；订阅密钥配置（401/403/408/410 语义、`/api/plans`） |
| 二级 | [用量](docs/用量.md) · [English](docs/en/usage.md) | OpenCode Go 用量 Rolling / Weekly / Monthly；密钥在手机端配置 |
| 二级 | [摄像头](docs/摄像头.md) · [English](docs/en/camera.md) | GC0308 预览与拍照 |
| 二级 | [器件](docs/器件.md) · [English](docs/en/components.md) | 各器件手册摘要：型号、总线与地址、寄存器与时序要点、与固件对应、手册缺口 |
| 二级 | [构建与素材](docs/构建与素材.md) · [English](docs/en/build-and-assets.md) | 芯片配置、分区、嵌入图片、许可、验收 |
| 二级 | [烧录与验收](docs/烧录与验收.md) · [English](docs/en/flashing-and-acceptance.md) | 首次烧录 / 擦除重烧 / 失败恢复 / 上电验收清单与记录模板（已实机验证 2026-10-07） |

芯片和板卡手册放在本地工作区的 `instruction/`，属于参考资料，不随本仓库提交；其要点已整理进 [器件](docs/器件.md)。ES7210 已接入可开关的离线语音模块，默认不采集。GC0308 已接入，进入 Camera 页时由媒体任务打开，不在 `app_main` 里同步初始化。启动链还包含设置存储；Wi-Fi、媒体任务和用量监控按保存的模块掩码条件启动，语音控制和手机控制 HTTP 服务始终启动但保持空闲（存储卡、codec 和喇叭的初始化属于媒体步骤）。

## 编译和烧录

开发板的串口是 COM11（有板期间记下的口）。在 ESP-IDF 5.5.5 的 PowerShell 环境里进入本目录：

```powershell
idf.py --no-ccache build
idf.py --no-ccache -p COM11 flash monitor
```

LVGL 版本钉在 `main/idf_component.yml`。两张校园插画已经放在 `assets/`，构建时不用重新下载。第一次构建会安装 LVGL 组件。目标芯片、分区和烧录后要看的日志见 [构建与素材](docs/构建与素材.md)；首次烧录、擦除重烧和失败恢复见 [烧录与验收](docs/烧录与验收.md)。

各项实机结果的采集时间见对应分册与 [STATE.md](STATE.md)。编译、烧录和启动检查通过，不等于播放质量或语音识别率已验收。

## 许可

固件自身源码采用 **MIT**，见 [`LICENSE`](LICENSE)。

有两类内容不在该授权范围内，单独记在 [`assets/LICENSING.md`](assets/LICENSING.md)
（中文版 [`assets/LICENSING.zh-CN.md`](assets/LICENSING.zh-CN.md)）：

- `components/media/third_party/` 下随仓库携带的第三方解码器与点阵字库——各自保留自己的宽松许可
  （公有领域或 MIT 类，因此都与 MIT 兼容）；
- 图像素材。校园插画是 **CC BY 3.0、带署名要求**；多数菜单图标取自 Apache-2.0 的 Material Symbols，
  Video 与 Modules 字形为本仓库绘制。Audio 页不含位图素材（v4 精简页；旧 CD 播放器版的唱片与传输图标已于 2026-10-11 删除）。

## 离线语音控制

Setting → Voice control 开启本地语音识别，默认关闭；“播放、暂停、下一首、上一首”四条指令仍待实机验收。见[使用、模型烧录与验收范围](docs/语音控制.md)。

## 手机 Wi-Fi 控制

Setting → Phone control 开启后，点击 **Scan QR**，用手机扫码并打开链接即可自动配对；也可使用 **Address mode** 打开设备地址，手动输入六位配对码。二维码在 URL 片段中携带当前配对码，网页读取后移除该片段再提交验证；配对成功后隐藏二维码。可使用同一路由器或允许本机访问客户端的手机热点；见[连接步骤与验收范围](docs/手机控制.md)。

模块内存释放与必须保留的共享服务见[资源生命周期](docs/资源生命周期.md)。

## 天气预报

新增 `Setting → Weather`，手机遥控页配置高德 Web 服务 Key 和城市 adcode 后，设备与手机均可查看实况和白天／夜间预报。ESP 直接联网查询，无需服务器；每 30 分钟自动更新，支持手动刷新、缓存和错误提示。免费额度与权限以高德账户为准。详见[天气配置与验证说明](docs/天气预报.md)。
