# DSH Wi-Fi 任务完成提醒（2026-11-14）

- 与 `KeS1Ke/reminder-dsh` 联动，电脑热点或同一局域网均可。沿用 Setting → Phone control 的地址、六位码与配对凭据；DSH 新增配对、测试、提醒和提示音开关。当前配对会话由电脑或手机中的一个使用，设备重启后重新配对。
- 新增经过 Host/Origin/Bearer 校验的 `POST /api/reminder`，正文 <1024 字节；四条等待槽、最近十六个 ID 去重、接收中撤销检查，关闭服务清空队列。
- LVGL 顶层弹窗复用已有中文字体，显示会话标题和最终回复摘录，十秒或 Dismiss / Next 前进，跨页面/旋转保留。现有 I2S 输出任务混入 0.6 秒双音，不恢复或消费暂停音乐，不依赖 SD 音效；使用媒体音量，未初始化扬声器时显示文字提示。
- ESP-IDF **5.5.5** 完整构建通过：app **0x315db0**，4 MiB 应用分区余 **0xea250（23%）**。生产解析/FIFO/去重/HTTP/音频输出循环测试通过；原有手机控制、音频页面、视频音量/按键、资源生命周期回归通过。DSH 实际生成的中文、长文本与转义消息已通过固件生产解析器联测。
- 未连接或烧录实体设备；触摸显示、旋转、提示音音量、音乐/视频并行及真实 Wi-Fi 延迟仍待验收。配置与协议见 [手机控制](docs/手机控制.md#dsh-任务完成提醒)。

# 高德天气预报（2026-10-23）

- ESP 直接通过校验证书的 HTTPS 请求高德实况与预报，无需服务器。`Setting → Weather` 和配对手机共用缓存，支持远程打开天气页。
- 手机配置独立 Web 服务 Key 与 6 位 adcode，NVS 持久化；Key 不回显。天气随 Setting 模块启动，未配置不联网查询。
- 自动 30 分钟刷新、手动至少 60 秒间隔，每轮两次 API 请求间隔至少 1.1 秒；失败保留旧数据并标记，切换配置／清除拒绝迟到结果。账户免费额度与权限以高德控制台为准。
- 内置 OFL 中文字体，显示城市、天气、温湿度、风向风力、发布时间及接口返回的 1–4 天昼夜预报；支持滚动、旋转和 K0 返回。
- ESP-IDF 5.5.5 构建通过：app `0x315210`，4 MiB 应用分区剩余 23%。天气生产解析器／worker／HTTP／网页及既有远程、AI、导航、模块、生命周期、扫码、媒体控制与相机回归通过。
- 未使用真实 Key 调用高德、未烧录或验收实体布局／长期并行负载。配置和限制见 `docs/天气预报.md`。

# AI 音乐语音控制首版（2026-10-23）

- 新增 `ai_control`：用户独立配置 AI/ASR 的 HTTPS 地址、模型和密钥；默认 OpenCode Go Chat Completions / glm-5.3-flash。Go 官方主要面向编程代理，本场景是否接受未验证；板载录音需另配 ASR，不借用订阅监控密钥。
- 手机或设备 Setting 的 AI music 按钮启动最多 8 秒板载录音；复用 44.1→16 kHz 重采样，生成 PCM16 WAV；支持提前结束、取消和文字输入替代。与离线四口令互斥占用麦克风。
- 严格单动作 JSON 白名单：播放、暂停、上/下一首、音量；拒绝错误响应、越界音量、未知字段/工具调用。取消后旧结果不能提交音乐动作。配置状态不回显密钥。
- 手机显示识别/执行结果并可选浏览器朗读；ESP 扬声器 TTS、连续唤醒对话、按歌名点播不在首版范围。
- ESP-IDF 5.5.5 构建与 AI 协议/实际 worker/HTTP、网页、离线语音宿主回归通过。修正旧语音测试中硬编码 0.80 的断言为当前阈值边界，未改变生产阈值 0.60。
- 未使用真实 API Key、未烧录；实际 ASR/Go、录音质量、网络与播放/摄像头并发资源仍待验收。配置步骤与边界见 `docs/AI语音控制.md`。

# 手机黑屏隐私保护（2026-10-22）

- 已添加手机端独立隐私开关和认证 `/api/privacy` 接口；AW9523 P1_0 背光控制保留其余供电位。
- 3 秒心跳续期、15 秒设备端超时；退出/后台/页面关闭主动恢复，远程停用与会话轮换清除；不持久化、不在恢复连接后自动黑屏。
- ESP-IDF 5.5.5 构建及远程控制、设备命令、摄像头、生命周期、二维码、媒体操作回归通过。
- 固件与网页回归覆盖认证、超时、过期心跳、退出、迟到响应、I2C 恢复重试。未烧录，背光及手机浏览器生命周期仍需真机验收。

---
updated: "2026-10-22"
base_commit: 7991cd2
verify: "ESP-IDF 5.5.5 完整及最终增量构建通过，app 0x2ce6a0、应用分区剩余 30%；远程/扫码/摄像头/设备命令/媒体/导航/生命周期/模块/视频按键宿主测试与 FFmpeg 实际转换通过。未烧录、未做真机测试；Windows 专用媒体集成测试未执行。"
---

# 当前状态：手机完整控制台、扫码配对与格式转换（2026-10-22）

- 保留六位码手动配对；设备 Scan QR 使用 URL 片段携带当前配对信息，手机打开链接后自动验证并移除片段，成功后设备隐藏二维码。
- 手机可直接启停摄像头，无需设备停留 Camera 页；15 秒续期租约处理意外断网，切后台停止预览。本地 Camera 页保留独立使用权。
- 新增 UI 所有者线程命令槽与设备状态接口：页面、图库、视频、相机变换、显示设置、Wi-Fi、模块/重启、订阅用量；需要删除或断连的操作有手机确认，图库删除核对完整当前路径。
- 手机新增 M4A/AAC/OGG/Opus/WebA/AIFF 音频转换为 WAV 后上传；支持情况取决于手机浏览器，限 16 MiB、五分钟和双声道。电脑 `tools/prepare_media.py` 将 FFmpeg 可解码的视频/音频转成设备兼容 AVI/WAV。
- 手机不是整屏镜像：Gallery/Video 仍在设备播放，照片回看作用于设备 LCD。固件无新增 H.264/H.265 解码器，视频需先在电脑转码。
- 构建已通过，未烧录。下一步真机检查：二维码识别、Android/iOS 解码与热点互访、摄像头帧率/颜色、媒体播放、网络切换及重启恢复。详细能力与边界见 `docs/手机控制.md` / `docs/en/mobile-control.md`。

# 当前状态：手机实时取景与媒体上传（2026-10-22）

- 已实现配对权限下的 RGB565 取景；设备须打开 Camera，手机主动开启预览，隐藏网页或上传时暂缓取帧。
- 上传支持现有音乐/图片/MJPEG AVI 格式，32 KiB 分块、128 MiB 上限、进度、同名拒绝、临时文件与失败清理。文件保存和媒体目录更新分别报告，目录每类 40 项，视频播放时更新可能延后。
- 相关代码：`components/remote_control/`、`components/media/`；接口与取舍见 `docs/adr/0003-phone-preview-and-media-upload.md`。
- 网页行为测试通过；C 协议新增用例尚未运行（无可用宿主 C 编译环境）。源码随本次手机预览与上传功能提交；GitHub 同步完整当前源码。待真机验证预览颜色/连续性、上传内容一致与播放、断网/拔卡/关闭服务中断。未新增 MP4/MOV/HEIC 转码。


# 当前状态：Video 按键改为音量与组合选片（2026-10-21）

- Video 页：K1/K2 各改一次音量（−/+ 5%，限制 0–100%，按住不连发）；K0 短按（松开且不足 400 ms）播放/暂停；按住 K0 至少 400 ms 后再按 K1/K2 上一段/下一段，选中即播。仅长按 K0、或未到 400 ms 就按侧键，松开后不触发播放/暂停，也不改音量。
- 音量与 Audio 共用，不写 NVS。播放和暂停循环都会把待写入音量交给媒体任务写 codec；暂停期间的 I2C 耗时计入暂停时钟补偿。
- 底部提示改为三行、控制区高 80 px，避免 14 px 字体叠字。返回仍是左上角触摸键。
- 20 ms 门槛之后（23:15）：`1722 shown, 4852 dropped (audio 585, late 4248, busy 19), decode avg 57630 us`。音频跳帧从 5004 降到 585，画出的帧从 1497 增到 1722。解码仍约 58 ms，多数丢帧改记为过点。
- 未做：硬件 JPEG、提高屏时钟、卡上素材重新转码。按键和听感仍未在屏上验收。宿主 `tests/run_video_controls_tests.py` 未跑（本机无 C 编译器）。源码提交是 `683f439`；这条采集记录还没提交。

# 当前状态：模块生命周期修复已完整烧录并验证启动（2026-10-21）

## COM11 完整烧录与启动验证（2026-10-21）

- 用户授权编译并烧录 COM11；已烧录当前 `e41f1b9-dirty` 修复源码，四个镜像写入及回读校验均通过。
- 实际启动：SD 挂载成功，目录为 11 首音频、1 张图片、1 个视频；菜单、ES8311 输出与 Wi-Fi 正常启动。保留 NVS 模块掩码 `0x09`（Setting / Audio），Plans 按设置跳过。
- 18 秒串口观察未见 panic/WDT；串口已关闭，无临时脚本或日志文件。未做断电冷启动、触控开关、播放质量或保存失败实机测试。
- 本轮修复仍未提交；此条烧录记录取代下方历史阶段的“不烧录”边界。


- 已修复：待重启模块设置与启动快照分离，菜单/Setting/Audio 导航使用 `ui_active_modules`，编辑开关不再暴露未初始化服务。
- `main` 向 `ui_start(active_modules)` 传入启动门控的同一掩码；`media_start(..., audio_enabled)` 在发布就绪前记录 Audio 是否可用。禁用 Audio 时音频控制命令在入队和停止视频之前拒绝（手机 409），VIEW 命令与视频声音不受影响。
- `Restart now` 同步保存失败则保留设置、不重启，并将失败提示滚入视野；成功才重启。
- 双轴复查确认三项原问题的代码路径已修复；复查指出的错误提示离屏问题也已修正。没有做实机复现或触控验证。
- 新增正式回归脚本 `tests/run_module_tests.py`，复用生产函数抽取与编译工具，覆盖编辑/保存重启和音频命令准入。受宿主编译器缺失限制未执行成功；临时目录自动清理，无专用后台进程。
- 本轮改动未提交；未烧录。下一步实机验收：禁用后重新启用但不重启的菜单、Audio 禁用时手机 PLAY 拒绝且不误停 Video、保存失败提示与成功重启。

## 上一轮文档/图谱验证（历史）
"2026-10-21 文档/图谱轮：本轮无 C 代码改动，未运行编译、烧录或宿主测试。文档事实逐条 read/grep 核对源码（main.c、board*.c/h、media.c、settings_store.*、ui_*.c），并按独立审计清单修正 16 项事实错误、2 项中英不一致与旧残留；graphify 增量脚本均退出 0，graphify-out/GRAPH_REPORT.md 最终显示 2005 nodes / 4843 edges / 155 communities，诊断 0 dangling / 0 self-loop / 0 重复边。"

# 功能文档同步与图谱历史记录（2026-10-21）

- 用户范围：更新 `graphify` 知识图谱与全部功能文档；本轮只动文档、graphify-out 与交接记录，不改 C 代码、不烧录。
- graphify（`--update`，两轮增量）：第一轮 detect 92 个变更文件（code 49 / document 41 / image 2），另有 2 个源文件已删除（wifi_plan_portal.c、tests/run_background_audio_tests.py，prune 5 个节点）；AST 复用 539 nodes / 1,555 edges；语义抽取覆盖 43 个文档/图片文件（5 个宿主子代理分块，360 nodes / 497 edges / 12 hyperedges，159,822 in / 83,091 out）→ 2,034 nodes / 4,921 edges / 153 communities。文档按独立审计修正定稿后跑第二轮：detect 27 篇文档（code/image/deleted 均 0），3 个宿主子代理重抽语义 257 nodes / 339 edges / 9 hyperedges（92,400 in / 49,578 out，chunk id 已统一为 `docs_<文件名>_<实体>` 规范命名空间），合并后 `graph.json` 2,005 nodes / 4,843 edges / 155 communities / 41 hyperedges，manifest 183 行，cost.json 累计 4 次运行（355,242 in / 174,969 out）；`GRAPH_REPORT.md`、`graph.html` 与 `.graphify_labels.json`（155 条标签：151 条沿用、4 条派生）已按最终版重生成。
- 图差异（上一版 → 第一轮 → 最终）：nodes 2,061 → 2,034 → 2,005、edges 5,046 → 4,921 → 4,843；第二轮相对 2,034 版新增 237 个节点、移除 266 个（document 110→38、concept 271→329），属 27 篇文档整体重抽取后的归类与粒度变化，非漏抽（27 篇每篇均有产出节点，整文件归零仅限两个已删源文件）。首轮 −27 触发 #479 收缩保护后经核对按合法重抽取 `force=True` 写盘。
- 文档（含审计修正）：中文 14 篇（板级、媒体、器件、框架、用量、配网、手机控制、语音控制、资源生命周期、烧录与验收、摄像头、界面、构建与素材、显示与旋转中需改者）+ `docs/notes/待办与已知问题.md`，英文 10 篇（board、media、components、usage、framework、provisioning、mobile-control、voice-control、flashing-and-acceptance、camera）已按源码核对更新：模块掩码与门控启动链、`board_init(media_module)`、SD 挂载归 `board_sd.c`、七入口菜单（横屏 4+3 / 竖屏 2×4）、验收 A/B 表与 PSRAM 数字、七枚图标。README/CONTEXT/LICENSING 等上一轮已同步的内容未重改。
- 交接：`HANDOFF.md` 已更新（updated 2026-10-21 01:00：§6 文档同步标完成、图标 5 枚→7 枚、持久化口径补模块掩码 `mods`）。
- 固件与设备状态未变：上一轮 SD 顺序修复编译通过但未烧录，本轮未再编译。Modules 页触控、全功能、视频播放与语音排查等实机验收仍未做。
- 未做：README 静态预览图仍为五枚图标的旧截图（需重摄）；`docs/notes/待办与已知问题.md` 的历史归档未动。

## 上一轮：SD 共享 SPI 初始化顺序修复（2026-10-20，历史）

- 用户范围：修复 SD 挂载逻辑并编译，不烧录；本轮修改未提交。
- 原顺序先向 LCD 发 SPI 指令，后在媒体任务挂载 SD，违反 ESP-IDF `sdspi_share.rst` 的共享总线启动要求。
- 新顺序：读取模块掩码 → `board_init(media_module)` → 初始化 SPI、保持片选高 → 媒体启用时由 `board_sd.c` 挂载 SD → LCD 通信 → 后续媒体任务复用挂载并扫描。媒体全关时跳过挂载，失败保留重试、片选置高、不格式化。
- 代码与规范自查：单一挂载所有者、启动阶段与媒体重试不并发、仅成功后缓存卡指针；原媒体扫描和模块开关行为保留。构建通过不代表挂载实机验收通过。
- 后续需在获授权烧录后验证：插卡断电冷启动、缺卡启动及重试、全部媒体模块关闭。旧日志的超时/无效响应不能证明当时无卡。
- 本轮无临时检验文件或后台进程；固件保留于 `build/box3_template.bin`。

## 上一轮 Modules 验证记录（历史）
"本轮（功能模块开关 / Modules 页）：`ninja -C build`（SDKCONFIG=build/sdkconfig.integration）exit 0、0 warning / 0 error；`box3_template.bin 0x2c5c80`（factory 4 MB 余 31%）；`assets/icons/make_icons.py --check` 七枚图标均 current；烧录 COM11 四镜像全部 `Hash of data verified`。正常启动：`Menu ready: modules=0x3f`、`Speaker ready at 44100 Hz`、无 panic/WDT，`Free PSRAM heap: 8141304`。另烧一版强制全模块关闭的验证固件：日志依次 `Wi-Fi skipped: Setting and Plans are disabled`、`Media skipped: Gallery, Video, Audio and Camera are disabled`、`Plan monitor skipped: Plans is disabled`，随后 `Menu ready` 正常，`Free PSRAM heap: 8371328`（较正常版 +230,024 B ≈ 225 KiB）；验证后已恢复最终镜像并重新烧录。两次抓取期间 SD 卡未挂载（当时记录归因为无卡，但未证实；见本轮 SD 初始化顺序修复）。未运行：宿主 `tests/`（本机无 C 编译器）；Modules 页触控开关与 `Restart now` 的实机操作验收（需人点屏）。"

# 功能模块开关（Modules 页）历史记录（2026-10-19）

需求：主菜单新增一个图标，进入后选择其他图标对应功能是否启用；关闭的模块在下次启动时不再初始化，以减少常驻占用。

用户确认的决定：
- 六个模块都可关（含 Setting）；Modules 图标自身常驻、不可关。
- 开关写入 NVS，下次重启生效；页面底部提供 `Restart now`，点击后先同步保存再重启。
- 关闭的图标从主菜单隐藏，菜单按剩余图块重排。
- 门控按后端分组：Setting 与 Plans 都关 → 跳过 `wifi_init()`；Gallery/Video/Audio/Camera 全关 → 跳过 `media_start()`；Plans 关 → 跳过 `plan_monitor_start()`。单个媒体页关闭只隐藏入口，四个媒体页仍共用一个媒体任务。
- 页面标题 `Modules`，新图标为绿色滑杆，界面文字沿用短英文。

实现要点：
- `components/settings_store`：`settings_t` 增 `uint32_t modules`（`settings_module_t` 位；NVS `box3_set/mods` u32，默认 0x3F，旧库无该键时保持默认）；新增阻塞式 `settings_store_save_now()`（清空待写快照、等工作线程退出后同步保存，避免重启前被旧快照覆盖）。
- `main/main.c`：读取设置后按掩码条件执行 wifi/media/plan 三步，跳过时打印 `Wi-Fi skipped…` / `Media skipped…` / `Plan monitor skipped…`；voice/remote/ui 始终启动。
- UI：`ui_menu.c` 七入口（模块过滤 + Modules 常驻），横屏单行或两行（全开 4+3）、竖屏两列最多四行的动态布局；新增 `ui_modules.c`（六个开关、提示、`Restart now`）；`ui_widgets.c` 导出 `ui_switch_style()` 供 Setting/Modules 共用；`ui_home.c` 在无媒体模块时灰显语音开关并显示 `Needs a media module`、Storage 显示 `SD off`；`ui_shell.c` 持久化快照包含掩码、语音/手机请求自动进 Audio 页前检查 Audio 模块、开机断言七枚图标。
- 素材：`assets/icons/source/modules.png`（本仓库绘制的白色三滑杆，96×96）+ `make_icons.py` 新增 TILES/ICONS 项；`icon-modules.rgb565a8` 13068 B，`EMBED_FILES` 与 `ui_start()` 断言同步。
- 文档：README(zh/en)、`docs/框架.md`、`docs/界面.md`、`docs/构建与素材.md`、`assets/LICENSING{,.zh-CN}.md`、`CONTEXT.md` 及对应英文分册、`docs/{摄像头,en/camera}.md` 菜单表已同步。

验证与边界：见 front matter 的 verify。未做：Modules 页触摸操作与重启后图标隐藏/重排的屏幕确认（需人点屏）；视频/音频既有验收与语音排查不受影响，仍未完成。设备上原有的语音排查探针固件已被本轮镜像覆盖。

# 视频播放页与调度优化（2026-10-18，上一轮）

## 2026-10-18 视频解码调度优化

- 用户确认声音连续与同步优先，允许跳过来不及显示的帧。`video.c` 改用跨 `LIST rec` 的共享时间轴、动态 JPEG 解码预算、低音频水位立即补数据、过期帧跳过及暂停时间补偿；不支持的音轨按纯视频播放。
- 软件 PCM 保留量为近期解码成本 + 10 ms，最多 150 ms；预读另留 100 ms 给未计入软件 FIFO 的输出暂存区和 DMA，避免慢帧后再也无法满足解码门槛。它不是精确 DAC 播放时钟，实际同步误差仍待测。
- `picture.c` 每帧诊断日志降 DEBUG；中英文媒体文档已同步。保留之前已有改动与诊断材料；本轮未创建临时脚本或日志。
- 本轮 verify：固件目录执行 `ninja -C build` 退出 0，修改源文件无编译 warning/error，镜像 `0x2c2140`，factory 余 31%；相关 diff 空白检查通过。受限环境的工具链启动曾报 WinError 623，经批准在沙箱外编译成功。
- 收尾：临时计时探针全部移除（`picture.c` 的每帧诊断日志随探针一并删除，不再有 `box3_probe` 输出）。为开 `-O2` 修掉 3 个文件里只在 `-O2` 下暴露的 `-Werror` 告警：`media.c` 文件名拷贝加精度、`usage_store.c` 6 处 `strncpy` 换成必定终止的定长拷贝、`wifi_portal.c` 链接符号 `-1` 改经 `uintptr_t`、`ui_wifi.c` SSID 加 32 字节精度。已烧录 COM11（四镜像哈希通过）并复位启动：无 panic/WDT，日志无 PROBE。
- 未运行播放行为的量化验收：抓取窗口被用户中断，未采到优化后的帧率/音频数据。待设备验证：25 fps PCM/MP3 交错 AVI、嵌套 rec、暂停恢复、慢帧后恢复、声音连续性与音画误差。

## 2026-10-18 视频播放（初始功能：选片 / 出声 / 暂停）

需求与决策：新增视频播放，且**不**在 Gallery 里恢复 Pics/Video/Text 模式切换，改为**主菜单第 6 格独立 Video 页**（当时为六格；现为七格，增加 Modules 入口，见 2026-10-19 记录。取舍与后果记入 `docs/adr/0001` 的第三条追加决定）。

- 媒体层（唯一硬缺口）：`media.h`/`media.c` 新增 `media_view_set_mode(media_view_t)`（直接置模式、不入队；切到 VIDEO 时按当前索引起播）与 `media_view_info_t::name[64]`（当前文件名副本，在 `command_mux` 下从目录表拷出）。`media_view_cycle()` 仍未恢复。
- UI 层：新增 `components/ui/src/ui_video.c`（整屏黑底、自持 40 ms 定时器换帧、左上角 36×36 触摸返回、底部状态行 `文件名 n/N`，非播放态改显 `detail`）；`ui_priv.h` 加 `PAGE_VIDEO=9` 与 `UI_VIDEO_REFRESH_MS`；`ui_state.c` 加 case；`ui_shell.c` 的 K0/K1/K2 分派加 Video 分支（照 Audio 的"按下沿直接触发、无长短按"先例）、`ui_show_page()` 的 halt 条件改为放过 Gallery 与 Video；`ui_gallery.c` 进页显式声明 `MEDIA_VIEW_PICTURE`（模式是全局的）。
- 素材：新增 `assets/icons/source/video.png`（本仓库绘制）与 `icon-video.rgb565a8`（13068 B）；菜单 3+2 → 3+3（竖屏仍 2×3；当时为六格，现为七格：横屏 4+3、竖屏 2×4）。
- 文档：`媒体.md`/`en/media.md`（入口、`media_view_set_mode` 行、40 ms 刷新、ffmpeg 转码模板）、`界面.md`/`en/ui.md`（新增 Video 小节与按键表）、`构建与素材.md`/`en/build-and-assets.md`、`框架.md`/`en/framework.md`（块 14）、`README`/`README.zh-CN`、`assets/LICENSING{,.zh-CN}.md`、`docs/notes/待办与已知问题.md`（§2#2 收口、§3#1 解阻塞、§6）、`CONTEXT.md`、本文件。

验收素材（工作区级、不入库）：`.artifacts/video-feature/make_sample_avi.py` 生成 `sample-320x240.avi`（320×240、25 fps、6 s、单声道 44.1 kHz PCM）。拷到卡上 `/VIDEO/` 即可实机验收。

**未做**：真机烧录与验收（未获授权）；宿主回归（本机无 C 编译器）；Text 入口（维持不做）；进度条 / 拖动 / 循环 / 独立音量 / 播放列表（按决策不做）。

## 下一步（视频轮，历史）
1. 实机验收视频：把 `.artifacts/video-feature/sample-320x240.avi` 拷到卡上 `/VIDEO/`，进 Video 页看"每帧更新、有声音、K0 暂停/继续、K1/K2 换片"；顺带确认菜单六格与竖屏 2×3 排布（当时布局；现为七格 / 竖屏 2×4）。
2. 需要留档时再提交本轮改动（当前工作树未提交，含 `6e3ba7e` 的语音探针提交）。
3. 语音探针提交 `6e3ba7e` 的收尾仍挂在工作区级 `HANDOFF.md` §6。

## 前几轮记录（整合上板、审查修复与文档精简）

### 仓库布局（2026-10-16 变更）
- 本地只有一个仓库：`<workspace>/.git`（无远端），只跟踪 `00-build/box3_template/` 的源码；`build/`、`sdkconfig`、`managed_components/` 等仍被排除。审查后的防御代码精简与文档同步已入库：`5a1d25b`（refactor，5 源文件 +1/−13）+ `09567ed`（docs，8 文档 +48/−45），本文件基线单独提交；工作树干净。
- 原固件仓库的 `.git` 移到 `<workspace>/.backup/box3_template-git-20261016-preabsorb/`（原 HEAD `c85f0dd`、main `cf92475`）；完整历史在 `.backup/box3_template-20261016-preabsorb.bundle` 与 GitHub `KeS1Ke/ESP32-BOX3`。
- 本地与 GitHub 已分叉且路径不同（源码多了 `00-build/box3_template/` 前缀）：要再推 GitHub，要么重新 clone，要么把上面那份 `.git` 还原回子目录（推之前先确认）。
- 另一 agent 的改动分两次入库：`a5ad5c8`（内存相关快照；对照 GitHub `cf92475` 的差异见 `.artifacts/absorb-20261016/gpt-wip.patch`）与 `87ccfcf`（订阅配置一轮）。

## 2026-10-16 审查修复（`418ce67`，基于 f04e189）
- OCR 审查 `a5ad5c8..HEAD` 后的三项修复：① 订阅密钥正文传输超时改回 408（remote_control.c、remote.html 及两个测试补用例）；② `run_remote_tests.py` 支持 `CJSON_SRC` 覆盖 cJSON 源（无 IDF 也可跑）；③ 删除 wifi 死代码链：`wifi_plan_portal.c`、`wifi_plan_key_register/handle/handler_t/form`、`WIFI_CMD_PROV_NEW_SESSION`/`wifi_prov_new_session`、`wifi_form_get`/`wifi_urldecode`、`BODY_BUDGET_MS`（删 1 文件改 7 文件）。
- 文档同步：`用量.md`、`en/usage.md`（门户端点章节改为退役说明）、`手机控制.md`、`en/mobile-control.md`（接口表补 `/api/plans`、408 语义、测试前提）、`tests/README.md`、本文件。

## 2026-10-17 审查后防御代码精简 + 文档同步（`5a1d25b` / `09567ed`，基于 5119922）
按 karpathy 准则清理「按当前调用方可证明不可达」的防御性代码（+1/−13，5 文件）：
- `usage_store.c`：`usage_store_set_key` 删同函数内的重复 `len > USAGE_API_KEY_MAX` 复检（顶部 `key_len_ok` 已保证）；`usage_store_mask_key` 删 `cap < 2` 早退与 `"****"` 极小缓冲回退分支（两个调用方 cap 恒为 17，剩余两分支仍按 cap 写界）。
- `plan_monitor_info` / `remote_control_status` / `wifi_get_status` / `wifi_prov_get_status`：删 `if (!out) return;` 静默忽略守卫（全库 16 处调用点均传局部地址；与同族 `wifi_request_status`/`wifi_scan_status` 的无守卫风格一致）。
- 评估后保留：`remote_parse`/`opencode_go_parse_body` 入口 NULL 检查（纯函数信任边界，前者被 test_remote_protocol.c 断言）；`opencode_go_fetch` 的 key 长度/截断三层守卫（TLS 路径）；`usage_store_set_key` 的第二层校验与 `memchr`（跨模块 NVS API 契约）；`plan_control fetch()` 的 `has_key` 守卫（可被 CLEAR 竞争窗口触发，非死代码）；`command`/`plan_change` 二次 `authorized`（TOCTOU 安全意图）；全部 `secure_zero` 擦除。范围限本轮审查深入覆盖的 remote_control / plan_monitor / wifi 链路。
- 同轮文档同步（`界面.md`/`en/ui.md`、`配网.md`/`en/provisioning.md`、`框架.md`/`en/framework.md`、`README.md`/`README.zh-CN.md`，均逐条对源码核实后改写）：① 框架启动链七步→九步（并入 mermaid、fail-soft 清单、模块表补 `remote_control`/`resource_guard`、分层允许头补 `remote_control`）；② 界面 Wi-Fi 页改写为开关/Scan/Forget/密码键盘+K1K2K0 现状（旧“Set up Wi-Fi／无键盘／K0 配网开关”段落描述的是已删除的旧 UI），Usage 段删去 Set key/Clear（设备端仅有 Refresh，脚注指向手机控制），连线是 `Connection failed. Select network and retry password.` 等 ui_wifi.c 实文；③ 配网文档删除"Plans→Set key 扫码填钥"整章（ADR 0002 前留存），改为退役说明，`/connect` 契约从 202/403/400/409/413 改为固定 410，Host 校验范围改为 `/`、`/scan`（`/status` 无校验），portal.html 描述改为单说明页，2026-10-14 验收句标注为历史；④ README 地图补 `手机控制`/`Phone control` 分册行、配网行改为退役表述、启动链句补语音/手机控制。全部残留锚点 grep 复核：仅存于历史归档与新写的退役说明。

## 目标
把 GitHub `KeS1Ke/ESP32-BOX3` 的 PR #9–#12 合并进本地工作目录、编译、烧 COM11，按用户要求停掉临时探针，再推送分支、更新 main、关闭四个 PR，最后把源码并入工作区根仓库。

## 进度
- [x] 整合：`integration/pr-9-12` 在 `88d3778`(#9+#10+#11) 之上依次并入 #10 `d4224e6`、#11 `82ee87b`、#12 `2081c49`；四个 PR head 均为 HEAD 祖先。回滚点 `backup/pre-pr12-20261016`(`88d3778`)。
- [x] 编译 `Project build complete`（0 warning / 0 error，`.artifacts/pr12-merge/build-integration-pr9-12.log`）→ 烧录 COM11（四镜像哈希通过）→ 启动复验。
- [x] 停掉临时探针 `memory_probe`：删 3 个 include、函数体与 `lv_timer_create` → 重编（map 无该符号）→ 重烧 → 26 s 日志 `PROBE` 0 次。
- [x] 交接文档提交 `212bd2b`；推送 `integration/pr-9-12`；main `40e4490` = 集成分支 + 未推送的 2026-10-14 模拟器清理 `bf4354e`（13 文件解冲突），再并入 `c85f0dd` 得 `cf92475`。
- [x] PR #9–#12 全部关闭（#9/#10 由 GitHub 自动判为 merged，#11/#12 closed）。
- [ ] 听音 / 触摸 / 语音 / 手机配对 / 拍照未做真机验收。

## 阻塞与风险
- **GPT 的 memory-fix 未评审**：8 modified + 2 untracked，18:06–18:09 写入，内容已随并入快照入库；采纳与否待定。探针原样备份 `.artifacts/pr12-merge/probe-removed-20261016.patch`。
- 无凭据开机时音频起不来（`i2s_alloc_dma_desc` 失败、每 2 s 重试）；GPT 的内存改动可能改变余量，需重验。
- Wi-Fi 仍 `reason 201` 重试（既有问题，与本轮无关）。
- 文档漂移遗留：`assets/LICENSING*.md` 的素材描述未复核；`框架.md`「审核分块对照」表缺 voice_control / remote_control / resource_guard 条目（块号沿用历史编号，未代拟）。

## 边界
- 不动 `.backup/` 与既有交付物；不改回双仓库布局，除非要推 GitHub。
- 构建优先 `ninja -C build`（`idf.py` 在受限沙箱下会因 asyncio 命名管道被拒）；烧录只用 esptool + `@flash_args`。
- 本机 git 直连 `github.com:443` 不通，需走系统代理（`git -c http.proxy=http://127.0.0.1:<系统 ProxyServer 端口>`）。

### 整合轮的下一步（历史）
1. 决定 GPT 的内存改动是否保留、是否重跑相关宿主测试。
2. 真机验收：听音、触摸、语音四指令、手机配对、拍照、并发内存。
3. 复核 `assets/LICENSING*.md` 的素材描述；决定 `框架.md` 审核分块对照表是否补三个新组件条目。

### 整合轮验证记录（历史）
| 项 | 命令或位置 | 结果 |
|---|---|---|
| 编译 | 仓库根 `ninja -C build` | exit 0；`box3_template.bin 0x2c2590`，app 分区余 31% |
| 探针是否入镜像 | `build/box3_template.map` 搜 `memory_probe` | 无 |
| 烧录 | `build/` 下 esptool `write_flash @flash_args` | 4 镜像全部 `Hash of data verified`，exit 0 |
| 启动 | `.artifacts/pr12-merge/boot-noprobe.log` | `App version 63321f1-dirty`；`Menu ready`；`ES8311 online`；`Speaker ready at 44100 Hz (371 ms output buffer)`；SD 11 音频/2 图/1 视频；`PROBE` 0 次；无 panic / 看门狗 / DMA 失败 |
| 内存 | 同上日志 | `internal free=265663 largest=172032`（提升来自 GPT 的内存改动，未单独评审） |
| 合并是否改 C 行为 | `git diff integration/pr-9-12 40e4490`（4 个 UI 源文件） | 无差异 → 已烧录固件的 C 行为不变 |
| 推送 | `git push origin integration/pr-9-12 main` | `1cd3683..cf92475` 快进；PR #9–#12 关闭 |
| 仓库并入 | 根仓库 `a5ad5c8` | 199 个文件入库；`build/`、`sdkconfig`、`managed_components/` 被排除；工作树干净 |

# 历史归档

细节移到 `docs/notes/state-archive.md`（原样保留，不代表本轮重跑）。三轮摘要：

- **2026-10-16 02:05 Forget 后配网失效修复**（已并入 WIP `db04995`）：UI 按当前视图选 `PROV_STOP` / `PROV_NEW_SESSION`；`wifi_prov_new_session()` 恢复会话可见性并清零失败计数；`wifi_forget()` 清驱动 RAM 里的 STA 凭据。
- **2026-10-15 Setting 页面 + 整合固件音频修复**：Home 改 Setting、齿轮图标；I2S 全双工 DMA 回归用 TX/RX 各 4×512 修复；根 `CMakeLists.txt` 修 esp-sr 2.0.1 空格路径（managed_components 保持上游原版）。
- **2026-10-15 审计修复**：GBK 列主序转行主序、Audio 标题早退、摄像头退避降频、中英文文档对齐；`tests/run_audit_regressions.py` 与 FIFO 契约测试通过。
