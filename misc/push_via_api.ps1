# =============================================================================
#  push_via_api.ps1  -  通过 GitHub API 推送整个仓库
#  ---------------------------------------------------------------------------
#  背景：这台机器上 github.com:443（git push 用的）超时，
#  但 api.github.com 可以访问。所以改用 Git Data API 直接建树 + 提交。
#
#  用法：pwsh -File push_via_api.ps1 -Repo yulinLY/BeatWeaver
# =============================================================================
param(
    [string]$Repo = "yulinLY/BeatWeaver",
    [string]$Branch = "main"
)

$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)   # 切到项目根目录，否则 git ls-files 的相对路径会错
$TMP = Join-Path $env:TEMP "beatweaver_push"
New-Item -ItemType Directory -Force -Path $TMP | Out-Null

$env:GH_TOKEN = (gh auth token)

Write-Host "=== 1) 收集要推送的文件 ===" -ForegroundColor Cyan
$files = git ls-files
Write-Host "  共 $($files.Count) 个文件"

# ---------------------------------------------------------------------------
#  2) 分批创建 blob（每个文件一次 API 调用）
# ---------------------------------------------------------------------------
Write-Host "=== 2) 上传文件内容 ===" -ForegroundColor Cyan
$tree = @()
$i = 0
$skipped = 0

foreach ($f in $files) {
    $i++
    if ($f -match '"') { $skipped++; continue }   # 文件名带引号（非 ASCII 转义），跳过
    if (-not (Test-Path -LiteralPath $f)) { $skipped++; continue }

    $item = Get-Item -LiteralPath $f
    if ($item.Length -gt 2MB) {
        Write-Host "  跳过（过大）: $f" -ForegroundColor Yellow
        $skipped++
        continue
    }

    # 二进制安全地读成 base64
    $bytes = [System.IO.File]::ReadAllBytes($item.FullName)
    $b64 = [Convert]::ToBase64String($bytes)

    # 一次 API 调用同时建 blob 并拿到 sha
    $payload = @{ content = $b64; encoding = "base64" } | ConvertTo-Json -Compress
    $payload | Out-File -Encoding ascii -NoNewline (Join-Path $TMP 'blob.json')
    $resp = Get-Content (Join-Path $TMP 'blob.json') -Raw | gh api "repos/$Repo/git/blobs" -X POST --input - 2>&1

    try {
        $sha = ($resp | ConvertFrom-Json).sha
    } catch {
        Write-Host "  失败: $f" -ForegroundColor Red
        continue
    }

    # 路径不加 ./ 前缀（GitHub 会报 malformed path）
    $path = ($f -replace '\\', '/')
    $tree += @{ path = $path; mode = "100644"; type = "blob"; sha = $sha }

    if ($i % 20 -eq 0) {
        Write-Host "  已上传 $i / $($files.Count)"
    }
}

Remove-Item (Join-Path $TMP 'blob.json') -ErrorAction SilentlyContinue
Write-Host "  完成：$($tree.Count) 个文件，跳过 $skipped" -ForegroundColor Green

# ---------------------------------------------------------------------------
#  3) 建树
# ---------------------------------------------------------------------------
Write-Host "=== 3) 创建 tree ===" -ForegroundColor Cyan
$treeJson = @{ tree = $tree } | ConvertTo-Json -Depth 5 -Compress
$treeJson | Out-File -Encoding utf8 -NoNewline (Join-Path $TMP 'tree.json')
$treeResp = Get-Content (Join-Path $TMP 'tree.json') -Raw | gh api "repos/$Repo/git/trees" -X POST --input - 2>&1
$treeSha = ($treeResp | ConvertFrom-Json).sha
Remove-Item (Join-Path $TMP 'tree.json') -ErrorAction SilentlyContinue
Write-Host "  tree: $treeSha"

# ---------------------------------------------------------------------------
#  4) 建提交
# ---------------------------------------------------------------------------
Write-Host "=== 4) 创建 commit ===" -ForegroundColor Cyan
$msg = git log -1 --pretty=format:'%s'
$commitJson = @{
    message = "BeatWeaver 1.0.0`n`n$msg"
    tree    = $treeSha
    parents = @()
} | ConvertTo-Json -Compress
$commitJson | Out-File -Encoding utf8 -NoNewline (Join-Path $TMP 'commit.json')
$commitResp = Get-Content (Join-Path $TMP 'commit.json') -Raw | gh api "repos/$Repo/git/commits" -X POST --input - 2>&1
$commitSha = ($commitResp | ConvertFrom-Json).sha
Remove-Item (Join-Path $TMP 'commit.json') -ErrorAction SilentlyContinue
Write-Host "  commit: $commitSha"

# ---------------------------------------------------------------------------
#  5) 更新分支引用
# ---------------------------------------------------------------------------
Write-Host "=== 5) 更新 $Branch 分支 ===" -ForegroundColor Cyan
$refJson = @{ sha = $commitSha; force = $true } | ConvertTo-Json -Compress
$refJson | Out-File -Encoding utf8 -NoNewline (Join-Path $TMP 'ref.json')

$existing = gh api "repos/$Repo/git/refs/heads/$Branch" 2>&1
if ($LASTEXITCODE -eq 0) {
    Get-Content (Join-Path $TMP 'ref.json') -Raw | gh api "repos/$Repo/git/refs/heads/$Branch" -X PATCH --input - | Out-Null
    Write-Host "  已更新"
} else {
    $newRef = @{ ref = "refs/heads/$Branch"; sha = $commitSha } | ConvertTo-Json -Compress
    $newRef | Out-File -Encoding utf8 -NoNewline (Join-Path $TMP 'ref.json')
    Get-Content (Join-Path $TMP 'ref.json') -Raw | gh api "repos/$Repo/git/refs" -X POST --input - | Out-Null
    Write-Host "  已创建"
}
Remove-Item (Join-Path $TMP 'ref.json') -ErrorAction SilentlyContinue

Write-Host ""
Write-Host "完成: https://github.com/$Repo" -ForegroundColor Green
