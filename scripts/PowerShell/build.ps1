# Configure + build Dockly with the Qt 6.12.1 MinGW kit, then (optionally) deploy.
#   .\scripts\PowerShell\build.ps1            incremental build into .\out\dist\build (Ninja recompiles only what changed)
#   .\scripts\PowerShell\build.ps1 -Deploy    build + copy Qt DLLs/plugins into .\out\dist so Dockly.exe runs anywhere
#   .\scripts\PowerShell\build.ps1 -Native    also add the hardware bridge; combines with -Deploy
# The Rust code in .\scripts\Rust is part of every build, so cargo must be on PATH.
param([switch]$Deploy, [switch]$Native)
Set-Location (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) # the repository root

$qtRoot = 'E:\Tools\Frameworks\Qt' # E: is a removable drive
# Use the newest installed Qt 6 MinGW kit and the newest MinGW compiler under Tools, so the script
# follows what is installed instead of fixed version numbers.
$qtKit = Get-ChildItem $qtRoot -Directory | Where-Object { $_.Name -match '^6\.\d+\.\d+$' -and (Test-Path "$($_.FullName)\mingw_64\bin\qmake.exe") } |
    Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
if (-not $qtKit) { Write-Host "No Qt 6 MinGW kit found under $qtRoot"; exit 1 }
$qt = "$($qtKit.FullName)\mingw_64"
$mingw = Get-ChildItem "$qtRoot\Tools" -Directory -Filter 'mingw*_64' | Where-Object { Test-Path "$($_.FullName)\bin\g++.exe" } |
    Sort-Object Name -Descending | Select-Object -First 1
if (-not $mingw) { Write-Host "No MinGW compiler (mingw*_64\bin\g++.exe) found under $qtRoot\Tools"; exit 1 }
$gccDir = "$($mingw.FullName)\bin"
$env:PATH = "$gccDir;$qtRoot\Tools\Ninja;$qtRoot\Tools\CMake_64\bin;$qt\bin;$env:PATH"

# Compiler output and test programs. The deployed app goes beside it, directly in .\out\dist.
$bin = 'out\dist\build'

# CMake caches absolute paths, so a build folder left over from before the project was moved
# or renamed is unusable: recreate it. It only holds generated files.
$cache = "$bin\CMakeCache.txt"
if (Test-Path $cache) {
    $line = Select-String -Path $cache -Pattern '^CMAKE_CACHEFILE_DIR:INTERNAL=(.+)$' | Select-Object -First 1
    $want = (Join-Path (Get-Location).Path $bin).Replace('\', '/')
    # the same goes for a folder configured with a compiler that has since been replaced
    $oldKit = -not (Select-String -Path $cache -SimpleMatch -Quiet -Pattern $mingw.FullName.Replace('\', '/'))
    if (($line -and $line.Matches[0].Groups[1].Value -ne $want) -or $oldKit) {
        Write-Host "The build folder belongs to another location or toolkit - recreating it."
        try { Remove-Item $bin -Recurse -Force -ErrorAction Stop }
        catch { Write-Host "Cannot delete the build folder - close anything running from it and retry."; exit 1 }
    }
}

cmake -S . -B $bin -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$qt" `
      "-DCMAKE_CXX_COMPILER=$($gccDir.Replace('\', '/'))/g++.exe" `
      "-DCMAKE_C_COMPILER=$($gccDir.Replace('\', '/'))/gcc.exe" `
      "-DCMAKE_RC_COMPILER=$($gccDir.Replace('\', '/'))/windres.exe" `
      "-DDOCKLY_NATIVE=$(if ($Native) { 'ON' } else { 'OFF' })"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
cmake --build $bin
if ($LASTEXITCODE) { exit $LASTEXITCODE }

if ($Deploy) {
    # out\dist\Dockly.exe is a stub; everything else lives in out\dist\resources:
    #   resources\DLLs  DocklyApp.dll + all Qt DLLs      resources\<plugin dirs>, resources\qml  Qt plugins / QML modules
    # Incremental: the slow Qt deployment (windeployqt) only runs when it has never completed for this Qt
    # (delete .\out\dist or run "build.bat clean" to force it). Our own files are refreshed only when they changed.
    $stamp = 'out\dist\.qt-deployed'
    # A Qt module added since the last deployment needs it again, so its DLL is checked too.
    if (-not (Test-Path $stamp) -or (Get-Content $stamp -TotalCount 1) -ne $qt -or -not (Test-Path out\dist\resources\DLLs\Qt6Multimedia.dll)) {
        # Deploy in place (never wipe out\dist: a running Dockly.exe may lock files, and a half-wiped out\dist is broken).
        New-Item -ItemType Directory -Force out\dist\resources\DLLs | Out-Null
        Copy-Item $bin\DocklyApp.dll, $bin\dockly_native.dll out\dist\resources\DLLs\ -Force -ErrorAction Stop
        windeployqt --release --compiler-runtime --no-translations --qmldir scripts\Qml --no-ffmpeg --dir out\dist\resources\DLLs $bin\DocklyApp.dll
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
        # plugin folders (platforms, qml, styles ...) go up into resources; only loose DLLs stay in resources\DLLs
        foreach ($d in Get-ChildItem out\dist\resources\DLLs -Directory) {
            robocopy $d.FullName "out\dist\resources\$($d.Name)" /E /MOVE /NFL /NDL /NJH /NJS /NP | Out-Null
            if ($LASTEXITCODE -ge 8) { Write-Host "Could not move $($d.Name)"; exit 1 }
            Remove-Item $d.FullName -Recurse -Force # robocopy leaves files that were already identical in place
        }
        $global:LASTEXITCODE = 0
        Set-Content $stamp $qt
    }
    # Hashed with .NET, not Get-FileHash: Windows PowerShell started from PowerShell 7 (build.bat typed
    # there) cannot load that command, and both sides then compare as equal, so nothing gets copied.
    function Get-Sha256($path) {
        $sha = [System.Security.Cryptography.SHA256]::Create()
        $stream = [System.IO.File]::OpenRead((Convert-Path -LiteralPath $path -ErrorAction Stop))
        try { [System.BitConverter]::ToString($sha.ComputeHash($stream)) }
        finally { $stream.Dispose(); $sha.Dispose() }
    }
    function Sync-IfChanged($from, $to) {
        if (-not (Test-Path $to) -or (Get-Sha256 $from) -ne (Get-Sha256 $to)) {
            try { Copy-Item $from $to -Force -ErrorAction Stop }
            catch { Write-Host "Cannot update $to - close the running Dockly.exe and run again."; exit 1 }
            Write-Host "updated $to"
        }
    }
    Sync-IfChanged $bin\Dockly.exe out\dist\Dockly.exe
    Sync-IfChanged $bin\DocklyApp.dll out\dist\resources\DLLs\DocklyApp.dll
    Sync-IfChanged $bin\dockly_native.dll out\dist\resources\DLLs\dockly_native.dll
    Copy-Item $bin\connectors out\dist\resources\ -Recurse -Force
    # Dockly's own Python for the importers
    if (Test-Path out\third_party\python\python.exe) {
        New-Item -ItemType Directory -Force out\dist\resources\python | Out-Null
        Get-ChildItem out\third_party\python -File | ForEach-Object { Sync-IfChanged $_.FullName "out\dist\resources\python\$($_.Name)" }
    } else {
        Write-Host "WARNING: out\third_party\python is missing, so the Firefox import will not work. Run .\scripts\PowerShell\get-python.ps1"
    }
}
