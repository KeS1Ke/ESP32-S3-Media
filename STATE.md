---
updated: "2026-10-16 19:15 +08:00"
base_commit: 212bd2b7fd5be8eacc4299f268897c226d4243fd
verify: "构建：仓库根 `ninja -C build`（build/ 已由 idf.py 配置）→ 期望 exit 0 且 check_sizes.py 报 app 分区有余量；已通过（bin 0x2c2590，余 31%）。烧录：在 build/ 下 `python -m esptool --chip esp32s3 -p COM11 -b 460800 --before default_reset --after hard_reset write_flash @flash_args` → 期望四段 Hash of data verified；已通过。启动：复位后抓 26 s → 期望 Menu ready / Speaker ready 且日志无 PROBE；已通过（.artifacts/pr12-merge/boot-noprobe.log）。推送后的合并未改 C 代码，本轮未重新编译。"
---

# 当前状态：PR #9–#12 整合已推送 main，设备仍跑 63321f1-dirty

## 目标
把 GitHub `KeS1Ke/ESP32-BOX3` 的 PR #9–#12 合并进本地工作目录、编译、烧 COM11，按用户要求停掉临时探针，再推送分支、更新 main 并关闭四个 PR。

## 进度
- [x] 远端一致性：`gh api` 逐 SHA 比对 `main`=1cd3683、#9=5150f42、#10=d4224e6、#11=82ee87b、#12=2081c49。
- [x] 整合：分支 `integration/pr-9-12`，在 `88d3778`(#9+#10+#11) 之上依次并入 #10 `d4224e6`、#11 `82ee87b`、#12 `2081c49`；四个 PR head 均为 HEAD 祖先。回滚点 `backup/pre-pr12-20261016`(`88d3778`)。
- [x] 编译：`idf.py --no-ccache -D SDKCONFIG=build/sdkconfig.integration build` → `Project build complete`，0 warning / 0 error（`.artifacts/pr12-merge/build-integration-pr9-12.log`）。
- [x] 烧录 COM11 + 启动复验（四镜像 `Hash of data verified`，未擦 NVS）。
- [x] 停掉临时探针 `memory_probe`：删 `components/ui/src/ui_shell.c` 的 3 个 include、函数体与 `lv_timer_create` → `ninja` 重编（map 无 `memory_probe`）→ 重烧 → 启动 26 s 日志 `PROBE` 0 次。
- [x] 交接文档提交 `212bd2b`（`STATE.md`、`CONTEXT.md`、新增 `docs/notes/state-archive.md`）并推送 `integration/pr-9-12`。
- [x] 更新 main：把 `212bd2b` 与 main 上未推送的 2026-10-14 模拟器残留清理 `bf4354e` 合并 → 合并提交 `40e4490`（13 文件解冲突，原则见该提交信息），`1cd3683..40e4490` 快进推送。
- [x] 关闭 PR #9–#12：`#9`/`#10` 由 GitHub 自动判为 merged，`#11`/`#12` 状态 closed；四者内容均在 `main` 中。
- [ ] 听音 / 触摸 / 语音 / 手机配对 / 拍照未做真机验收。

## 阻塞与风险
- **工作树 dirty**：GPT 的 memory-fix 实验占 **8 modified + 2 untracked**（`components/media/src/audio_out.c`、`components/media/src/media.c`、`components/resource_guard/src/resource_policy.h`、`components/ui/src/ui_shell.c`、`components/wifi/src/wifi_scan.c`、`sdkconfig.defaults`、`tests/run_{resource,voice}_tests.py`；新增 `tests/run_background_audio_tests.py`、`tests/run_scan_tests.py`），18:06–18:09 写入，未提交、未评审，且可能继续变化 → **不要在其上做集成、推送或全量验证**。
- 探针代码按用户要求删除，原样备份 `.artifacts/pr12-merge/probe-removed-20261016.patch`；需要复现实验可从该 patch 还原。
- `sdkconfig.defaults` 已被改（未提交）；`build/sdkconfig.integration` 未变，`sdkconfig` 未提交进仓库。
- Wi-Fi 仍 `reason 201` 重试（既有问题，与本轮无关）。
- 文档漂移：`docs/框架.md` / `docs/en/framework.md` 仍写“七步 / seven steps”，实际启动链已 9 步（`resource_guard_boot_report` → `board_init` → `settings_store_init` → `wifi_init` → `media_start` → `plan_monitor_start` → `voice_control_init` → `remote_control_init` → `ui_start`）。

## 边界
- 不推送 GPT 的未提交改动，不重写已推送历史；不动 `.backup/` 与既有交付物。
- 构建优先 `ninja -C build`（`idf.py` 在受限沙箱下会因 asyncio 命名管道被拒）；烧录只用 esptool + `@flash_args`。
- 本机 git 直连 `github.com:443` 不通，需走系统代理：`git -c http.proxy=http://127.0.0.1:<代理端口> …`。

## 下一步
1. 与 GPT 的 memory 改动对齐（是否提交、是否重跑宿主测试）。
2. 真机验收：听音、触摸、语音四指令、手机配对、拍照、并发内存。
3. 回写 `docs/框架.md` 的启动链步数，并处理 `assets/LICENSING*.md` 等文档漂移。

## 本轮验证记录
| 项 | 命令或位置 | 结果 |
|---|---|---|
| 编译 | 仓库根 `ninja -C build` | exit 0；`box3_template.bin 0x2c2590`，app 分区余 31% |
| 探针是否入镜像 | `build/box3_template.map` 搜 `memory_probe` | 无 |
| 烧录 | `build/` 下 esptool `write_flash @flash_args` | 4 镜像全部 `Hash of data verified`，exit 0 |
| 启动 | `.artifacts/pr12-merge/boot-noprobe.log` | `App version 63321f1-dirty`；`Menu ready`；`ES8311 online`；`Speaker ready at 44100 Hz (371 ms output buffer)`；SD 11 音频/2 图/1 视频；`PROBE` 0 次；无 panic / 看门狗 / DMA 失败 |
| 内存 | 同上日志 | `internal free=265663 largest=172032`（17:52 版 234K → 提升来自 GPT 的内存改动，未单独评审） |
| 合并是否改 C 行为 | `git diff integration/pr-9-12 40e4490`（4 个 UI 源文件） | 无差异 → 已烧录固件的 C 行为不变 |
| 推送 | `git push origin integration/pr-9-12 main` | `1cd3683..40e4490` 快进；PR #9–#12 均关闭或判 merged |

## 未提交
`git status`：8 modified + 2 untracked，全部属于 GPT 的 memory-fix 实验；交接文档已随 `212bd2b` 提交并推送。

# 历史归档

细节移到 `docs/notes/state-archive.md`（原样保留，不代表本轮重跑）。三轮摘要：

- **2026-10-16 02:05 Forget 后配网失效修复**（已并入 WIP `db04995`）：UI 按当前视图选 `PROV_STOP` / `PROV_NEW_SESSION`；`wifi_prov_new_session()` 恢复会话可见性并清零失败计数；`wifi_forget()` 清驱动 RAM 里的 STA 凭据。真机探针对照与固件 SHA 见归档。
- **2026-10-15 Setting 页面 + 整合固件音频修复**：Home 改 Setting、齿轮图标；I2S 全双工 DMA 回归用 TX/RX 各 4×512 修复；根 `CMakeLists.txt` 修 esp-sr 2.0.1 空格路径（managed_components 保持上游原版）。
- **2026-10-15 审计修复**：GBK 列主序转行主序、Audio 标题早退、摄像头退避降频、中英文文档对齐；`tests/run_audit_regressions.py` 与 FIFO 契约测试通过。
