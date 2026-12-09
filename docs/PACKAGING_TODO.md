# BeatWeaver 1.0.0 打包待办

> 记录打包发布前必须处理的事。**不要删这个文件**，打包时逐条核对。

---

## 【必做】内嵌 OGG 转码能力

### 背景

冰与火之舞（ADOFAI）用 GameMaker 引擎，对 mp3 解码不稳定。
用户实测：音乐唱到一半突然断掉（"听雨的声……啪一下没了"），
而谱面时长、音频文件完整性全部正常——是格式兼容性问题。

[ADOFAI 官方编辑器指南](https://adofaieditor.gitbook.io/english/editor-menu-list/song-settings)：

> Audio file for your level music (Accepts .ogg .mp3 .wav .aiff .aif) **(Ideal: .ogg)**

所以打包时必须把音频转成 OGG。

### 当前实现（v0.1，依赖外部 ffmpeg）

`src/AudioConvert.h` 调用系统 ffmpeg：

```
ffmpeg -y -loglevel error -i 输入.mp3 -vn -map 0:a -c:a libvorbis -q:a 6 输出.ogg
```

探测顺序：PATH → 常见安装位置（含 `D:/msys2/ucrt64/bin`）。

**问题：用户机器上不一定有 ffmpeg。** 找不到时程序会退回原格式并警告，
对最终用户来说等于"音乐还是会断"。

### 1.0.0 必须做的事

把转码能力打包进发行版，用户开箱即用。

### 方案对比

| 方案 | 体积 | 优点 | 缺点 |
|---|---|---|---|
| **A. 打包 msys2 ffmpeg 全家桶** | **36.7 MB** | 现成可用 | 体积大；avcodec 单个就 19.7MB；依赖 libwinpthread 等，兼容性风险 |
| **B. 静态编译 ffmpeg** | 全静态 70-80 MB / 裁剪后 5-10 MB | 单文件无依赖 | 需自己裁剪或找第三方构建 |
| **C. 内嵌 libvorbis + libogg** | **~0.6 MB** | 极小，直接编进 bw.exe | 需写转码代码（miniaudio 解码 → libvorbis 编码） |
| D. 改用 wav 打包 | 巨大（未压缩） | 零依赖 | 一个 4 分钟曲子约 40MB，zip 体积爆炸 |

### 推荐：方案 C

理由：

1. **体积最优**：libvorbis ~0.5MB + libogg ~0.1MB，比方案 A 小 60 倍
2. **无外部依赖**：直接编进 bw.exe，用户开箱即用
3. **技术路径清晰**：
   - 解码：项目已用 miniaudio（`AudioCore.h`），本来就支持 mp3/wav/flac/ogg
   - 编码：libvorbis 提供 `vorbis_encode_init_vbr()` 做 VBR 编码，配合 libogg 封装
   - 现成的参考实现很多（如 stb_vorbis 的反向、libvorbisenc 官方示例）
4. **稳定性可控**：不引入 pthread/gcc 运行时这类容易出问题的依赖

实现要点：

```
现有 loadAudio() 已经能解码出 float PCM（单声道、原始采样率）
→ 需要改成保留立体声（编码质量更好）
→ 调用 libvorbisenc 的 vorbis_encode_init_vbr(vd, channels, rate, quality)
→ 逐块 vorbis_analysis_buffer → vorbis_analysis_wrote → vorbis_bitrate_flushpacket
→ ogg_stream_packetin → ogg_stream_flush 写入文件
```

**注意**：`AudioConvert.h` 目前是 header-only（因为 build.bat 只编译 main.cpp
一个翻译单元）。换成 libvorbis 后也需要保持这个结构，或修改 build.bat 支持多文件。

### 兜底策略（即使用方案 C 也要保留）

1. 已经是 `.ogg` 的输入 → 直接跳过转码
2. 转码失败 → 退回原格式 + **明确提示用户**
3. 绝不让转码失败阻断生成

### 验证清单

- [ ] 打包后**在没有装 ffmpeg 的机器**上测试
- [ ] 输出的 .ogg 时长与原音频一致（用系统 API 或 ffprobe 核对）
- [ ] `settings.song` 与实际文件名一致
- [ ] zip 内只有一个音频文件（不能 mp3/ogg 同时存在）
- [ ] 中文文件名路径正常（用宽字符 API）

---

## 其他待办

### 待确认问题

- **音乐中断是否能完全解决**：OGG 是官方推荐格式，但还没在游戏里实测确认。
  1.0.0 前需要用户实际玩一遍确认。

### 已知遗留

- 多边形模式仍有约 30% 的 `0°` 直行砖（外推产生的连接段），观感上偏"直"。
- AI 功能已打通（`--ai-actions`），但只在配了 API Key 时生效。
- 模板弹窗、AI 设置弹窗的样式与主窗口还不够统一。

---

## 打包检查清单

- [ ] `build.bat` 零警告零错误
- [ ] `build_ui.bat` 零警告零错误
- [ ] `bw.exe` 和 `bwstudio.exe` 放在同一目录
- [ ] Qt 运行库已用 `windeployqt` 部署
- [ ] ffmpeg 或内嵌编码器就位
- [ ] 默认模式回归：435 砖 / 236.8s 不变
- [ ] 用一首中文歌名的 mp3 完整测一遍（转码 + 生成 + 游戏内播放）
- [ ] 用一首纯音乐测一遍
- [ ] 用已经转好的 ogg 输入测一遍（不重复转码）
