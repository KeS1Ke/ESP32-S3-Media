# ESP32-S3-BOX3 固件 上下文

正点原子 ESP32-S3-BOX3（ATK_DNESP32S3B3）上的 LVGL 9 固件：ESP-IDF v5.5.5 / C17。本分支 `feat/opencode-usage` tip 主菜单 **4 格** Home / Gallery / Audio / **Plans**（`PAGE_SETTINGS` 枚举保留、菜单不挂）；追加 `PAGE_PLANS` / `PAGE_USAGE`（只追加不重排）。相对 PR #7（Home 并 Settings、菜单 3 格）合入后仍为 **4 格**（+Plans）；再加 Camera 为 **5 格**。另有 `components/plan_monitor`（HTTPS `/usage` + NVS Key，完整 Key 不进日志；SoftAP Set key 仍 TODO）。图片·MJPEG·音频·txt 播放 + 四向转屏。主菜单仅触摸导航；Plans 上 K0→菜单、Usage 上 K0→Plans；Audio 用 K0 播放/暂停、K1 上一首、K2 下一首，并用水平触摸条调音量。另带一个在 PC 上跑同一套 UI 代码的宿主模拟器。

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
| **Plans / Usage** | 主菜单磁贴 Plans → `PAGE_PLANS` 套餐列表 → `PAGE_USAGE` 详情；首期仅 OpenCode Go。Key 走 NVS/`usage_store`，屏上只脱敏；拉取需 Wi‑Fi STA。详见 `docs/用量.md` |
| **CD 播放器页** | Audio 页 2026-10-07 的旧观感（唱片 + 传输键 + 滑杆）。2026-10-08 被 v4 精简页取代，vinyl 素材已不再嵌入 |

## 文件角色

| 路径 | 角色（整表 ≤10 行） |
|---|---|
| `components/board/` | 板级驱动：I²C0 + AW9523、ST7789、CHSC5432 触摸、SC7A20H 加速度、实体键 `board_keys.c` |
| `components/media/` | 媒体层：SD 扫描、图片（PNG/JPEG/BMP）、MJPEG、音频（MP3/FLAC/WAV + ES8311）、txt 绘制、字库 |
| `components/ui/` | LVGL：shell、菜单、Home、Gallery、Audio、Settings；Plans/Usage（`31473a0`）；K0 映射 `7fc6978` |
| `components/plan_monitor/` | OpenCode Go HTTPS `/usage` + JSON 解析 + NVS Key/缓存（完整 Key 不进日志）；SoftAP 灌 Key 仍 TODO |
| `main/` | 入口：初始化 board / media / ui，起 UI 刷新定时器 |
| `assets/` | 图像素材（`EMBED_FILES`）与 `LICENSING*.md`；含 `icon-plans` |
| `docs/` | 中英分册（含 [用量](docs/用量.md)）；`docs/images/` README 截图 |
| `simulator/` | 宿主模拟器；假夹具 + `host_plan_monitor`（`7cb9db0`）+ `host_usage_store`（`7fc6978`）；菜单 4 格断言与 `sim_ctl` Plans=5 / Usage=6（`b6d6a05`） |
| `sdcard/` · `partitions.csv` · `sdkconfig.defaults` | 卡模板；`factory` 4 MB；含 `PLAN_MONITOR_OPENCODE_TIMEOUT_MS` |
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
