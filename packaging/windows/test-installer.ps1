# Only run on a fresh Windows CI runner. Exercise the actual per-user defaults.
$ErrorActionPreference = 'Stop'
if ($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted') {
    throw 'Installer tests require a disposable GitHub-hosted Windows runner'
}
$target = "$env:LOCALAPPDATA\Programs\VoxRack"
$settings = "$env:APPDATA\VoxRack"
$menu = Join-Path ([Environment]::GetFolderPath('Programs')) 'VoxRack.lnk'
$desktop = Join-Path ([Environment]::GetFolderPath('DesktopDirectory')) 'VoxRack.lnk'
$uninstallKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\VoxRack_is1'
if ((Test-Path $target) -or (Test-Path $settings) -or (Test-Path $uninstallKey)) {
    throw 'Refusing to touch an existing installation'
}
function Invoke-Setup([string]$Program, [string[]]$Options) {
    $proc = Start-Process -FilePath $Program -ArgumentList (@('/VERYSILENT','/NORESTART','/SUPPRESSMSGBOXES','/SP-') + $Options) -Wait -PassThru
    if ($proc.ExitCode -ne 0) { throw "$Program failed: $($proc.ExitCode)" }
}
function Assert-Payload {
    foreach ($source in Get-ChildItem dist/win-staging -File) {
        $installed = Join-Path $target $source.Name
        if ((Get-FileHash $installed).Hash -ne (Get-FileHash $source.FullName).Hash) {
            throw "Installed file mismatch: $installed"
        }
    }
    if (!(Test-Path $menu) -or !(Test-Path $uninstallKey)) { throw 'Missing shortcut or uninstall registration' }
    & "$target\voxrack-cli.exe" --version
    if ($LASTEXITCODE -ne 0) { throw 'CLI failed to launch' }
}
Invoke-Setup 'dist\VoxRack-Setup.exe' @('/LANG=english')
Assert-Payload
if (Test-Path $desktop) { throw 'Desktop shortcut should be optional' }
New-Item -ItemType Directory -Force $settings | Out-Null
Set-Content "$settings\test.txt" 'preserved'
Set-Content "$target\vrlinear-LICENSE.txt" 'old version'
Invoke-Setup 'dist\VoxRack-Setup.exe' @('/LANG=chinesesimplified','/TASKS=desktopicon')
Assert-Payload
if (!(Test-Path $desktop)) { throw 'Desktop shortcut missing' }
Invoke-Setup "$target\unins000.exe" @()
foreach ($removed in @("$target\VoxRack.exe","$target\voxrack-cli.exe",$menu,$desktop,$uninstallKey)) {
    if (Test-Path $removed) { throw "Not uninstalled: $removed" }
}
if ((Get-Content "$settings\test.txt") -ne 'preserved') { throw 'User data lost' }
