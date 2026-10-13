# ESP32-S3-BOX3 固件 上下文

正点原子 ESP32-S3-BOX3（ATK_DNESP32S3B3）上的 LVGL 9 固件：ESP-IDF v5.5.5 / C17，六页 UI（菜单 / Home / Gallery / Audio / Camera）+ 图片·MJPEG·音频·txt 播放 + 四向转屏。主菜单仅触摸导航；Audio 用 K0 播放/暂停、K1 上一首、K2 下一首，并用水平触摸条调音量。另带一个在 PC 上跑同一套 UI 代码的宿主模拟器。

## 术语

| 术语 | 定义（每条 ≤2 行，不写实现细节） |
|---|---|
| **画面框 / box** | Gallery 里媒体可用的绘制区域。v4 起为整屏（`ui_screen_w/h`）；旧版曾左右各留 12 px |
| **视图三模式** | `MEDIA_VIEW_PICTURE / VIDEO / TEXT`（屏上 Pics / Video / Text）。开机固定 Pics；只有 `media_view_cycle()` 能切模式，v4 之后 UI 没有入口 |
| **媒体就绪标志** | `media_ready` / `media_ok`：区分"卡上没内容"与"媒体任务启动失败"，避免页面永远空白 |
| **预取（prefetch）** | Gallery 提前解码下一张，翻页不等解码；离开页面时主动放弃 |
| **帧绑定 / `frame_id`** | UI 只在媒体任务发布新帧后才重绑图，避免读到半张图 |
| **`acc_reset()`** | 图片解码累加器的复位；容量不足时走降级路径（转屏后首帧） |
| **曲名行 / marquee** | 屏上曲名为 16 px 高的黑色细体透明单行：ASCII 8×16，已核对的 JP16 优先，GBK 按列转行，超宽时按 24 px/s 从起点滚到末尾再跳回；静态标题不重绘 |
| **实体键 K0/K1/K2** | K0 = SW2/GPIO0、K1 = SW3/AW9523 P0_0，低电平有效；K2 = SW4/P0_1，高电平有效；30 ms 去抖（原理图 p.5/p.10） |
| **短按 / 长按** | board 给按下、松开边沿；Audio 按下执行一次固定功能，无长按动作；Gallery 长按阈值约 400 ms |
| **AW9523** | I²C 0x59 的 16 路 GPIO/LED 扩展器：背光、codec 电源、功放使能、按键。P0/P1 网络名三方说法不一致，见 `docs/器件.md` b4 |
| **转屏 / orientation** | 依 SC7A20H 切横竖屏。日志 `orientation auto=on/off` 表示**加速度计是否在线**，不是"自动旋转开关" |
| **`school-*` / `menu-bg-*`** | `school-*` 是 CC BY 3.0 图库占位图（有署名要求）；`menu-bg-*` 是所有者授权纳入的主菜单壁纸（非 CC） |
| **JP16.BIN / UNIGBK.BIN** | 正文读取卡上字库；Audio 优先使用已核对的固件 JP16，GBK 按列回退。半角曲名仅在笔画放得下时步进 8 px，否则 16 px 防叠字 |
| **`MEDIA_SRC_MAX`** | 源图尺寸上限（8000）：PNG/JPEG/BMP 超限直接拒绝，不先分配再判断 |
| **宿主模拟器（box3_sim）** | 在 PC 上跑真机 UI 代码：`simulator/host/*` 换掉板级驱动，`sim_vfs` 假造 SD 卡 |
| **CD 播放器页** | Audio 页 2026-10-07 的旧观感（唱片 + 传输键 + 滑杆）。2026-10-08 被 v4 精简页取代，vinyl 素材已不再嵌入 |

## 文件角色

| 路径 | 角色（整表 ≤10 行） |
|---|---|
| `components/board/` | 板级驱动：I²C0 + AW9523、ST7789、CHSC5432 触摸、SC7A20H 加速度、实体键 `board_keys.c` |
| `components/media/` | 媒体层：SD 扫描、图片（PNG/JPEG/BMP）、MJPEG、音频（MP3/FLAC/WAV + ES8311）、txt 绘制、字库、拍照存盘 |
| `components/ui/` | LVGL 页面与公共控件：shell、菜单、Home、Gallery、Audio、Camera；`components/camera/` 为 GC0308 HAL |
| `main/` | 入口：初始化 board / media / ui，起 UI 刷新定时器 |
| `assets/` | 图像素材（`*.rgb565` 经 `EMBED_FILES` 进 flash）与 `LICENSING*.md` |
| `docs/` | 中文分册 8 份；`docs/en/` 英文对照 8 份；`docs/images/` README 截图 |
| `simulator/` | 宿主模拟器：源码入库，编译产物与虚拟 SD 卡由 `simulator/.gitignore` 挡住 |
| `sdcard/` | 卡上目录模板（字库等） |
| `partitions.csv`、`sdkconfig.defaults` | 分区表（`factory` 4 MB）与默认配置 |
| `.artifacts/`（**工作区级，不入库**） | 构建/串口日志、探针脚本、评估报告，在仓库之外 |

## 关键命令

- 环境变量：`IDF_PATH`、`IDF_TOOLS_PATH`、`IDF_PYTHON_ENV_PATH`（先设 `IDF_PYTHON_ENV_PATH` 再跑 `export.ps1`）；模拟器 MSVC 路径可用 `BX3_VCVARS` 覆盖
- 构建：`idf.py build`
- 门禁（verify）：`idf.py build` → 期望 `Project build complete`，且应用大小不超过 `factory` 分区；本次构建尺寸见 `STATE.md`
- 烧录：`esptool --chip esp32s3 -p <PORT> -b 460800 --before default_reset --after hard_reset write_flash --flash_mode dio --flash_size 16MB --flash_freq 80m 0x0 build/bootloader/bootloader.bin 0x8000 build/partition_table/partition-table.bin 0x10000 build/box3_template.bin`
- 抓启动日志：先 `dtr=False`（否则芯片被按在复位/下载态），再脉冲 `rts` 复位，然后按 115200 读
- 模拟器：`simulator/build_sim.bat`（Windows）/ `simulator/build_sim.sh`（Linux）；素材自检 `python simulator/gen_assets.py --check`
- 素材重生成：`assets/icons/make_icons.py`、`assets/vinyl/make_vinyl.py`

## 决策索引（只留指针，不写摘要）

- `docs/adr/0001-v4-ui-supersedes-cd-player.md` — v4 图标菜单取代 CD 播放器页，Gallery 模式入口暂缺

<!--
维护判据（AGENTS.md §2.7）：
- 半年不写也不会错的内容才留在这里；进度 / 阻塞 / 下一步去 STATE.md；实现细节去 docs/notes/ 或 ADR
- 决策只写「编号 + 标题」一行，不写摘要——摘要会跟着决策演进而腐烂
- 上限 150 行
-->


## Integrated module contracts / 集成接口

Settings are part of Home. Menu: Home/Gallery/Audio/Camera/Plans; Wi-Fi is entered from Home or Usage Set key. Camera=5, Wi-Fi=6, Plans=7, Usage=8; old ids 0..4 remain stable. Camera/media, Wi-Fi/settings and plan-monitor I/O run on background owners. UI only posts commands and reads snapshots. Current usage/key workflow and verification: [中文](docs/用量.md) / [English](docs/en/usage.md).
