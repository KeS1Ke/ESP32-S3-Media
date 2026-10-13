# Wi-Fi 后台命令与链接修复

本 PR 依赖摄像头 PR #5（包含 #7）。Wi-Fi 入口位于 Home 的可滚动内容区；Camera=5，Wi-Fi=6，0..4 保留。

删除 UI 的 HAL weak 桩。wifi_request 是可从 UI 调用的非阻塞有界命令队列；wifi_init、wifi_prov_start/stop 等同步接口仍供初始化和后台使用。开启/关闭无线电、配网服务开关及 Forget 由 wifi_control 执行，UI 只轮询 wifi_get_status / wifi_prov_get_status。settings_store_request_save 将设置快照交给独立持久化任务。

保留 Host、会话 token、body 长度验证。SSID JSON 缓冲按 32 字节各自最多展开为 6 个字符计算，避免截断与 IDF -Werror 构建失败。

验证：ESP-IDF 5.5.5 构建通过，应用 0x2546a0 / 0x400000；ELF 中 wifi_prov_start/stop/get_status 为真实 strong 符号；Linux 模拟器构建通过，Wi-Fi harness 15 PASS / 0 FAIL / 1 SKIP（QR 像素未自动化）。未做手机/真机配网或 Windows MSVC 实编。
