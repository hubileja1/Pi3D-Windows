# Builds apr-build\installer\Pi3DSetup.exe. Changes nothing in Windows, needs no administrator rights.
# Uses ..\package (INF files, catalogs), the drivers from build_v3dv.py and gl\build_gl.py, and
# RasPutWin's unmodified signed package as Windows keeps it on this computer.
param([Parameter(Mandatory)][string]$Work, [string]$Version = '26.3.2.4', [string]$Icon = "$PSScriptRoot\icons\icon_6A1.ico")
$ErrorActionPreference = 'Stop'
$zig = "$Work\zig-aarch64-windows-0.14.1\zig.exe"
$env:ZIG_GLOBAL_CACHE_DIR = "$Work\zigcache"; $env:ZIG_LOCAL_CACHE_DIR = "$Work\ziglocal"
& "$PSScriptRoot\..\package\build_package.ps1" -Work $Work
$stage = "$Work\apr-build\driver-package"
$out = (New-Item -ItemType Directory -Force "$Work\apr-build\installer").FullName

# RasPutWin: every file must match the signed catalog, and the certificate comes from that catalog.
$store = Get-ChildItem "$env:SystemRoot\System32\DriverStore\FileRepository" -Directory -Filter 'vc7km.inf_arm64_*' |
    Where-Object { Select-String -LiteralPath "$($_.FullName)\vc7km.inf" -SimpleMatch ',0.4.5.0' -Quiet } | Select-Object -First 1
if (-not $store) { throw 'RasPutWin 0.4.5.0 is not in the driver store of this computer' }
$ras = (New-Item -ItemType Directory "$stage\rasputwin").FullName
$names = 'vc7km.inf', 'vc7km.sys', 'vc7umd11.dll', 'vc7hevcmft.dll', 'vc7km.cat'
foreach ($n in $names) { Copy-Item "$($store.FullName)\$n" $ras }
foreach ($n in $names) {
    $s = Get-AuthenticodeSignature "$ras\$n"
    if ($n -ne 'vc7km.inf' -and $s.Status -ne 'Valid') { throw "$n`: signature $($s.Status)" }
}
$signer = (Get-AuthenticodeSignature "$ras\vc7km.cat").SignerCertificate
if ($signer.Subject -notlike '*RasPutWin*') { throw "unexpected signer $($signer.Subject)" }
[IO.File]::WriteAllBytes("$ras\rasputwin.cer", $signer.Export('Cert'))

$lic = (New-Item -ItemType Directory "$stage\licenses").FullName
$ref = "$Work\ref-rasputwin-0.4.5.0"
Copy-Item "$ref\LICENSE" "$lic\RasPutWin-LICENSE.txt"
Copy-Item "$ref\THIRD_PARTY_NOTICES.md" "$lic\RasPutWin-THIRD_PARTY_NOTICES.md"
Copy-Item "$ref\umd\THIRD_PARTY_NOTICES.md" "$lic\RasPutWin-umd-THIRD_PARTY_NOTICES.md"
Copy-Item "$Work\mesa-port\src\mesa-26.3.2\licenses\MIT" "$lic\Mesa-MIT.txt"
Copy-Item "$Work\mesa-port\src\mesa-26.3.2\docs\license.rst" "$lic\Mesa-license.rst"
Copy-Item "$PSScriptRoot\..\LICENSE" "$lic\Pi3D-LICENSE.txt"
Copy-Item "$PSScriptRoot\apply.ps1" $stage

# The layout is described in setup.c.
$ms = [IO.MemoryStream]::new(); $bw = [IO.BinaryWriter]::new($ms)
$files = Get-ChildItem $stage -Recurse -File
$bw.Write([uint32]$files.Count)
foreach ($f in $files) {
    $name = [Text.Encoding]::Unicode.GetBytes($f.FullName.Substring($stage.Length + 1)); $data = [IO.File]::ReadAllBytes($f.FullName)
    $bw.Write([uint32]$name.Length); $bw.Write($name); $bw.Write([uint32]$data.Length); $bw.Write($data)
}
$bw.Flush(); $raw = $ms.ToArray()
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
public static class AprLzms {
  [DllImport("cabinet.dll", SetLastError = true)] static extern bool CreateCompressor(uint alg, IntPtr r, out IntPtr h);
  [DllImport("cabinet.dll", SetLastError = true)] static extern bool Compress(IntPtr h, byte[] s, UIntPtr n, byte[] d, UIntPtr dn, out UIntPtr got);
  [DllImport("cabinet.dll")] static extern bool CloseCompressor(IntPtr h);
  public static byte[] Pack(byte[] s) {
    IntPtr h; UIntPtr got;
    if (!CreateCompressor(5, IntPtr.Zero, out h)) throw new Exception("CreateCompressor " + Marshal.GetLastWin32Error());
    var d = new byte[s.Length + 65536];
    if (!Compress(h, s, (UIntPtr)s.Length, d, (UIntPtr)d.Length, out got)) throw new Exception("Compress " + Marshal.GetLastWin32Error());
    CloseCompressor(h); Array.Resize(ref d, (int)got); return d;
  }
}
'@
$z = [AprLzms]::Pack($raw)
$p = [IO.File]::Create("$out\payload.bin")
$sha = [Security.Cryptography.SHA256]::Create().ComputeHash($raw)
$p.Write($sha, 0, 32); $p.Write([BitConverter]::GetBytes([uint64]$raw.Length), 0, 8); $p.Write($z, 0, $z.Length); $p.Close()

$v = $Version -replace '\.', ','
[IO.File]::WriteAllText("$out\setup.rc", @"
#include <windows.h>
100 RCDATA "payload.bin"
$(if ($Icon) { '1 ICON "setup.ico"' })
1 24 "setup.manifest"
1 VERSIONINFO FILEVERSION $v PRODUCTVERSION $v
BEGIN
  BLOCK "StringFileInfo" BEGIN BLOCK "040904b0" BEGIN
    VALUE "FileDescription", "Pi3D Setup"
    VALUE "CompanyName", "HubiL"
    VALUE "LegalCopyright", "Copyright (c) 2026-2027 HubiL, MIT license"
    VALUE "ProductName", "Pi3D"
    VALUE "FileVersion", "$Version"
    VALUE "ProductVersion", "$Version"
  END END
  BLOCK "VarFileInfo" BEGIN VALUE "Translation", 0x409, 1200 END
END
"@)
Copy-Item "$PSScriptRoot\setup.manifest" $out
if ($Icon) { Copy-Item $Icon "$out\setup.ico" }
Push-Location $out
try {
    & $zig cc -target aarch64-windows-gnu -O2 -g0 -fno-sanitize=all -municode "-Wl,--subsystem,windows" -Wall "-DAPR_VERSION=`"\`"$Version\`"`"" "$PSScriptRoot\setup.c" setup.rc `
        -lcomctl32 -lshell32 -lole32 -luuid -lcfgmgr32 -lbcrypt -lcabinet -lntdll -lgdi32 -luser32 -ladvapi32 -o Pi3DSetup.exe
    if ($LASTEXITCODE) { throw "the compiler failed ($LASTEXITCODE)" }
} finally { Pop-Location }
Remove-Item "$out\payload.bin", "$out\setup.rc", "$out\setup.manifest", "$out\setup.ico", "$out\*.pdb" -ErrorAction SilentlyContinue
"$out\Pi3DSetup.exe: $([math]::Round((Get-Item "$out\Pi3DSetup.exe").Length / 1MB, 1)) MB, $($files.Count) files, $([math]::Round($raw.Length / 1MB, 1)) MB unpacked"
