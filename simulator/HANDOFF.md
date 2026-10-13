# 交接：模拟器的板级音频模型（ES8311 音量 / 功放底噪 / I2S ppm / DMA 饿死）

> **2026-10-13 — OpenCode Go usage（`feat/opencode-usage`）**  
> Host stub：`host/host_plan_monitor.c` 代替真实 HTTPS `opencode_go_fetch`；`host/host_usage_store.c` 提供 in-RAM `usage_store_*`（萨尼娅）；假 Key 仅 `test-key` / `test-key-auth` / `test-key-forbidden`（或空 → NO_KEY）；fixture 在 `fixtures/usage_*.json`。单元测试：`./test_opencode_parse fixtures`（`build_sim.sh` 会编并跑）。  
> **UI 调用：** 有 Key 时 `opencode_go_fetch("test-key", &snap, 0, &res)`（或从 `usage_store_get_key` 取假 Key）；无 Key 传 `NULL`/空串。`BOX3_SIM_USAGE=ok|rate_limited|partial|auth|forbidden|nokey`；`BOX3_SIM_USAGE_JSON=<path>` 可覆盖；`BOX3_SIM_USAGE_KEY` 可种子假 Key。  
> **菜单断言（已跟）：** 4 格 Home / Gallery / Audio / **Plans**（无 Settings 磁贴）。`PAGE_*` 不重排：`sim_ctl` / PROTOCOL = 0 menu / 1 home / 2 gallery / 3 audio / 4 settings（保留）/ 5 plans / 6 usage。`SIM_SRCS` 含 `ui_plans.c` / `ui_usage.c`；壳临时 `#include` 宿主 hack 已清。不推、不独占跑模拟器 QC。


> 2026-10-08：本文音频标定记录使用旧 CD 播放器布局。当前主菜单仅触摸，Audio 使用实体键切歌/播放与独立音量滑动条；交互坐标见 [README](README.md#主菜单与音频页操作2026-10-08)，不要复用本文旧按钮/滑杆坐标。

> 这份文档只写**状态、证据、待办和坑**，给"下次继续"用。怎么用看 [README.md](README.md)，
> 文件与 HTTP 约定看 [PROTOCOL.md](PROTOCOL.md)。日期：2026-10-06。

> 2026-10-12：摄像头宿主后端（`BX3_CAM` / `cam` / page id 5）的用法与能验边界写在 [README.md](README.md#摄像头页2026-10-12)，本文不重复。

## 0. 现在的状态

- **代码完成**：四个模型全部**可选、默认关闭**。不给任何 `BOX3_SIM_*` 开关时，行为与改动前一致
  （同一首、同一 25% 音量：`peak` 0.244 → 0.256、`underruns=0`、`starved=0ms`）。
- **构建通过**：`simulator\build_sim.bat` → `BUILD OK`，产物 `simulator\box3_sim.exe`（`/W3`、`/DEBUG`）。
- **固件树本次一行未动**：`00-build\box3_template\components\media\src\audio_out.c` 等 18 个已改动文件的
  mtime 全部落在 09-27…10-04，早于本次工作。
- **进程**：写这份文档时已 `python sim_ctl.py quit`，模拟器与服务端都不在跑（8731 无监听）。
  之前那个还活着的 `box3_sim.exe` 是服务端被关掉后留下的孤儿进程，已经停掉。
- **唯一没有闭环的用户可见结论**：ES8311 的音量曲线在真机上是否成立（见 §3.1）。
  模拟器侧的证据是充分的（抽头实测），但"真机上 100% 会不会削波、低音量是不是几乎没声"必须真板验。

## 1. 下次从哪一行开始

按想做的事挑一行：

| 想做什么 | 起点 |
| --- | --- |
| 复现本次全部实测数字 | §2.2 的三条命令，逐个 tag 跑，对照 §2.4 的表 |
| 把占位电平换成真实测值 | §3.2：先按 §2.3 在真板上量，再回填 `host/host_audio.c` 的默认值和 README 表 |
| 修固件的音量映射 | §3.1：改点 `audio_out.c:513` 的 `audio_hw_set_volume()`（**改固件要用户先批准**） |
| 补 AVI 音轨 | §3.4 |
| 先把声学验证恢复起来 | §3.5（本机环回端点已经不接输出，见 §4.2） |

## 2. 这次做了什么、怎么验的

### 2.1 四个开关（全在 `simulator/host/host_audio.c`）

| 变量 | 建模内容 | 数值来源 |
| --- | --- | --- |
| `BOX3_SIM_ES8311=1` | 用 ES8311 的 dB 音量曲线代替线性增益（寄存器 0x32），并做 16 bit 削波 | 曲线是**外部来源**（[rusty_esp_audio_core es8311.rs](https://docs.rs/rusty_esp_audio-core/latest/src/rusty_esp_audio_core/chip/es8311.rs.html)，它自称按 esp-adf + 数据手册重写）→ **待核对** |
| `BOX3_SIM_AMP_NOISE=<dBFS>` | 功放/编解码器底噪（白噪 + 低频加权），`<dBFS>` 就是合成 RMS；并在**上电**与**解除静音**时注入一个 64 帧的冲击 | 两个电平都是**占位值** → 待真板标定 |
| `BOX3_SIM_PPM=<ppm>` | DAC 时钟相对系统时钟的偏差（正 = DAC 更快），按 `(1+ppm)` 改重采样步长 | 数值**未测**，逻辑与分析仪量 BCLK/WS |
| `BOX3_SIM_STALL_MS`（+`BOX3_SIM_STALL_AT_MS`，默认 1500） | 模型重启后约 N ms 处**一次性**扣住喂数线程，给饿死模型制造输入 | 自检用 |

量尺两个，也走环境变量：`BOX3_SIM_TAP=<file.wav>`（DAC 抽头：把交给 `waveOutWrite` 的样本写成
16 bit 立体声 WAV；**是抽头不是环回**）和 `BOX3_SIM_DRAIN_DEBUG=1`（打排空模型的前 40 次喂数、
每次重启的原因）。开关是环境变量而不是参数，是因为 `web/sim_server.py` 拉起 exe 时只传 `--fps`，
环境变量顺着进程继承下来，不用改启动代码。

### 2.2 复现命令（都跑过）

```powershell
cd <repo>\simulator
python sim_ctl.py quit                 # 有实例在跑就先停（否则重编撞 LNK1168）
.\build_sim.bat                        # 需要重编时
```

**默认实例**（用户的曲子、真实素材卡）：

```powershell
$env:BOX3_SIM_ES8311="1"               # 或 $env:BOX3_SIM_AMP_NOISE="-60" / $env:BOX3_SIM_PPM="100000"
$env:BOX3_SIM_TAP="$PWD\.artifacts\tap.wav"
python web\sim_server.py --port 8731   # 服务端拉起的 exe 继承这些变量；改完点页面「重启模拟器」或 POST /restart
# 环境变量取自**服务端进程**，改了就重启服务端
```

**隔离实例**（要试多组开关时用这个，不动用户的曲子）：

```powershell
cd <workspace>\.artifacts\tmp\amp_probe
python drive.py --tag es8311_50 --env BOX3_SIM_ES8311=1 --volume 50 --seconds 8
python analyze.py run\es8311_50.wav --peak-hz     # 时长/峰值/RMS/主频
```

`drive.py` 自己起 exe（`--dir run --sdcard card`，即隔离的日志/帧/事件与一张只放了
120 s、1 kHz、幅度 0.5 的 `tone.wav` 的卡），点菜单→音乐→滑杆→Play，结束时写 `quit`。
它内部有两条经验：**启动后必须先往 events.jsonl 写一行无意义命令**（模拟器首轮从文件末尾开始读，
不写占位会让第一次点击被吞、后面所有点击错位一格）；坐标要按重写后的 Audio 页给——
**320×240 横屏**：菜单音乐 `(240,195)`（Plan A 3 格）、Prev / Play / Next `(181,195) (231,195) (281,195)`、
音量滑杆行 `y=224`（`x` 从 12 起、宽 212，即 0%→12、50%→118、100%→224，按下即设值不用拖）；
**240×320 竖屏**另有一套 `(62,284) (120,284) (178,284)` 与 `y=312`（0%→36、50%→110、100%→184），
点之前先看 `/state` 的 `orientation`。完整表与实测记录在 [README.md](README.md) 的"音频页控件坐标"。
⚠ **`.artifacts/tmp/amp_probe/drive.py:27-30` 里还是旧常量**（`MENU_MUSIC=(192,205)`、
`BTN_PLAY=(165,145)`、`SLIDER_Y=186`、`22→302`）：那是 Audio 页重写（CD 播放器形态）之前的布局，
现在 `(165,145)` 与 `y=186` 都点空，复用那个脚本前先按上面的数值改掉。

### 2.3 真板标定要量什么（还没做，这是 §3.2 的输入）

| 要的量 | 怎么量 | 用来填 |
| --- | --- | --- |
| 0 dBFS 满幅音 + 100% 音量下的 THD/是否削波 | 板上放 1 kHz 满幅，录 DAC 输出或麦克风看波形顶部 | 判定 §3.1 的曲线对不对 |
| 0% 音量下的输出噪声 RMS（按 A 计权或就宽带 RMS） | 板上进 0% 音量，录输出 | `AMP_NOISE` 默认值（现在 −80 是占位） |
| 上电/切歌瞬间的冲击幅度与时宽 | 录上电那一下 | `POP_PEAK_DBFS`（现在 −40 是占位）与 64 帧时长 |
| BCLK / WS 实际频率 | 逻辑分析仪或示波器（板子是 master，直接量） | `PPM` 默认值（0 = 按理论值） |

### 2.4 已量到的数字（DAC 抽头 + 1 kHz 幅度 0.5 的测试音，滑杆 51% 除注明外）

| 开关 | 抽头里量到 | 解析值/设计值 |
| --- | --- | --- |
| 无（线性 51%） | 峰值 0.25391、RMS −14.92 dBFS | 0.5 × 0.5078 = 0.2539 |
| `ES8311=1`（51%） | 峰值 0.01492、主频 1000.00 Hz（日志 `ES8311 -30.5 dB`） | 0.5 × 10^(−30.5/20) = 0.01493 |
| `ES8311=1`（76%） | 峰值 0.56097（日志 `ES8311 +1.0 dB`） | 0.5 × 10^(+1.0/20) = 0.5610 |
| `ES8311=1`（100%） | 峰值 1.00000、RMS 0.98929 | +32 dB → 削波（方波 RMS≈1） |
| `AMP_NOISE=-60`、0% | RMS **−60.09** dBFS；冲击只在第 1 个缓冲、−39.9 dBFS | 旋钮即 RMS；注入右界 −40 dBFS |
| `PPM=100000` | 主频 **1099.99 Hz** | 1000 × 1.1 = 1100 |
| `STALL_MS=800` | 日志 `output starved: 728 ms of silence fed to the DAC (worst 728 ms, 1 events)` | 800 减去当时仍在队列里的 ~72 ms |
| 默认、连续播 100.3 s | `starved=0ms`；8704 个设备缓冲峰值**全部** = 12416（无一块掉） | 队列从未被喂断 |

另外 `dumpbin /imports box3_sim.exe` 只有 `waveOut*` + `timeBeginPeriod`（含新增的**只读**
`waveOutGetVolume`），**没有** `waveOutSetVolume`、没有任何 mixer API —— 这是"不碰系统音量"这条
约束的机器可验证证据，改完 code 可以再跑一次核对。

## 3. 没做的 / 待办（含难度判断）

### 3.1 ES8311 音量曲线（**要真板验，然后可能改固件**）

现状：模拟器按数据手册口径实现。固件写的是

```c
/* 00-build\box3_template\components\media\src\audio_out.c:513 audio_hw_set_volume() */
es_write(0x32, (uint8_t)((percent * 255) / 100));
es_write(0x31, percent == 0 ? 0x20 : 0x00);
```

而寄存器 0x32 是 dB 台阶（0xBF = 0 dB、0.5 dB/步、0x00 = −95.5 dB、0xFF = +32 dB），于是
`percent*255/100` 这条线性映射变成：25% ≈ **−64 dB**（几乎没声）、50% = −32.5 dB、76% 起是**正增益**、
100% = **+32 dB**（必然削波）。滑杆下 3/4 是"看着有、实际听不见"。

待办顺序：① 真机上用 0 dBFS 测试音验 100% 是否失真、25% 是否几乎没声、对照数据手册确认 0x32 的
台阶定义；② 若成立，改 `audio_hw_set_volume()` 的映射（例如先把 percent 映射到 dB 再换成寄存器码，
或按应用需要的响度曲线），**这是固件行为变更，动手前要用户点头**；③ 改完把模拟器这边的
`volume_gain()` 跟着对齐，并把 README 的表述从"照手册实现"改成"某日期起固件已改"。

### 3.2 占位电平要标定

`AMP_NOISE` 默认 −80 dBFS、冲击 −40 dBFS 都是占位。按 §2.3 拿到真板数字后，回填
`host/host_audio.c` 的 `s_amp_noise_dbfs`、`POP_PEAK_DBFS`，并更新
`README.md` 的「已经量到的数字」表（表里"数据来源"列要写清是实测还是占位，别再留模糊）。

### 3.3 有意不做的两件事（别当遗漏）

- **采样时钟的随机抖动**：共享模式 waveOut 会把我们的流交给系统混音器重采样，注入的"抖动"不是
  那条链路上的抖动，固件也看不到它 → 做了只能是假精确。
- **class-D 载波**（NS4150B 的 250–400 kHz）：远在 44.1 kHz 的 Nyquist 之上，这条路表达不了。

### 3.4 AVI 音轨（未建模，中到大工程）

`media/` 里视频走 `video.c`，主机侧 `host/host_media.c` 现在**没有**视频音轨这条路径。
要做就得把 AVI 的音轨解析（RIFF/Avi 的音频流、常见的 MP3/PCM）接进同一个 `audio_hw_write`，
并决定"视频播放时音频和音乐谁占喇叭"（板子上 `media.c` 有先把音乐流 flush 掉的行为，
`audio_hw_flush_output` 的注释就是这个语义）。上次用户明确先不做。

### 3.5 声学验证（本机受限，见 §4.2）

现在能用的是：DAC 抽头（强证据，但它只证明"进程发出了什么"）+ 麦克风（弱证据）。
上次（10-05，环回还通时）的记录：1 kHz A/B 环回 83.4% vs 0.5%、音乐频谱相关 0.888。
本次只有"播放中麦克风 1 kHz 带内 +5.7 dB"。**最终还得用耳朵确认**，这是唯一替不了的验收项。

## 4. 坑（下次别重踩）

### 4.1 模型本身被量出来的四个 bug（都写在代码注释里了）

1. **排空模型毫秒取整的系统偏差**：52 s 干净播放报出 843 ms 幻报饿死。板子喂数粒度 46.44 ms，
   `/1000` 截断在减法/加法两侧互相抵消；这里粒度 11.61 ms 且 `waveOutWrite` 立即返回，喂数时间戳
   带着 ~5 ms 等待粒度的抖动，截断就成了系统性亏空。改成**帧精确 + 余数进位**后 100.3 s 稳态 `starved=0`。
2. **冲击计数器不清零**：`s_pop_left` 减到 0 后没写回，导致每个缓冲都重放一次 pop（频谱里 86 Hz
   谐波串是 11.6 ms 一次的痕迹，峰值 415 远超模型上界）。修完：冲击只在前 64 帧，−39.9 dBFS。
3. **"阻塞写入抵扣"把真实饿死也吞了**：曾用 `write_us > 20000 → dev_model_restart` 并把 `blocked_us`
   减掉，结果注入 800 ms 报 0 ms。回到与板子完全一致的口径（不抵扣）后量到 728 ms——驱动那 ~300 ms
   起播阻塞本来就被"激活时重启模型"吸收，不需要额外豁免。
4. **停顿注入落在合法 flush 上**：最初被"打开曲目时的 flush"（板子也这么设计）豁免。改成
   "模型重启后第 N 个喂数"才落在真实播放中。

### 4.2 本机环境（与代码无关，但会误导结论）

- **本机环回端点没有接在输出上**：Python 自己放满幅 1 kHz 时环回只有 −76…−78 dBFS 底噪，
  同一次测量里麦克风听得见（纯音带内 −4）。判定工具：`python web\loopback_selfcheck.py`
  （它放满幅 1 kHz，比较环回与麦克风，exit code 1 = 环回没接在输出上）。**先用它判定再信环回**。
- **`pip install` 被沙箱拒**：`sounddevice` 已解包在 `.artifacts\pydeps`，脚本要带
  `$env:PYTHONPATH="<workspace>\.artifacts\pydeps"` 才能 import（`.artifacts/` 在工作区、不在本仓库内）。
- **`NtSuspendProcess` 用不了**：`OpenProcess(0x800)` / `(0x1F0FFF)` 都返回 `err=5`（ACCESS_DENIED，
  沙箱）→ 冻结进程这条路放弃了，改用上面的停顿注入。
- **系统音量/静音/驱动一律不碰**（用户明确要求）：`waveOutGetVolume` 是只读地打一行日志，
  这台机器返回 `0xFFFFFFFF`（驱动不报）。听不到声音时先看系统音量、音量合成器、是否路由到蓝牙。
- **`LNK1168`**：重编前先 `python sim_ctl.py quit`。
- **工作区根不是 git 仓库**（`simulator/` 自己有一个 `.gitignore`）：拿不到 `git diff`，
  改动清单看本文 §5。
- **用户的素材卡不要覆盖**：`simulator\sdcard\MUSIC` 里 5 首真曲子 + 2 张 PNG + 字体/文本；
  `seed_sdcard.py` 只补空缺，别写"清空重来"的脚本。

### 4.3 板子侧的契约常量（对照实现时用）

| 常量 | 值 | 位置 |
| --- | --- | --- |
| `MEDIA_OUT_HZ` / `AUDIO_MIN_HZ` / `AUDIO_MAX_HZ` | 44100 / 8000 / 96000 | `audio_out.c`、`media_internal.h` |
| PCM ring | 64 KB（`AUDIO_RING_MS` 的毫秒表述） | `audio_out.c` |
| DMA | 8 × 512 帧 ≈ 93 ms，`auto_clear` 整块静音 | `audio_out.c` |
| 写超时 | 板子 250 ms；宿主 `waveOut` 推送 1000 ms | 各自的 `audio_hw_write` |
| 宿主设备队列 | `DEV_BUFS 8` × `DEV_BUF_BYTES 2048` = 512 帧/缓冲 = 92 ms | `host/host_audio.c` |
| 饿死日志 | `output starved: %ld ms of silence fed to the DAC (worst %ld ms, %ld events)` | 两边同款文案 |

## 5. 文件清单

**本次改动（都是模拟器侧）**

| 文件 | 改动 |
| --- | --- |
| `host/host_audio.c` | 四个模型 + 抽头 + 排空调试日志；ES8311 音量曲线、底噪/冲击注入、ppm 重采样步长、帧精确排空记账 |
| `README.md` | 新增「板级模型：可选」（开关表、实测数字表、DAC 抽头）；「声音」一节重写验证流程；坐标更正 |
| `web/README.md` | 量声音一节补 `loopback_selfcheck.py` 与 2026-10-06 的环回失效 |
| `web/audio_check.py` | 文档串更正（删掉过时的"MME 5 号设备可用"结论），指向自检脚本 |
| `web/loopback_selfcheck.py` | 新增：环回是否接在输出上的自检 |
| `HANDOFF.md` | 本文 |

**临时脚本（`.artifacts\tmp\amp_probe\`，不属于交付物，标定做完前建议留着）**

| 文件 | 作用 |
| --- | --- |
| `drive.py` | 起隔离实例、驱动到播放、按 `--env` 试开关组合、抽 WAV |
| `analyze.py` | 离线量抽头 WAV 的时长/峰值/RMS/主频（不信任头部，硬杀留下的 size=0 也能读） |
| `mic_tone.py` | 麦克风纯音 A/B（环回不可用时的弱证据） |
| `card\MUSIC\tone.wav` | 120 s、1 kHz、幅度 0.5 的测试音（隔离卡的素材） |
| `run\*.log` / `run\*.wav` | 本次各 tag 的原始证据（`steady.wav` 17.8 MB 是那条 100.3 s 稳态） |

同级还有 `.artifacts\tmp\probe_inputs.py`（枚举 PortAudio 输入端点）、`mic_ab.py`、
`loopback_control.py`（Python 自己放音测环回的对照）。

## 6. 纪律（沿用）

- 模拟器只做"把 PCM 交给默认输出设备"这一层；**系统音量/静音/驱动/路由不动**。
- 固件树的任何改动，先说明影响并取得用户同意；模拟器改动不需要。
- 报告里区分**实测**、**解析值**、**占位值**、**推断**，别混着说（README 的表也要保持这个口径）。

## 7. 知识图谱（graphify）的范围与更新

> **历史快照**：这一节记的是 **2026-10-06 01:15** 那一次重建（`graphify-out/graph.json`、
> `GRAPH_REPORT.md`、`cost.json` 的 mtime 都是这个时间），与本文其余部分的音频模型无关；
> 里面的节点/边/社区数、脚本路径与 token 数都按当时的状态，之后固件与模拟器的改动都没有重跑，
> 别把它当成"图是最新的"。下次按本节末尾的 `--update` 流程更新。

2026-10-06 把图**重新根化**到工作区根，这样固件与模拟器在同一张图里，跨边界的边（模拟器的
`host_audio.c` ↔ 固件的 `audio_out.c`、两边的 `media_internal.h` 契约）才连得起来。
范围由**工作区根**的 `.graphifyignore` 钉死（该文件在工作区根，不在本仓库内，所以这里不给链接）：
收固件源码/文档、模拟器、
根目录的两份方案文档；排除 `.artifacts/`、`instruction/`（PDF 手册）、`managed_components/`、
模拟器二进制与运行产物、生成的 `host_assets.c`、`*.png`。

- 扫描根与解释器记录在 `graphify-out/.graphify_root`、`graphify-out/.graphify_python`。
- **因为换了根，节点 ID 整体变了**（源码路径前缀从 `components/...` 变成
  `00_build_box3_template_components_...`）；旧图备份在 `.artifacts/archive/gf_update3/backup_old/`（2026-10-08 从 `.artifacts/gf_update3/` 原样移入）。
- 本次重建结果：**836 节点 / 1710 边 / 52 个社区**（77 个文件，81% EXTRACTED、19% INFERRED），
  边界完整：0 悬空端点、0 重复 id；token 约 2.5 万入 / 0.6 万出（估算，明细在 `cost.json`）。
  **注意**：本文这一节是在抽图之后写的，所以图里存的还是改写前的这一节，下次 `--update` 会重抽
  这一个文件（约 1 个文档的语义成本）——别把它当成"图坏了"。
- 重建流程的脚本留在 `.artifacts/archive/gf_update3/`（`01_detect` → `02_ast` → `03_cache` → 子代理分块 →
  `05_merge_sem` → `06_merge_ast` → `07_health` → `08_build` → `09_labels`(+`labels.json`) →
  `10_finalize`，辅助脚本 `9x_*.py` 用于排查）。几个已经踩过的点：
  - 沙箱里**进程池不可用**（`ProcessPoolExecutor` 开命名管道 → `WinError 5`），AST 必须
    `extract(..., parallel=False, root=<扫描根>)`；
  - AST 的 `imports` 边会指向 `esp_log`/`stdio`/`stdint` 这类**模块名**，它们没有对应节点，
    所以"悬空端点"里 232 处是正常的，建图时会剪掉；**语义端点悬空才是真问题**；
  - **拼函数节点 id 别带扩展名段**：函数是 `<不带扩展名的路径>_<符号>`
    （`..._audio_out_audio_hw_set_volume`），只有类型/符号节点才形如 `..._audio_out_c_esp_err_t`；
    这次子代理按我给的错例样拼了一条 `..._audio_out_c_audio_hw_set_volume`，用
    `11_fix_endpoints.py` 改成正确 id 后语义悬空从 2 处收敛到 0；
  - 中文文件名（`器件.md`/`界面.md`…）在机械规则下会得到相同的 stem（一串下划线），
    所以节点 id 的区分全靠实体名——分块时同一批中文文档尽量不要拆到两个子代理里。
- 下次改动后增量更新：`--update` 流程（`graphify.detect.detect_incremental` → 变更文件的
  AST + 语义抽取 → `build_merge` → 重新聚类/报告/HTML）。改动的文件若只有代码，语义这步可以
  整段跳过（AST 是确定性的、不花 token）；改了 `*.md` 才需要语义抽取。
  重新聚类会让**社区编号变**，`labels.json` 是按编号索引的，届时要按成员重叠重新对一遍名字。
- 输出：`graphify-out/graph.html`（交互图）、`GRAPH_REPORT.md`（审计报告）、`graph.json`。
- 上一次运行的 token 数与次数在 `graphify-out/cost.json`；别把它当"必须重建"的理由，
  `--update` 与语义缓存（`graphify-out/cache/`）会省掉没变的文件。

