# 相机与媒体任务契约

本 PR 依赖 Home/Settings PR #7。主菜单为 Home/Gallery/Audio/Camera，page id 0..4 保留，Camera=5。

- LVGL 抓帧后复制到 UI 自有内存，立即 release；不把 HAL 像素长期绑定给 LVGL。宿主与 DVP 均拒绝未释放时再次 grab。
- UI 使用 media_camera_visible / media_camera_capture 发命令；媒体任务执行开关相机、still 抓取、JPEG 编码及 SD 保存。media_camera_info 是加锁的完成快照，不从后台访问 LVGL。
- 保存成功后由媒体任务追加图库目录项，使已有索引保持有效。
- SCCB 的读写/探测由 linker wrapper 参与 board_i2c_lock；只锁传输，不锁含延时的整段初始化。CMake 的 --undefined 保证 wrapper 成员进入固件。

验证：ESP-IDF 5.5.5 构建通过，应用 0x1b9c90 / 0x400000。宿主模拟器已随 `simulator/` 于 2026-10-11 移出仓库，当时的摄像头 harness 数字不再作数；未做真实 GC0308、GPIO45/46 冷启动验收。
