# Puts Dockly's own Python in .\out\third_party\python (git-ignored). Nothing is installed on the PC:
# no PATH or registry changes. Run once after cloning:  .\scripts\PowerShell\get-python.ps1
# To update, change $version and $sha256 and delete .\out\third_party\python.
$ErrorActionPreference = 'Stop'
Set-Location (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) # the repository root

$version = '3.13.15'
$sha256 = 'D1F04D990AEE1253D8569E8E5104E30FA9F5FA830899F14843448872D936A2CF'
$target = 'out\third_party\python'

if (Test-Path "$target\python.exe") { Write-Host "$target is already there."; exit 0 }

$zip = Join-Path ([IO.Path]::GetTempPath()) "dockly-python-$version-$PID.zip"
try {
    Invoke-WebRequest "https://www.python.org/ftp/python/$version/python-$version-embed-amd64.zip" -OutFile $zip -UseBasicParsing
    if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne $sha256) { throw 'The downloaded file does not match the expected hash.' }
    Expand-Archive $zip $target -Force
}
finally {
    Remove-Item $zip -Force -ErrorAction SilentlyContinue
}
Write-Host "Python $version is in $target"
