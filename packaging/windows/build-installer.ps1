# Run from the repository root with a verified portable ZIP in dist/.
$ErrorActionPreference = 'Stop'
$stage = 'dist/win-staging'
Expand-Archive -LiteralPath dist/VoxRack-Windows-x64.zip -DestinationPath $stage -Force
$version = (Get-Item "$stage/VoxRack.exe").VersionInfo.ProductVersion
if ($version -notmatch '^\d+\.\d+\.\d+$') { throw "Invalid application version: $version" }
if ($env:RELEASE_TAG -and $env:RELEASE_TAG -ne "v$version") { throw 'Release tag and application version differ' }

function Get-VerifiedFile($url, $path, $sha256) {
    Invoke-WebRequest -Uri $url -OutFile $path -MaximumRetryCount 3
    if ((Get-FileHash $path -Algorithm SHA256).Hash -ne $sha256) { throw "Checksum mismatch: $path" }
}
# Inno Setup 6.7.3 (hash from the Microsoft WinGet manifest) and its matching translation.
Get-VerifiedFile 'https://github.com/jrsoftware/issrc/releases/download/is-6_7_3/innosetup-6.7.3.exe' 'dist/inno.exe' '9c73c3bae7ed48d44112a0f48e66742c00090bdb5bef71d9d3c056c66e97b732'
Get-VerifiedFile 'https://raw.githubusercontent.com/jrsoftware/issrc/is-6_7_3/Files/Languages/Unofficial/ChineseSimplified.isl' 'dist/ChineseSimplified.isl' '7d544b9bb1d142cfa11f2e5d3cc8abe2e55f8e066c5124e3772675aa236e1278'
$compiler = Join-Path (Resolve-Path dist) 'inno'
$proc = Start-Process 'dist/inno.exe' -ArgumentList "/CURRENTUSER /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /DIR=`"$compiler`"" -Wait -PassThru
if ($proc.ExitCode -ne 0) { throw 'Failed to install Inno Setup' }

# Reuse the icon embedded in the exact executable shipped in the ZIP.
Add-Type -AssemblyName System.Drawing
$icon = [System.Drawing.Icon]::ExtractAssociatedIcon((Resolve-Path "$stage/VoxRack.exe").Path)
$stream = [IO.File]::Create((Join-Path (Resolve-Path dist) 'VoxRack.ico'))
try { $icon.Save($stream) } finally { $stream.Dispose(); $icon.Dispose() }
& "$compiler/ISCC.exe" "/DAppVersion=$version" 'packaging/windows/VoxRack.iss'
if ($LASTEXITCODE -ne 0) { throw 'Failed to compile VoxRack installer' }
