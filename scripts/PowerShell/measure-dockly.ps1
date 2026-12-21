# Samples CPU and memory of a running Dockly process (R-06 method, see docs/motion-measurement.md).
#   .\scripts\PowerShell\measure-dockly.ps1 -Seconds 60 -Interval 1 -Csv out\measure.csv
# Reads the process's total CPU seconds (all cores) and working set, and reports CPU % of one logical
# processor's time as well as % of the whole machine.
param([int]$Seconds = 60, [int]$Interval = 1, [string]$Csv = '', [int]$ProcessId = 0)
$procs = if ($ProcessId -gt 0) { @(Get-Process -Id $ProcessId) } else { @(Get-Process -Name Dockly -ErrorAction SilentlyContinue) }
if (-not $procs) { Write-Host 'No Dockly process found.'; exit 1 }
$p = $procs[0]
$cores = [Environment]::ProcessorCount
$rows = @()
$prevCpu = $p.TotalProcessorTime.TotalSeconds
$prevAt = Get-Date
for ($i = 0; $i -lt $Seconds; $i += $Interval) {
    Start-Sleep -Seconds $Interval
    $p.Refresh()
    $now = Get-Date
    $cpu = $p.TotalProcessorTime.TotalSeconds
    $wall = ($now - $prevAt).TotalSeconds
    $pctOneCore = 100 * ($cpu - $prevCpu) / $wall
    $rows += [pscustomobject]@{
        t = ($i + $Interval)
        cpuPctCore = [math]::Round($pctOneCore, 2)
        cpuPctMachine = [math]::Round($pctOneCore / $cores, 2)
        workingSetMB  = [math]::Round($p.WorkingSet64 / 1MB, 1)
        privateMB     = [math]::Round($p.PrivateMemorySize64 / 1MB, 1)
        threads       = $p.Threads.Count
    }
    $prevCpu = $cpu
    $prevAt = $now
}
$avg = [pscustomobject]@{
    samples = $rows.Count
    avgCpuPctMachine = [math]::Round((($rows | Measure-Object cpuPctMachine -Average).Average), 2)
    maxCpuPctMachine = ($rows | Measure-Object cpuPctMachine -Maximum).Maximum
    avgWorkingSetMB  = [math]::Round((($rows | Measure-Object workingSetMB -Average).Average), 1)
    maxWorkingSetMB  = ($rows | Measure-Object workingSetMB -Maximum).Maximum
    logicalCores     = $cores
}
if ($Csv) { $rows | Export-Csv -Path $Csv }
$avg | Format-List


