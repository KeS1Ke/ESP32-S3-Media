# BOX3 渲染模拟窗口

在没有开发板的情况下把**固件真实 UI** 跑在 Windows 上，画面投到浏览器里看。

- 编译进去的是真代码：`components/ui/src/*.c`（8 个文件）、LVGL 9.2.0（固件用的同一个
  `managed_components/lvgl__lvgl`）、真解码器 `picture.c` / `text_draw.c` / `audio_dec.c` /
  pngle / tjpgd / minimp3 / dr_flac。
- 被替换的是**板卡、媒体任务与喇叭**：`host/host_board.c` 实现 `board.h`（LVGL 显示即面板，
  每次刷新完成写一帧；触摸来自浏览器；加速度来自姿态按钮），`host/host_media.c` 实现
  `media.h`（用真解码器扫一张虚拟 SD 卡，模拟 media 任务的发布/握手语义与播放状态机），
  `host/host_audio.c` 实现 `media_internal.h` 的 `audio_hw_*`，也就是板上 `audio_out.c`
  的位置——ES8311 + I2S + NS4150B 换成 Windows 的 waveOut（默认输出设备），所以音乐从
  电脑扬声器出声。ES8311 的音量曲线、功放底噪与上电冲击、I2S 时钟偏差、DMA 排空/饿死模型
  另有开关可以打开，见下面"板级模型：可选"。
- 因此它能验证：页面布局、控件与事件、转屏重建、图像缩放/裁切、文本分页、标题渲染、
  有卡/无卡两种状态、**音乐播放（时长/进度/暂停/切歌/续播、音量）**、LVGL 与固件代码的交互，
  打开板级模型后还包括**音量的 dB 台阶、功放底噪与上电冲击、DAC 时钟偏差、DMA 饿死量化**。
  它**不能**验证：`media.c` 的并发与挂卡逻辑、AVI 播放、ES8311 的其余寄存器与 I2S 时序细节、
  采样时钟抖动的随机成分（理由见下）、SD/FatFS、I²C/SPI 时序、以及 xtensa 上的栈与内存
  （主机栈被调大到 256 KB）。这两张清单的逐条依据、以及"哪几条只能上板"的分工，见下面的
  **「边界：能验什么、不能验什么」**一节。

> **2026-10-13 / Plans usage：** `host/host_plan_monitor.c` + `host/host_usage_store.c` + `fixtures/usage_*.json`；假 Key `test-key`（无真实密钥）。菜单 **4 格** Home / Gallery / Audio / **Plans**（无 Settings 磁贴；`PAGE_SETTINGS` 枚举保留）。`SIM_SRCS` 含 `ui_plans.c` / `ui_usage.c`；`gen_assets` ICONS 含 `plans`。`build_sim.sh` 编跑 `test_opencode_parse`。详见 [HANDOFF.md](HANDOFF.md)。

## 跑起来

本目录在固件仓库内（`<repo>/simulator/`），固件树就是它的父目录。整个文件夹可以整体移动或改名：
`sim_paths.py` 与三个 `.bat` 都会**先探测两种布局**——仓库内 `<repo>/simulator`（固件树 = 父目录），
或者与构建树并列的 `<workspace>/simulator`（固件树 = `../00-build/box3_template`）——两种都找得到就直接用，
都找不到会明确报错，而不是抛一堆编译器的路径错误。

```powershell
cd <repo>\simulator

python gen_assets.py          # 12 组素材 -> host_assets.c（两张插画 + 四个菜单图标 + 两张唱片 + 四个传输图标）
python seed_sdcard.py         # 造虚拟 SD 卡；已有真素材的目录只补空缺，不覆盖
cmd /c build_sim.bat          # MSVC 编译，首次约 3 分钟（LVGL 入 obj\lvgl.lib），之后十几秒

python web\sim_server.py --port 8731
# 浏览器打开 http://127.0.0.1:8731/
```

`build_sim.bat` 用 `vswhere` 自己找 MSVC；找不到、或者你想钉死某一套工具链时，
设环境变量 `BX3_VCVARS` 指向 `vcvars64.bat` 即可。`build_manual.bat` 是不经 `vcvars64.bat`
的退路（它需要 `reg.exe`，受限沙箱下可能被挡），它的 `MSVC` / `SDK` / `SDKV` 也都可以用环境变量覆盖。

**不会入库的东西**由同目录的 `.gitignore` 挡住：`obj/`、`*.exe/.pdb/.ilk/.map`、`lvgl_srcs.rsp`、
生成的 `host_assets.c`、日志与运行时状态（`frame.bin`、`events.jsonl`、`shot*.png`）、`__pycache__/`，
以及 `sdcard/`——那里面是示例素材，**包含不属于本项目的示例音乐**，请用 `seed_sdcard.py` 自己在本地生成。

服务端会自己拉起 `box3_sim.exe`；页面里鼠标就是触摸，工具条的四个姿态按钮就是重力方向。
不带页面、纯命令行驱动：

```powershell
python sim_ctl.py state            # 打印当前帧头（分辨率/页面/姿态/图库模式）
python sim_ctl.py shot out.png 2   # 当前帧存 PNG（2 倍最近邻放大）
python sim_ctl.py click 160 195    # 点主菜单第二个图标（Gallery；3 格横屏中心）
python sim_ctl.py orient 1         # 模拟竖屏
python sim_ctl.py key esc          # 回主菜单
python sim_ctl.py quit
```

### 主菜单与音频页操作（2026-10-08）

当前源码的主菜单仅触摸，K0/K1/K2 不导航，也不显示按键焦点框。主菜单 3 格：Home / Gallery / Audio（Settings 已并入 Home，枚举 `PAGE_SETTINGS` 保留但壳层重定向到 Home）。点击三个图标进入页面；进入 Audio 后 K1 上一首、K2 下一首、K0 播放/暂停，去抖后的每次按下执行一次，按住与松开不追加动作。点击页头返回菜单。

主菜单图标中心（`ui_menu.c` Plan A，66×66 横屏 / 74×74 竖屏）：

| 图标 | 横屏 320×240 | 竖屏 240×320 |
| --- | --- | --- |
| Home | (80,195) | (42,264) |
| Gallery | (160,195) | (120,264) |
| Audio | (240,195) | (198,264) |

音量为独立水平滑动条，和曲名、状态、百分比文字及底部提示分开。以下是当前 Montserrat 14 字体下的坐标；倒置姿态沿用对应横竖屏坐标。

| 控件 | 横屏 320×240 | 竖屏 240×320 |
| --- | --- | --- |
| 主菜单 Audio 图标中心 | (240,195) | (198,264) |
| 音量滑动条中心行 | y=192，x=104→296 对应 0→100% | y=256，x=104→216 对应 0→100% |
| 50% 落点 | (200,192) | (160,256) |
| 扩展触摸范围 | x=88..311，y=172..211 | x=88..231，y=236..275 |

滑动条可点击定位或水平拖动；范围为 0–100%，操作时实时更新 `Vol N%`。转屏或切页后保留音量。音量行根据底部提示的实际字体高度排布，因此换字体后应读取控件坐标，不直接复用本表。

```powershell
python sim_ctl.py click 240 195  # 横屏触摸进入 Audio
python sim_ctl.py key k0        # 播放 / 暂停
python sim_ctl.py key k2        # 下一首
python sim_ctl.py key k1        # 上一首
python sim_ctl.py click 200 192 # 横屏音量 50%
```

旧 CD 播放器的传输按钮和滑动条坐标已不适用。修改源码后须重新构建模拟器。

### 摄像头页（2026-10-12）

宿主摄像头后端 `host/host_camera.c` 顶替固件的 DVP/GC0308 后端（`camera_dvp.c`），由环境变量选择：

| 变量 | `camera_info().backend` | 含义 |
| --- | --- | --- |
| `BX3_CAM=pattern` | `host-pattern` | **默认**：确定性活动色条 + seq 计数，便于对像素断言 |
| `BX3_CAM=file:<dir>` | `host-file` | 从目录读 JPEG/PNG（走树内图片解码器） |
| `BX3_CAM=v4l2:/dev/videoN` | `host-v4l2` | 可选；本 Linux box 通常没有 `/dev/video*` |

```powershell
python sim_ctl.py cam unplug   # 进入 NO_DEVICE，应出现 "Camera not ready — check GC0308 (J8)"
python sim_ctl.py cam plug     # 恢复取流
```

`frame.bin` 头里的页面 id：0 菜单 / 1 Home / 2 Gallery / 3 Audio / 4 Settings / **5 Camera**，见 [PROTOCOL.md](PROTOCOL.md)。

K0 短按拍照：宿主用 `stb_image_write.h` 把 320×240 RGB565 转 RGB888 再编成 JPEG（质量 80），写到 `sdcard/DCIM/IMG_NNNN.JPG`，与固件的 `fmt2jpg` 流程对应。

**按键限制**：`sim_ctl.py key` 只发短脉冲，不能验证长按。Camera 页 K0 长按 = 返回，要用 `key … hold <ms>`（若当前 sim_ctl 已提供）或上板验证。

| 模拟器能验 | 不能验 |
| --- | --- |
| 点 Camera 图标进页（page==5）、pattern 下 seq 推进、已知坐标色值 | GC0308 寄存器初始化、SCCB 与 I²C0 上其它器件的并发 |
| `cam unplug`/`plug` 的未就绪叠加与恢复 | DVP 时序、GPIO45/46 strapping 对冷启动的影响 |
| K0 短按写出 `sdcard/DCIM/IMG_NNNN.JPG`、Gallery 能看到 | 目标上 `fmt2jpg` 的耗时与 PSRAM 压力 |
| 镜像 / 翻转 / 旋转 90° 开关、`orient 1` 竖屏裁切 | 模组真实安装方向、开 Wi-Fi 时预览是否花屏 |
| 反复进出页的泄漏粗查（日志堆计数） | xtensa 栈与实机帧率 |

固件侧说明：[摄像头](../docs/摄像头.md)、[板级 · 板载摄像头 GC0308（J8）](../docs/板级.md#板载摄像头-gc0308j8)。

## 声音：模拟喇叭接到电脑扬声器

`host/host_audio.c` 顶的是板上 `audio_out.c` 的位置（ES8311 编解码 + I2S + NS4150B 功放），
契约是 `media_internal.h` 的 `audio_hw_*`；音乐解码用的是**固件自己的 `audio_dec.c`**
（minimp3 / dr_flac / WAV），原样编进模拟器。也就是说这条链上只有"最后一段"是新的：

```
虚拟卡 /sdcard/MUSIC → audio_dec.c（真解码器） → media.h 状态机（host_media.c）
                     → audio_hw_*（host_audio.c） → waveOut → 默认输出设备 → 电脑扬声器
```

- **输出**：`WAVE_MAPPER` + 共享模式，44.1 kHz / 2 ch / 16-bit，8 个 2048 B 缓冲 =
  92 ms 设备队列（对齐 `audio_out.c` 的 DMA 模型 8×512 帧），前面还有一个 64 KB（371 ms）
  的 PCM ring，参数都取板上的值。
- **音量**：默认只做**进程内线性数字增益**（`gain = percent/100`）。模拟器**不调用**
  `waveOutSetVolume`，也不碰 mixer / 端点属性 / 驱动：导入表里只有
  `waveOutOpen/Write/Pause/Restart/Reset/Prepare/Unprepare/GetPosition/GetDevCaps/GetID/Close`
  （`waveOutGetVolume` 只读、仅用于日志），所以**系统音量与静音状态不受任何影响**。
  默认增益是线性的，响度不等于板子；要一致就开 `BOX3_SIM_ES8311`（见下）。
- **启动抖动**：这台机器的驱动在每次起播/恢复后的第一次写入会阻塞约 300 ms（实测 294~334 ms，
  日志里会打 `waveOutWrite blocked ... ms`）。板上的 push 上限是 250 ms（`pcm_push`），
  宿主侧因此放宽到 1000 ms，否则每次按播放都会把开头 26 ms 判超时丢掉。
- **暂停**：`waveOutPause` + 停止喂数据，ring 与设备队列里的 PCM 都留着，所以恢复是原地续播
  （实测暂停在 136.0 s、恢复从 136.0 s 继续）；**切歌**只丢 ring，设备队列里最多 93 ms 的旧曲
  会播完——这正是板上 flush 的语义（`audio_out.c` 只 reset ring、重启 DMA 模型，不复位 I2S）。

### 怎么验

```powershell
# 1) 播放中和暂停后各看一行日志：设备时钟、峰值、欠载、饿死毫秒
Get-Content simulator\sim.log | Select-String 'audio_out:'
#   playing, pushed=130.4 s, underruns=0, writes_failed=0, starved=0ms, ring=98%,
#   dev_pos=130.3s, peak=0.696, gain=71% (linear)
#   dev_pos 按实时推进 = 驱动真的在消费；peak 非零 = 送出去的不是静音；
#   starved 一直是 0 说明 92 ms 设备队列从没被喂断过（板子同一模型会打 "output starved: N ms"）

# 2) 环回录音：默认输出设备上到底有没有声音（需要 sounddevice，见下）
python web\audio_check.py --seconds 5            # 播放中 → 应该有声音
python web\audio_check.py --seconds 5 --control  # 暂停时 → 应该基本静音
python web\audio_check.py --list                 # 有哪些环回入口可用
```

`audio_check.py` 录的是**系统混音之后**的信号，所以它是"扬声器上确实有声音"的证据，而不是
"程序产生了样本"的证据。这台机器上曾经用它量到两个结论（2026-10-05）：1 kHz 纯音 A/B
**播放时 1 kHz 占 83.4%、暂停时 0.5%**；放真曲子录下来与源文件**频谱相关 0.888**（最强频段
87–92 Hz）。

**先给环回做自检**（2026-10-06 再量时它已经不响了，所以这一步写进流程）：

```powershell
python web\loopback_selfcheck.py     # 放满幅 1 kHz 音，比环回与麦克风能不能听到
#   这台机器当时：环回纯音带内 -40.6、麦克风 -3.9 → 环回没接在输出上
```

绕开模拟器直接用 PortAudio 放满幅纯音即可判定：满幅音若在环回里也录不到，说明**这台机器的
环回端点没有接在输出上**，不是模拟器的问题——此时别用环回下结论，改用下面的 DAC 抽头量"送进
声卡的样本"，再用麦克风做纯音 A/B 判断扬声器有没有出声。系统音量/静音脚本不改也不读
（`waveOutGetVolume` 只读地打一行日志，这台驱动返回 0xFFFFFFFF）；听不到声音时先看系统音量、
音量合成器，以及是不是把本机音频路由到了蓝牙——那都是系统侧的事。

## 板级模型：可选

> 做完之后的状态、验证证据、待标定项和"下次从哪开始"都在 [HANDOFF.md](HANDOFF.md)，本节只讲怎么用。

默认全关——不给任何开关时，模拟器就是"能正常出声"的那个。四个开关都是**环境变量**：
exe 由 `web/sim_server.py` 拉起（它只传 `--fps`），环境变量顺着继承下来，不用改任何启动参数。
改完要重启模拟器（页面上的"重启模拟器"或 `POST /restart` 都行，环境变量取自服务端进程）。

| 变量 | 作用 | 数据来源 |
| --- | --- | --- |
| `BOX3_SIM_ES8311=1` | 用 ES8311 的音量曲线代替线性增益：固件写的是 `reg 0x32 = percent*255/100`，而该寄存器是 dB 台阶（0xBF = 0 dB、每步 0.5 dB、0x00 = −95.5 dB、0xFF = +32 dB），所以 25% ≈ −64 dB、76% 起是**正增益**、100% = +32 dB 并削波 | 曲线是**数据手册口径**（外部来源，建议核对）；模拟器实测见下 |
| `BOX3_SIM_AMP_NOISE=<dBFS>` | 功放/编解码器底噪（白噪 + 低频加权，`<dBFS>` 就是合成 RMS），并在上电和解除静音时注入一个 64 帧、−40 dBFS 的冲击（在数字音量之后，所以 0% 也在） | 电平是**占位值**，要用真板实测标定 |
| `BOX3_SIM_PPM=<ppm>` | DAC 时钟相对系统时钟的偏差（正 = DAC 更快），按 `(1+ppm)` 改重采样步长：音调与进度会整体偏移 ppm×t（300 ppm 是每小时 1.1 s） | 数值要实测（逻辑分析仪/示波器量 BCLK/WS）；模拟器实测见下 |
| `BOX3_SIM_STALL_MS=<ms>`（配合 `BOX3_SIM_STALL_AT_MS=<ms>`，默认 1500） | 模型重启后约 N ms 处**一次性**扣住喂数线程，用来复现和验证饿死模型 | 自检用 |

打开后会多两行日志：`board model: ...`（哪些开着）和 `process wave volume: ...`（只读）。理由
说明白了两件事**不做**，因为做了只能是假的：

- **采样时钟的随机抖动**：共享模式 waveOut 会把我们的流交给系统混音器重采样，注入的"抖动"
  不是那条链路上的抖动，固件也看不到它；
- **class-D 载波**（250–400 kHz）：远在 44.1 kHz 的 Nyquist 之上，这条路根本表达不了。

### 已经量到的数字（DAC 抽头 + 1 kHz 满幅测试音，51% 滑杆）

| 开关 | 抽头里量到 | 设计值/解析值 |
| --- | --- | --- |
| 无（线性 51%） | 峰值 0.25391、RMS −14.92 dBFS | 0.5 × 0.5078 = 0.2539 |
| `ES8311=1`（51%） | 峰值 0.01492、主频 1000.00 Hz | 0.5 × 10^(−30.5/20) = 0.01493 |
| `ES8311=1`（76%） | 峰值 0.56097 | 0.5 × 10^(+1.0/20) = 0.5610 |
| `ES8311=1`（100%） | 峰值 1.00000、RMS 0.98929 | +32 dB → 削波（方波 RMS≈1） |
| `AMP_NOISE=-60`（0% 静音） | RMS −60.09 dBFS；上电冲击只在第 1 个缓冲、−39.9 dBFS | 旋钮即 RMS；冲击占位 −40 dBFS |
| `PPM=100000` | 主频 **1099.99 Hz** | 1000 × 1.1 = 1100 |
| `STALL_MS=800`（`STALL_AT_MS` 默认） | 日志 `output starved: 728 ms of silence fed to the DAC (worst 728 ms, 1 events)` | 800 ms 减去当时还在队列里的 ~72 ms |
| 默认、连续播放 100.3 s | `starved=0ms`，8704 个设备缓冲峰值全部 = 12416（无一块掉） | 队列从未被喂断 |

### DAC 抽头：量"送进声卡的样本"

`BOX3_SIM_TAP=<file.wav>` 把每个交给 `waveOutWrite` 的缓冲写成 16 bit 立体声 WAV。它是
**抽头不是环回**：说明进程发出了什么，不说明扬声器做了什么；但它不依赖任何系统录音设置，
所以是这套模型的量尺（头部的长度字段在正常退出时回填，硬杀会留 0，数据仍在）。

```powershell
$env:BOX3_SIM_TAP = "$PWD\.artifacts\tap.wav"
$env:BOX3_SIM_ES8311 = "1"          # 或 AMP_NOISE / PPM，按需
python web\sim_server.py --port 8731   # 服务端拉起的 exe 继承这些变量
# 播一会儿后停掉服务端/模拟器，tap.wav 就是刚刚送进驱动的样本
```

另外 `BOX3_SIM_DRAIN_DEBUG=1` 会把排空模型的头 40 次喂数、以及每次重启的原因打进日志，
用来核对 `starved` 这个数是怎么算出来的。

## 锁帧：按屏幕原生帧率 60 fps

锁帧值不是我挑的，是屏幕自己的：**ST7789VW 正常模式帧率寄存器 FRCTRL2(C6h) 的 IC 默认值
`0Fh` 就是 60 Hz**（`instruction/ST7789.pdf` p.285 的表：`00h`=119 Hz、`0Eh`=62 Hz、
`0Fh`=**60 Hz**、`1Fh`=39 Hz），而 IDF 的 `esp_lcd_panel_st7789` 初始化只发 SLPOUT / MADCTL /
COLMOD / RAMCTRL，**从不写 C6h**，所以这块屏实际就跑在 60 Hz。模拟器把这个 60 当作面板的
刷新上限，画面按 16.67 ms 的格子投给浏览器。

四处配合才有这个结果，缺一处就掉下来（括号里是实测到的症状）：

| 改动 | 位置 | 为什么 |
| --- | --- | --- |
| `LV_DEF_REFR_PERIOD 10` | `lv_conf.h` | 这一个值同时是显示刷新、触摸读取、动画的周期。必须**小于**锁帧周期：`ui_shell.c` 的循环把自己的 sleep 夹在 `[10,100]` ms，主机上定时器大约每 10 ms 才被服务一次；若设 16 ms，刷新会落在 20 ms 那一拍 → 只有 48 fps |
| LVGL 时钟取自 QPC | `host/host_board.c` 的 `lv_tick_set_cb()` | 板上 `lv_tick_inc(2)` 很准，Windows 的 `Sleep(2)` 不准（实测回调只有 130~500/s）→ LVGL 时间基会慢好几倍，16 ms 的周期实际要几十毫秒 |
| 主机 tick 1 kHz | `shim/freertos/FreeRTOS.h` | 板子是 100 Hz，`pdMS_TO_TICKS(16)` 会被截成 1 个 10 ms tick，UI 的 sleep 永远到不了 60 fps 需要的精度 |
| 按网格发布 | `host/host_board.c` 的 `presenter_proc()` | 刷新完成先在 LVGL 线程里"抓拍"，再由独立线程按 16.67 ms 绝对格子投递；画面与状态都没变就不写盘（空闲时 0 次写盘，而不是每秒 9 MB） |

页面侧每 16 ms 轮询一次，带 `If-None-Match`：画面没变时服务端直接 304，不重复传 153 KB。

另外两个 Windows 特有的坑也已经绕开（都在 `host/sim_main.c` 与 `host/host_board.c` 里注明）：

- **Windows 11 会给"没有前台窗口"的进程重新节流定时器精度**，`timeBeginPeriod(1)` 不够。
  症状是启动 3 秒后整条链路一起塌（实测 tick 500/s→122/s、UI 循环 96/s→61/s、帧率 60→19）。
  已用 `SetProcessInformation(ProcessPowerThrottling, IGNORE_TIMER_RESOLUTION)` 显式退出该策略。
- **rename 覆盖一个正被别的进程打开的文件在 Windows 上会失败**（浏览器/服务端正在读
  `frame.bin` 的那一瞬间）。所以写盘失败会短暂重试，彻底失败才计入 `failed`。

### 怎么验

```powershell
# 1) 校验锁帧本身：让模拟器忽略"画面有没有变"，每个格子都发布
python web\sim_server.py --port 8731 --probe      # 另开一个终端；服务端会带 --fps-probe 拉起模拟器
python web\fps_check.py --probe                   # → 60.0 fps、16.67 ms 中位、相位漂移 <1 个格子
python web\fps_check.py --probe --fps 30          # 换 --fps 30 起服务端，应得 30.0 fps（证明锁的是值，不是写死的 60）

# 2) 正常模式下量真实 UI
python web\fps_check.py --idle                    # 画面静止：0 帧（不重写 frame.bin）
python web\fps_check.py --ui                      # key esc 翻页：中位约 32 ms 从命令到新页面发布完成
```

`--fps-probe` 会在左上角 16 个像素里画一个走动的小计数，所以浏览器里能直接看见"帧在动"；
它也会往 `sim.log` 每秒打一行 `[fps-probe] captures=… published=… failed=… write_avg=… ms
loop=…/s tick=…/s`，掉帧时第一眼看这行就知道卡在哪一段（抓拍 90/s 说明 LVGL 供得上，
发布 60/s 才是锁帧生效）。

### 边界（别把它当板子的性能结论）

- 面板的 60 Hz 是**屏幕自己的扫描帧率**；板子上把新内容推过去还受 SPI 限制：40 MHz、16 bit/像素，
  全屏 320×240 一帧 153,600 B ≈ 30.7 ms（**推算**，仅按位宽算，不含命令开销），也就是全屏重绘
  约 32 fps。LVGL 是局部刷新（两块 320×32 行 DMA 缓冲，每块约 20 KB / 4.1 ms），小块更新才能跟上
  面板的 60 Hz。
- 固件自己的 `CONFIG_LV_DEF_REFR_PERIOD` 是 **33 ms**（≈30 fps 的目标刷新率），所以实机上这个 UI
  本来就按 30 fps 的节奏重绘。模拟器为了让画面跑到面板的 60 Hz 把它调成 10 ms（`lv_conf.h`），
  **这是主机侧为了"供得上 60"做的选择，不改固件**；真机上是否也调，是另一个决定。
- 这里量到的都是主机上的数字（QPC、内存渲染、文件传输），不能用来断言板上帧率、栈或内存余量。

## 结构

| 路径 | 作用 |
| --- | --- |
| `host/sim_main.c` | 入口：`board_init → media_start → ui_start`，然后轮询 `events.jsonl`；`--fps` / `--fps-probe` 在这里解析 |
| `host/host_board.c` | `board.h`：显示/触摸/加速度/面板调用；LVGL 时钟源、抓拍与 60 fps 发布节拍器 |
| `host/host_media.c` | `media.h`：假 media 任务 + 真解码器 + 虚拟 SD 卡扫描；音乐播放状态机（播放/暂停/切歌/续播/音量）与 `media.c` 对齐 |
| `host/host_audio.c` | `media_internal.h` 的 `audio_hw_*`：板上 `audio_out.c`（ES8311+I2S+功放）的主机替身，用 waveOut 接到默认输出设备；真值见"声音"一节 |
| `host/host_platform.c` | `esp_timer`、FreeRTOS 任务、`heap_caps_*`（含 `realloc`，dr_flac 要用）的主机实现；顺带统计定时器与任务 sleep 的实际速率 |
| `host/host_assets.c` | 由 `gen_assets.py` 生成的 12 组素材（`_binary_*_start/_end`）：两张插画、四个菜单图标、两张唱片、四个传输图标 |
| `shim/` | ESP-IDF 头文件替身（`esp_err.h`、`esp_log.h`、`driver/i2c_master.h`…）；`freertos/FreeRTOS.h` 里是主机 tick 率 |
| `sim_vfs.[ch]` | 把固件里的 `/sdcard/...` 映射到本目录的 `sdcard/`（`sim_vfs_prefix.h` 用 `/FI` 注入，`fopen` 与 `fopen_s` 两个拼写都映射——dr_flac 用的是后者） |
| `sdcard/` | 虚拟卡：`PICTURE/ VIDEO/ TEXT/ MUSIC/ SYSTEM/FONT/`；`seed_sdcard.py` 只补空缺（目录里已有真素材就不写占位文件） |
| `web/` | 本地服务端 + 浏览器页面 + Node DOM 桩冒烟测试 + `fps_check.py`（帧率）+ `audio_check.py`（环回录音，验证有没有真出声）+ `loopback_selfcheck.py`（先判环回端点接没接在输出上） |
| `PROTOCOL.md` | 模拟器与页面之间的文件/HTTP 约定（`frame.bin` 头格式、事件命令、接口表） |
| `HANDOFF.md` | 交接记录：板级模型做到哪、实测数字、待标定的占位值、环境坑、下次的起点 |
| `build_spike.bat` `spike_main.c` `lv_conf.h` | 可行性验证：最小 LVGL 主机程序（保留作参考）；`lv_conf.h` 是模拟器自己的 LVGL 配置 |

## 约定要点（详见 `PROTOCOL.md`）

- `frame.bin`：32 字节头（魔数 `BX3F`、宽高、seq、页面、姿态、标志、图库模式）+ RGB565 小端像素，
  先写 `.tmp` 再 rename，读到的永远是完整帧。红在高 5 位：`v=(r5<<11)|(g6<<5)|b5`。
- `events.jsonl`：页面/命令行追加命令（`down x y`、`move x y`、`up`、`orient 0-3`、`key esc`、`quit`），
  模拟器按偏移读取。
- 画面尺寸随姿态在 320×240 与 240×320 之间切换，页面必须按帧头自适应。

## 边界：能验什么、不能验什么

分工由 `build_sim.bat:83-95` 的编译清单钉死：**真代码**是 `components/ui/src/*.c`（8 个文件）、
`picture.c`、`text_draw.c`、`audio_dec.c`、third_party 的 pngle / miniz / tjpgd 与 LVGL 9.2.0；
**替身**是 `host/host_board.c`（`board.h`）、`host/host_media.c`（`media.h`）、
`host/host_audio.c`（`media_internal.h` 的 `audio_hw_*`）。被替身顶掉的那几个固件文件
**一行都没进编译清单**，所以它们内部的行为在模拟器里验不到：

| 验不到的 | 为什么 | 只能在哪验 |
| --- | --- | --- |
| `media.c` 的媒体任务内部时序：SD 挂载与重试、目录扫描、预取、任务优先级与并发、与 UI 的握手轮次 | 这些接口由 `host/host_media.c` 顶掉：它用一条主机线程 + 临界区按固定节拍（播放 1 ms / 空闲 15 ms）镜像可观察行为，没有 FreeRTOS 优先级与调度语义 | 真机（串口日志 + 逻辑分析仪） |
| 真实 SD / FatFS 取数路径（解码器本身是真的，卡和文件系统不是） | `/sdcard/...` 由 `sim_vfs.c` 映射到本机文件，没有 SDIO/SPI 驱动、没有 FatFS，也没有真机的解码耗时 | 真机 |
| AVI 播放 | `video.c` 不在编译清单里，视频模式在主机侧退化成"用图片列表当 MJPEG 帧" | 真机 |
| 音频驱动侧：ES8311 寄存器时序、I2S/DMA 半满中断、NS4150B 使能时序、真机上的饿死 | `audio_out.c` 由 `host/host_audio.c` 顶掉，只复现到"PCM 交给默认输出设备"这一层 | 真机（示波器/逻辑分析仪量 BCLK、WS） |
| 板级驱动时序：I²C/SPI、ST7789 初始化与 MADCTL/swap·mirror 转屏寄存器、触摸坐标变换公式、加速度计姿态判定 | `board_lcd.c` / `board_io.c` / `board_accel.c` / `board_touch.c` 都没编进来；`esp_lcd_panel_swap_xy()` 与 `esp_lcd_panel_mirror()` 在 `host/host_board.c:118-131` 是空函数 | 真机（`00-build/box3_template/docs/显示与旋转.md` 的四种姿态表也只能在实板上核对） |
| xtensa 上的栈、堆、PSRAM 余量与性能 | 每个主机线程的栈被抬到至少 256 KB（`host/host_platform.c:194`），内存是主机内存、时钟是 QPC | 真机（`idf.py size` + 串口日志） |

反过来，模拟器**能**替真机验"UI + 解码器 + 状态机"这一层：页面布局与控件、触摸事件与姿态切换、
图像缩放/裁切、文本分页与标题渲染、有卡/无卡、音乐播放状态机（时长/进度/暂停/切歌/续播/音量），
以及打开板级模型后的 dB 音量台阶、底噪与上电冲击、DAC 时钟偏差、DMA 饿死量化。
摄像头页还可验宿主 `BX3_CAM` 预览、DCIM 存盘与 `cam unplug`/`plug`（见上文「摄像头页」）；
GC0308 / DVP / SCCB 并发与目标 JPEG 编码耗时只能上板。
操作者按这条线分工：`docs/notes/待办与已知问题.md` §3 的 9 条实机测试方案（烧录后看什么、怎么复现）
**必须上板**；旧文档 §4 的 26 条独立核验大多落在这一层，原文归档在工作区级 `.artifacts/archive/`。

## 已知限制

- 虚拟卡里没有 `GBK16.FON`（仓库里就没有），所以中文正文按固件既定行为画成 `?`；日文点阵
  `JP16.BIN` 与 `UNIGBK.BIN` 从仓库拷入，可用。
- 视频模式用图片列表当 MJPEG 帧。
- **音频的边界**：只复现到"PCM 交给默认输出设备"这一层。默认（不开板级模型）时，ES8311 的 dB
  音量曲线、功放（NS4150B）的增益与底噪、I2S 时钟偏差、AVI 里的音轨都没有建模，音量是线性数字
  增益，所以同一个百分比在模拟器和板子上响度不同——要一致就开 `BOX3_SIM_ES8311`（见"板级模型"）。
  开了之后仍然没有的是：**采样时钟的随机抖动**（共享模式重采样决定了它只能是假的）、
  **class-D 载波**（44.1 kHz 表达不了）、以及 ES8311 的其余寄存器与 PA 的实际增益曲线。
  系统音量/静音是系统侧的事，模拟器只送样本、不改也不读它们。
- 不带 `--sdcard` 时默认用本目录的 `sdcard/`；想跑"无卡"场景就 `--sdcard <空目录>`，
  或者直接把 `sdcard/` 改名。
- 主机栈、PSRAM 大小、时序都不是板上数字，不要拿它断言性能或内存余量。
- `sim_ctl key` 只有短脉冲：Camera 的 K0 长按（返回）等长按路径不能靠它验收，需硬件或未来的 `key hold ms`。

## 排错

- `box3_sim.exe` 一启动就退出：看 `sim.log`；崩溃会打印 `code=`/`address=`/符号与源码行
  （链接带 `/DEBUG`，PDB 就在旁边）。历史坑：`/W0` 下 MSVC 会把未声明的函数当返回 `int`，
  曾把堆指针截成 32 位（现已开 `/W3`）。
- 页面 404 `frame.bin`：模拟器还没写出第一帧，或没被拉起；`POST /restart` 或页面上的「重启模拟器」。
- 按播放没声音：先看 `sim.log` 里有没有 `Speaker ready: WAVE_MAPPER -> "…"`——没有就是 `waveOutOpen`
  失败（日志里有原因），此时音频页会显示 `Speaker offline`；有的话看 `[audio]` 行的 `dev_pos` 是否
  按实时推进、`peak` 是否非零。再要区分"程序没送样本"和"送出去了但没听见"，用
  `BOX3_SIM_TAP` 把送进驱动的样本抽出来量（不依赖系统录音设置），或用 `web\audio_check.py`
  录环回（它同时能告诉你声音落在哪个端点上，因为 `WAVE_MAPPER` 是伪设备，日志里的名字永远是
  "Microsoft 声音映射器"；录之前先按上面的自检确认这台机器的环回是接在输出上的）。
  **音量与静音在系统侧**，模拟器不碰：系统音量为 0、端点被静音、或音量合成器里把 `box3_sim.exe`
  静音，都会让它"在放但听不见"。另外**开了 `BOX3_SIM_ES8311` 之后小音量本来就几乎没声**（25% 是
  −64 dB），那是照板子做的，不是 bug。
- FLAC 打不开（`Cannot open` + `errno=2`）：这是宿主 VFS 的映射问题，不是解码器——dr_flac 在 MSVC 上
  走 `fopen_s` 而不是 `fopen`，`sim_vfs_prefix.h` 必须把两个拼写都映射掉。已修；若又有人只映射一个，
  症状就是 mp3 能放、flac 一律 ENOENT。
