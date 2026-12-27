# Canonical RTOS linker fixture. Compile only; never upload this sketch.
param(
    [string]$ArduinoCli = $(if ($env:ARDUINO_CLI) { $env:ARDUINO_CLI } else { 'arduino-cli' }),
    [string]$ArduinoConfig = $env:ARDUINO_CLI_CONFIG,
    [string]$LvglDir = $env:RIO_LVGL_DIR,
    [string]$BuildDir = '',
    [string]$Python = 'python',
    [int]$Jobs = 6
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not $BuildDir) { $BuildDir = Join-Path $root 'build-rtos' }
if (-not $LvglDir) { $LvglDir = Join-Path $root 'third_party/lvgl' }
$manifest = Join-Path $root 'device/rtos/scripts/target_manifest.py'
$arguments = @($manifest, 'build', $root, $BuildDir, '--lvgl', $LvglDir,
    '--arduino-cli', $ArduinoCli, '--jobs', "$Jobs")
if ($ArduinoConfig) { $arguments += @('--arduino-config', $ArduinoConfig) }
& $Python @arguments
if ($LASTEXITCODE -ne 0) { throw "RiOS compile-only build failed ($LASTEXITCODE)." }
