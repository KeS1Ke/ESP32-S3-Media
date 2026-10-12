# BOX3 渲染模拟窗口 — 接口约定 v1.2

本项目当前**没有开发板**（这是 2026-10-05 写这份文档时的状态；固件 `docs/` 里的实机实测数据
采集于 2026-09-27～09-30，两者不冲突）。这个模拟窗口让固件的真实 UI 代码（`components/ui/src/*.c` +
LVGL 9.2）在 Windows 主机上编译运行，把 320×240 / 240×320 的画面投到浏览器里，
鼠标当触摸、按钮当重力方向。

三段结构，各自独立：

| 角色 | 路径 | 谁写 |
| --- | --- | --- |
| 模拟器二进制（真固件 UI + LVGL） | `simulator/`（C，MSVC 编译） | Lead |
| 本地服务 + 页面 | `simulator/web/sim_server.py`、`web/sim.html` | 见任务 |
| 浏览器侧边栏 tab | 用户界面（DSH 右侧 Sidebar 的浏览器） | 用户打开 `http://127.0.0.1:8731/` |

模拟器与页面之间**只通过文件 + HTTP 通信**，不使用管道：

## 1. `frame.bin` — 模拟器写，页面读（只读整个文件，不 range 请求）

小端，32 字节头 + 像素：

| 偏移 | 类型 | 含义 |
| --- | --- | --- |
| 0 | char[4] | 魔数 `BX3F` |
| 4 | uint32 | 宽（横屏 320，竖屏 240） |
| 8 | uint32 | 高（横屏 240，竖屏 320） |
| 12 | uint32 | 帧序号 seq，每发布一帧 +1（可用来判断有无新帧） |
| 16 | uint32 | 页面 id：0 菜单 / 1 Home / 2 Gallery / 3 Audio / 4 Settings / 5 Wi-Fi（feat/wifi） |
| 20 | uint32 | 姿态：0 横屏 / 1 竖屏 / 2 横屏倒置 / 3 竖屏倒置 |
| 24 | uint32 | 标志位：bit0 = 有 SD 内容；bit1 = 扬声器在线（waveOut 设备已打开；打不开时音频页显示 `Speaker offline`）；**v1.1** bit2–4 = Wi-Fi 状态 `wifi_state_t`（0 OFF / 1 IDLE / 2 SCANNING / 3 CONNECTING / 4 CONNECTED / 5 FAILED）；bit5–6 = 信号格数 0–3（仅 CONNECTED 时非 0：RSSI ≥ −60 → 3，≥ −72 → 2，其余 1）；**v1.2** bit7–9 = 配网状态 `wifi_prov_state_t`（0 OFF / 1 WAITING / 2 CLIENT / 3 CONNECTING / 4 DONE / 5 FAILED / 6 TIMEOUT）；其余位保留为 0。v1 读者只看 bit0/bit1，不受影响 |
| 28 | uint32 | 图库模式：0 Pics / 1 Video / 2 Text |
| 32 | uint16[] | 宽×高 个 RGB565 小端像素 |

模拟器**先写 `frame.bin.tmp` 再 rename 覆盖 `frame.bin`**，所以读到的文件永远完整。
页面按 seq 去重，seq 不变就不用重画。

帧是**按屏幕原生帧率发布**的（默认 60 fps，见 §6）：模拟器每个 16.67 ms 的格子最多投递一帧，
画面与状态都没变化就不重写文件 —— 所以 seq 表示"内容变了多少次"，静止时 seq 不动、文件也不被写。
`GET /frame.bin` 带 `ETag`，客户端回 `If-None-Match` 且没变化时服务端回 **304**（无正文）。

## 2. `events.jsonl` — 页面写（HTTP POST），模拟器读

`POST /event`，请求体是一行文本命令（末尾换行可有可无）；服务端把它**原样追加**到
`simulator/events.jsonl`（末尾没有换行就补一个）。模拟器自己记录已读到的字节偏移，只处理新增的行；
文件不会被截断或清空，重启时从当时的文件末尾开始读（`sim_main.c:124-153`），所以写给上一个进程的
命令不会重放。

命令（每行一条，字段用单个空格分隔）：

| 命令 | 例子 | 含义 |
| --- | --- | --- |
| `down <x> <y>` | `down 40 200` | 触摸按下（设备坐标，原点左上） |
| `move <x> <y>` | `move 41 201` | 拖动 |
| `up` | `up` | 抬起 |
| `orient <0-3>` | `orient 1` | 模拟把板子转成该姿态（0 横屏 / 1 竖屏 / 2 横屏倒置 / 3 竖屏倒置） |
| `key <name>` | `key esc` | 可选：`esc` 回主菜单（备用通道） |
| `wifi aps <json\|path>` | `wifi aps [{"ssid":"A","rssi":-50,"secure":1}]` | 替换假 AP 表（行内 JSON 数组，或相对模拟器目录的文件路径；按 SSID 去重、按 RSSI 排序，扫描最多 20 条）。默认表 `simulator/wifi_aps.json`，可用环境变量 `BX3_WIFI_APS` 指定 |
| `wifi drop` | `wifi drop` | 模拟断线：CONNECTED → CONNECTING，退避 1 s 起倍增至 60 s 自动重连 |
| `wifi rssi <n>` | `wifi rssi -75` | 设当前 AP 的 RSSI（dBm，夹到 −127…0） |
| `wifi scan` / `wifi forget` / `wifi enable <0\|1>` | `wifi forget` | 仅模拟器/harness 用：直接调 `wifi_scan_start` / `wifi_forget` / `wifi_set_enabled` |
| `wifi prov start\|stop` | `wifi prov start` | `wifi_prov_start()` / `wifi_prov_stop()`：开/关模拟 SoftAP 与本机门户 `http://127.0.0.1:8732/` |
| `wifi prov seed <n>`（别名 `wifi seed <n>`） | `wifi prov seed 7` | 固定随机数，下次 `prov start` 生成的 AP 密码 / token 可复现 |
| `wifi clock +<s>` | `wifi clock +301` | 把配网计时钟拨快 s 秒（测 5 分钟超时） |
| `wifi connect <ssid> <pass\|-> [save]` | `wifi connect Lab - 0` | 仅 harness：调 `wifi_connect`（`-` = 开放网络，save 默认 1）。**密码会以明文出现在 events.jsonl**，只用测试密码 |
| `wifi status` | `wifi status` | 把状态快照写到 `wifi_status.json`（state/ssid/rssi/ip/seq/扫描列表 + prov{state, ap_ssid, ap_pass_len, target_ssid, seconds_left, clients, portal_open}，**不含任何密码与 token**） |
| `quit` | `quit` | 让模拟器退出（正常结束） |

坐标越界由模拟器夹到屏幕范围内，页面不必自己夹。

## 3. `sim.log` — 模拟器 stdout/stderr

服务端启动模拟器时把 stdout/stderr 重定向到 `simulator/sim.log`
（**不要用管道**，本项目沙箱下管道 stdio 会失败）。可执行文件是 `box3_sim.exe`（`--exe` 可改，
见 `sim_server.py:519-520`），与 `sim.log`、`frame.bin`、`events.jsonl` 同在 `--dir` 指向的目录。
模拟器原来就在跑时，`POST /restart` 先结束它再拉起来。

## 4. HTTP 接口（服务端）

| 方法 | 路径 | 语义 |
| --- | --- | --- |
| GET | `/` | 返回 `sim.html`（`Content-Type: text/html; charset=utf-8`，`Cache-Control: no-store`） |
| GET | `/frame.bin` | 原样返回 `frame.bin`，带 `ETag`（`"<seq>-<size>-<mtime_ns>"`）；不存在返回 404 + 说明文本；`If-None-Match` 命中时返回 **304 且无正文** |
| GET | `/state` | JSON：`{"running":bool,"seq":n,"w":n,"h":n,"page":name,"orientation":name,"mode":name,"fps":n,"fps_target":n,"fps_probe":bool,"log_tail":"..."}`，帧头缺失时给 `null` |
| POST | `/event` | 追加命令，返回 204；请求体过大（>1 KB）、空命令、或含换行以外的控制字符（含 `\r`、`0x7F`）时返回 400 |
| POST | `/restart` | 结束并重启模拟器，返回 202 |
| GET | `/shot.png` | 把当前帧转成 PNG 返回（Pillow，缺 Pillow 时 503），没有帧或帧不完整时 404 |
| GET | `/health` | `{"ok":true}` |

> 本表已于 **2026-10-07** 逐条与 `web/sim_server.py` 的实际实现核对（路由、状态码、`/state` 字段名、
> 端口、1 KB 上限、ETag 格式、304 无正文、Pillow 懒加载）。

- 端口默认 **8731**，可用 `--port` 覆盖；只监听 `127.0.0.1`。
- 只允许本机访问，不做鉴权（本地模拟器，无敏感数据）。
- 服务端是 Python 标准库实现（`http.server`），**不得引入第三方依赖**（Pillow 允许：本机已装）。
- 服务端启动模拟器用 `subprocess.Popen(..., stdout=日志文件, stderr=日志文件)`（文件重定向，不是管道），
  并透传 `--fps <n>`（`--fps` 默认 60）与可选的 `--fps-probe`（`--probe`）。
- 页面不需要轮询 `/state`，`/state` 主要是给命令行与调试用；页面从 `frame.bin` 头里拿状态。
- `/state` 的 `fps` 是**最近窗口内新帧的速率**，最近 3 秒没有新帧就报 0（静止时是 0，不是"上次的 60"）。

## 5. 页面要求

- 单文件 `sim.html`（内联 CSS/JS，不引用外部 CDN/字体）。
- 画布按设备像素 1:1 渲染到离屏 canvas，再用 CSS 放大显示（`image-rendering: pixelated`），
  外框画一个机身边框，角落写分辨率与姿态。
- 顶部工具条：四个姿态按钮（横屏 / 竖屏 / 横屏倒置 / 竖屏倒置）、重启模拟器、截图链接、
  一行状态（seq、页面、图库模式、FPS、最后一次错误）。
- 指针事件：`pointerdown/move/up` → `down/move/up`，坐标 = 画布内位置按比例换算成设备坐标，
  取整并夹到 `[0,w-1]`、`[0,h-1]`。
- 每 **16 ms** 轮询一次 `/frame.bin`（60 Hz 量级），带 `If-None-Match`；用"上一请求未回就不发下一个"
  避免堆积，304 不算错误；请求失败时在状态行显示错误，不弹窗、不停止轮询。
- RGB565 → RGBA 的转换在 JS 里做（`Uint32Array` 按 ABGR 组装），不要每个像素调函数。
- 页面宽度自适应侧边栏（侧边栏很窄，320×240 的设备屏建议按容器宽度等比缩放，最大 2×）。

## 6. 锁帧与实测数据

- 锁帧值 = **屏幕原生帧率**：ST7789VW 的 FRCTRL2(C6h) 默认 `0Fh` = 60 Hz（`ST7789.pdf` p.285），
  IDF 的 `esp_lcd_panel_st7789` 不写这个寄存器，所以面板就是 60 Hz。
- 模拟器侧：`LV_DEF_REFR_PERIOD 10`（必须小于锁帧周期）、LVGL 时钟取自 QPC、主机 tick 1 kHz、
  `host_board.c` 里按 16.67 ms 绝对格子发布。`--fps N` 可改锁帧值，`--fps 0` 关闭锁帧。
- 实测（本机，`web/fps_check.py`）：锁 60 时 59.99~60.4 fps、间隔中位 16.67 ms、相位漂移 ≤6.7 ms；
  `--fps 30` 时 30.03 fps、间隔中位 33.35 ms；空闲时 0 帧；`key esc` 翻页从写命令到新页面发布完成
  中位约 32 ms（触摸路径约 49 ms，含 host 侧为防丢拍多报的两拍按下）。
- 板上的真实上限另有两处（模拟器**不**模拟）：SPI 40 MHz 下全屏 320×240 一帧 ≈30.7 ms（全屏重绘
  ≈32 fps，局部刷新才跟得上面板）；固件 `CONFIG_LV_DEF_REFR_PERIOD=33`（≈30 fps 目标刷新率）。

## Wi-Fi 模拟（v1.2，`host/host_wifi.c` + `host/host_wifi_portal.c`，实现冻结 `wifi.h` v2）

- STA：连接延时 800 ms；密码 `wrong`（或 SSID 不在表中 / 加密 AP 空密码）→ 新凭据 FAILED；已保存/连过的网络断线后退避 1 s→60 s 无限重连；已连接时扫描保持 CONNECTED，结束时 `wifi_status_seq()` +1；`status.ip` 网络字节序（192.168.4.x）。
- 模拟 NVS（命名空间 `box3_wifi`）：`<--dir>/nvs_box3_wifi.txt`，STA 密码 XOR 混淆十六进制（`pass_obf=`，**混淆不是加密**，与设备上未加密 NVS 同属已知限制）。重启后自动连；无凭据时 `wifi_init()` 自动 `wifi_prov_start()`。
- 配网：每次 `wifi_prov_start()` 重新随机生成 AP 密码（8 位，去 0/O/1/l/I）与 16 字节 hex token；AP 名 `BOX3-B3A5`（假 MAC）。**AP 密码和 token 不写日志、不落盘**（AP 密码只在 `wifi_prov_get_status()` 里供屏幕/二维码 `WIFI:T:WPA;S:<ap>;P:<pw>;;` 用）。不做 DNS 劫持。
- 门户 `127.0.0.1:8732`（仅在 AP 开着时监听）：

| 方法 路径 | 结果 |
| --- | --- |
| `GET /` | `components/wifi/web/portal.html`（缺失时用内置最小页），所有 `{{TOKEN}}` 换成当前 token |
| `GET /scan` | `{"aps":[{"ssid","rssi","secure"}],"token":".."}`，重扫限速 10 s |
| `POST /connect` | 表单 `ssid`、`pass`、`token`（空 pass = 开放网络）。202 受理；403 token 错/Host 错/AP 已关；400 输入非法（ssid 1–32，pass 空或 8–63；**不回显 pass**）；409 正在连接；413 体 > 256 B |
| `GET /status` | `{"state":"waiting\|connecting\|connected\|failed","ip":"a.b.c.d","reason":"auth\|no_ap\|timeout\|other\|"}`，不校验 Host，不含 token |
| 探测路径、未知路径 | 302 → `http://192.168.4.1/` |

  `/`、`/scan`、`/connect` 要求 Host 为 `127.0.0.1:8732` 或 `192.168.4.1`：GET 其它 Host → 302 `/`，POST → 403。token 比较为常数时间。
- AP 关闭条件：`wifi prov stop`；5 分钟无成功（`wifi clock` 可快进）→ TIMEOUT；成功 → DONE，3 s 后关；同一会话 5 次失败提交 → FAILED 并关。关闭后端口不再监听，`POST /connect` 不可能 202。
