# ESP32-S3-BOX3 固件 上下文

正点原子 ESP32-S3-BOX3（ATK_DNESP32S3B3）上的 LVGL 9 固件：ESP-IDF v5.5.5 / C17。图标主菜单七格（Setting / Gallery / Video / Audio / Camera / Plans / Modules），末格 Modules 管理各模块开关并决定下次启动跳过哪些步骤；Setting 内含配网入口（Wi-Fi 页）与显示项，另有 Usage 内页；功能包括图片·MJPEG·音频·txt 播放、**AVI 视频播放（Video 页：选片/出声/暂停）**、四向转屏、离线语音、手机控制与用量页。主菜单仅触摸导航；Audio 用 K0 播放/暂停、K1 上一首、K2 下一首，并用水平触摸条调音量；Video 用 K0 短按播放/暂停、K1/K2 调音量、长按 K0 配合 K1/K2 选片（选中即播），返回靠左上角触摸键。启动链 9 步（`main/main.c`）：`resource_guard_boot_report` → `settings_store_init/load` → `board_init(media_module)`（媒体启用时先挂载 SD，再向 LCD 发 SPI 指令） → `wifi_init` → `media_start` → `plan_monitor_start` → `voice_control_init` → `remote_control_init` → `ui_start`；其中 Wi-Fi、媒体任务、用量监控按保存的模块掩码条件执行，其余步骤始终执行，每步失败只告警不中断。宿主模拟器已于 `8a9f1cb` 移出仓库，仅保留在 git 历史；当前分支与验证状态见 `STATE.md`。

## 术语

页面退出与服务关闭是两种操作：离开 Audio 暂停播放并释放曲名资源，离开 Setting 不关闭已启用的 Wi-Fi、语音或手机服务。手机/语音显式播放会请求打开 Audio；左上角返回按页面父子层级逐层退出。

| 术语 | 定义（每条 ≤2 行，不写实现细节） |
|---|---|
| **画面框 / box** | Gallery 里媒体可用的绘制区域。v4 起为整屏（`ui_screen_w/h`）；旧版曾左右各留 12 px |
| **视图三模式** | `MEDIA_VIEW_PICTURE / VIDEO / TEXT`。Gallery 进页显式声明 Pics，Video 由独立 Video 页声明并起播；TEXT 仍不可达（入口缺失见 `docs/adr/0001`） |
| **媒体就绪标志** | `media_ok`：区分"卡上没内容"与"媒体任务启动失败"，避免页面永远空白。`media_ready()` 已于 2026-10-11 删除，UI 读 `media_sd_summary()` / 各页 detail 字符串 |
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
| **CD 播放器页** | Audio 页 2026-10-07 的旧观感（唱片 + 传输键 + 滑杆）。2026-10-08 被 v4 精简页取代，2026-10-11 起 `assets/vinyl/*` 与相关 stub 符号已从仓库删除 |

## 文件角色

| 路径 | 角色（整表 ≤10 行） |
|---|---|
| `components/board/`、`components/camera/` | 板级驱动（I²C0 + AW9523、ST7789、CHSC5432、SC7A20H、实体键 `board_keys.c`）与 GC0308 DVP 摄像头 |
| `components/media/` | 媒体层：SD 扫描、图片（PNG/JPEG/BMP）、MJPEG、音频（MP3/FLAC/WAV + ES8311）、txt 绘制、字库 |
| `components/ui/` | LVGL 页面与公共控件：shell、菜单、Modules（`ui_modules.c`）、Gallery、Video（`ui_video.c`）、Audio、Camera、Plans/Usage、Wi-Fi、Setting |
| `components/wifi/`、`components/plan_monitor/`、`components/settings_store/` | 配网热点与门户、OpenCode 用量页、NVS 设置持久化（自动旋转、强调色、模块掩码） |
| `components/voice_control/`、`components/remote_control/`、`components/resource_guard/` | 离线语音（#10）、手机控制（#11）、资源准入与回收（#12） |
| `main/` | 入口：9 步启动链（Wi-Fi、媒体、用量三步按模块掩码条件执行），失败只告警不中断 |
| `assets/`、`docs/`、`sdcard/` | 图像素材（`*.rgb565` 经 `EMBED_FILES` 进 flash）与 `LICENSING*.md`；中文分册 + `docs/en/` 对照；卡上目录模板 |
| `partitions.csv`、`sdkconfig.defaults` | 分区表（`factory` 4 MB + `model` 6 MiB @ `0x410000`）与默认配置 |
| 根 `CMakeLists.txt` + 各组件 `CMakeLists.txt` | 组件注册、逐文件 `SRCS`/`REQUIRES`/`EMBED_FILES`；根文件在组件注册后修正 esp-sr 2.0.1 未加引号的 `-L` 链接项（工作区路径含空格时必需，`managed_components` 保持上游原版） |
| `.artifacts/`（**工作区级，不入库**） | 构建/串口日志、探针脚本、评估报告，在仓库之外 |

## 关键命令

- 环境变量：`IDF_PATH`、`IDF_TOOLS_PATH`、`IDF_PYTHON_ENV_PATH`（先设 `IDF_PYTHON_ENV_PATH` 指向本机 IDF 的 Python 3.11 环境，再跑 `export.ps1`）
- 构建：`idf.py build`；`build/` 已配置过时最快的等价命令是 `ninja -C build`（受限文件沙箱下 `idf.py` 会因 asyncio 命名管道被拒，`ninja` 不受影响）。整合分支加 `-D SDKCONFIG=build/sdkconfig.integration`。
- 门禁（verify）：构建退出码 0、应用大小不超过 `factory` 分区且 `check_sizes.py` 报有余量；本次尺寸见 `STATE.md`
- 完整烧录：`idf.py -p <PORT> flash`，或等价的 `cd build && python -m esptool --chip esp32s3 -p <PORT> -b 460800 --before default_reset --after hard_reset write_flash @flash_args`；必须包含 `build/flash_args` 里的引导程序、分区表、应用及 `0x410000` 的语音模型
- 抓启动日志：先 `dtr=False`（否则芯片被按在复位/下载态），再脉冲 `rts` 复位，然后按 115200 读
- 回归：见 `tests/README.md`；FIFO 核心可独立运行，旧 Windows 集成测试依赖已删除的模拟器，当前树不可运行。
- 素材重生成：`assets/icons/make_icons.py`（`assets/vinyl/make_vinyl.py` 已于 2026-10-11 删除，需要时从 git 历史 `5d12be6` 取回）

## 决策索引（只留指针，不写摘要）

- `docs/adr/0003-phone-preview-and-media-upload.md` — 配对手机实时取景与分块上传、格式和目录边界

- `docs/adr/0002-paired-phone-subscription-configuration.md` — 订阅配置统一归入已配对的手机控制

- `docs/adr/0001-v4-ui-supersedes-cd-player.md` — v4 图标菜单取代 CD 播放器页，Gallery 模式入口暂缺；追加决定：2026-10-11 删掉无人引用的标题通道与死素材

<!--
维护判据（AGENTS.md §2.7）：
- 半年不写也不会错的内容才留在这里；进度 / 阻塞 / 下一步去 STATE.md；实现细节去 docs/notes/ 或 ADR
- 决策只写「编号 + 标题」一行，不写摘要——摘要会跟着决策演进而腐烂
- 上限 150 行
-->
