# Runs the Spall automation tests headless and prints the failures and the counts (DABTool's runner, adapted).
#   powershell -ExecutionPolicy Bypass -File .\Tools\test.ps1                      # all Spall tests
#   powershell -ExecutionPolicy Bypass -File .\Tools\test.ps1 -Filter Spall.Geometry
#   powershell -ExecutionPolicy Bypass -File .\Tools\test.ps1 -Filter DABTool       # the DABToolBreach fork's own tests
#   powershell -ExecutionPolicy Bypass -File .\Tools\test.ps1 -VerifyRunner        # proves a failing test fails the run
#   powershell -ExecutionPolicy Bypass -File .\Tools\test.ps1 -Render              # SpallCapture tests: real GPU, no window
#   powershell -ExecutionPolicy Bypass -File .\Tools\test.ps1 -Sound               # SpallSound tests: a real audio device (no -NoSound)
#   powershell -ExecutionPolicy Bypass -File .\Tools\test.ps1 -Perf                # the budgets: Spall.Perf.*, the wire tests + the GPU spawn and render-cost tests
#     against Tools\perf_budgets.json, written to Saved\Spall\perf.csv; prints PERF ok=1 or ok=0 with what is over.
# Build first (Tools\build.ps1): the editor will not compile modules in an unattended run.
# The run quits through the automation controller ("Automation RunTests ...; Quit"): a bare -ExecCmds=Quit leaves the
# 5.8 editor ticking forever (found in T1). A run that outlives -TimeoutMinutes is killed and reported as a crash.
# Exit code: 0 all passed, 1 a failure or an ensure, 3 the editor crashed or timed out (fewer "Test Completed" lines than
# started), 4 no test matched the filter (a module that failed to load looks exactly like this), 5 (-Perf) the tests
# passed but a measurement is more than the tolerance over its budget (perf_budgets.json _tolerance, 10%: within it
# reads NEAR and passes) or missing.
param(
    [string]$Filter = '',
    [switch]$VerifyRunner,
    [switch]$Render,
    [switch]$Perf,
    [switch]$Sound,
    [int]$TimeoutMinutes = 30,
    [string]$Engine = $env:UE_ROOT
)
# 'Spall.' (with the dot): RunTests matches by substring, SpallCapture.* needs a GPU and SpallSound.* an audio device.
if ($Filter -eq '') { $Filter = $(if ($Render) { 'SpallCapture' } elseif ($Sound) { 'SpallSound' } else { 'Spall.' }) }
# Every run but -Sound starts the editor without an audio device; SpallSound.* tests fail (not skip) without one.
$SoundArgs = $(if ($Sound) { @() } else { @('-NoSound') })
$RhiArg = $(if ($Render) { '-RenderOffscreen' } else { '-nullrhi' })
$Root = Split-Path $PSScriptRoot -Parent
$Project = Join-Path $Root 'SpallHost.uproject'
$Tool = 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
$Engine = & "$PSScriptRoot\resolve_engine.ps1" -Engine $Engine -RequiredFile $Tool
$Editor = Join-Path $Engine $Tool

function Invoke-Tests([string]$TestFilter, [string[]]$Extra, [string]$LogName, [string]$Rhi = $RhiArg) {
    $Log = Join-Path $Root "Saved\Logs\$LogName"
    New-Item -ItemType Directory -Force (Split-Path $Log) | Out-Null
    $EditorArgs = @("`"$Project`"", "-ExecCmds=`"Automation RunTests $TestFilter; Quit`"",
        '-unattended', '-nopause', '-nosplash', $Rhi) + $SoundArgs + @('-DDC-ForceMemoryCache', '-ddc=InstalledNoZenLocalFallback',
        "-abslog=`"$Log`"") + $Extra
    # A failed launch must never pick up the preceding run's successful results.
    if (Test-Path -LiteralPath $Log) { Move-Item -LiteralPath $Log -Destination "$Log.previous" -Force -ErrorAction Stop }
    $Proc = Start-Process -FilePath $Editor -ArgumentList $EditorArgs -PassThru -WindowStyle Hidden -ErrorAction Stop
    $TimedOut = -not $Proc.WaitForExit($TimeoutMinutes * 60 * 1000)
    if ($TimedOut) { Stop-Process -Id $Proc.Id -Force -ErrorAction SilentlyContinue }
    $EditorExit = $(if ($TimedOut) { 'timeout' } else { $Proc.ExitCode })
    if ($TimedOut -or -not (Test-Path -LiteralPath $Log)) {
        "TESTS filter=$TestFilter editor-exit=$EditorExit log=$Log"
        return 3
    }
    $Strip = '^\[[^\]]*\]\[[ 0-9]*\]'
    $Started = (Select-String -Path $Log -Pattern 'Test Started\. ').Count
    $Passed = (Select-String -Path $Log -Pattern 'Test Completed\. Result=\{Success\}').Count
    $Failed = @(Select-String -Path $Log -Pattern 'Test Completed\. Result=\{(Fail|Error)')
    $Failed | ForEach-Object { $_.Line -replace $Strip, '' }
    Select-String -Path $Log -Pattern 'LogAutomationController: Error: (?!Test Completed)' | ForEach-Object { $_.Line -replace $Strip, '' } | Select-Object -First 30
    # An ensure anywhere in the run (module load included, where no test sees it) fails the run.
    $Ensures = @(Select-String -Path $Log -Pattern 'Ensure condition failed|LogOutputDevice: Error: (?!Stack|\[Callstack\]|===|$).+' |
        ForEach-Object { $_.Line -replace $Strip, '' } | Select-Object -Unique)
    $Ensures | Select-Object -First 10
    "TESTS filter=$TestFilter started=$Started passed=$Passed failed=$($Failed.Count) ensures=$($Ensures.Count) editor-exit=$EditorExit log=$Log"
    if ($Failed.Count -gt 0 -or $Ensures.Count -gt 0) { return 1 }
    if ($Started -eq 0 -and (Select-String -Path $Log -Pattern 'No automation tests matched' -Quiet)) { return 4 }
    if ($EditorExit -ne 0 -or $Passed -ne $Started) { return 3 }
    if ($Started -eq 0) { return 4 }
    return 0
}

"Spall tests: $Project"
if ($VerifyRunner) {
    # Spall.Runner.FailureIsReported fails only when -SpallExpectFail is on the command line.
    $Output = Invoke-Tests 'Spall.Runner' @('-SpallExpectFail') 'tests_verify_runner.log'
    $Code = $Output[-1]
    $Output | Select-Object -SkipLast 1
    $Summary = ($Output | Where-Object { $_ -is [string] -and $_ -like 'TESTS *' }) | Select-Object -Last 1
    if ($Code -eq 1 -and $Summary -match 'started=1 passed=0 failed=1') {
        'RUNNER CHECK OK: the deliberately failing test was reported and the run exited 1'
        exit 0
    }
    "RUNNER CHECK FAILED: expected exit 1 with started=1 passed=0 failed=1, got exit $Code"
    exit 2
}
if ($Perf) {
    # The budgets: headless perf tests, then the two that need a GPU (a pooled Niagara spawn; what 100 walls cost to draw).
    $BudgetFile = Get-Content (Join-Path $PSScriptRoot 'perf_budgets.json') -Raw | ConvertFrom-Json
    $Budgets = $BudgetFile.budgets
    # Up to this fraction over a budget reads NEAR and passes (the owner, 2026-10-24: "10% to both side deviation from
    # the budget is not a big concern for now"); 0 makes every budget strict again.
    $Tolerance = $(if ($null -ne $BudgetFile._tolerance) { [double]$BudgetFile._tolerance } else { 0.0 })
    $Runs = @(@('Spall.Perf.+Spall.Net.SnapshotRoundTrips+Spall.Host.Net.WireCostPerBullet+Spall.Host.Net.WireCostPerProjectBullet', '-nullrhi', 'tests_perf.log'),
              @('SpallCapture.DebrisPoolReuses+SpallCapture.RenderCost', '-RenderOffscreen', 'tests_perf_render.log'))
    $Worst = 0
    $Values = @{}
    foreach ($Run in $Runs) {
        $Output = Invoke-Tests $Run[0] @() $Run[2] $Run[1]
        $Code = $Output[-1]
        $Output | Select-Object -SkipLast 1
        if ($Code -ne 0) { $Worst = [Math]::Max($Worst, $Code); continue }
        Select-String -Path (Join-Path $Root "Saved\Logs\$($Run[2])") -Pattern 'SPALL_METRIC (\S+) ([0-9.eE+-]+)' | ForEach-Object {
            $Values[$_.Matches[0].Groups[1].Value] = [double]$_.Matches[0].Groups[2].Value
        }
    }
    $Csv = @('metric,value,max,ok')
    $Over = @()
    $Near = @()
    foreach ($Name in ($Budgets.PSObject.Properties.Name | Sort-Object)) {
        $Max = [double]$Budgets.$Name.max
        if ($Values.ContainsKey($Name)) {
            $Within = $Values[$Name] -le $Max
            $Ok = $Values[$Name] -le $Max * (1.0 + $Tolerance)
            $Inv = [System.Globalization.CultureInfo]::InvariantCulture  # this machine writes decimal commas
            $Csv += "$Name,$($Values[$Name].ToString($Inv)),$($Max.ToString($Inv)),$(if ($Ok) { 1 } else { 0 })"
            "PERF {0,-32} {1,10:N4}  max {2,8}  {3}" -f $Name, $Values[$Name], $Max, $(if ($Within) { 'ok' } elseif ($Ok) { 'NEAR' } else { 'OVER' })
            if (-not $Ok) { $Over += $Name } elseif (-not $Within) { $Near += $Name }
        } else {
            $Csv += "$Name,,$($Max.ToString([System.Globalization.CultureInfo]::InvariantCulture)),0"
            "PERF {0,-32} {1,10}  max {2,8}  MISSING" -f $Name, '-', $Max
            $Over += $Name
        }
    }
    $CsvPath = Join-Path $Root 'Saved\Spall\perf.csv'
    New-Item -ItemType Directory -Force (Split-Path $CsvPath) | Out-Null
    $Csv | Set-Content -Encoding utf8 $CsvPath
    "PERF ok=$(if ($Over.Count -eq 0 -and $Worst -eq 0) { 1 } else { 0 }) over=$($Over -join ',') near=$($Near -join ',') tolerance=$Tolerance tests-exit=$Worst csv=$CsvPath"
    if ($Worst -ne 0) { exit $Worst }
    if ($Over.Count -gt 0) { exit 5 }
    exit 0
}
$Output = Invoke-Tests $Filter @() $(if ($Render) { 'tests_render.log' } elseif ($Sound) { 'tests_sound.log' } else { 'tests.log' })
$Code = $Output[-1]
$Output | Select-Object -SkipLast 1
exit $Code
