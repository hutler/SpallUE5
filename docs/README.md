# Spall documentation

[Project home](../README.md) · [Быстрый старт на русском](QUICKSTART_RU.md)

| I want to… | Start here |
| --- | --- |
| Run the sample, compare presets or start a LAN session | [Demo guide](DEMO.md) |
| Add Spall to a C++ or Blueprint workflow | [Project integration](INTEGRATION.md) |
| Author layers, materials, openings and custom shapes | [Spall manual · PDF](../Plugins/Spall/Docs/Spall_Manual_EN.pdf) |
| Look up the supplied presets, materials and cutters | [Starter library](../Plugins/Spall/Docs/StarterLibrary.md) |
| Align cuts with brickwork or tiles and clip a sign with a wall | [Patterns and decorations](../Plugins/Spall/Docs/PatternsAndDecorations.md) |
| Match cut shapes, edge effects and callbacks to the GDC talk | [How Spall handles a cut](DESTRUCTION.md) |
| Understand event ordering, prediction and late joins | [Replication](REPLICATION.md) |
| Build, run automation, profile or package the plugin | [Development and testing](DEVELOPMENT.md) |
| Use Spall through Unreal's editor toolset | [SpallMCP tools](../Plugins/SpallMCP/Docs/SpallContentSkill.md) |
| Build rooms with DAB Tool | [English PDF](../Plugins/DABToolBreach/Docs/DABTool_Manual_EN.pdf) · [Руководство на русском](../Plugins/DABToolBreach/Docs/DABTool_Manual_RU.pdf) |

![A cut through the outer wall reveals a second wall with a window in the sample room](art/poc-wall.png)

*The sample room in L_PoC. The exposed rim follows the cut through the wall.*

## Repository layout

- [Spall](../Plugins/Spall) contains the runtime, editor authoring tools, tests and starter assets.
- [SpallHost](../Source/SpallHost) connects the demo controls, sessions and HUD to the plugin.
- [DABToolBreach](../Plugins/DABToolBreach) is the sample's fork of DAB Tool 0.3.1. It bakes destructible walls into Spall panels.
- [SpallMCP](../Plugins/SpallMCP) adds editor-only authoring commands through the experimental Toolset Registry.

The manuals and tool descriptions live beside the plugins that read or package them. This index links to those files directly.
