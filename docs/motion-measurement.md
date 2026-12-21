# Motion and sound measurement method (R-06)

## What is measured
- CPU % of the whole machine and of one logical core, and working set / private memory of `Dockly.exe`.
- Idle means: the app open on Home, no input, no scan, no launch.
- Effect cost means: the same run with one trigger repeated (launch, drag over the window, scan).

## How to run
1. Build with `scripts\PowerShell\build.ps1 -Deploy` (never `build.bat`, which commits and pushes).
2. Close any other `Dockly.exe`: the app is single-instance, so a second start only forwards to the first.
3. Start `out\dist\Dockly.exe`, wait 20 s for startup work to finish.
4. Sample, once with sounds on and once with `soundEnabled` off, and once with `motionGraphics` off:
   `.\scripts\PowerShell\measure-dockly.ps1 -ProcessId <pid> -Seconds 60 -Interval 1 -Csv out\measure-<label>.csv`
5. Repeat each run three times; report the average and the maximum.

## Rules
- Lite mode is off for these runs; say so when it is on.
- Run on battery-free power, with no other heavy program open. Record the machine and the Qt renderer
  (`software` is the default; `d3d11` only when the setting is changed).
- A sample is valid only if the process is the build under test (check its start time).

## Results
Not yet recorded: see the report of the session that ran it. The sampler was smoke-tested on an
already running instance only; that run is not a measurement of this build.
