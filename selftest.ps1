# =============================================================================
#  selftest.ps1  -  BeatWeaver 自动化回归
#  -----------------------------------------------------------------------------
#  每次改完代码跑一遍，确认关键行为没退化。
#
#  用法:  pwsh -File selftest.ps1
#
#  覆盖：构建、默认模式、三种走位、节奏模式、长按计时、tidy、音频格式。
#  输出：控制台 + misc/selftest_report.txt
# =============================================================================

$ErrorActionPreference = 'Continue'
Set-Location $PSScriptRoot

$report = Join-Path $PSScriptRoot 'misc\selftest_report.txt'
$tmp    = Join-Path $PSScriptRoot 'output\_selftest'
New-Item -ItemType Directory -Force -Path $tmp | Out-Null
if (Test-Path $report) { Remove-Item $report -Force }

$script:pass = 0
$script:fail = 0
$lines = @()

function Section($name) {
    Write-Host ""
    Write-Host "--- $name ---" -ForegroundColor Cyan
    $script:lines += ""
    $script:lines += "--- $name ---"
}

function Check($name, [bool]$ok) {
    if ($ok) {
        Write-Host "  PASS  $name" -ForegroundColor Green
        $script:lines += "  PASS  $name"
        $script:pass++
    } else {
        Write-Host "  FAIL  $name" -ForegroundColor Red
        $script:lines += "  FAIL  $name"
        $script:fail++
    }
}

function RunBw($argList, $logName) {
    # 用 cmd 重定向而不是 PowerShell 的 *>：
    #   BeatWeaverCLI.exe 把大部分输出写到 stdout，但 *> 在旧版 PowerShell 里
    #   对原生程序的重定向不可靠，实测一条都收不到。
    $log = Join-Path $tmp $logName
    $quoted = ($argList | ForEach-Object { if ($_ -match "[\s]") { "`"$_`"" } else { $_ } }) -join " "
    cmd /c "`"$PSScriptRoot\BeatWeaverCLI.exe`" $quoted > `"$log`" 2>&1"
    return (Get-Content $log -Raw -Encoding UTF8 -ErrorAction SilentlyContinue)
}

# ---------------------------------------------------------------------------
Section "构建"
# ---------------------------------------------------------------------------
& cmd /c "build.bat" *> (Join-Path $tmp 'build.log')
$buildOk = ($LASTEXITCODE -eq 0)
$buildLog = Get-Content (Join-Path $tmp 'build.log') -Raw -ErrorAction SilentlyContinue
Check "命令行构建成功" $buildOk
Check "构建零警告" (-not ($buildLog -match 'warning C'))

# ---------------------------------------------------------------------------
Section "默认模式回归（红线：435 砖）"
# ---------------------------------------------------------------------------
$out = RunBw @('-i','misc\input.mp3','-o',"$tmp\d.zip",'--no-color','--no-progress','-d','P7') 'd.log'
Check "默认模式 435 砖" ($out -match '435 块砖')
Check "默认模式 180° 掉头为 0" ($out -match '180°折返 0 次')

# ---------------------------------------------------------------------------
Section "三种走位"
# ---------------------------------------------------------------------------
foreach ($mode in 'greedy','template','polygon') {
    $o = RunBw @('-i','misc\input.mp3','-o',"$tmp\$mode.zip",'--no-color','--no-progress','-d','P7','--path',$mode) "$mode.log"
    Check "走位 $mode 可用" ($o -match 'SUCCESS')
}

# ---------------------------------------------------------------------------
Section "节奏密度模式"
# ---------------------------------------------------------------------------
$o = RunBw @('-i','misc\input.mp3','-o',"$tmp\r.zip",'--no-color','--no-progress','-d','P7','--rhythm') 'r.log'
Check "节奏模式产出节奏点" ($o -match '\[Rhythm\] 节奏点')

# ---------------------------------------------------------------------------
Section "长按计时（曾出现 8085ms 偏差）"
# ---------------------------------------------------------------------------
$o = RunBw @('-i','misc\input.mp3','-o',"$tmp\h.zip",'--no-color','--no-progress','-d','P7','--special','--hold') 'h.log'
$devMatch = [regex]::Match($o, '基准最大偏差 ([\d.]+) ms')
if ($devMatch.Success) {
    $dev = [double]$devMatch.Groups[1].Value
    Check ("长按时间偏差 {0:F1} ms < 1000ms" -f $dev) ($dev -lt 1000)
} else {
    Check "长按时间偏差可读" $false
}

# ---------------------------------------------------------------------------
Section "tidy 总拍数守恒"
# ---------------------------------------------------------------------------
@"
add misc\input.mp3
build /d:P7 /path:polygon
tidy
exit
"@ | Set-Content (Join-Path $tmp 'tidy.txt') -Encoding UTF8
$tidyLog = & cmd /c "BeatWeaverCLI.exe < `"$tmp\tidy.txt`" 2>&1" | Out-String
Check "tidy 总拍数保持不变" ($tidyLog -match '总拍数保持不变: 是')
$straightMatch = [regex]::Match($tidyLog, '直行砖 (\d+) → (\d+)')
if ($straightMatch.Success) {
    $before = [int]$straightMatch.Groups[1].Value
    $after  = [int]$straightMatch.Groups[2].Value
    Check ("tidy 直行砖 {0} -> {1}（应下降）" -f $before, $after) ($after -lt $before)
} else {
    Check "tidy 报告直行砖数量" $false
}

# ---------------------------------------------------------------------------
Section "--tidy 开关"
$o = RunBw @('-i','misc\input.mp3','-o',"$tmp\t.zip",'--no-color','--no-progress','-d','P7','--path','polygon','--tidy') 'tidyflag.log'
Check "CLI --tidy 生效" ($o -match '\[Tidy\] 直行砖')

Section "谱面格式合规（防损坏回归）"
# 全开关生成一份，逐项检查 ADOFAI 格式要求：
#   · angleData 必须全是整数（22.5 这类小数会让游戏判整份损坏）
#   · 事件类型必须在白名单内
$o = RunBw @('-i','misc\input.mp3','-o',"$tmp\fmt.zip",'--no-color','--no-progress','-d','P7',
              '--path','polygon','--special','--twirl','--speed','--effects','--tidy') 'fmt.log'
if (Test-Path "$tmp\fmt.zip") {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $za = [System.IO.Compression.ZipFile]::OpenRead("$tmp\fmt.zip")
    $ze = $za.Entries | Where-Object { $_.Name -like '*.adofai' } | Select-Object -First 1
    $sr = New-Object System.IO.StreamReader($ze.Open())
    $raw = $sr.ReadToEnd(); $sr.Close(); $za.Dispose()

    $m = [regex]::Match($raw, '"angleData"\s*:\s*\[([^\]]+)\]')
    if ($m.Success) {
        $vals = $m.Groups[1].Value -split ','
        $bad  = @($vals | Where-Object { $_.Trim() -match '\.' })
        Check ("angleData 全为整数（共 {0} 个）" -f $vals.Count) ($bad.Count -eq 0)
    } else {
        Check "angleData 可解析" $false
    }

    $types = @([regex]::Matches($raw, '"eventType"\s*:\s*"([^"]+)"') | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)
    $allowed = @('MoveCamera','Bloom','Flash','ShakeScreen','Twirl','SetSpeed')
    $unknown = @($types | Where-Object { $allowed -notcontains $_ })
    Check ("事件类型均在白名单内（{0}）" -f ($types -join '/')) ($unknown.Count -eq 0)
} else {
    Check "全开关生成成功" $false
}

Section "音频格式"
# ---------------------------------------------------------------------------
$o = RunBw @('-i','misc\input.mp3','-o',"$tmp\f1.zip",'--no-color','--no-progress','-d','P7') 'f1.log'
Check "mp3 自动转 OGG" ($o -match '已转为 OGG')

$oggSample = 'D:\yingyue\III_ADOFAI\Towards the Light.ogg'
if (Test-Path $oggSample) {
    $o = RunBw @('-i',$oggSample,'-o',"$tmp\f2.zip",'--no-color','--no-progress','-d','P7') 'f2.log'
    Check "ogg 输入可解码（miniaudio 无 vorbis，需 ffmpeg 兜底）" ($o -match '成功加载')
} else {
    Write-Host "  SKIP  ogg 输入（样本不存在）" -ForegroundColor Yellow
    $script:lines += "  SKIP  ogg 输入（样本不存在）"
}

# ---------------------------------------------------------------------------
#  汇总
# ---------------------------------------------------------------------------
Write-Host ""
Write-Host "==========================================" -ForegroundColor Cyan
if ($script:fail -eq 0) {
    Write-Host ("  全部通过：{0} 项" -f $script:pass) -ForegroundColor Green
} else {
    Write-Host ("  通过 {0}  失败 {1}" -f $script:pass, $script:fail) -ForegroundColor Red
}
Write-Host "==========================================" -ForegroundColor Cyan

$script:lines += ""
$script:lines += ("通过 {0}  失败 {1}" -f $script:pass, $script:fail)
$script:lines | Set-Content $report -Encoding UTF8

Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue

exit $(if ($script:fail -gt 0) { 1 } else { 0 })






