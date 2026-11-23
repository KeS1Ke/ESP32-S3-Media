# ADR 0001 — 图标菜单与独立 Video 页取代旧 CD 播放器页

- **Status**: accepted

## Decision

主菜单采用全屏壁纸 + 图标图块（当前演进为六格 Material 3 布局），Audio 页采用精简播放卡片而非旧 CD 唱片播放器页，Gallery 保持整屏无控件且固定为图片模式（`MEDIA_VIEW_PICTURE`）。视频播放通过独立 `Video` 页（`PAGE_VIDEO` + `media_view_set_mode()`）提供入口，不再恢复 `media_view_cycle()` 或 Gallery 像素标题通道；`Text` 浏览维持不提供 UI 入口。

## Considered Options

1. **保留旧 CD 播放器页与 Gallery 模式切换按钮**：破坏主界面观感统一性与 Gallery 整屏无控件设计，且保留大量无读者的嵌入式唱片位图。
2. **恢复 `media_view_cycle()` 并复用 Gallery 页承载 Video / Text**：会迫使 Gallery 引入播放/暂停与文件名覆盖层，与整屏看图体验冲突。
3. **采用独立 `Video` 页并永久移除死通道与旧素材**（已采纳）：删除 `assets/vinyl/*`、Gallery 像素标题双缓冲与 `media_view_cycle()`，由 Gallery 与 Video 进页时各自显式声明共享视图模式。

## Consequences

- **收益**：消除每换图一次的空转标题渲染与两块 PSRAM 标题缓冲；Gallery 维持纯整屏看图，Video 拥有独立的播放/选片/音量交互。
- **代价与约束**：视图模式在媒体层是全局共享状态，所有占用画面框的页面（`ui_gallery.c`、`ui_video.c`）进页时必须显式调用 `media_view_set_mode()`，否则会串页；`Text` 解码器代码仍保留在媒体层但无界面入口。
