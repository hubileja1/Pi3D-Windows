# The work behind Pi3DSetup.exe, which unpacks it to "Program Files\Pi3D" and runs it as administrator.
#   -Vulkan, -OpenGL   add the Pi3D extension packages to the RasPutWin display device
#   -Direct3D11        install RasPutWin's own display driver (kernel + Direct3D 11), only where it is missing
#   -Remove            remove the Pi3D packages, certificate and uninstall entry; RasPutWin always stays
#   -Check             print what would happen and change nothing (no administrator rights needed)
#   -TestMode          turn on Windows test signing, only together with -Direct3D11 and only if it is off; Pi3DSetup.exe
#                      asks the user first. Put back if the installation fails. Never turned off otherwise: RasPutWin's
#                      disk drivers need it too, and Windows would not start without them.
#   -RestorePoint      make a system restore point first; a failure is reported and ignored
# Exit codes: 0 done, restart needed; 2 refused, nothing changed; 1 failed, see install.log.
param([switch]$Vulkan, [switch]$OpenGL, [switch]$Direct3D11, [switch]$Remove, [switch]$Check, [switch]$TestMode, [switch]$RestorePoint, [string]$Version = '?')
$ErrorActionPreference = 'Stop'
$subject = 'CN=Pi3D local driver signing'
$uninstallKey = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Pi3D'
# What versions up to 26.3.2.3 were called.
$oldSubject = 'CN=APR V3DV local driver signing'
$oldKey = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\AprV3dv'
$oldHome = "$env:ProgramFiles\APR V3DV"
$packages = @(
    @{ Name = 'Vulkan'; Dir = 'vulkan'; Inf = 'aprvk.inf'; Cat = 'aprvk.cat'; Id = '{5b0d9c52-6f0e-4c1b-9a53-2f8c7e1d4a67}'; Want = [bool]$Vulkan },
    @{ Name = 'OpenGL'; Dir = 'opengl'; Inf = 'aprgl.inf'; Cat = 'aprgl.cat'; Id = '{c1f7a0e4-93b2-4d58-8a6e-70d5b3f21c94}'; Want = [bool]$OpenGL })

function Get-Gpu { Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object InstanceId -like 'ACPI\BRCM2720*' | Select-Object -First 1 }
function Get-DeviceValue($gpu, $key) { (Get-PnpDeviceProperty -InstanceId $gpu.InstanceId -KeyName $key -ErrorAction SilentlyContinue).Data }
function Test-Kernel($gpu) { $gpu -and (Get-DeviceValue $gpu 'DEVPKEY_Device_Service') -eq 'vc7km' }
function Find-Package($id) {
    Get-ChildItem "$env:SystemRoot\INF\oem*.inf" | Where-Object { Select-String -LiteralPath $_.FullName -SimpleMatch $id -Quiet } | ForEach-Object Name
}
function Invoke-Step([string]$what, [scriptblock]$do) { if ($Check) { "would: $what" } else { "-- $what"; & $do } }
function Remove-OldName {
    if (Test-Path $oldKey) { Invoke-Step 'remove the old entry "APR Vulkan + OpenGL" from Installed apps' { Remove-Item $oldKey -Recurse } }
    if (Test-Path "$oldHome\apply.ps1") { Invoke-Step "delete the old folder $oldHome" { Remove-Item $oldHome -Recurse -Force } }
}
function Invoke-Pnputil([string[]]$list) {
    & "$env:SystemRoot\System32\pnputil.exe" @list | Out-String -Stream | Where-Object { $_.Trim() }
    "pnputil exit code $LASTEXITCODE"
    # 3010: restart needed. 259: nothing newer to install.
    if ($LASTEXITCODE -notin 0, 3010, 259) { throw "pnputil $($list -join ' ') failed with $LASTEXITCODE" }
}
$bcdedit = "$env:SystemRoot\System32\bcdedit.exe"
function Test-BootTestSigning { [bool]((& $bcdedit /enum '{current}' | Out-String) -match '(?im)^testsigning\s+(yes|tak)\s*$') }
function Remove-AprCertificates($keep) {
    foreach ($s in 'Root', 'TrustedPublisher') {
        Get-ChildItem "Cert:\LocalMachine\$s" | Where-Object { $_.Subject -in $subject, $oldSubject -and $_.Thumbprint -ne $keep } | ForEach-Object { Remove-Item $_.PSPath; "removed old certificate $($_.Thumbprint) from $s" }
    }
}

if (-not $Check) { Start-Transcript "$PSScriptRoot\install.log" -Append | Out-Null }
$code = 1
$testModeSet = $false
try {
    $gpu = Get-Gpu
    $kernel = Test-Kernel $gpu
    "Pi3D $Version; GPU device $(if ($gpu) { $gpu.InstanceId } else { 'not found' }); RasPutWin driver $(if ($kernel) { Get-DeviceValue $gpu 'DEVPKEY_Device_DriverVersion' } else { 'not installed' })"

    if ($Remove) {
        foreach ($p in $packages) {
            foreach ($inf in @(Find-Package $p.Id)) { Invoke-Step "remove $($p.Name) package $inf" { Invoke-Pnputil '/delete-driver', $inf, '/uninstall' } }
        }
        Invoke-Step 'remove the Pi3D certificate from Root and TrustedPublisher' { Remove-AprCertificates '' }
        Invoke-Step 'remove the entry from Installed apps' { if (Test-Path $uninstallKey) { Remove-Item $uninstallKey -Recurse } }
        Remove-OldName
        $code = 0
        return
    }

    $chosen = @($packages | Where-Object { $_.Want })
    if (-not $chosen -and -not $Direct3D11) { 'Nothing was selected.'; $code = 2; return }
    if (-not $gpu) { 'This computer has no ACPI\BRCM2720 device. It comes with the RasPutWin firmware for Raspberry Pi 5.'; $code = 2; return }
    if (-not $kernel -and -not $Direct3D11) { 'Vulkan and OpenGL need the RasPutWin kernel driver, which is not installed.'; $code = 2; return }

    if ($RestorePoint) {
        Invoke-Step 'create a system restore point' {
            try { Checkpoint-Computer -Description "Pi3D $Version" -RestorePointType DEVICE_DRIVER_INSTALL -WarningAction Stop; 'restore point created' } catch { "no restore point: $_" }
        }
    }
    if ($TestMode -and $Direct3D11 -and -not $kernel) {
        Invoke-Step 'turn on Windows test mode (bcdedit /set testsigning on)' {
            if (Test-BootTestSigning) { 'already set' }
            else {
                & $bcdedit /set '{current}' testsigning on | Out-String -Stream | Where-Object { $_.Trim() }
                if ($LASTEXITCODE) { throw "bcdedit failed with $LASTEXITCODE, is Secure Boot on?" }
                $script:testModeSet = $true
            }
        }
    }

    if ($Direct3D11 -and $kernel) { 'RasPutWin is already installed and stays as it is.' }
    elseif ($Direct3D11) {
        $r = "$PSScriptRoot\rasputwin"
        Invoke-Step 'trust the RasPutWin signing certificate (Root, TrustedPublisher)' {
            foreach ($s in 'Root', 'TrustedPublisher') { Import-Certificate -FilePath "$r\rasputwin.cer" -CertStoreLocation "Cert:\LocalMachine\$s" | Out-Null }
        }
        Invoke-Step 'install the RasPutWin display driver' { Invoke-Pnputil '/add-driver', "$r\vc7km.inf", '/install' }
        if (-not $Check -and -not (Test-Kernel (Get-Gpu))) { throw 'Windows did not start using the RasPutWin driver.' }
    }

    if ($chosen) {
        $before = if ($kernel) { Get-DeviceValue $gpu 'DEVPKEY_Device_DriverVersion' }
        Invoke-Step 'make a signing certificate, sign the packages, delete its private key' {
            $cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject $subject -CertStoreLocation Cert:\LocalMachine\My -KeyExportPolicy NonExportable -NotAfter (Get-Date).AddYears(5)
            $script:thumb = $cert.Thumbprint
            try {
                foreach ($p in $chosen) {
                    $s = Set-AuthenticodeSignature -FilePath "$PSScriptRoot\$($p.Dir)\$($p.Cat)" -Certificate $cert -HashAlgorithm SHA256
                    if (-not $s.SignerCertificate) { throw "signing failed: $($s.StatusMessage)" }
                }
                Export-Certificate -Cert $cert -FilePath "$PSScriptRoot\pi3d.cer" | Out-Null
            } finally { Remove-Item "Cert:\LocalMachine\My\$($cert.Thumbprint)" -DeleteKey }
        }
        Invoke-Step 'trust that certificate (Root, TrustedPublisher)' {
            foreach ($s in 'Root', 'TrustedPublisher') { Import-Certificate -FilePath "$PSScriptRoot\pi3d.cer" -CertStoreLocation "Cert:\LocalMachine\$s" | Out-Null }
        }
        foreach ($p in $chosen) {
            $old = @(Find-Package $p.Id)
            Invoke-Step "install the $($p.Name) package" { Invoke-Pnputil '/add-driver', "$PSScriptRoot\$($p.Dir)\$($p.Inf)", '/install' }
            $new = @(Find-Package $p.Id)
            # Windows keeps older versions. One still in use until the restart is refused, which is harmless.
            foreach ($inf in $old) {
                if ($Check -or @($new | Where-Object { $_ -notin $old })) {
                    Invoke-Step "drop the older $($p.Name) package $inf" { try { Invoke-Pnputil '/delete-driver', $inf } catch { "kept: $_" } }
                }
            }
        }
        # An older certificate may go once no package that is left relies on it.
        $others = @($packages | Where-Object { -not $_.Want -and @(Find-Package $_.Id) })
        if (-not $others) { Invoke-Step 'remove older certificates' { Remove-AprCertificates $script:thumb } }
        if ($before -and -not $Check) { "RasPutWin version before $before, after $(Get-DeviceValue (Get-Gpu) 'DEVPKEY_Device_DriverVersion')" }
    }
    Invoke-Step 'add Pi3D to Installed apps' {
        New-Item $uninstallKey -Force | Out-Null
        $values = @{ DisplayName = 'Pi3D: Vulkan + OpenGL (Raspberry Pi 5)'; DisplayVersion = $Version; Publisher = 'HubiL'; InstallLocation = $PSScriptRoot
                     UninstallString = "`"$PSScriptRoot\Pi3DSetup.exe`" /uninstall"; DisplayIcon = "$PSScriptRoot\Pi3DSetup.exe" }
        foreach ($v in $values.GetEnumerator()) { Set-ItemProperty $uninstallKey $v.Key $v.Value }
        Set-ItemProperty $uninstallKey NoModify 1 -Type DWord; Set-ItemProperty $uninstallKey NoRepair 1 -Type DWord
    }
    Remove-OldName
    $code = 0
} catch {
    "FAILED: $_"; $code = 1
    if ($testModeSet) { & $bcdedit /deletevalue '{current}' testsigning | Out-String -Stream; 'test mode setting put back' }
}
finally { "exit code $code"; if (-not $Check) { Stop-Transcript | Out-Null }; exit $code }
