# ADOFAI 谱面格式规范（本项目踩坑总结）

> 这份文档记录了 BeatWeaver 在生成谱面时**实际踩过的每一个坑**。
> 每条都附有当时的症状与验证方法，改代码前请先读一遍。

---

## 一、`angleData` 必须是整数

**症状**：游戏弹出「文件.adofai已损坏」，无法导入。

**原因**：写入了 `22.5` 这类小数。

**核实方法**：
```powershell
# 从真实谱面提取全部角度值，确认都是整数
$j.angleData | Where-Object { $_ -match '\.' }
```

**踩坑经过**：
- 多边形外推用 `outer * 0.5` 当脱困角度，八角外角 45° → 22.5°
- 代码注释曾写着「ADOFAI 接受任意浮点角度」——**这句是错的**
- 用户一份谱面里有 16 个 22.5，整份打不开

**现在的处理**：
- `ZipExporter` 一律 `llround` 成整数
- `ChartPolygon::polyExtrude` 的候选角度只接受整数
- `ChartReadability`（tidy）只允许整数角度
- 导出前自检会拒绝写出含小数的谱面

---

## 二、事件类型只用真实谱面里存在的

**症状**：同上，损坏。

**原因**：写入了游戏不认识的事件类型。

**核实方法**：
```powershell
# 从真实谱面提取所有 eventType
$j.actions | Select-Object -ExpandProperty eventType | Sort-Object -Unique
```

**踩过的坑**（以下类型**在真实谱面里不存在**）：

| 类型 | 状态 |
|---|---|
| `CustomBackground` | 不存在 |
| `PositionTrack` | 不存在 |
| `MoveTrack` | 不存在 |
| `SetFilter` | 不存在 |
| `SetBackgroundColor` | 不存在 |
| `AddFilter` | 不存在 |
| `HallOfMirrors` | 不存在 |
| `Hold` | 属于 Neo Cosmos DLC，字段要求不同，**未找到可靠样本** |

**当前允许的 6 种类型**（字段与真实谱面逐一对齐）：

```
MoveCamera   floor, eventType, position, rotation, zoom, duration, angleOffset
Bloom        floor, eventType, threshold, intensity, duration, angleOffset
Flash        floor, eventType, color, opacity, duration, angleOffset
ShakeScreen  floor, eventType, intensity, intensityTo, intensityToDuration, duration, angleOffset
Twirl        floor, eventType
SetSpeed     floor, eventType, speedType, beatsPerMinute, bpmMultiplier, angleOffset
```

**字段不能多也不能少**——多写一个游戏不认识的字段同样会被判损坏。

---

## 三、事件格式严格到"缺一个字段就废"

AI 返回的自由 JSON 无法保证覆盖所有字段要求，因此：

- `ui/src/AiPrompt.h` 把规则写到"照着抄就不会错"的程度：
  完整骨架 + 3 个正例 + 8 个反例 + 9 条自查清单
- `ui/src/AiEvents.h` 的 `translateStrict` 是最后一道白名单，
  即使 AI 不听话，也不会把非法内容写进谱面

---

## 四、同一 floor 不宜堆叠过多事件

**表现**：即使类型合法，同帧叠加太多事件也可能导致渲染异常。

**当前策略**：
- AI 生成的事件：同一 floor 只保留第一条
- `--effects`：数量按谱面长度限流（约每 96 格一组）

---

## 五、变速倍率不设限制

**曾经做错**：按官方文档「BPM Speeds 最佳实践」把倍率收窄到 2x / 0.5x。

**实际上**：那是**新手建议**，不是游戏规则。社区谱面里 1.25 / 1.5 / 0.75
都正常存在，游戏完全支持。人为限制反而把创作空间掐掉了。

**唯一保留的约束**：自愈等式必须成立
```
n1/m1 + n2/m2 == n1 + n2
```
保证变速段结束后时间轴精确回到原节拍网格。

---

## 六、时间轴口径

- 单砖耗时 = `|angle| / 180` 拍
- **`0°` 直行是特例 = 1 拍**（不是 0 拍）
- 中旋 `999` = 1 拍
- 负角会在导出时变成 `360+x`，耗时爆炸（`-12°` → `348°` = 1.93 拍）
  → 多边形引擎只产出 `[0,180]` 的正转角

**验证手段**：`misc/probe/duration.cpp` 按上述规则重算谱面时长，
与音频时长对比；偏差应 < 1%。

---

## 七、音频格式

- ADOFAI 官方推荐 **.ogg**（`.mp3` 在 GameMaker 引擎下播放不稳，
  会中途断掉——这正是用户早期抱怨"音乐被截断"的真正原因）
- 项目在打包时用 ffmpeg 转成 ogg
- **miniaudio 默认不带 vorbis 解码**，所以 `.ogg` 输入需要 ffmpeg 兜底转 wav
- 用 `CreateProcessW` 而不是 `_wsystem`：后者经 cmd.exe 会破坏中文路径引号

---

## 八、导出前自检

`ZipExporter` 在序列化之前会做一遍硬校验，任何一项不通过就**拒绝写文件**：

1. `angleData` 全是整数
2. `angleData` 在 `[0,360)` 或 `999`
3. `action.floor` 在 `[0, 砖数)`
4. `action` 含 `eventType` 且是字符串

错误信息精确到索引，例如：
```
导出前自检失败，已拒绝写出文件：angleData[0] 是小数 22.500000（ADOFAI 只接受整数角度）
```

---

## 九、验证工具

| 工具 | 用途 |
|---|---|
| `selftest.ps1` | 16 项自动化回归（含格式合规检查） |
| `misc/probe/eventaudit.exe` | 审计单份谱面的事件类型与字段 |
| `misc/probe/duration.exe` | 按 ADOFAI 计时规则算谱面时长 |
| `misc/probe/readability.exe` | 检查空间挤压 / 长串 / 小角度 |
| `misc/probe/aieventscheck.exe` | 验证 AI 事件翻译的合规性 |

---

## 十、改代码前的检查清单

- [ ] 新加的事件类型，能从真实谱面里找到样本吗？
- [ ] 新的角度值，是整数吗？
- [ ] 改了走位算法，默认模式还是 435 砖吗？
- [ ] 改了 tidy，总拍数还逐位一致吗？
- [ ] 跑过 `selftest.ps1` 了吗？
