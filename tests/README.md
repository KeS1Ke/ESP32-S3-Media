# 媒体命令契约测试

在 Windows 安装 Visual Studio C++ Build Tools，然后从固件根运行：

```powershell
python tests/run_media_command_tests.py
```

工具链未被 vswhere 找到时，设置 `BX3_VCVARS` 为 `vcvars64.bat`。编译产物与日志保存在 `.artifacts/media-command-tests/<时间戳>/`。

- `test_media_command_queue.c`：九组生产 FIFO 契约，覆盖顺序、满队列、环绕、只查看不消费及页面代次过滤。

脚本用 MSVC（`/W4 /WX /Od`）只编译 `tests/test_media_command_queue.c` 与 `components/media/src/media_command_queue.c`，通过后打印 `MEDIA_COMMAND_TESTS_PASS (9 queue contracts)`。FIFO 核心不依赖平台，也可以直接用任意 C17 编译器编译这两个文件运行。

这些测试不能替代 COM11 的固件烧录与实机验收。

## 当前树可运行的回归

```sh
python3 tests/run_audit_regressions.py
cc -std=c17 -Wall -Wextra -Werror -Icomponents/media/src tests/test_media_command_queue.c components/media/src/media_command_queue.c -o /tmp/box3-queue-tests
/tmp/box3-queue-tests
```

审计回归从生产文件提取实际 C 函数，以最小桩编译运行，覆盖 GBK 像素方向、标题未更新/容量不足时不写目标，以及摄像头失败退避。它不验证完整固件链接、真实任务调度或硬件显示。

## 离线语音模块（不依赖 ESP-IDF）

运行 `python3 tests/run_voice_tests.py`，需要 Python 3 和 C17 编译器（默认 `cc`，可用 `CC` 指定）。覆盖重采样/抗混叠、识别结果门限、模型目录校验、FIFO、实际媒体处理函数及会话边界。临时产物自动清理。没有运行模型推理或真实麦克风，也不替代 ESP 编译与真机验收。

资源保护：`python3 tests/run_resource_tests.py` 测试主机桩下的余量边界、碎片化、预留分配失败、释放和重试。语音生命周期测试增加按需任务创建失败与退出/重开。

## 手机 Wi-Fi 控制（不依赖 ESP-IDF）

运行 `python3 tests/run_remote_tests.py`，需要 Python 3、C17 编译器与 Node.js。覆盖命令协议、实际 HTTP 守卫/配对/提交函数的宿主桩，以及网页 JavaScript 的 DOM/fetch 桩；不包含真实浏览器排版或 ESP 网络栈测试。

## 设备端 Wi-Fi 配网（不依赖 ESP-IDF）

运行 `python3 tests/run_wifi_tests.py`，需要 Python 3 与 C17 编译器。测试生产队列、凭据副本与清理、输入边界、扫描状态/失败/重连中止、连接成功后保存和保存错误。没有进行 ESP 编译、触摸屏或真实 Wi-Fi 测试。

## 跨模块资源生命周期

`python3 tests/run_lifecycle_tests.py`：Gallery 分配失败/页面与消费者引用/退出重开、Camera 关闭超时后重试、设置按需工作任务、套餐按需 HTTPS 与后台刷新。详见 [资源生命周期](../docs/资源生命周期.md)。主机桩不代替真实 LCD/RTOS/驱动验证。
