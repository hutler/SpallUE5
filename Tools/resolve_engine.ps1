# Resolve the installation selected by SpallHost.uproject, or an explicit override.
param([string]$Engine = $env:UE_ROOT, [string]$RequiredFile = 'Engine\Build\Build.version')
$ErrorActionPreference = 'Stop'
$Project = Join-Path (Split-Path $PSScriptRoot -Parent) 'SpallHost.uproject'
$Version = (Get-Content -LiteralPath $Project -Raw | ConvertFrom-Json).EngineAssociation
if ($Engine) {
    $Candidates = @($Engine)
} else {
    $Builds = Get-ItemProperty 'HKCU:\Software\Epic Games\Unreal Engine\Builds' -ErrorAction SilentlyContinue
    $Launcher = Get-ItemProperty "HKLM:\SOFTWARE\EpicGames\Unreal Engine\$Version" -ErrorAction SilentlyContinue
    $Candidates = @($Builds.$Version, $Launcher.InstalledDirectory, "$env:ProgramFiles\Epic Games\UE_$Version")
}
foreach ($Path in $Candidates) {
    if ($Path -and (Test-Path -LiteralPath (Join-Path $Path $RequiredFile) -PathType Leaf)) {
        return (Get-Item -LiteralPath $Path).FullName
    }
}
throw "Cannot find $RequiredFile for UE $Version. Set UE_ROOT or pass -Engine with the installation directory."
