# BOX3 渲染模拟窗口 — web/

| 文件 | 作用 |
| --- | --- |
| `sim_server.py` | 本地服务端（纯标准库 `http.server`，只监听 `127.0.0.1:8731`） |
| `sim.html` | 单文件页面（内联 CSS/JS，不引任何外部资源），按 60 Hz 轮询并带 `If-None-Match` |
| `smoke.js` | Node 最小 DOM 桩冒烟测试（无浏览器也能验页面脚本） |
| `fps_check.py` | 量发布帧率：`--probe` 校验锁帧本身、`--ui` 量真实 UI 的发布延迟、`--idle` 验静止不写盘 |
| `audio_check.py` | 录默认输出设备的环回，回答"扬声器上到底有没有声音"（需要可选依赖 sounddevice） |
| `loopback_selfcheck.py` | 先判"这台机器的环回端点有没有接在输出上"：放满幅 1 kHz 音，对比环回与麦克风，避免用坏掉的环回下结论 |
| `test_frame.bin` | 假帧夹具（240×320 竖屏、seq=42、渐变+已知色），模拟器还没编出来时用来试服务端 |

接口与文件格式以 `../PROTOCOL.md` 为准，这里只记怎么用。

## 量声音

`audio_check.py` 录的是**系统混音之后**的信号，所以它是"扬声器上确实有声音"的证据，而不是
"程序产生了样本"的证据（后者看 `sim.log` 的 `[audio]` 行就够了：`dev_pos` 按实时推进、`peak` 非零）。
它需要 sounddevice（自带 PortAudio），不在项目依赖里：

    python -m pip install sounddevice
    python web\loopback_selfcheck.py                  # 先自检：环回端点到底接没接在输出上
    python web\audio_check.py --list                  # 这台机器上有哪些环回入口
    python web\audio_check.py --seconds 5             # 播放中录 5 秒 → 应该有声音
    python web\audio_check.py --seconds 5 --control   # 暂停时录 5 秒 → 应该基本静音
    python web\audio_check.py --seconds 6 --wav cap.wav

选择环回入口的坑：它不只看"能不能打开"，还会对每个候选**先试录 0.6 秒选电平最高的**——WDM-KS 的
"立体声混音"是可用的环回候选，而 MME 的"主声音捕获驱动程序"其实是默认输入设备（麦克风），
拿它当环回会录到环境噪声、得出错误结论。没装 sounddevice 时脚本以 2 退出并说明原因，不假装测过。

`loopback_selfcheck.py` 是 2026-10-06 补的：那天这台机器的"立体声混音"**已经不接在输出上了**
（Python 自己放满幅 1 kHz 也只剩 -76 dBFS 底噪，同一次测量里麦克风听得见），于是环回录音一律
得不出结论。端点接没接在输出上是系统侧的事（驱动、录音源选择），模拟器不碰也改不了，所以自检
先判一次；判定为"没接"时改用 `BOX3_SIM_TAP`（见 `../README.md` 的"板级模型"）把模拟器送给驱动的
样本抽出来量，或用麦克风 + 纯音做 A/B。

## 起服务

`sim_server.py` 自己算好模拟器目录（本文件的上一级），所以从哪个工作目录跑都一样：

    python <项目根>\simulator\web\sim_server.py --port 8731
    # 然后浏览器打开 http://127.0.0.1:8731/

可选参数：`--port`（默认 8731）、`--dir`（默认 `simulator/`，即本文件的上一级）、
`--exe`（默认 `box3_sim.exe`，也可以给绝对路径）、`--fps`（默认 60，透传给模拟器；0 = 不锁帧）、
`--probe`（透传 `--fps-probe`，模拟器忽略"画面有没有变"、按锁帧节奏持续发布，供
`fps_check.py --probe` 校验锁帧本身；测试用，常驻别开）。

## 模拟器可执行文件

服务端启动时会顺手把 `--dir` 里的 `box3_sim.exe` 拉起来：**stdout/stderr 重定向到
`sim.log`（文件，不是管道）**。exe 不存在也不会崩，`/state` 里 `running=false`，
服务端日志会说明原因；编译出来以后点页面上的「重启模拟器」或 `POST /restart` 即可拉起。
想先跑 spike 版本：先 `cmd /c build_spike.bat` 编出 `spike.exe`（它不在仓库里，要自己编一次），再用 `--exe spike.exe`。
模拟器每次启动会**跳过 `events.jsonl` 里已有的内容**（那些命令是写给上一个进程的），
从文件末尾开始读。

## 量帧率

    python web\fps_check.py --probe            # 模拟器要以 --probe 起服务端；校验锁帧本身
    python web\fps_check.py --probe --fps 30   # 校验换一个锁帧值也成立
    python web\fps_check.py --ui --seconds 5   # 真实 UI 翻页的发布延迟（中位约 32 ms）
    python web\fps_check.py --idle             # 画面静止：应当 0 帧（不重写 frame.bin）

`--probe` 也顺带把 16 ms 的 `Sleep` 精度问题挡在门外：`sim.log` 里每秒一行 `[fps-probe]` 会写出
抓拍数、发布数、失败数与 `loop`/`tick` 速率，掉速时能一眼看出是 LVGL 供不上还是发布被卡住。

## 没有模拟器时想看画面

把夹具拷成帧文件，页面立刻就能显示（真正的模拟器稍后会自己覆盖它）：

    copy simulator\web\test_frame.bin simulator\frame.bin

## 冒烟测试

    node simulator\web\smoke.js

跑的是 `sim.html` 里的真脚本（DOM 用桩），覆盖：像素换算、画布随帧头改尺寸、
指针事件到 `down x y` 的换算与夹取、请求失败只写状态行、上一请求未回不发下一个、
轮询间隔按 60 Hz 设成 16 ms、`ETag` → `If-None-Match` → 304 时不重画不报错。

## 两个约定，别弄反

* 像素是 **RGB565 小端**：红在高 5 位、蓝在低 5 位（LVGL `lv_color16_t` 在小端上的
  bitfield 顺序，与 `spike_main.c` 的 `write_ppm`、服务端 Pillow 的 `"BGR;16"` 一致）。
* 页面里 `Uint32Array` 的组装是 `0xAABBGGRR`（小端宿主上就是 ImageData 的 RGBA 字节序）。
