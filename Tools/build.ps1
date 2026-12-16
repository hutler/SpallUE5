# Builds a target of the Spall host project and prints only what matters: compiler/linker/UHT errors and the result.
#   powershell -ExecutionPolicy Bypass -File .\Tools\build.ps1                          # SpallHostEditor
#   powershell -ExecutionPolicy Bypass -File .\Tools\build.ps1 -Target SpallHost         # the game target (proves the runtime module has no editor deps)
#   powershell -ExecutionPolicy Bypass -File .\Tools\build.ps1 -NoUnity                  # catches missing includes unity builds hide
#   powershell -ExecutionPolicy Bypass -File .\Tools\build.ps1 -Engine C:\Unreal\UE-AS   # compile check against the AngelScript fork (ask the owner first)
#   powershell -ExecutionPolicy Bypass -File .\Tools\build.ps1 -Clean                    # UBT clean of the target, then nothing else
# Exit code is UBT's (0 = built). The full log is Saved\Logs\build_<Target>[_<Config>][_nounity].log.
param(
    [string]$Target = 'SpallHostEditor',
    [string]$Config = 'Development',
    [switch]$NoUnity,
    [string]$Engine = $env:UE_ROOT,
    [switch]$Clean
)
$Root = Split-Path $PSScriptRoot -Parent
$Project = Join-Path $Root 'SpallHost.uproject'
$Tool = 'Engine\Build\BatchFiles\Build.bat'
try { $Engine = & "$PSScriptRoot\resolve_engine.ps1" -Engine $Engine -RequiredFile $Tool }
catch { "BUILD $Target EXIT 2 ($_)"; exit 2 }
$BuildBat = Join-Path $Engine $Tool
$LogDir = Join-Path $Root 'Saved\Logs'
New-Item -ItemType Directory -Force $LogDir | Out-Null
$Suffix = ''
if ($Config -ne 'Development') { $Suffix += "_$Config" }
if ($NoUnity) { $Suffix += '_nounity' }
if ($Clean) { $Suffix += '_clean' }
$Log = Join-Path $LogDir ("build_{0}{1}.log" -f $Target, $Suffix)
"Spall build: $Target $Config ($Project) engine $Engine"
# Close this project's editor before running the build.
$UbtArgs = @($Target, 'Win64', $Config, "-Project=$Project", '-WaitMutex', '-NoHotReloadFromIDE')
if ($NoUnity) { $UbtArgs += '-DisableUnity' }
if ($Clean) { $UbtArgs += '-Clean' }
& $BuildBat @UbtArgs *>&1 | Out-File -FilePath $Log -Encoding utf8
$Code = $LASTEXITCODE
Select-String -Path $Log -Pattern ': (fatal )?error|error LNK|Error:|Result:|warning C' | ForEach-Object { $_.Line.Trim() } | Select-Object -Unique -First 40
"BUILD $Target$(if ($NoUnity) { ' (non-unity)' })$(if ($Clean) { ' (clean)' }) EXIT $Code"
exit $Code
