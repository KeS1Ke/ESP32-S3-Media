# ADR 0001 — v4 观感取代 CD 播放器页，Gallery 模式入口暂缺

- 状态：已采纳
- 日期：2026-10-08
- 相关：PR #4 `feat/ui-v4`（`098d416`）→ 合并提交 `9337ee4`；被取代的 Audio 页来自 `0dbf584`

## 背景

`main` 上同时存在两代 UI：

- Audio 页是 2026-10-07 重做的 **CD 唱片播放器**（`0dbf584`）：唱片图 + 传输键 + 音量滑杆，并新增 `assets/vinyl/*` 六个嵌入素材；Gallery 有 Pics/Video/Text **模式按钮**（`media_view_cycle()`）与像素曲名通道（`559058c`）。
- PR #4（v4）把四页重做成另一套观感：图标磁贴主菜单 + 用户壁纸、Gallery 整屏、Audio/Settings 精简版、实体键 K0/K1/K2 优先，并把已关闭 PR #1 的媒体加固、PR #2 的 Linux 模拟器构建一并带上。

PR 的分支**已包含** `0dbf584` 与 `559058c`（合并基 `4f1500e` = `main~1`），因此 GitHub 判定 `clean`：合并不会有冲突，也不会提示任何功能损失。

## 决策

接受 v4 观感作为唯一方向，合并 PR #4：

1. Audio 页改用 v4 精简页；CD 唱片播放器与 `assets/vinyl/*` 不再参与构建（`components/ui/CMakeLists.txt` 去掉六个 `EMBED_FILES`）。
2. 主菜单改用所有者授权的 `assets/menu-bg-*.rgb565` 壁纸 + 图标磁贴。
3. Gallery 改整屏、去掉触摸工具条；**暂不提供 Pics/Video/Text 的模式切换入口**。

## 后果

- 好：四页观感统一；菜单可用用户壁纸；固件 flash 净增约 191 KiB（4 MB `factory` 分区内，余量充足）；实体键可用；顺带修掉 `main` 上缺失的四项媒体加固。
- 代价：丢掉 CD 播放器页与像素曲名通道；`media_view_cycle()` 在合并后**没有调用者**，Gallery 锁在开机默认的 Pics，**卡上有 MJPEG / txt 也进不去**；`assets/vinyl/*`（约 175 KB）成为无人引用的死素材；README 截图与部分文档仍描述旧 UI。
- 缓解：`media_view_cycle()` 与 View 模式分支代码都还在（`components/media/src/media.c`），补一个键位或触摸绑定即可恢复；未补之前，Video/Text 属于已知不可达功能。

## 替代方案

1. 不合并 v4，保留 CD 播放器页 —— 否决：所有者选择了 v4 观感，且 v4 还携带媒体加固与模拟器构建。
2. 合并但保留模式按钮（在 v4 布局里加一个控件）—— 未采纳：与"整屏无控件"的 v4 Gallery 设计冲突。
3. 合并并立刻补模式入口 —— 当前未做，记为待办（见 `STATE.md` Q-002）。

## 为什么值得单独记录

难以逆转（已合并 + 已烧录，revert 会连带丢掉四页 v4 改动）、令人意外（合并本身显示为 `clean`，看不出会少两项功能）、真实取舍（观感统一 vs 保住 CD 播放器页与三个视图模式）。
