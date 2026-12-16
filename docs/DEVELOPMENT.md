# Development and testing

[Documentation](README.md) · [Demo guide](DEMO.md) · [Integration](INTEGRATION.md)

## Build on Windows

Run the scripts from the checkout root in PowerShell with the project editor closed. Install the Windows SDK and Visual Studio 2022 C++ game development workload. The host targets UE 5.8. The tested configuration was UE 5.8.4 on Win64.

```powershell
.\Tools\build.ps1
.\Tools\build.ps1 -Target SpallHost
```

The first command builds the editor modules used by automation. The second builds the Development game target and checks that runtime code can link without the editor. Add `-NoUnity` to check source files individually. If script execution is restricted, use `powershell -NoProfile -ExecutionPolicy Bypass -File .\Tools\build.ps1` for that run.

The [engine resolver](../Tools/resolve_engine.ps1) reads the project association and checks the registered installation and the default Epic Games directory. For a custom build set `$env:UE_ROOT` to the directory containing `Engine` or pass `-Engine` explicitly.

## Run automation

| Command | Scope |
| --- | --- |
| `.\Tools\test.ps1 -Filter 'Spall.+DABTool.'` | Headless tests across the plugins and host |
| `.\Tools\test.ps1 -Filter Spall.Geometry` | Geometry tests only |
| `.\Tools\test.ps1 -Filter Spall.Host.Net` | In-process multiplayer scenarios |
| `.\Tools\test.ps1 -VerifyRunner` | A deliberate failure verifies the runner. Look for `RUNNER CHECK OK`. |
| `.\Tools\test.ps1 -Render` | Offscreen rendering with a GPU |
| `.\Tools\test.ps1 -Sound` | Audio test with an available audio device |
| `.\Tools\test.ps1 -Perf` | CPU, network and rendering budgets |
| `python Tools/net_check.py` | Separate game processes on one machine using LAN sessions |

Read the summaries in the console and full logs in `Saved/Logs`. The test runner returns 0 on success, 1 for a failed test or ensure, 3 for a crash or timeout, 4 for an empty filter result and 5 for missing or over-budget performance metrics.

Run performance tests with other builds stopped. Compare `Saved/Spall/perf.csv` with [perf_budgets.json](../Tools/perf_budgets.json). The runner reports values up to 10% above a target as `NEAR`. Wall rendering times are differences between scene captures, so values near zero can fluctuate in sign.

## Package the plugins

Use `.\Tools\package_plugin.ps1 -Check` for a standalone build in a temporary host. It checks Spall for the editor and for Development and Shipping game targets, then checks the editor-only SpallMCP plugin. Omit `-Check` to write the ZIP to `Dist/`. Run `.\Tools\package_game.ps1` separately to package the Win64 demo.

Keep the plugin's packaged `Intermediate` directory when installing the ZIP. It contains the precompiled manifests and object files UnrealBuildTool needs to package a game. The demo ZIP includes the project and Advanced Sessions licenses. Use `.\Tools\package_game.ps1 -NoZip` to keep a local development folder with debug symbols.

## Regenerate content

**The content generator replaces both demo maps and updates the starter assets.** Save custom work in a separate map or working copy first. A checkout already includes the maps and samples.

- `python Tools/make_sounds.py` regenerates the 13 procedural WAV files under `RawAssets/Sounds`.
- `.\Tools\make_content.ps1` imports the PNG and WAV files, rebuilds the starter library and generates the maps. Build the editor target before running it.
- `python Tools/make_trig_table.py` recreates the integer sine table used by the geometry code.
