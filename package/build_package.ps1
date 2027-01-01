# Collects the Vulkan and OpenGL driver packages and makes their catalogs. Changes nothing in Windows, needs no
# administrator rights. The catalog is signed later, by ..\installer\apply.ps1.
param([Parameter(Mandatory)][string]$Work)
$ErrorActionPreference = 'Stop'
$out = "$Work\apr-build\driver-package"
if (Test-Path $out) { Remove-Item $out -Recurse -Force }
New-Item -ItemType Directory $out | Out-Null
foreach ($d in 'vulkan', 'opengl') { New-Item -ItemType Directory "$out\$d" | Out-Null }
Copy-Item "$PSScriptRoot\aprvk.inf", "$Work\apr-build\mesa\apr_v3dv.dll", "$Work\apr-build\mesa\apr_v3dv_icd.json",
    "$Work\apr-build\mesa-x64\apr_v3dv_x64.dll", "$Work\apr-build\mesa-x64\apr_v3dv_x64_icd.json" "$out\vulkan"
Copy-Item "$PSScriptRoot\aprgl.inf", "$Work\apr-build\mesa\libgallium_wgl.dll" "$out\opengl"
# The same functions as makecat.exe from the Windows driver kit.
Add-Type -TypeDefinition @'
using System; using System.Collections.Generic; using System.Runtime.InteropServices;
public static class AprCat {
  public delegate void Err(uint area, uint local, [MarshalAs(UnmanagedType.LPWStr)] string line);
  [DllImport("wintrust.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern IntPtr CryptCATCDFOpen(string path, Err e);
  [DllImport("wintrust.dll", SetLastError = true)] static extern bool CryptCATCDFClose(IntPtr cdf);
  [DllImport("wintrust.dll", CharSet = CharSet.Unicode)] static extern IntPtr CryptCATCDFEnumCatAttributes(IntPtr cdf, IntPtr prev, Err e);
  [DllImport("wintrust.dll", CharSet = CharSet.Unicode)] static extern IntPtr CryptCATCDFEnumMembersByCDFTagEx(IntPtr cdf, IntPtr prevTag, Err e, ref IntPtr member, bool cont, IntPtr reserved);
  [DllImport("wintrust.dll", CharSet = CharSet.Unicode)] static extern IntPtr CryptCATCDFEnumAttributesWithCDFTag(IntPtr cdf, IntPtr tag, IntPtr member, IntPtr prev, Err e);
  public static List<string> Make(string cdfPath, out int members) {
    var errors = new List<string>(); members = 0;
    Err e = (a, l, s) => errors.Add(string.Format("area {0:x} error {1:x} {2}", a, l, s));
    IntPtr cdf = CryptCATCDFOpen(cdfPath, e);
    if (cdf == IntPtr.Zero) { errors.Add("open failed " + Marshal.GetLastWin32Error()); return errors; }
    IntPtr at = IntPtr.Zero;
    while ((at = CryptCATCDFEnumCatAttributes(cdf, at, e)) != IntPtr.Zero) { }
    IntPtr tag = IntPtr.Zero, member = IntPtr.Zero;
    while ((tag = CryptCATCDFEnumMembersByCDFTagEx(cdf, tag, e, ref member, true, IntPtr.Zero)) != IntPtr.Zero) {
      members++;
      IntPtr ma = IntPtr.Zero;
      while ((ma = CryptCATCDFEnumAttributesWithCDFTag(cdf, tag, member, ma, e)) != IntPtr.Zero) { }
    }
    if (!CryptCATCDFClose(cdf)) errors.Add("close failed " + Marshal.GetLastWin32Error());
    GC.KeepAlive(e);
    return errors;
  }
}
'@
foreach ($p in @(@('vulkan', 'aprvk'), @('opengl', 'aprgl'))) {
    $dir = "$out\$($p[0])"; $cat = "$dir\$($p[1]).cat"
    $files = Get-ChildItem $dir -File
    $cdf = @('[CatalogHeader]', "Name=$cat", 'PublicVersion=0x0000001', 'CatalogVersion=2', 'HashAlgorithms=SHA256', 'EncodingType=0x00010001',
        'CATATTR1=0x10010001:OSAttr:2:10.0', 'CATATTR2=0x10010001:HWID1:acpi\ven_brcm&dev_2720', '', '[CatalogFiles]')
    foreach ($f in $files) { $cdf += "<HASH>$($f.Name)=$($f.FullName)"; $cdf += "<HASH>$($f.Name)ATTR1=0x10010001:File:$($f.Name)"; $cdf += "<HASH>$($f.Name)ATTR2=0x10010001:OSAttr:2:10.0" }
    $list = "$Work\apr-build\$($p[1]).cdf"
    [IO.File]::WriteAllLines($list, $cdf, [Text.ASCIIEncoding]::new())
    $count = 0
    $errors = [AprCat]::Make($list, [ref]$count)
    if ($errors.Count -or $count -ne $files.Count -or -not (Test-Path $cat)) { throw "catalog: $count of $($files.Count) files; $($errors -join '; ')" }
    # Test-FileCatalog cannot open driver catalogs, so look for the plain files' hashes in the dump.
    $dump = (certutil -dump $cat) -join "`n"
    foreach ($f in $files | Where-Object Extension -ne '.dll') {
        if ($dump -notmatch (Get-FileHash $f.FullName).Hash.ToLower()) { throw "catalog has no hash of $($f.Name)" }
    }
    "package $dir, catalog lists $count files, not signed yet"
}
