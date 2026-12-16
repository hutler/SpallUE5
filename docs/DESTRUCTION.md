# How Spall handles a cut

[Documentation](README.md) · [Integration](INTEGRATION.md) · [Replication](REPLICATION.md)

Julien L’Heureux’s [GDC 2016 talk on destruction in Rainbow Six Siege](https://www.youtube.com/watch?v=SjkQxowsL0I) is the main technical reference for Spall. The times below are approximate positions in the [GDC Vault recording](https://gdcvault.com/play/1023307/The-Art-of-Destruction-in). The slide links open the corresponding pages of the official PDF.

## Making a patterned wall

- **Shape** · [15:00, slide 35](https://media.gdcvault.com/gdc2016/Presentations/LHeureux_Julien_Art_Of_Destruction.pdf#page=35). Spall cuts a polygon out of a flat sheet. For a repeatable silhouette, set a material row’s shape to `Custom` and assign a [Spall cutter](../Plugins/Spall/Source/Spall/Public/SpallCutter.h). Use one simple outline with 3–64 integer points.
- **Pattern** · [18:00, slide 42](https://media.gdcvault.com/gdc2016/Presentations/LHeureux_Julien_Art_Of_Destruction.pdf#page=42). The talk shows a cut following a brick pattern in texture coordinates. In Spall, `UVScaleCm` controls the texture repeat. Changing it leaves the cutter outline unchanged. A brick texture alone will not make cuts follow mortar joints.
- **Edges** · [20:00, slides 46–47](https://media.gdcvault.com/gdc2016/Presentations/LHeureux_Julien_Art_Of_Destruction.pdf#page=46). Use [`EdgeMesh` and `EdgeSpacingCm`](../Plugins/Spall/Source/Spall/Public/SpallMaterial.h) for fragments attached to fresh cut edges. These cosmetic instances have no collision and leave the panel’s original outline and authored windows bare. Separate meshes placed on the wall, such as a flat sign, need their own clipping logic.

To check the result, cut across a tile boundary near an authored window. The texture should line up across the tiles and edge pieces should appear only along the new cut. The [panel tests](../Plugins/Spall/Source/Spall/Private/Tests/SpallPanelTests.cpp) include `Spall.Panel.TileSeamsAreExact` and `Spall.Panel.EdgePiecesFollowCuts`.

## Choosing when to react

The talk separates event listeners ([10:12, slide 24](https://media.gdcvault.com/gdc2016/Presentations/LHeureux_Julien_Art_Of_Destruction.pdf#page=24)) from the cost of processing a change ([30:00, slide 66](https://media.gdcvault.com/gdc2016/Presentations/LHeureux_Julien_Art_Of_Destruction.pdf#page=66)). Spall can queue work on a [panel](../Plugins/Spall/Source/Spall/Private/Panel/SpallPanel.cpp). Choose a [world subsystem callback](../Plugins/Spall/Source/Spall/Public/SpallSubsystem.h) according to what your game needs.

| When you need to… | Listen for |
| --- | --- |
| Play feedback even when the surface stays intact | `OnEventApplied` |
| React to a changed panel, for example to update a linked sign | `OnPanelChanged` |
| Handle each whole piece that detached | `OnPieceDropped` |

These callbacks run in the order shown. Collision cooking can still be in progress when the panel changes.

For multiplayer, the talk discusses [rollback as one alternative around 43:00](https://media.gdcvault.com/gdc2016/Presentations/LHeureux_Julien_Art_Of_Destruction.pdf#page=87). Spall keeps predictions separate from confirmed state. When comparing two clients with `SpallHashes`, wait until both report `pending=0` and `busy=0` for every panel. Compare the panel IDs and confirmed hashes. Local debris can differ. See the [LAN demo](DEMO.md) for setup.
