# Configure + build Dockly with the Qt 6.12.1 MinGW kit, then (optionally) deploy.
#   .\scripts\build.ps1            incremental build (Ninja recompiles only what changed)
#   .\scripts\build.ps1 -Deploy    build + copy Qt DLLs/plugins into .\dist so Dockly.exe runs anywhere
#   .\scripts\build.ps1 -Native    also add the hardware bridge; combines with -Deploy
# The Rust code in .\native is part of every build, so cargo must be on PATH.
param([switch]$Deploy, [switch]$Native)
Set-Location (Split-Path $PSScriptRoot -Parent)

$qtRoot = 'C:\Qt'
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

# CMake caches absolute paths, so a build folder left over from before the project was moved
# or renamed is unusable: recreate it. It only holds generated files.
$cache = 'build\CMakeCache.txt'
if (Test-Path $cache) {
    $line = Select-String -Path $cache -Pattern '^CMAKE_CACHEFILE_DIR:INTERNAL=(.+)$' | Select-Object -First 1
    $want = (Join-Path (Get-Location).Path 'build').Replace('\', '/')
    # the same goes for a folder configured with a compiler that has since been replaced
    $oldKit = -not (Select-String -Path $cache -SimpleMatch -Quiet -Pattern $mingw.FullName.Replace('\', '/'))
    if (($line -and $line.Matches[0].Groups[1].Value -ne $want) -or $oldKit) {
        Write-Host "The build folder belongs to another location or toolkit - recreating it."
        try { Remove-Item build -Recurse -Force -ErrorAction Stop }
        catch { Write-Host "Cannot delete the build folder - close anything running from it and retry."; exit 1 }
    }
}

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$qt" `
      "-DCMAKE_CXX_COMPILER=$($gccDir.Replace('\', '/'))/g++.exe" `
      "-DCMAKE_C_COMPILER=$($gccDir.Replace('\', '/'))/gcc.exe" `
      "-DCMAKE_RC_COMPILER=$($gccDir.Replace('\', '/'))/windres.exe" `
      "-DDOCKLY_NATIVE=$(if ($Native) { 'ON' } else { 'OFF' })"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
cmake --build build
if ($LASTEXITCODE) { exit $LASTEXITCODE }

if ($Deploy) {
    # dist\Dockly.exe is a stub; everything else lives in dist\resources:
    #   resources\DLLs  DocklyApp.dll + all Qt DLLs      resources\<plugin dirs>, resources\qml  Qt plugins / QML modules
    # Incremental: the slow Qt deployment (windeployqt) only runs when it has never completed for this Qt
    # (delete .\dist or run "build.bat clean" to force it). Our own files are refreshed only when they changed.
    $stamp = 'dist\.qt-deployed'
    if (-not (Test-Path $stamp) -or (Get-Content $stamp -TotalCount 1) -ne $qt) {
        # Deploy in place (never wipe dist: a running Dockly.exe may lock files, and a half-wiped dist is broken).
        New-Item -ItemType Directory -Force dist\resources\DLLs | Out-Null
        Copy-Item build\DocklyApp.dll, build\dockly_native.dll dist\resources\DLLs\ -Force -ErrorAction Stop
        windeployqt --release --compiler-runtime --no-translations --qmldir qml --dir dist\resources\DLLs build\DocklyApp.dll
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
        # plugin folders (platforms, qml, styles ...) go up into resources; only loose DLLs stay in resources\DLLs
        foreach ($d in Get-ChildItem dist\resources\DLLs -Directory) {
            robocopy $d.FullName "dist\resources\$($d.Name)" /E /MOVE /NFL /NDL /NJH /NJS /NP | Out-Null
            if ($LASTEXITCODE -ge 8) { Write-Host "Could not move $($d.Name)"; exit 1 }
            Remove-Item $d.FullName -Recurse -Force # robocopy leaves files that were already identical in place
        }
        $global:LASTEXITCODE = 0
        Set-Content $stamp $qt
    }
    function Sync-IfChanged($from, $to) {
        if (-not (Test-Path $to) -or (Get-FileHash $from).Hash -ne (Get-FileHash $to).Hash) {
            try { Copy-Item $from $to -Force -ErrorAction Stop }
            catch { Write-Host "Cannot update $to - close the running Dockly.exe and run again."; exit 1 }
            Write-Host "updated $to"
        }
    }
    Sync-IfChanged build\Dockly.exe dist\Dockly.exe
    Sync-IfChanged build\DocklyApp.dll dist\resources\DLLs\DocklyApp.dll
    Sync-IfChanged build\dockly_native.dll dist\resources\DLLs\dockly_native.dll
    Copy-Item build\connectors dist\resources\ -Recurse -Force
    # Dockly's own Python for the importers
    if (Test-Path third_party\python\python.exe) {
        New-Item -ItemType Directory -Force dist\resources\python | Out-Null
        Get-ChildItem third_party\python -File | ForEach-Object { Sync-IfChanged $_.FullName "dist\resources\python\$($_.Name)" }
    } else {
        Write-Host "WARNING: third_party\python is missing, so the Firefox import will not work. Run .\scripts\get-python.ps1"
    }
}
