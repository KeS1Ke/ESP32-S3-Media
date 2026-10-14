# 媒体命令契约测试

在 Windows 安装 Visual Studio C++ Build Tools，然后从固件根运行：

```powershell
python tests/run_media_command_tests.py
```

工具链未被 vswhere 找到时，设置 `BX3_VCVARS` 为 `vcvars64.bat`。编译产物与日志保存在 `.artifacts/media-command-tests/<时间戳>/`。

- `test_media_command_queue.c`：九组生产 FIFO 契约，覆盖顺序、满队列、环绕、只查看不消费及页面代次过滤。

脚本用 MSVC（`/W4 /WX /Od`）只编译 `tests/test_media_command_queue.c` 与 `components/media/src/media_command_queue.c`，通过后打印 `MEDIA_COMMAND_TESTS_PASS (9 queue contracts)`。FIFO 核心不依赖平台，也可以直接用任意 C17 编译器编译这两个文件运行。

这些测试不能替代 COM11 的固件烧录与实机验收。
