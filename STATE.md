---
updated: 2026-10-10
base_commit: 9337ee4
verify: "ninja -C build" # ESP-IDF 环境；期望 exit 0。最终 app 0x1ac080 字节。
---

# 目标

Audio 曲名统一为 16 px 高的黑色细体透明单行，修复日文字模转置和错误映射，超宽标题保持滚动。

# 进度

- [x] 曲名字形与细体 `components/media/src/text_draw.c:769`；基线 9337ee4，未提交；COM11 上 引/リ/レ/保/あ/か/音/乐/中 与独立正确字模逐像素一致。
- [x] 透明标题 `components/ui/src/ui_audio.c:139`；基线 9337ee4，未提交；真实 LCD 绘制数据核验两首歌，空白像素等于页面背景，笔画像素为纯黑。
- [x] 滚动与复制 `components/media/src/media.c:385`；基线 9337ee4，未提交；80/208/288 px 视口、长名移动、短名静止、隐藏冻结、重入停留、小缓冲保护及 3000 次复制通过。
- [x] 正常入口与最终固件 `main/main.c:9`；基线 9337ee4，未提交；构建 exit 0，COM11 写入校验通过，ELF 286ec7454… 匹配，20 s 菜单/SD/按键/codec 正常，无 panic/assert/watchdog。
- 验证记录：工作区级 `.artifacts/player-ui/2026-10-10/RESULT.md`；实机标题截取同目录 `device-title-japanese.png`。

# 阻塞

- 本次修复无阻塞；未请求提交或推送。
- Gallery Video/Text 无 UI 入口仍待产品决策，见 `docs/adr/0001`。

# 边界

- 保留既有工作树修改；公共媒体 RGB565 接口和滚动时序保持原样。
- 未运行或构建模拟器；仅同步宿主资源生成声明以提供新增字库符号。
- Gallery/正文绘制、SD 卡内容、按键和音量交互未改。此次真实 UI 像素合成检查为横屏，另检验了竖屏标题视口宽度。
- JP16 使用已核对的固件字库；其缺少的字由卡上 GBK 回退。旧卡 JP16 的正文问题不在本次 Audio 范围内。
- 旧 STATE 保存在 `.artifacts/_preserved/STATE.md.bak_20261010_audio-font-fix`。
