# 分析谱面可读性问题（tidy 当前不检测的那些）
param([string]$ZipPath)

Add-Type -AssemblyName System.IO.Compression.FileSystem
$a = [System.IO.Compression.ZipFile]::OpenRead((Resolve-Path $ZipPath))
$e = $a.Entries | Where-Object { $_.Name -like '*.adofai' } | Select-Object -First 1
$sr = New-Object System.IO.StreamReader($e.Open())
$j = ($sr.ReadToEnd() | ConvertFrom-Json)
$sr.Close(); $a.Dispose()

$angs = $j.angleData
$n = $angs.Count
Write-Host "砖数: $n"

# 1) 180 度掉头
$n180 = @($angs | Where-Object { [math]::Abs([double]$_) -eq 180 }).Count
Write-Host "180度掉头: $n180"

# 2) 最长连续同角
$maxRun = 1; $run = 1
for ($i = 2; $i -lt $n; $i++) {
  if ($angs[$i] -eq $angs[$i-1]) { $run++; if ($run -gt $maxRun) { $maxRun = $run } }
  else { $run = 1 }
}
Write-Host "最长连续同角: $maxRun"

# 3) 相邻转角变化过小
$small = 0
for ($i = 2; $i -lt $n; $i++) {
  $prev = [double]$angs[$i-1]; $cur = [double]$angs[$i]
  if ($prev -ne 0 -and $cur -ne 0) {
    $diff = [math]::Abs((($cur - $prev + 540) % 360) - 180)
    if ($diff -lt 30) { $small++ }
  }
}
Write-Host "相邻转角变化小于30度: $small"

# 4) 路径空间挤压：非相邻砖在 1.5 格内
$px = New-Object 'double[]' $n
$py = New-Object 'double[]' $n
$px[0] = 0.0; $py[0] = 0.0
$abs = 0.0
for ($i = 1; $i -lt $n; $i++) {
  $a2 = [double]$angs[$i]
  if ($a2 -ne 999) { $abs += $a2 }
  $rad = $abs * [math]::PI / 180
  $px[$i] = $px[$i-1] + [math]::Sin($rad)
  $py[$i] = $py[$i-1] - [math]::Cos($rad)
}
$near = 0
for ($i = 0; $i -lt $n; $i++) {
  $lim = [math]::Min($i + 40, $n)
  for ($k = $i + 3; $k -lt $lim; $k++) {
    $dx = $px[$i] - $px[$k]; $dy = $py[$i] - $py[$k]
    if (($dx*$dx + $dy*$dy) -lt 2.25) { $near++ }
  }
}
Write-Host "路径4格内反复靠近(视觉挤压): $near 对"

# 5) 角度种类
$uniq = ($angs | Sort-Object -Unique)
Write-Host "角度种类: $($uniq.Count)  值: $($uniq -join ',')"
