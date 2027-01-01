# Starts one program with the local APR Vulkan driver, ARM64 or x64 as the program needs.
# Nothing is registered: the setting exists only in the started process and its children.
#   run_app.ps1 -Work DIR -Program C:\Games\game.exe [-Arguments '...'] [-Stats file]
param([Parameter(Mandatory)][string]$Work, [Parameter(Mandatory)][string]$Program, [string]$Arguments, [string]$Stats)
$ErrorActionPreference = 'Stop'
$exe = (Resolve-Path -LiteralPath $Program).ProviderPath
$s = [IO.File]::OpenRead($exe)
try {
    $r = [IO.BinaryReader]::new($s)
    $s.Position = 0x3c; $s.Position = $r.ReadInt32() + 4
    $machine = $r.ReadUInt16()
} finally { $s.Dispose() }
# A launcher passes the setting on to the game, so list both drivers; the loader skips the one
# whose DLL does not fit the process.
$arm = "$Work\apr-build\mesa\apr_v3dv_icd.json"; $x64 = "$Work\apr-build\mesa-x64\apr_v3dv_x64_icd.json"
switch ($machine) {
    0xAA64 { $kind = 'ARM64'; $list = @($arm, $x64) }
    0x8664 { $kind = 'x64'; $list = @($x64, $arm) }
    default { throw ('{0} is a 32-bit or unknown program (machine {1:x4}); there is no driver for it' -f $exe, $machine) }
}
$list = @($list | Where-Object { Test-Path -LiteralPath $_ })
if (-not $list) { throw 'The driver is not built, see BUILDING.md' }
$env:VK_DRIVER_FILES = $list -join ';'
$env:VK_LOADER_LAYERS_DISABLE = '~implicit~'
if ($Stats) { $env:APR_STATS = $Stats }
try {
    $p = @{ FilePath = $exe; WorkingDirectory = (Split-Path $exe); PassThru = $true }
    if ($Arguments) { $p.ArgumentList = $Arguments }
    $started = Start-Process @p
    "$kind program started, pid $($started.Id)"
} finally {
    'VK_DRIVER_FILES', 'VK_LOADER_LAYERS_DISABLE', 'APR_STATS' | ForEach-Object { [Environment]::SetEnvironmentVariable($_, $null) }
}
