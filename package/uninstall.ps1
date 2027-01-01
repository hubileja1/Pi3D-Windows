# The same as "Uninstall Pi3D" in Pi3DSetup.exe. Removes the Pi3D Vulkan and OpenGL extensions and its certificate. Run as administrator. RasPutWin stays.
$ErrorActionPreference = 'Stop'
if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'Run this as administrator.' }
$found = Get-ChildItem "$env:SystemRoot\INF\oem*.inf" | Where-Object { Select-String -LiteralPath $_.FullName -SimpleMatch '{5b0d9c52-6f0e-4c1b-9a53-2f8c7e1d4a67}', '{c1f7a0e4-93b2-4d58-8a6e-70d5b3f21c94}' -Quiet }
foreach ($f in $found) { pnputil /delete-driver $f.Name /uninstall; "removed $($f.Name), exit code $LASTEXITCODE" }
if (-not $found) { 'The package is not installed.' }
foreach ($s in 'Root', 'TrustedPublisher') {
    Get-ChildItem "Cert:\LocalMachine\$s" | Where-Object Subject -in 'CN=Pi3D local driver signing', 'CN=APR V3DV local driver signing' | ForEach-Object { Remove-Item $_.PSPath; "removed certificate from $s" }
}
'Restart Windows to finish.'
