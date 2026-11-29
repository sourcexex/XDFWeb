#requires -Version 5.1
<#
.SYNOPSIS
  编译并生成 ESP Launchpad 所需的整片合并固件。

.DESCRIPTION
  生成：
    docs/launchpad/xdfweb-esp32.bin     (4MB, dio/40MHz)
    docs/launchpad/xdfweb-esp32s3.bin   (4MB, qio/80MHz)
  两个文件都从 0x0 开始烧写，已包含 bootloader、分区表、boot_app0 和应用。
  S3 板是 8MB flash，但镜像只需覆盖前 4MB（bootloader/分区/应用都在 4MB 内）。

.PARAMETER OutDir
  输出目录，默认 docs/launchpad。

.PARAMETER SkipBuild
  跳过 pio run，直接复用 .pio/build 下的现有产物。
#>
[CmdletBinding()]
param(
    [string]$OutDir = "docs\launchpad",
    [switch]$SkipBuild
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    $pio = Join-Path $env:USERPROFILE ".platformio\penv\Scripts\platformio.exe"
    if (-not (Test-Path $pio)) {
        $cmd = Get-Command pio -ErrorAction SilentlyContinue
        if (-not $cmd) { throw "找不到 PlatformIO：请先安装 pio 或在 VSCode 中安装 PlatformIO。" }
        $pio = $cmd.Source
    }

    if (-not $SkipBuild) {
        Write-Host "==> pio run（esp32dev + esp32s3）" -ForegroundColor Cyan
        & $pio run
        if ($LASTEXITCODE -ne 0) { throw "pio run 失败，退出码 $LASTEXITCODE" }
    }

    $bootApp0 = Get-ChildItem (Join-Path $env:USERPROFILE ".platformio\packages") `
        -Recurse -Filter boot_app0.bin -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if (-not $bootApp0) { throw "找不到 PlatformIO 的 boot_app0.bin" }

    $out = Join-Path $root $OutDir
    New-Item -ItemType Directory -Force $out | Out-Null

    $esp32Out = Join-Path $out "xdfweb-esp32.bin"
    $s3Out    = Join-Path $out "xdfweb-esp32s3.bin"

    $esp32Inputs = @(
        (Join-Path $root ".pio\build\esp32dev\bootloader.bin"),
        (Join-Path $root ".pio\build\esp32dev\partitions.bin"),
        (Join-Path $root ".pio\build\esp32dev\firmware.bin")
    )
    $s3Inputs = @(
        (Join-Path $root ".pio\build\esp32s3\bootloader.bin"),
        (Join-Path $root ".pio\build\esp32s3\partitions.bin"),
        (Join-Path $root ".pio\build\esp32s3\firmware.bin")
    )
    foreach ($f in ($esp32Inputs + $s3Inputs)) {
        if (-not (Test-Path $f)) { throw "缺少构建产物：$f" }
    }

    Remove-Item $esp32Out, $s3Out -Force -ErrorAction SilentlyContinue

    $esp32Args = @(
        "--flash-mode", "dio", "--flash-freq", "40m",
        "--flash-size", "4MB", "--pad-to-size", "4MB",
        "0x1000",  $esp32Inputs[0],
        "0x8000",  $esp32Inputs[1],
        "0xe000",  $bootApp0.FullName,
        "0x10000", $esp32Inputs[2]
    )
    Write-Host "==> 合并 ESP32 固件" -ForegroundColor Cyan
    & $pio pkg exec -p tool-esptool -- esptool --chip esp32 merge-bin -o $esp32Out @esp32Args
    if ($LASTEXITCODE -ne 0) { throw "ESP32 merge-bin 失败，退出码 $LASTEXITCODE" }

    $s3Args = @(
        "--flash-mode", "qio", "--flash-freq", "80m",
        "--flash-size", "8MB", "--pad-to-size", "4MB",
        "0x0",     $s3Inputs[0],
        "0x8000",  $s3Inputs[1],
        "0xe000",  $bootApp0.FullName,
        "0x10000", $s3Inputs[2]
    )
    Write-Host "==> 合并 ESP32-S3 固件" -ForegroundColor Cyan
    & $pio pkg exec -p tool-esptool -- esptool --chip esp32s3 merge-bin -o $s3Out @s3Args
    if ($LASTEXITCODE -ne 0) { throw "ESP32-S3 merge-bin 失败，退出码 $LASTEXITCODE" }

    # 自定义输出目录时把 TOML 一起复制过去
    $configSrc = Join-Path $root "docs\launchpad\config.toml"
    $configDst = Join-Path $out "config.toml"
    if ($configSrc -ne $configDst -and (Test-Path $configSrc)) {
        Copy-Item $configSrc $configDst -Force
    }

    $expected = @{
        $esp32Out = 4MB
        $s3Out    = 4MB
    }
    Write-Host ""
    Write-Host "生成完成：" -ForegroundColor Green
    foreach ($p in @($esp32Out, $s3Out)) {
        $item = Get-Item $p
        $hash = (Get-FileHash $p -Algorithm SHA256).Hash
        Write-Host ("  {0}  {1:N0} 字节  SHA256 {2}" -f $item.Name, $item.Length, $hash)
        if ($item.Length -ne $expected[$p]) {
            throw ("{0} 大小异常：期望 {1}，实际 {2}" -f $item.Name, $expected[$p], $item.Length)
        }
    }

    Write-Host ""
    Write-Host "发布步骤：" -ForegroundColor Cyan
    Write-Host "  1. 提交 docs/launchpad/config.toml 和生成物（或使用 GitHub Actions 发布 Pages）"
    Write-Host "  2. Launchpad: https://espressif.github.io/esp-launchpad/?flashConfigURL=https://sourcexex.github.io/XDFWeb/launchpad/config.toml?v=2"
}
finally {
    Pop-Location
}
