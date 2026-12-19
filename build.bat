@echo off
rem Incremental build of Dockly: only what changed is recompiled, and Qt is deployed into .\out\dist only once.
rem   build.bat                  incremental build + deploy
rem   build.bat nodeploy         incremental build only
rem   build.bat clean            wipe .\out\dist (including .\out\dist\build) first (full rebuild); "clean nodeploy" also works
rem   add "nopause" to any of the above to skip the final "press any key" wait (for scripted runs)
rem On a successful build, commits everything with .\commit.txt and pushes (if commit.txt exists).
rem commit.txt is deleted once the commit succeeds, so each message is used only once.

rem Wrapper: run the real script in a child cmd so the window can wait for a key press at the end,
rem whatever the exit path (success, build failure, commit/push failure).
if not defined DOCKLY_INNER goto :wrapper
cd /d "%~dp0"

set "NODEPLOY="
set "CLEAN="
for %%A in (%*) do (
    if /i "%%A"=="nodeploy" set "NODEPLOY=1"
    if /i "%%A"=="clean" set "CLEAN=1"
)

if defined CLEAN (
    if exist out\dist rmdir /s /q out\dist
    if exist out\dist\build (
        echo Could not delete the build folder - is Dockly.exe still running?
        exit /b 1
    )
)

if defined NODEPLOY (
    powershell -NoProfile -ExecutionPolicy Bypass -File scripts\PowerShell\build.ps1
) else (
    powershell -NoProfile -ExecutionPolicy Bypass -File scripts\PowerShell\build.ps1 -Deploy
)
if errorlevel 1 (
    echo.
    echo BUILD FAILED - if the linker could not write a file, close the running Dockly.exe and retry.
    exit /b 1
)

echo.
echo BUILD OK

rem Commit and push: the message comes from commit.txt (git-ignored, rewritten for each change).
if exist commit.txt (
    git add -A
    git diff --cached --quiet
    if errorlevel 1 (
        echo Committing with commit.txt
        git commit -F commit.txt
        if errorlevel 1 (
            echo COMMIT FAILED
            exit /b 1
        )
        rem The message is used up: remove it so a later build cannot reuse it.
        del commit.txt
        git push
        if errorlevel 1 (
            echo PUSH FAILED
            exit /b 1
        )
    ) else (
        rem Nothing was staged, so this message has no changes to describe: remove it so it cannot be applied to a later change.
        del commit.txt & echo Nothing to commit - skipping commit and push.
    )
) else (
    echo commit.txt not found - skipping commit and push.
)

rem Auto-launch: the deployed copy in .\out\dist, or the raw output in .\out\dist\build with "nodeploy".
if defined NODEPLOY (
    set "DOCKLY_EXE=out\dist\build\Dockly.exe"
) else (
    set "DOCKLY_EXE=out\dist\Dockly.exe"
)
if exist "%DOCKLY_EXE%" (
    echo Launching %DOCKLY_EXE%
    start "" "%DOCKLY_EXE%"
) else (
    echo %DOCKLY_EXE% not found - not launching.
)
exit /b 0

:wrapper
set "DOCKLY_INNER=1"
set "DOCKLY_NOPAUSE="
for %%A in (%*) do if /i "%%A"=="nopause" set "DOCKLY_NOPAUSE=1"
cmd /c ""%~f0" %*"
set "DOCKLY_RC=%errorlevel%"
echo.
if defined DOCKLY_NOPAUSE goto :wrapper_end
if "%DOCKLY_RC%"=="0" (echo Done.) else (echo Finished with errors - exit code %DOCKLY_RC%.)
pause
:wrapper_end
exit /b %DOCKLY_RC%
