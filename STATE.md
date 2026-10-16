---
updated: "2026-10-16 02:05 +08:00"
base_commit: 88d37785531c3fb6a48e83264403fb1b9f4d3abd
verify: "修复“Forget 后新的 Set up Wi-Fi 无效”：构建通过、COM11 完整烧录四镜像哈希校验通过；探针真机对照（PROV_START 无效 / NEW_SESSION 生效、forget 清空驱动内 SSID、门户 GET / 与 /scan 均 200）见 .artifacts/wifi-forget/verify_fix2.log；清理探针后 final_boot.log 启动 Menu ready。UI 触摸路径未实机点按，需用户复验。"
---

# 当前交付：Forget 后重新配网失效修复

用户报告：选择 Forget 后，新的 Set up Wi-Fi 无法正常工作。

- 根因（两层状态不一致）：`wifi_prov_get_status()` 的 `WIFI_PROV_DONE` 既是“STA 已连上”也是“热点仍开着”的状态——成功配网后热点会继续开到密钥提交窗口结束，而屏幕已离开配网页。此时按 Set up：旧代码发 `WIFI_CMD_PROV_START`，命中 `wifi_prov_start()` 的“已开则只重置计时（同一会话）”快路径，既不轮换 token 也不改状态，界面永远不进配网页（“点了没反应”，每次点击还把倒计时续 300 s）。
- 修复（3 文件，均未提交）：
  - `components/ui/src/ui_wifi.c`：`do_setup_toggle()` 改为按当前视图判定——配网页=Stop 发 `PROV_STOP`，普通页=Set up 发 `WIFI_CMD_PROV_NEW_SESSION`（无会话时等价新建）；`do_forget()` 清掉遗留的 “Wi-Fi saved…” 提示。
  - `components/wifi/src/wifi_prov.c`：`wifi_prov_new_session()` 在有会话时除轮换 token/重置倒计时外，还把会话重新变为可见（状态回 `WAITING`/`CLIENT`，`CONNECTING` 不动），并清零 `s_bad` 与 `s_stop_req`；失败提交满 5 次的终态由 `FAILED`（含义=热点仍开）改为 `OFF`，避免配网页卡死且与既有提示 “Hotspot closed after too many failed tries.” 对齐。
  - `components/wifi/src/wifi.c`：`wifi_forget()` 在断开的同时用空配置清掉驱动 RAM 里的 STA 凭据（`WIFI_STORAGE_RAM`）。
  - `components/wifi/include/wifi.h`：仅更新 `wifi_prov_new_session()` 注释，接口签名未变（未改枚举、未加字段）。
- 真机对照（`.artifacts/wifi-forget/verify_fix2.log`，临时探针，已移除）：注入驱动 SSID `PROBE-CFG-TEST` → forget 后 `drv_cfg_ssid=""`；把会话强制成 DONE（热点仍开）后 forget，`PROV_START` 后状态仍为 `DONE`（复现“点了没反应”），`PROV_NEW_SESSION` 后状态变 `WAITING`、倒计时 299、热点密码仍在屏上可扫，门户 `GET /` 与 `GET /scan` 均 200。
- 正式固件（无探针）：应用 2,891,152 B（4 MiB 分区剩余 31%），app SHA256 `d6e00acc9f4505f81d817524b17bcd54a16b6c702a40e861d479f7dd301b5773`；已烧 COM11，四段 `Hash of data verified`。

## 复现与剩余边界

- 构建：`idf.py --no-ccache -D SDKCONFIG=build/sdkconfig.integration build`（先设 `IDF_PYTHON_ENV_PATH`；在 Git Bash 里跑 powershell 需先 `Remove-Item Env:MSYSTEM`，否则 export.ps1 拒绝）。
- 串口复位采集：`DtrEnable=$false` 后脉冲 RTS 并 `setDTR($dtr)` 回写（Windows usbser 需要这次 DTR 回写，否则电平不生效）；脚本 `.artifacts/wifi-forget/serial_capture.py`。
- 本轮未提交、未推送。工作树的 `components/media/src/audio_out.c` 等上一轮改动原样保留。
- **本轮未修（相邻问题，有实证）**：无凭据开机时配网热点先起，内部 RAM 只剩约 16 KB/free 15.9 K、largest 7.4 K，I2S DMA 分配失败（`I2S start failed` 每 2 s 重试，`final_boot.log:131`）；有凭据（不占 AP/门户内存）时音频正常。Forget 后恰是这一状态，属既有内存余量问题，与本次修复无关。
- **本轮未修（竞态，低概率）**：`wifi_dns_start()` 以 `if (s_task) return ESP_OK;` 短路，若上一会话 DNS 任务晚于 `wifi_dns_stop()` 的 1 s 仍未退出，第二次配网的 DNS 劫持会静默缺失（强制门户不弹窗，手工访问 192.168.4.1 仍可用）。
- UI 触摸/按键路径未做真机点按验证（无自动化输入手段）；探针验证覆盖的是 UI 发出的同一条命令序列与状态快照。手机实机配网顺带待用户复验。
- 真机启动见 `Menu ready`、门户 `BOX3-C378`；仍无凭据（探针未保存任何网络），reason 201 观察与语音/摄像头并发验收照旧待安排。

# 历史：上一轮 Setting 页面与整合固件音频修复（保留原有结果，不代表本轮重跑）

- Home 标题改为 `Setting`，主菜单第一枚图标改用现有灰色渐变齿轮；移除 Display 方向卡片，状态行及设置项上移。自动旋转功能保留，内部 PAGE_HOME 路由不变。
- 图标生成器的五项菜单列表与固件顺序一致，齿轮资源校验通过（66×66 RGB565A8）。本次界面修改已烧 COM11，15 秒启动无图标尺寸错误、断言、DMA 分配失败或崩溃；实际页面观感未代替用户验收。

- 分支 `integration/pr-9-10-11`，该轮修改未提交、未推送；保留三个 PR 的整合结果。
- `audio_out.c`：TX/RX 各 4×512 帧 DMA，共约 16.7 KB；丢音监测共用 DMA 常量。单向缓冲约 46 ms，64 KB PSRAM PCM 环不变。
- 根 `CMakeLists.txt` 修正 esp-sr 2.0.1 的空格路径链接项；已撤销 managed_components 临时补丁，其 CMake 文件 SHA256 与上游 CHECKSUMS 一致，使用原版组件构建通过。
- 完整烧录 `0x0` bootloader、`0x8000` 分区表、`0x10000` app、`0x410000` srmodels，四段均 `Hash of data verified`；未擦除 NVS。
- 应用 2,891,088 B（4 MiB 分区剩余 31%），模型 3,703,659 B（6 MiB 分区）；app SHA256 `e854293de11b37315819b609c8f22767a1cc7b3126a1938d3b5bbacb94e096d1`。
- 最终设备运行正常入口 `88d3778-dirty`（ELF SHA 前缀 `841846929`），无临时诊断代码。启动见 `Menu ready`、`ES8311 online, id 83 11`、`Speaker ready at 44100 Hz`，SD 识别 11 音频/2 图片/1 视频。
- 听音验收：用户在本次 UI 修改前明确确认“播放和切歌正常”；未做长时间无丢音统计。
- 原 `sdkconfig` SHA256 未变；构建使用 `build/sdkconfig.integration`，内部保留池仍为 32768。

## 复现与剩余边界

- 工作目录：本仓库根；先激活 ESP-IDF 5.5.5，设置 `IDF_PYTHON_ENV_PATH` 为对应 Python 3.11 环境。
- 构建：`idf.py --no-ccache -D SDKCONFIG=build/sdkconfig.integration build`；通过标准 `Project build complete` 与分区容量检查。
- 完整烧录：`idf.py -D SDKCONFIG=build/sdkconfig.integration -p COM11 flash`；或在 `build` 下执行 `python -m esptool --chip esp32s3 -p COM11 -b 460800 --before default_reset --after hard_reset write_flash "@flash_args"`。
- 启动日志首次仅 RTS 脉冲未捕获启动，随后用 esptool `chip_id --after hard_reset` 的等价参数顺序复位并立即采集，20 秒验证通过；串口已释放。
- Wi-Fi 保存的 AP 仍 reason 201 重试，未在本轮修复。语音四指令/识别率、手机配对与控制、拍照存盘及 Wi-Fi+语音+摄像头并发仍待实际操作验收。
- 本轮验证限固件构建、分区容量、完整烧录、正常启动、用户听音反馈与相关 diff；未运行宿主测试/模拟器/全量回归。
- 无 Git 提交、推送或合并到 main；构建产物和原有回滚备份保留，本轮临时构建日志已清理。

# 历史：此前审计修复记录（保留原有结果，不代表本轮重跑）

# 目标

对照 2026-10-15 审计报告修复 8 项开放问题；base_commit 是本次修复对照的 main 基线，不是包含本文件修改的提交。

# 进度

- [x] Gallery/正文 GBK 列主序转行主序，与 Audio 共用转换函数。
- [x] Audio 标题复制在锁内按 last_id 早退，未更新时不复制 PSRAM 像素。
- [x] 摄像头空帧/异常帧退避；连续 10 次失败进入 ERROR 并降频，保留有效帧恢复。
- [x] 中英文构建/界面/框架文档与 CONTEXT、待办清单对齐当前树；旧模拟器集成测试明确标为不可运行。
- [x] 配网/用量中英文文档明确明文 NVS、实体信任边界与加密部署前提。
- [x] `python3 tests/run_audit_regressions.py` 与独立 FIFO 契约测试通过（命令见 `tests/README.md`）。

# 边界与待验收

- 变化的 Audio 标题仍在锁内复制，维持像素/尺寸/id 一致性；本次只消除未变化时的冗余复制。
- 默认仍未启用 NVS/flash 加密，分区与 eFuse 不变；安全项按审计建议完成风险披露，不表示已实现静态加密。
- 待 ESP-IDF 5.5.5 完整构建、分区大小检查与真机验收：GBK-only 中文名、Audio 静态/滚动/切歌/转屏、摄像头持续失败/恢复/退出。
- Gallery 的 Video/Text 入口仍未开放，见 `docs/adr/0001-v4-ui-supersedes-cd-player.md`。
- 2026-10-14 COM11 配网/密钥保存验收属于旧提交记录，不能作为本次固件的验证结果。
