# BeatWeaver

冰与火之舞（A Dance of Fire and Ice）谱面生成器。

把 M4A、MP3、FLAC、OGG 丢进去，得到一个能直接拖进游戏的 `.zip` 谱面包。

> 当前版本 **1.0.0**

---

## 特性

### 音频分析：模拟人类听感

- **双轨频段分离** —— 模拟耳蜗基底膜把频谱切成两轨分别提取 onset：
  - 低频轨 `60-250 Hz`：底鼓、贝斯、重拍
  - 中高频轨 `500-4000 Hz`：人声、钢琴、吉他等旋律
- **动态权重融合** —— 低频强（副歌）跟鼓走，低频弱（主歌）跟唱走
- **局部自适应校准** —— 沿 BPM 网格逐拍在 ±100ms 内吸附实际峰值，并微调后续拍长
- **强弱拍层次** —— 每拍记录强度，自动检测小节周期（2/3/4/6/8 拍），重音拍强制拐弯

### 谱面生成

- **三种走位**：`greedy` 直走 / `template` 段落配方 / `polygon` 多边形绕圈
- **节奏密度模式**：人声按音节、纯音乐按音符排砖
- **特殊砖**：转子 / 中旋 / 变速 SetSpeed / 长按
- **视觉特效**：视角推近、泛光、闪屏、震屏
- **自动整理**（默认开启）：打断过多直线段，总拍数逐位不变

### 可靠性

- **导出前硬自检** —— `angleData` 必须全整数、事件类型必须在白名单内。
  任何一项不通过就直接拒绝写文件，绝不产出一份打不开的谱面
- **自动化回归** —— 16 项测试覆盖构建、走位、节奏、音频格式、谱面合规

---

## 安装

### 方式一：安装程序（推荐）

下载 `BeatWeaver-Setup-1.0.0.exe` 并运行。安装到用户目录，**无需管理员权限**。

卸载：开始菜单 →「卸载 BeatWeaver」，或在「应用和功能」里卸载。
卸载时会询问是否一并删除任务记录和配置（默认保留，方便重装）。

### 方式二：从源码构建

需要 MSVC 2022 与 Qt 6。

```bash
build.bat        # 命令行版 -> BeatWeaverCLI.exe
build_ui.bat     # 图形界面 -> BeatWeaver.exe（需要 Qt6）
```

两个 exe 必须放在**同一目录**（界面靠这个找到 CLI）。

---

## 使用

### 图形界面

双击 `BeatWeaver.exe`。

流程：新建任务 → 选音乐、勾选项 → 保存 → 选中任务 → 开始生成。
生成过程分四步，界面有进度指示：

```
AI 推荐参数 → 生成基础谱面 → AI 加特效 → 打包输出
```

（第 0、2 步需要配置 AI API Key，没配会自动跳过。）

### 命令行

```bash
BeatWeaverCLI.exe -i 歌曲.mp3 -o 输出.zip -d P7
```

常用参数：

| 参数 | 说明 |
|---|---|
| `-d P1..P20` | 难度 |
| `--path greedy\|template\|polygon` | 走位风格 |
| `--rhythm` | 节奏密度模式 |
| `--special --twirl --speed --hold` | 特殊砖 |
| `--effects` | 视觉特效 |
| `--tidy` / `--no-tidy` | 自动整理（默认开） |
| `--batch <目录>` | 批量处理整个目录 |
| `--analyze-only` | 只分析音频，输出 JSON |

完整参数见 `BeatWeaverCLI.exe -h`。

---

## AI 参与生成

AI 不只是"生成完加特效"，它参与**决定谱面怎么生成**：

```
[第 0 步] --analyze-only  →  BPM / 时长 / 节奏点密度
            ↓ 交给 AI 推荐
          走位风格 / 难度 / 特殊砖 / 是否跟随节奏
            ↓ 严格校验后应用
[第 1 步] 用 AI 推荐的参数生成谱面
[第 2 步] AI 加特效（严格白名单，不会写坏谱面）
[第 3 步] 打包
```

AI 是增强而非必需品：没配 Key、调用失败、返回格式不合规，
都会自动跳过并回退到你原本的设置。

---

## 开发

### 自动化回归

```bash
powershell -NoProfile -ExecutionPolicy Bypass -File selftest.ps1
```

覆盖 16 项：构建零警告、默认模式 435 砖、三种走位、节奏模式、
长按计时、tidy 总拍数守恒、`--tidy` 开关、
**谱面格式合规**（angleData 全整数 / 事件类型白名单）、mp3/ogg 音频处理。

### 文档

- [**ADOFAI 格式规范**](docs/ADOFAI_FORMAT.md) —— **改代码前必读**
  记录了每一个导致「文件.adofai已损坏」的坑及验证方法
- [打包待办](docs/PACKAGING_TODO.md)

### 验证工具

| 工具 | 用途 |
|---|---|
| `misc/probe/eventaudit.exe` | 审计谱面的事件类型与字段是否合法 |
| `misc/probe/duration.exe` | 按 ADOFAI 计时规则算谱面时长 |
| `misc/probe/readability.exe` | 检查空间挤压 / 长串 / 小角度 |
| `misc/probe/aieventscheck.exe` | 验证 AI 事件翻译的合规性 |

---

## 许可

[MIT](LICENSE)

第三方组件：
- [miniaudio](https://github.com/mackron/miniaudio)（音频解码）
- [nlohmann/json](https://github.com/nlohmann/json)（JSON）
- [CLI11](https://github.com/CLIUtils/CLI11)（命令行解析）
- Qt 6（图形界面，LGPL）
- ffmpeg（音频转码，LGPL/GPL）

---

## 免责声明

本项目为第三方工具，与 7th Beat Games 无关。
生成的谱面仅供个人练习与分享，请尊重原曲版权。
