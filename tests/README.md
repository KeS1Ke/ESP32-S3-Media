# 媒体命令契约测试

## DSH Wi-Fi 完成提醒

`CJSON_SRC=/path/to/cJSON python3 tests/run_reminder_tests.py` 编译并执行实际提醒解析、FIFO、去重、混音核心与 HTTP handler；也可由 `IDF_PATH` 提供 cJSON。覆盖中文与长度/UTF-8 边界、重复消息不再入队、队列满不消耗 ID、关闭服务清空队列、Host/Origin/Bearer、接收中撤销和 408 超时、提示音双声道/饱和及结束后不改变 PCM。需要 Python 3 与 C17 编译器，不替代 RTOS 调度、真实扬声器和 Wi-Fi 验收。

> 2026-10-15：以下 Windows 集成入口依赖已于 `8a9f1cb` 删除的 `simulator/`，当前树无法运行。保留为历史说明；可运行的独立测试见下方。

在 Windows 安装 Visual Studio C++ Build Tools，并先构建 ESP-IDF 工程取得锁定的 LVGL 头文件，然后从固件根运行：

```powershell
python tests/run_media_command_tests.py
```

工具链未被 vswhere 找到时，设置 `BX3_VCVARS` 为 `vcvars64.bat`。测试产物、真实 WAV/BMP 夹具和日志保存在 `.artifacts/media-command-tests/`；素材生成使用隔离副本，不覆盖模拟器的现有生成物。

- `test_media_command_queue.c`：九组生产 FIFO 契约，覆盖顺序、满队列、环绕、只查看不消费及页面代次过滤。
- `test_media_commands.c`：七个公开媒体接口场景，覆盖三次 Next、混合顺序、完整队列消费、退出重进、取消检查、离页后命令拒绝及无卡命令不重放。

集成测试链接真实宿主媒体、VFS、图片/文本/音频解码器，只替换系统时钟、内存接口及已有硬件音频适配器。通过 Win32 事件控制消费时机，不读取生产私有状态。每个场景使用独立进程。

FIFO 核心不依赖平台，可另用 C17 编译器编译两个源文件运行；本轮自动集成入口仅支持 Windows。这些测试不能替代 COM11 的固件烧录与实机验收。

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

页面播放：`python3 tests/run_audio_page_tests.py` 测试显式播放等待 Audio 页面、离页暂停解码、回页恢复；`python3 tests/run_navigation_tests.py` 测试逐层返回及 Wi-Fi 编辑层。

## 手机 Wi-Fi 控制（不依赖 ESP-IDF）

运行 `python3 tests/run_remote_tests.py`，需要 Python 3、C17 编译器与 Node.js，并设置 `IDF_PATH`（或 `CJSON_SRC` 指向含 `cJSON.c` 的目录）以提供 cJSON 源码（不编译 ESP 固件）。覆盖订阅配置鉴权、撤销/输入边界、密钥正文超时 408、状态 JSON，及命令协议、实际 HTTP 守卫/配对/提交函数的宿主桩，以及网页 JavaScript 的 DOM/fetch 桩；不包含真实浏览器排版或 ESP 网络栈测试。

## 设备端 Wi-Fi 配网（不依赖 ESP-IDF）

运行 `python3 tests/run_wifi_tests.py`，需要 Python 3 与 C17 编译器。测试生产队列、凭据副本与清理、输入边界、扫描状态/失败/重连中止、连接成功后保存和保存错误。没有进行 ESP 编译、触摸屏或真实 Wi-Fi 测试。

扫描缓冲：`python3 tests/run_scan_tests.py` 测试实际扫描完成函数的去重/排序、两个分配失败路径、空结果和内存回收；事件任务的真实栈余量仍须用设备验证。
## 跨模块资源生命周期

`python3 tests/run_lifecycle_tests.py`：Gallery 分配失败/页面与消费者引用/退出重开、Camera 关闭超时后重试、设置按需工作任务、套餐按需 HTTPS 与后台刷新。详见 [资源生命周期](../docs/资源生命周期.md)。主机桩不代替真实 LCD/RTOS/驱动验证。

## 模块启动与重启回归

运行 python tests/run_module_tests.py（Python 3 + C17 编译器，CC 可指定编译器）。抽取生产回调与命令入队函数，覆盖编辑不改变启动掩码、保存失败不重启且滚动显示错误、成功保存后重启、Audio 禁用拒绝命令且不中断 Video、正常命令及无卡/未启动拒绝。临时 C 文件和可执行文件由 TemporaryDirectory 自动清理。

## 视频按键与播放中音量

运行 `python tests/run_video_controls_tests.py`（Python 3 + C17 编译器，`CC` 可指定）。抽取 `keys_video`、音量发布和 `wait_pause`，覆盖 K0 短按、长按组合选片、提前组合键不改音量、音量步进与夹紧，以及播放和暂停循环都会把音量写到 codec。临时目录自动清理。不替代实机按键验收。
