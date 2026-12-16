# The playtest build: a DEVELOPMENT package of SpallHost (the network demo) for Win64, archived and zipped to share.
#   powershell -ExecutionPolicy Bypass -File .\Tools\package_game.ps1            # build, cook, stage, archive, zip
#   powershell -ExecutionPolicy Bypass -File .\Tools\package_game.ps1 -NoZip     # leave the folder only
# Development build with logs and console support. Use -NoZip to keep local debug symbols.
# Build SpallHostEditor before cooking.
param([switch]$NoZip, [string]$Engine = $env:UE_ROOT)
$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$Project = Join-Path $Root 'SpallHost.uproject'
$Out = Join-Path $Root 'Dist\SpallDemo_Dev'
$Log = Join-Path $Root 'Saved\Logs\package_game.log'
$Tool = 'Engine\Build\BatchFiles\RunUAT.bat'
$Engine = & "$PSScriptRoot\resolve_engine.ps1" -Engine $Engine -RequiredFile $Tool
$Uat = Join-Path $Engine $Tool
New-Item -ItemType Directory -Force (Split-Path $Log) | Out-Null
if (Test-Path $Out) { Remove-Item -Recurse -Force $Out -Confirm:$false }

"Spall game package: Development Win64 -> $Out"
$StageOptions = @()
if (-not $NoZip) { $StageOptions += '-nodebuginfo' }
# Use loose files for the cook, and wait for concurrent UBT sessions to finish.
& $Uat -WaitForUATMutex BuildCookRun "-project=$Project" -target=SpallHost -platform=Win64 -clientconfig=Development `
    -noP4 -utf8output -unattended -nocompileeditor -build -cook -stage -pak -iostore -compressed -prereqs `
    -ubtargs=-WaitMutex -archive "-archivedirectory=$Out" "-AdditionalCookerOptions=-DDC-ForceMemoryCache -ddc=InstalledNoZenLocalFallback -SkipZenStore" @StageOptions *> $Log
$Code = $LASTEXITCODE
Select-String -Path $Log -Pattern 'LogDABBake: Error|BUILD SUCCESSFUL|AutomationTool exiting with ExitCode' |
    ForEach-Object { $_.Line.Trim() } | Select-Object -Last 8
$Exe = Join-Path $Out 'Windows\SpallHost.exe'
if ($Code -ne 0 -or -not (Test-Path $Exe)) {
    "PACKAGE_GAME ok=False uat-exit=$Code log=$Log"
    exit 1
}

# Outside Steam, SteamAPI_Init fails without steam_appid.txt (480 = Spacewar, the dev app id in DefaultEngine.ini).
foreach ($Dir in @((Join-Path $Out 'Windows'), (Join-Path $Out 'Windows\SpallHost\Binaries\Win64'))) {
    if (Test-Path $Dir) { [IO.File]::WriteAllText((Join-Path $Dir 'steam_appid.txt'), '480') }
}
Copy-Item -LiteralPath (Join-Path $Root 'LICENSE') -Destination (Join-Path $Out 'Windows\LICENSE')
Copy-Item -LiteralPath (Join-Path $Root 'Plugins\AdvancedSessionsPlugin\LICENSE.txt') -Destination (Join-Path $Out 'Windows\LICENSE-AdvancedSessions.txt')
$Bytes = (Get-ChildItem -Recurse -File $Out | Measure-Object Length -Sum).Sum
$Zip = ''
if (-not $NoZip) {
    # A zip already made today may be in friends' hands: never overwrite it, take the next letter (2026-10-24, 2026-10-24b...).
    # A name is taken by a zip or by a folder of that name.

    $Day = Get-Date -Format 'yyyy-MM-dd'
    $Name = "SpallDemo_Dev_$Day"
    foreach ($Letter in [char[]]'bcdefghijklmnopqrstuvwxyz') {
        if (-not (Test-Path (Join-Path $Root "Dist\$Name.zip")) -and -not (Test-Path (Join-Path $Root "Dist\$Name"))) { break }
        $Name = "SpallDemo_Dev_$Day$Letter"
    }
    $Zip = Join-Path $Root "Dist\$Name.zip"
    if ((Test-Path $Zip) -or (Test-Path (Join-Path $Root "Dist\$Name"))) { throw "no free zip name for $Day" }
    Compress-Archive -Path (Join-Path $Out 'Windows\*') -DestinationPath $Zip -CompressionLevel Optimal
}
"PACKAGE_GAME ok=True exe=$Exe bytes=$Bytes zip=$Zip log=$Log"
exit 0
