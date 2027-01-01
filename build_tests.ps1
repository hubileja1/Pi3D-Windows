# Builds hw_clear, triangle, vk_features and vk_minecraft for ARM64. Nothing is installed or registered.
param([Parameter(Mandatory)][string]$Work)   # directory with zig-*, mesa-port and apr-build
$ErrorActionPreference = 'Stop'
$zig = "$Work\zig-aarch64-windows-0.14.1\zig.exe"
$mesa = "$Work\mesa-port\src\mesa-26.3.2"
$tri = "$PSScriptRoot\test\triangle"
$out = (New-Item -ItemType Directory -Force "$Work\apr-build\tests").FullName
$env:ZIG_GLOBAL_CACHE_DIR = "$Work\zigcache"; $env:ZIG_LOCAL_CACHE_DIR = "$Work\ziglocal"
$cc = @('cc', '-target', 'aarch64-windows-gnu', '-O1', '-g0', '-fno-sanitize=all', '-Wall', '-Wno-missing-field-initializers',
        '-I', "$mesa\include", '-I', $tri, '-I', $out)
function Invoke-Checked($exe, $list) { & $exe @list; if ($LASTEXITCODE) { throw "failed: $exe ($LASTEXITCODE)" } }
Invoke-Checked "$Work\mesa-port\py\python.exe" @("$PSScriptRoot\test\spvasm.py", "$mesa\src\compiler\spirv\spirv.core.grammar.json",
    "$PSScriptRoot\test\shaders.spvasm", "$out\shaders_spv.h")
Invoke-Checked $zig ($cc + @("$PSScriptRoot\hw_clear.c", "$PSScriptRoot\apr_winsys.c", '-ldxgi', '-ldxguid', '-o', "$out\hw_clear.exe"))
Invoke-Checked $zig ($cc + @("$tri\triangle.c", '-o', "$out\triangle.exe"))
# mc_spv.h is generated from mc_shaders.glsl, see test\Glsl2Spv.java.
Invoke-Checked $zig ($cc + @("$PSScriptRoot\test\vk_minecraft.c", '-lgdi32', '-luser32', '-o', "$out\vk_minecraft.exe"))
Invoke-Checked $zig ($cc + @("$PSScriptRoot\test\vk_features.c", '-lgdi32', '-luser32', '-o', "$out\vk_features.exe"))
'tests built'
