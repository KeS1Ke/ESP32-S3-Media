---
updated: 2026-10-15
base_commit: 1cd36833f47cb517e23d7e8b069939bfa72299a9
verify: "2026-10-15 宿主 C17 审计回归与 9 组 FIFO 契约通过，git diff --check 通过；当前环境无 ESP-IDF 5.5.5 工具链及连接的开发板，未构建/烧录本次固件。"
---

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
