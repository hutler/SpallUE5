# Run the demo

[Documentation](README.md) · [Build options](DEVELOPMENT.md)

The host was tested on Windows x64 with Unreal Engine 5.8.4, Visual Studio 2022 C++ Build Tools and a Windows SDK. The sample maps and assets are included.

1. Clone the repository and open PowerShell in its root.
2. Close the project editor and run `powershell -NoProfile -ExecutionPolicy Bypass -File .\Tools\build.ps1`. Look for `BUILD SpallHostEditor EXIT 0`.
3. Open `SpallHost.uproject` and press **Play**. Click the viewport for input. If the session panel is open, close it with **M**.

## Two things to try

**L_PoC** opens in a room built with DAB Tool. Compare an opening in a wall with one in a freestanding panel. Look along the edge to see the individual layers. Press **R** to restore the panels.

**L_Showcase** is a test range. In the Content Browser, open **Content → Maps → L_Showcase**. Use the same strength on the labelled panels and compare the outlines, debris and material names in the HUD.

| Input | Action |
| --- | --- |
| W A S D, mouse, Space | Move, look and jump |
| 1–4 | Select Low, Medium, High or Full |
| Left click / right click | Apply the selected strength / Full |
| R | Reset the panels |
| M | Toggle session information and release or capture the cursor |

## Local multiplayer

Build the editor target, then launch two standalone game instances. Run these commands in the repository root.

```powershell
$ue = .\Tools\resolve_engine.ps1
$editor = Join-Path $ue 'Engine\Binaries\Win64\UnrealEditor.exe'
$project = (Resolve-Path .\SpallHost.uproject).Path
1..2 | ForEach-Object {
    Start-Process $editor -ArgumentList @("`"$project`"", '-game', '-nosteam', '-windowed', '-ResX=960', '-ResY=540')
}
```

1. Open the first instance's console with **~**, run `SpallHost L_Showcase` and wait for the level to load.
2. In the second instance run `SpallFind`. The session panel shows result indices. Run `SpallJoin 0` for the first result.
3. Make an opening and inspect it from both clients. Run `SpallHashes` in each console to compare the confirmed panel hashes once pending work finishes.
4. Use `SpallLeave` to disconnect.

The demo uses Unreal's canvas HUD and Advanced Sessions. The Steam configuration uses the shared development app ID 480. The LAN example uses `-nosteam`.
