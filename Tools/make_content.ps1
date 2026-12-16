# Creates both plugins' content headless with Tools/make_content.py. Close the editor first; build first.
#   powershell -ExecutionPolicy Bypass -File .\Tools\make_content.ps1
# Exit code: 0 when the script printed SPALL_CONTENT_OK and the last asset it writes exists, 1 otherwise.
param([string]$Engine = $env:UE_ROOT)
$ErrorActionPreference = 'Stop'
$Tool = 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
$Engine = & "$PSScriptRoot\resolve_engine.ps1" -Engine $Engine -RequiredFile $Tool
$Editor = Join-Path $Engine $Tool
$Root = Split-Path $PSScriptRoot -Parent
$Project = Join-Path $Root 'SpallHost.uproject'
$Script = Join-Path $PSScriptRoot 'make_content.py'
$Log = Join-Path $Root 'Saved\Logs\make_content.log'
$Asset = Join-Path $Root 'Content\Maps\L_Showcase.umap'   # the last asset the script writes
$Maps = @((Join-Path $Root 'Content\Maps\L_PoC.umap'), $Asset)
New-Item -ItemType Directory -Force (Split-Path $Log) | Out-Null
# A plugin's content mount needs its folder before the editor starts.
New-Item -ItemType Directory -Force (Join-Path $Root 'Plugins\DABToolBreach\Content') | Out-Null
New-Item -ItemType Directory -Force (Join-Path $Root 'Plugins\Spall\Content') | Out-Null
"Spall content: $Project"
# The levels are rebuilt from nothing every run; the script owns these files (deleting a map from inside the editor fails).
foreach ($Map in $Maps) { if (Test-Path $Map) { Remove-Item -LiteralPath $Map -Force } }
& $Editor "`"$Project`"" -run=pythonscript "-script=`"$Script`"" `
    -unattended -nopause -nosplash -nullrhi -NoSound -DDC-ForceMemoryCache -ddc=InstalledNoZenLocalFallback "-abslog=`"$Log`"" *> $null
$EditorExit = $LASTEXITCODE
Select-String -Path $Log -Pattern 'SPALL_CONTENT|LogPython: Error|Error: ' | ForEach-Object { $_.Line -replace '^\[[^\]]*\]\[[ 0-9]*\]', '' } | Select-Object -First 40
$Ok = ($EditorExit -eq 0) -and (Select-String -Path $Log -Pattern 'SPALL_CONTENT_OK' -Quiet) -and (Test-Path $Asset)
"CONTENT ok=$Ok asset=$(Test-Path $Asset) editor-exit=$EditorExit log=$Log"
if ($Ok) { exit 0 } else { exit 1 }
