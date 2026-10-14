---
updated: 2026-10-14
base_commit: ffcb310c196ff4c3e79ca287a421713da7760ccc
verify: "idf.py build; git diff --check"
---

# 目标

菜单固件源码（Home / Gallery / Audio / Camera / Plans）与 GitHub `origin/main` 一致。

# 进度与验收

- `ffcb310`：摄像头预览与拍照、Wi-Fi 热点配网、OpenCode Go 用量、Home 内自动旋转/强调色（NVS）、媒体命令队列。入口 `main/main.c`，菜单 `components/ui/src/ui_menu.c`。
- 2026-10-14 未重跑 `idf.py build` 与 `git diff --check`。

# 阻塞

- 无。

# 边界

- Camera、手机配网、真实 OpenCode API 没有真机验收记录。
- Gallery 固定 Pics；Video/Text 没有入口。
- 音量只在本次上电内存；ES7210 麦克风未接入。
- `build/`、`sdkconfig`、`managed_components/`、`.artifacts/`、`graphify-out/` 不入库。
