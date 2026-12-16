# Material patterns and clipped decorations

## Match a repeating texture

Start with a **copy** of a Spall physical material assigned to a sheet. Set its face material to a texture using UV0. Under **Spall → Pattern**, enable **Cut Along Pattern**. Use **UV Scale Cm** for the width and height of a full texture repeat.

| Surface | UV Scale Cm | Pattern Cells (X, Y) | Stagger Rows | Result |
| --- | ---: | --- | --- | --- |
| Running bond | 100 | 4, 8 | On | 25 × 12.5 cm bricks with alternate rows shifted by half a brick |
| Square tiles | 100 | 4, 4 | Off | 25 × 25 cm tiles |
| Short horizontal boards | 200 | 1, 10 | Off | 200 × 20 cm boards |

**Pattern Offset UV** moves the grid origin from the panel's lower left. Positive U moves right and positive V moves down. For a 100 cm repeat, setting X to 0.125 moves the joints 12.5 cm right. Compensate for any additional UV scaling or panning in your shader. The pattern is an explicit grid, so no client needs to read a texture from the GPU. Irregular painted outlines and arbitrary UV islands are outside this mode.

A point or radial cut removes every cell whose interior the original outline overlaps. A cut exactly touching a seam leaves the neighboring cell intact. Each sheet uses its own material. Existing openings, disconnected pieces and support rules still apply. Patterned cuts skip the convex merge between nearby holes. The layer vertex limit can still trigger simplification. Shatter and unbreakable responses keep their usual behavior.

Use 1–128 cells on each axis with at least 1 cm per cell, an even row count for staggering and offsets in the range −1 to 1. Invalid settings or a single cut spanning more than 512 rows fall back to the original silhouette. Use matching presets and pattern settings on the server and all clients.

## Attach a sign or trim

1. Open a static mesh and enable **Allow CPU Access** before cooking. Use a lightweight mesh with UV0 and a resident LOD 0.
2. Select the Spall Panel, add an entry to **Decorations** and assign the mesh. **Sheet Index** starts at zero and skips support layers. Choose the visible sheet.
3. Set **Local Transform** in panel coordinates. X goes right, Z goes up and +Y points out of the front face. A 100 cm plane centered on a 300 × 300 cm wall can use location (150, 1, 150) and roll 90° to face +Y. Use **Material Overrides** to replace selected material slots.
4. For a runtime change, update the array and call **Refresh Decorations** in Blueprint. This retains the current damage. Configure the decoration on each client, since cosmetic meshes are local.

The panel clips the mesh along its local Y axis. Windows, new holes, removed pieces, predicted changes and snapshot restoration all use the displayed sheet geometry. The mesh preserves UV0, vertex colors, normals, tangents and material slots. The cut is cosmetic and has no collision or navigation geometry. It does not cap exposed interiors of solid objects or modify independent actors. Use thin signs, reliefs and surface trim.

## Check the result in the editor

Use a one-sheet panel with a single breakable material. Set the panel width and height to 300 cm. Give the sheet a 100 cm repeat and four cells per axis with staggering off. Set Pattern Offset UV to (0.125, 0.125). A centered 100 cm sign will overlap the middle cells.

Click **Preview Hit** on the panel. With the default Medium response, a small cut at the center removes a complete 25 × 25 cm tile through both the sheet and the sign. Use **Reset Preview** to restore them. Add a rectangular opening to the panel to see how the sign clips around an existing window.

For C++ callers, `ASpallPanel::Decorations` stores an array of `FSpallDecoration`. After changing the list at runtime, call `RefreshDecorations()` on the game thread. The refresh waits for outstanding work, reads the source meshes again and retains the current sheet states. `GetDecorationComponent(Index)` returns the current cosmetic mesh component. Reacquire it after a refresh or rebuild.

Run the four `Spall.Surface.` automation tests to check grid alignment, per-sheet responses, clipping, prediction rollback, UV interpolation and material slots.
