# Use Spall in another project

[Documentation](README.md) · [Starter library](../Plugins/Spall/Docs/StarterLibrary.md) · [Replication](REPLICATION.md)

## Install the plugin

1. Close the editor. Copy [Plugins/Spall](../Plugins/Spall) into your project's `Plugins` directory. Include the [MIT license](../LICENSE) when distributing copies.
2. Enable **Spall**, **Geometry Processing** and **Niagara**. Build the project's editor target. A Blueprint-only project needs a compatible compiled plugin or a C++ build environment for the source.
3. For C++ callers, add `"Spall"` to the dependency list in your module's `.Build.cs`. Use a public dependency if public headers expose Spall types.
4. In the Content Browser, enable **Show Plugin Content**. Place a **Spall Panel** actor and set **Preset** to `DA_Spall_StudWall` from `/Spall/Presets`. Set width and height in centimetres.

A panel is a flat surface with one or more sheet layers and at most one support layer. A rectangular panel uses its width and height. For shaped panels, provide a counterclockwise outline in panel coordinates. Use openings for permanent windows and doors. Duplicate presets into your own content directory before editing them.

## Connect a gameplay event

In Blueprints, pass a trace's **Hit Result** to **Apply Hit** in the Spall category. Choose **Medium**, set **Size** to 128, pass the trace direction and the controller responsible for the event. **Get Material At** identifies the Spall material under the hit.

The equivalent C++ call uses [USpallGameplayLibrary](../Plugins/Spall/Source/Spall/Public/SpallGameplayLibrary.h).

```cpp
#include "SpallGameplayLibrary.h"

bool ApplyPanelImpact(const FHitResult& Hit, const FVector& Direction, AController* Controller)
{
    return USpallGameplayLibrary::ApplyHit(
        Hit, ESpallStimulus::Medium, 128, Direction.GetSafeNormal(), Controller);
}
```

The actor rebuilds changed tiles asynchronously. A successful call means the event was submitted. Collision and rendering can finish later.

## Integration checklist

- **Navigation.** Set Recast runtime generation to **Dynamic** if AI should use new openings.
- **Cooking.** Include plugin assets referenced only through settings. The sample uses `/Spall` in [DefaultGame.ini](../Config/DefaultGame.ini).
- **Multiplayer.** Place matching panels in the level, preserve their IDs and attach a `USpallReporterComponent` to the player controller. See the [sample controller](../Source/SpallHost/SpallTestPlayerController.cpp) and [replication guide](REPLICATION.md).
- **Optional plugins.** SpallMCP provides editor tools. The demo uses Advanced Sessions and DABToolBreach. The DAB Tool fork shares class names with the original, so enable only one of them per project.
