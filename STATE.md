---
updated: "2026-10-19 00:05 +08:00"
base_commit: 6e3ba7e
verify: "本轮（视频播放页 + 解码/显示/音频调度优化，本轮入库）：`ninja -C build`（SDKCONFIG=build/sdkconfig.integration，全局优化由 IDF 默认 -Og 改为 -O2，需先 export IDF 环境）exit 0、0 warning / 0 error，`box3_template.bin 0x2c2140`（factory 4 MB 余 31%；带探针的 -O2 版为 0x2c29d0）；临时计时探针已全部移除（components 下 `grep PROBE` 为 0，仅 third_party 命中同名子串）；`git diff --check` 通过。实机：COM11 四个镜像 `Hash of data verified`，复位后启动无 panic/WDT，日志无 PROBE 输出。未运行：宿主 `tests/`（本机无 cc/gcc，`run_*.py` 全部依赖 C17 编译器）；优化后的帧率/声音连续性量化验收（抓取窗口被中断，未采到数据）。优化前实测基线见 `.artifacts/video-feature/probe-baseline.log`：单帧 JPEG 解码 105 ms（max 190 ms）、LVGL handler 2.5–6 ms、LCD 总线 ~887 KB/s、走片 11 次/秒、显示 6–7 fps。"
---

# 当前状态：Video 播放页与调度优化已实机烧录（本轮入库）

## 2026-10-18 视频解码调度优化

- 用户确认声音连续与同步优先，允许跳过来不及显示的帧。`video.c` 改用跨 `LIST rec` 的共享时间轴、动态 JPEG 解码预算、低音频水位立即补数据、过期帧跳过及暂停时间补偿；不支持的音轨按纯视频播放。
- 软件 PCM 保留量为近期解码成本 + 10 ms，最多 150 ms；预读另留 100 ms 给未计入软件 FIFO 的输出暂存区和 DMA，避免慢帧后再也无法满足解码门槛。它不是精确 DAC 播放时钟，实际同步误差仍待测。
- `picture.c` 每帧诊断日志降 DEBUG；中英文媒体文档已同步。保留之前已有改动与诊断材料；本轮未创建临时脚本或日志。
- 本轮 verify：固件目录执行 `ninja -C build` 退出 0，修改源文件无编译 warning/error，镜像 `0x2c2140`，factory 余 31%；相关 diff 空白检查通过。受限环境的工具链启动曾报 WinError 623，经批准在沙箱外编译成功。
- 收尾：临时计时探针全部移除（`picture.c` 的每帧诊断日志随探针一并删除，不再有 `box3_probe` 输出）。为开 `-O2` 修掉 3 个文件里只在 `-O2` 下暴露的 `-Werror` 告警：`media.c` 文件名拷贝加精度、`usage_store.c` 6 处 `strncpy` 换成必定终止的定长拷贝、`wifi_portal.c` 链接符号 `-1` 改经 `uintptr_t`、`ui_wifi.c` SSID 加 32 字节精度。已烧录 COM11（四镜像哈希通过）并复位启动：无 panic/WDT，日志无 PROBE。
- 未运行播放行为的量化验收：抓取窗口被用户中断，未采到优化后的帧率/音频数据。待设备验证：25 fps PCM/MP3 交错 AVI、嵌套 rec、暂停恢复、慢帧后恢复、声音连续性与音画误差。

## 2026-10-18 视频播放（初始功能：选片 / 出声 / 暂停）

需求与决策：新增视频播放，且**不**在 Gallery 里恢复 Pics/Video/Text 模式切换，改为**主菜单第 6 格独立 Video 页**（取舍与后果记入 `docs/adr/0001` 的第三条追加决定）。

- 媒体层（唯一硬缺口）：`media.h`/`media.c` 新增 `media_view_set_mode(media_view_t)`（直接置模式、不入队；切到 VIDEO 时按当前索引起播）与 `media_view_info_t::name[64]`（当前文件名副本，在 `command_mux` 下从目录表拷出）。`media_view_cycle()` 仍未恢复。
- UI 层：新增 `components/ui/src/ui_video.c`（整屏黑底、自持 40 ms 定时器换帧、左上角 36×36 触摸返回、底部状态行 `文件名 n/N`，非播放态改显 `detail`）；`ui_priv.h` 加 `PAGE_VIDEO=9` 与 `UI_VIDEO_REFRESH_MS`；`ui_state.c` 加 case；`ui_shell.c` 的 K0/K1/K2 分派加 Video 分支（照 Audio 的"按下沿直接触发、无长短按"先例）、`ui_show_page()` 的 halt 条件改为放过 Gallery 与 Video；`ui_gallery.c` 进页显式声明 `MEDIA_VIEW_PICTURE`（模式是全局的）。
- 素材：新增 `assets/icons/source/video.png`（本仓库绘制）与 `icon-video.rgb565a8`（13068 B）；菜单 3+2 → 3+3（竖屏仍 2×3）。
- 文档：`媒体.md`/`en/media.md`（入口、`media_view_set_mode` 行、40 ms 刷新、ffmpeg 转码模板）、`界面.md`/`en/ui.md`（新增 Video 小节与按键表）、`构建与素材.md`/`en/build-and-assets.md`、`框架.md`/`en/framework.md`（块 14）、`README`/`README.zh-CN`、`assets/LICENSING{,.zh-CN}.md`、`docs/notes/待办与已知问题.md`（§2#2 收口、§3#1 解阻塞、§6）、`CONTEXT.md`、本文件。

验收素材（工作区级、不入库）：`.artifacts/video-feature/make_sample_avi.py` 生成 `sample-320x240.avi`（320×240、25 fps、6 s、单声道 44.1 kHz PCM）。拷到卡上 `/VIDEO/` 即可实机验收。

**未做**：真机烧录与验收（未获授权）；宿主回归（本机无 C 编译器）；Text 入口（维持不做）；进度条 / 拖动 / 循环 / 独立音量 / 播放列表（按决策不做）。

## 下一步（本轮）
1. 实机验收视频：把 `.artifacts/video-feature/sample-320x240.avi` 拷到卡上 `/VIDEO/`，进 Video 页看"每帧更新、有声音、K0 暂停/继续、K1/K2 换片"；顺带确认菜单六格与竖屏 2×3 排布。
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
