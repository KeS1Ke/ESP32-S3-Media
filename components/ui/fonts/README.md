# Weather font

`../src/weather_font.c` is generated from **Noto Sans CJK SC Regular** (SIL Open Font License 1.1). Copyright and license are preserved in `OFL-NotoSansCJK.txt`. The font is renamed `weather_font` in firmware.

Source: https://github.com/notofonts/noto-cjk/blob/main/Sans/OTF/SimplifiedChinese/NotoSansCJKsc-Regular.otf

The generator is `tools/make_weather_font.py` (pinned `lv_font_conv@1.5.3`). It includes ASCII, GB2312 CJK ideographs and weather/UI punctuation at 16 px, 1 bpp. Generated C is committed, so firmware builds require neither npm nor the original font file. It does not depend on the media task's SD-card font.

Source OTF SHA-256: `2c76254f6fc379fddfce0a7e84fb5385bb135d3e399294f6eeb6680d0365b74b`.
