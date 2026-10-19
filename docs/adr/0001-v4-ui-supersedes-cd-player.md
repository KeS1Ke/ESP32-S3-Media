# ADR 0001 — v4 观感取代 CD 播放器页，Gallery 模式入口暂缺

- 状态：已采纳；2026-10-11 追加决定（见文末）取代了「缓解」一节
- 日期：2026-10-08（追加决定 2026-10-11）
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
- 缓解（2026-10-11 已被取代，见下）：`media_view_cycle()` 与 View 模式分支代码都还在（`components/media/src/media.c`），补一个键位或触摸绑定即可恢复；未补之前，Video/Text 属于已知不可达功能。

## 替代方案

1. 不合并 v4，保留 CD 播放器页 —— 否决：所有者选择了 v4 观感，且 v4 还携带媒体加固与模拟器构建。
2. 合并但保留模式按钮（在 v4 布局里加一个控件）—— 未采纳：与"整屏无控件"的 v4 Gallery 设计冲突。
3. 合并并立刻补模式入口 —— 当前未做，记为待办（见 `docs/notes/待办与已知问题.md` §2 第 2 条「Gallery 的 Video/Text 入口」）。

## 为什么值得单独记录

难以逆转（已合并 + 已烧录，revert 会连带丢掉四页 v4 改动）、令人意外（合并本身显示为 `clean`，看不出会少两项功能）、真实取舍（观感统一 vs 保住 CD 播放器页与三个视图模式）。

---

## 追加决定（2026-10-11）：删掉无人引用的死通道与死素材

上面「缓解」把 `media_view_cycle()` 和像素标题通道留作恢复路径。2026-10-11 的决定是**不再保留**，理由：这两条通道在 v4 之后没有任何调用者，却仍在每次换图时空转渲染（`publish_view_title()` 会读 SD 卡与字库画一整条标题，画完直接丢掉），并占用两块 PSRAM 标题缓冲（`view_title[0]/[1]`，各 320×16×2 B）。

1. 删除 Gallery 像素标题通道：`media_view_cycle()`、`media_view_title_copy()`、`title_copy_pixels()`、`publish_view_title()` 及其 5 个调用点、`view_title[0]/[1]` 与配套的 `view_title_*` 发布变量、`ui_view_title_buf`、`text_draw_title()`；`media_view_info_t` / `media_audio_info_t` 里随之失去读者的 `title_id/title_pixels/title_w/title_h/title` 字段一并去掉。
2. 删除 `assets/vinyl/*`（8 个文件，约 175 KB）与 `simulator/shots_v3|shots_v4`（10 个 PNG，约 348 KB），并同步 `assets/LICENSING*.md` 与 README / docs 里的引用。
3. 删除其余零读者代码：`media_ready()`、`text_files_close()`、`mp3_stream_shared()`、`ui_icon_button()`、`ui_button_set_text()`、`board_lcd_io()`，以及只被 `NULL` 写入的 UI 全局量（vinyl stub 符号与 v4 前的 Gallery 控件）。

后果：
- 好：固件不再为空转的标题条读卡与渲染；PSRAM 少两块标题缓冲；代码与素材各减一块无人维护的面积。
- 代价：`media_view_cycle()` 不再存在，**恢复 Video/Text 入口需要先把模式切换函数写回来**；实现可按 git 历史（本决定之前是 `5d12be6`）取回，检索时用 `git show 5d12be6:components/media/src/media.c`。
- `media_view_step()` / `media_view_page()` 仍在，Gallery 的 K1/K2 翻页与 TEXT 分页不受影响；未变的仍是「Video/Text 没有入口」这一条已知缺口。

---

## 追加决定（2026-10-18）：Video 用独立页，不恢复 `media_view_cycle()`

恢复视频播放时没有走上面那条"把模式切换函数写回来"的恢复路径，而是：

1. 媒体层新增 `media_view_set_mode(media_view_t)`：直接置模式（不入队），切到 VIDEO 时按当前索引起播；`media_view_info_t` 增加 `name[64]`（当前文件名的副本，UI 用来显示选中的是哪一段）。
2. UI 新增独立 Video 页（`PAGE_VIDEO`、`components/ui/src/ui_video.c`）与主菜单第 6 格图标；Gallery 进页显式声明 `MEDIA_VIEW_PICTURE`，把共享的视图模式抢回来。
3. 交互按已删除的旧按键分派表：K1/K2 选片（**选中即播**，沿用媒体层 `media_view_step()` 的既有语义）、K0 播放/暂停、左上角触摸块返回；不恢复 `media_view_cycle()`，也不恢复像素标题通道。
4. Text 维持"不做"。

## 后果

- 好：Gallery 的"整屏无控件"设计前提不动，传输语义（含触摸返回、文件名与状态行）放进自己的页面；不需要把 2026-10-11 删掉的标题通道带回来；`media_view_step()` / `media_view_play_toggle()` 这两个此前没有调用者的接口第一次被用上。
- 代价：多一个页面、一枚图标素材（`assets/icons/source/video.png`，为本仓库绘制）和一处共享状态约定——**视图模式是全局的**，所以每个占用它的页面进页都要声明自己的模式，漏掉就会串页。
- 检索提示：`media_view_cycle()` 这个名字仍然不存在，不要再按它查找；Video 的入口是菜单第 6 格，状态见 `docs/notes/待办与已知问题.md` §2 第 2 条与 §6。
