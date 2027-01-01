# Starts one PrismLauncher instance with the local APR Vulkan driver.
# VK_DRIVER_FILES exists only in the started launcher and its game process.
param([Parameter(Mandatory)][string]$Work, [Parameter(Mandatory)][string]$Instance, [string]$World,
      [string]$Driver = "$Work\apr-build\mesa", [string]$Stats, [switch]$Profile, [string]$MesaDebug)   # see "statistics" in apr_drm.c
$ErrorActionPreference = 'Stop'
if (Get-Process prismlauncher -ErrorAction SilentlyContinue) {
    throw 'PrismLauncher is already running and would not see the driver setting. Close it first.'
}
$manifest = "$Driver\apr_v3dv_icd.json"
if (-not (Test-Path $manifest)) { throw "missing $manifest" }
$env:VK_DRIVER_FILES = $manifest
$env:VK_LOADER_LAYERS_DISABLE = '~implicit~'
if ($Stats) { $env:APR_STATS = $Stats }
if ($Profile) { $env:APR_PROFILE = '1' }
if ($MesaDebug) { $env:V3D_DEBUG = $MesaDebug; $env:MESA_LOG_FILE = "$Stats.mesa" }
$list = @('--launch', "`"$Instance`"")
if ($World) { $list += @('--world', "`"$World`"") }
try {
    (Start-Process "$env:LOCALAPPDATA\Programs\PrismLauncher\prismlauncher.exe" -ArgumentList $list -PassThru).Id
} finally { 'VK_DRIVER_FILES', 'VK_LOADER_LAYERS_DISABLE', 'APR_STATS', 'APR_PROFILE', 'V3D_DEBUG', 'MESA_LOG_FILE' | ForEach-Object { [Environment]::SetEnvironmentVariable($_, $null) } }
