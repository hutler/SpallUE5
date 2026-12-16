<img align="right" width="205" src="docs/art/spall-mascot.png" alt="Spall's mascot inspecting a broken wall panel">

# SpallUE5

**Procedural destruction for Unreal Engine 5.8**<br>
C++ and Blueprints · Beta 0.1.0 · [MIT](LICENSE) · [Download the plugin and demo for Windows](https://github.com/hutler/SpallUE5/releases/latest)

Spall is a plugin for destructible walls, floors and ceilings. Build a wall from two sheets of drywall and a row of studs. Cut through the front sheet to expose the studs, or switch to plywood and see how the same impact changes the opening.

Spall rebuilds the affected tiles, updates collision and navigation, and spawns material-specific debris. In multiplayer, clients replay the server's ordered events to reconstruct the same openings.

[Preview · MP4 · 17 s](https://github.com/hutler/SpallUE5/raw/refs/heads/main/docs/media/Spall-preview.mp4) · [Patterned cuts and clipped decorations](Plugins/Spall/Docs/PatternsAndDecorations.md) are available in the source build on `main`.

**Primary technical reference** · [The Art of Destruction in Rainbow Six: Siege](https://www.youtube.com/watch?v=SjkQxowsL0I), presented by Julien L’Heureux (Ubisoft) at GDC 2016.

<br clear="right">

## Try it in the editor

On Windows, install UE 5.8 and Visual Studio 2022 with **Game development with C++**. Run in PowerShell from the repository root with the editor closed.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\Tools\build.ps1
if ($LASTEXITCODE -eq 0) { Start-Process .\SpallHost.uproject }
```

Press **Play** in `L_PoC`. Close the session panel with **M**, select a strength with **1–4**, and click a wall. Press **R** to reset. Open `L_Showcase` to compare materials side by side.

**Using your own project?** Copy [Plugins/Spall](Plugins/Spall) and follow the [integration guide](docs/INTEGRATION.md). The demo and editor tools are optional.

[Documentation](docs/README.md) · [Multiplayer](docs/REPLICATION.md) · [Russian quick start](docs/QUICKSTART_RU.md) · [Third-party notices](THIRD_PARTY_NOTICES.md)
