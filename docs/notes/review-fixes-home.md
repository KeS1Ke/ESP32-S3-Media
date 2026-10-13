# Home / Settings 接口修复

Settings 继续保留原 page id 4，实际重定向到 Home；主菜单为 Home/Gallery/Audio。Home 状态卡采用单行标题和值，状态值固定为字体行高并省略超长文字，横竖屏不再重叠。页面仍只置重建标志，Home 定时器由壳清理。

验证：ESP-IDF 5.5.5 构建通过；Linux 模拟器构建通过；Home 导航、四向旋转、开关/强调色和 20 次进入退出共 15 项检查通过。未做真机及 Windows MSVC 实编。
