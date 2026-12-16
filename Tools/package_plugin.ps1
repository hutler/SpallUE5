# Packages the Spall plugin for distribution and zips it (T3, T26; DABTool's script, adapted).
#   powershell -ExecutionPolicy Bypass -File .\Tools\package_plugin.ps1
#   powershell -ExecutionPolicy Bypass -File .\Tools\package_plugin.ps1 -Check   # the same build and checks, no zip kept
# Unreal's BuildPlugin compiles the plugin for the editor and for a generic game (UnrealGame) against a fresh host
# project, with a smaller precompiled header than this project's own targets: it is also the check that every file
# includes what it uses. Spall ships, and SpallMCP beside it (2026-10-25: the manual's LLM chapter needs it; editor only,
# so only its editor half is built, against Spall as a -Dependencies plugin). DABToolBreach is the proof of concept's fork
# and stays here.
# Output: Dist\Spall_<VersionName>_UE5.8_Win64.zip with two folders at its root, to copy into a project's Plugins folder:
# Spall and SpallMCP each include source, editor binaries, documentation and the MIT license.
param([switch]$Check, [string]$Engine = $env:UE_ROOT)
$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$Plugin = Join-Path $Root 'Plugins\Spall\Spall.uplugin'
$McpPlugin = Join-Path $Root 'Plugins\SpallMCP\SpallMCP.uplugin'
$Dist = Join-Path $Root 'Dist'
# Both plugins are built into one folder (check\ or stage\), which a release zips with the two plugin folders at its root.
$Stage = Join-Path $Dist $(if ($Check) { 'check' } else { 'stage' })
$Package = Join-Path $Stage 'Spall'
$McpPackage = Join-Path $Stage 'SpallMCP'
$Log = Join-Path $Dist 'buildplugin.log'
$McpLog = Join-Path $Dist 'buildplugin_mcp.log'
$Tool = 'Engine\Build\BatchFiles\RunUAT.bat'
$Engine = & "$PSScriptRoot\resolve_engine.ps1" -Engine $Engine -RequiredFile $Tool
$Uat = Join-Path $Engine $Tool

$Version = (Get-Content $Plugin -Raw | ConvertFrom-Json).VersionName
$Zip = Join-Path $Dist ("Spall_{0}_UE5.8_Win64.zip" -f $Version)
New-Item -ItemType Directory -Force $Dist | Out-Null
if (Test-Path $Stage) { Remove-Item -Recurse -Force $Stage }
"Spall package: $Version"
# BuildPlugin runs UBT three times (UnrealEditor Development, UnrealGame Development, UnrealGame Shipping) and, unlike
# build.ps1, never passes -WaitMutex. Another session's build that waits for the engine's mutex (build.ps1 style) while
# one of ours runs takes it the instant ours exits, and our next UBT fails at once with "A conflicting instance of
# Global\UnrealBuildTool_Mutex_... is already running" (2026-10-24: eight times in a row, always at the hand-over to the
# next configuration; waiting for no other UnrealBuildTool beforehand cannot see a build that queues up meanwhile).
# So: every BuildPlugin run starts once no other UnrealBuildTool runs and is retried at most three times on that error;
# -Check builds the editor half and the game half as separate runs (-NoTargetPlatforms, then -NoHostPlatform), and when
# the game half still meets the conflict it runs the UBT command BuildPlugin printed, and the configurations after it,
# itself with -WaitMutex. The release keeps one BuildPlugin run (its zip needs both halves in one folder).
function Test-OtherUbt { [bool](Get-CimInstance Win32_Process -Filter "Name='dotnet.exe'" | Where-Object { $_.CommandLine -like '*UnrealBuildTool*' }) }
$Tries = 0
function Invoke-BuildPlugin([string]$Into, [string]$IntoLog, [string[]]$Extra, [switch]$Fallback, [string]$Descriptor = $Plugin) {
    $Attempt = 0
    do {
        $Attempt++
        $script:Tries++
        while (Test-OtherUbt) { Start-Sleep -Seconds 15 }
        if (Test-Path $Into) { Remove-Item -Recurse -Force $Into }
        # -WaitForUATMutex: AutomationTool has its own single-instance mutex; another session's UAT (a BuildPlugin or a
        # BuildCookRun of its own project) made ours exit at once with "A conflicting instance of AutomationTool" (B2, 2026-10-24).
        & $Uat -WaitForUATMutex BuildPlugin "-Plugin=$Descriptor" "-Package=$Into" -TargetPlatforms=Win64 -Rocket -NoDeleteHostProject @Extra *> $IntoLog
        $Exit = $LASTEXITCODE
        $Conflict = ($Exit -ne 0) -and (Select-String -Path $IntoLog -Pattern 'ConflictingInstance' -Quiet)
        if ($Conflict) { "attempt ${Attempt} ($($Extra -join ' ')): another UnrealBuildTool held the engine's build mutex" | Out-Host }
    } while ($Conflict -and -not $Fallback -and $Attempt -lt 3)  # with -Fallback the first clash goes straight to it
    if ($Conflict -and $Fallback) {
        # The last UBT command BuildPlugin printed met the conflict; run it again with -WaitMutex, then the game
        # configurations that never ran (Shipping follows Development: same arguments but the configuration and manifest).
        $Run = @(Get-Content $IntoLog | Where-Object { $_ -match '^Running: (\S+dotnet\.exe) (.+UnrealBuildTool\.dll" .+)$' } | Select-Object -Last 1)
        if ($Run.Count -eq 1 -and $Run[0] -match '^Running: (\S+dotnet\.exe) (.+)$') {
            $Exe = $Matches[1]; $Args0 = $Matches[2]
            $Todo = @($Args0)
            if ($Args0 -match ' UnrealGame Win64 Development ') {
                $Todo += ($Args0 -replace ' UnrealGame Win64 Development ', ' UnrealGame Win64 Shipping ' -replace 'Win64-Development', 'Win64-Shipping')
            }
            $Exit = 0
            foreach ($UbtArgs in $Todo) {
                $Config = $(if ($UbtArgs -match ' UnrealGame Win64 (\w+) ') { $Matches[1] } else { '?' })
                "running UnrealGame $Config again with -WaitMutex" | Out-Host
                $UbtLog = Join-Path $Dist "buildplugin_ubt_$Config.log"
                $Proc = Start-Process -FilePath $Exe -ArgumentList "$UbtArgs -WaitMutex" -NoNewWindow -Wait -PassThru -RedirectStandardOutput $UbtLog
                if ($Proc.ExitCode -ne 0) {
                    Select-String -Path $UbtLog -Pattern 'error C|error :|error LNK' | Select-Object -First 10 | ForEach-Object { $_.Line.Trim() } | Out-Host
                    $Exit = $Proc.ExitCode
                    $IntoLog = $UbtLog
                    break
                }
                "UnrealGame $Config built" | Out-Host
            }
        }
    }
    if ($Exit -ne 0) {
        Select-String -Path $IntoLog -Pattern 'error C|error :|error LNK|ConflictingInstance' | Select-Object -First 10 | ForEach-Object { $_.Line.Trim() } | Out-Host
        "PACKAGE ok=False uat-exit=$Exit attempts=$script:Tries log=$IntoLog" | Out-Host
        exit 1
    }
}
if ($Check) {
    $GamePackage = Join-Path $Dist 'check\SpallGame'
    $GameLog = Join-Path $Dist 'buildplugin_game.log'
    Invoke-BuildPlugin $Package $Log @('-NoTargetPlatforms')
    "editor half built" | Out-Host
    Invoke-BuildPlugin $GamePackage $GameLog @('-NoHostPlatform') -Fallback
    # A plugin built for UnrealGame leaves object files, not libraries: Spall's module object must exist for both
    # configurations (the first version of this check looked for *.lib and called a good build a failure).
    $Objects = @(Get-ChildItem -Recurse -File $GamePackage -Filter 'Module.Spall.cpp.obj' -ErrorAction SilentlyContinue)
    $GameConfigs = @()
    foreach ($Config in 'Development', 'Shipping') {
        if ($Objects | Where-Object { $_.FullName -like "*\x64\UnrealGame\$Config\Spall\*" }) { $GameConfigs += $Config }
    }
    "game half built: UnrealGame $($GameConfigs -join ' + ')" | Out-Host
    if ($GameConfigs.Count -ne 2) { "PACKAGE ok=False the game half built $($GameConfigs.Count) of 2 configurations (log $GameLog)"; exit 1 }
    Remove-Item -Recurse -Force $GamePackage
} else {
    Invoke-BuildPlugin $Package $Log @()
}
# SpallMCP: an editor-only plugin (no game half), built against Spall, which BuildPlugin copies into its host project.
Invoke-BuildPlugin $McpPackage $McpLog @('-NoTargetPlatforms', "-Dependencies=$Plugin") -Descriptor $McpPlugin
"SpallMCP built (editor)" | Out-Host

# Keep the staged Intermediate directory. UnrealBuildTool needs the precompiled game manifests
# and their object files when a Blueprint-only project packages the installed plugin.
foreach ($Folder in $Package, $McpPackage) {
    $HostPath = Join-Path $Folder 'HostProject'
    if (Test-Path -LiteralPath $HostPath) { Remove-Item -LiteralPath $HostPath -Recurse -Force }
    Get-ChildItem -LiteralPath $Folder -File -Recurse -Filter '*.pdb' | Remove-Item -Force
}
if (-not $Check) {
    foreach ($Config in 'Development', 'Shipping') {
        $ModuleDir = Join-Path $Package "Intermediate\Build\Win64\x64\UnrealGame\$Config\Spall"
        $Manifest = Join-Path $ModuleDir 'Spall.precompiled'
        $Outputs = (Get-Content -LiteralPath $Manifest -Raw | ConvertFrom-Json).OutputFiles
        if (-not $Outputs) { throw "No precompiled outputs in $Manifest" }
        foreach ($Output in $Outputs) {
            if (-not (Test-Path -LiteralPath (Join-Path $ModuleDir $Output) -PathType Leaf)) {
                throw "Missing $Config precompiled output: $Output"
            }
        }
    }
}
# SpallMCP's agent skill reads its text from the plugin's Docs folder at run time (BuildPlugin leaves Docs out).
New-Item -ItemType Directory -Force (Join-Path $McpPackage 'Docs') | Out-Null
Copy-Item (Join-Path $Root 'Plugins\SpallMCP\Docs\*') (Join-Path $McpPackage 'Docs')
$Docs = Join-Path $Package 'Docs'
New-Item -ItemType Directory -Force $Docs | Out-Null
foreach ($Folder in $Package, $McpPackage) {
    Copy-Item -LiteralPath (Join-Path $Root 'LICENSE') -Destination $Folder
}
# BuildPlugin copies source, content and resources but not the plugin's own Docs folder (found when B12 required the
# manual): the manual and the starter library page come from there.
Copy-Item (Join-Path $Root 'Plugins\Spall\Docs\*') $Docs
$Required = @('Spall.uplugin', 'LICENSE',
    'Docs\Spall_Manual_EN.pdf', 'Docs\StarterLibrary.md',
    'Binaries\Win64\UnrealEditor-Spall.dll', 'Binaries\Win64\UnrealEditor-SpallEditor.dll',
    'Content\FX\NS_Spall_Debris.uasset', 'Content\Materials\PM_Spall_Drywall.uasset', 'Content\Presets\DA_Spall_StudWall.uasset',
    'Content\Textures\T_Spall_Drywall_D.uasset', 'Content\Sounds\Drywall_Hit_1.uasset', 'Source\Spall\Spall.Build.cs')
$McpRequired = @('SpallMCP.uplugin', 'LICENSE', 'Binaries\Win64\UnrealEditor-SpallMCP.dll', 'Docs\SpallContentSkill.md',
    'Source\SpallMCP\SpallMCP.Build.cs')
$Missing = @($Required | Where-Object { -not (Test-Path (Join-Path $Package $_)) }) +
    @($McpRequired | Where-Object { -not (Test-Path (Join-Path $McpPackage $_)) } | ForEach-Object { "SpallMCP\$_" })
if ($Missing.Count -gt 0) {
    "PACKAGE ok=False missing=$($Missing -join ',')"
    exit 1
}

$Files = (Get-ChildItem -Recurse -File $Package).Count
$McpFiles = (Get-ChildItem -Recurse -File $McpPackage).Count
if ($Check) {
    Remove-Item -Recurse -Force $Stage
    "PACKAGE ok=True check-only files=$Files mcp-files=$McpFiles attempts=$Tries (no zip written; $Zip untouched)"
    exit 0
}
Add-Type -AssemblyName System.IO.Compression.FileSystem
$TmpZip = Join-Path $Dist ("stage-{0}.zip" -f [guid]::NewGuid())
[System.IO.Compression.ZipFile]::CreateFromDirectory($Stage, $TmpZip, [System.IO.Compression.CompressionLevel]::Optimal, $false)
Move-Item -LiteralPath $TmpZip -Destination $Zip -Force
Remove-Item -Recurse -Force $Stage
"PACKAGE ok=True zip=$Zip bytes=$((Get-Item $Zip).Length) files=$Files mcp-files=$McpFiles attempts=$Tries"
