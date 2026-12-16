# Making Spall content (SpallToolset)

Spall cuts holes in **panels**: flat walls, floors or ceilings built from **sheet** layers (drywall, planks, plywood,
glass, metal) over at most one **support** layer (studs or joists). What a hit does is decided by the **stimulus** the
game sends (how hard: Low, Medium, High, Full for bullets; Melee; ExplosionSmall, ExplosionLarge; HardBreach; plus the
project's own) and by each layer's **Spall material** (what happens: the hole's shape and size, whether it goes on to
the next layer, whether it breaks the supports). Every machine in a match cuts the same holes, so content must be the
same on server and clients.

## Units and frames

- Lengths are **cm**. A panel's plane is its actor's XZ plane: width along X, height along Z, the front facing +Y.
  Points on a panel are (U, V) in cm from its bottom-left corner, U to the right, V up.
- `HitSize` 0-255 picks a hole size between a response's `MinSizeCm` (0) and `MaxSizeCm` (255).
- `Direction` 0-255 turns a shot in the panel plane (64 is a quarter turn).
- Cutter points are per mille of the hole: X along the shot (1000 = the response's size), Y across it
  (1000 = size / aspect).

## What the assets hold

- **Spall material** (`USpallMaterial`, named `PM_*`): one response row per stimulus (`FSpallResponse`):
  - `Kind`: `Cut` (a hole), `Shatter` (the whole piece under the hit drops: glass) or `None` (nothing, and the hit stops).
  - `Shape`: `Ellipse`, `Rect`, `Splinter` (a long jagged sliver along the shot), `Radial` (explosions) or `Custom`
    (the row's `Cutter`).
  - `MinSizeCm` / `MaxSizeCm`: the hole's radius (half-length for Rect, Splinter and Custom), at least 0.1.
  - `Aspect`: length over width, 1 or more. For a blast, its stretch along the panel's width.
  - `bPenetrates`: the hit goes on to the next layer. `bBreaksSupports`: members under the hole break (Cut rows only).
  - `MergeRadiusCm`: a strip between holes thinner than twice this vanishes. `Jaggedness` 0-0.6: how torn the edge is
    (ellipses, blasts and jagged cutters only).
  - On the material itself (change with the engine's property tools): `PenetrationKeep` (share of a bullet's damage left
    after this layer, 0-1), `RimMaterial`, `EdgeMesh`, sounds, debris colour.
  - A project stimulus without a row of its own answers with the row of the built-in it is `LikeBuiltIn`.
- **Panel preset** (`USpallPanelPreset`, `DA_*`): `Layers`, front to back (`FSpallLayerDef`): `Kind` (`Sheet` or
  `Support`), `Material`, `ThicknessCm`, a sheet's `RenderMaterial`, a support layer's `Layout` (`SpacingCm`,
  `WidthCm`, `FirstCenterCm`, `bAlongV`) and members' mesh and material.
- **Cutter** (`USpallCutter`, `SC_*`): a custom hole outline, 3-64 points within -1000..1000, one simple ring, no edge
  under 10. `bJagged` lets the row's jaggedness tear it, and needs every edge to turn the same way round the origin.
- **Panel** (`ASpallPanel`) in a level: `Preset`, `WidthCm`, `HeightCm`, a unique `PanelId`.

## Rules a working panel needs

1. A sheet's `RenderMaterial` has the layer's Spall material as its physical material, and is "Used with Instanced
   Static Meshes" (`CheckAssets` reports both; `FixRenderMaterial` sets the flag).
2. At most one support layer, and at most 16 members on a panel: an explosion's event carries 16 bits. Build wide walls
   from several panels.
3. Panel ids are unique in a level (`PlacePanel` gives a fresh one). Do not scale a panel actor: size it with `WidthCm`
   and `HeightCm`.
4. New assets go under `/Game`, never under `/Spall`: the plugin's own content is the template library.
5. Changing a material or a cutter changes the holes on every machine: server and clients need the same content.
   Clients compare the stimulus list and the level's cutters when they join, and leave on a mismatch.
6. Stimuli are wire values. Adding appends one; removing one moves every later stimulus down a value.

## Workflow

1. Look first: `ListTemplates` gives the starter library (the plugin's own five materials, eight presets and three
   cutters, each with what it is for and what to change in a copy); `ListMaterials`, `ListPresets`, `ListCutters` and
   `ListStimuli` also show the project's own. Never change an asset under `/Spall`: a plugin update replaces it. Copy
   it instead (`DA_Spall_StudWall` is drywall, studs, drywall; `SC_Spall_Rect` is the built-in Rect as a cutter).
2. Make a material from the nearest template with `CreateMaterial`, then `SetResponse` for the stimuli that should
   behave differently. `GetResponse` reads a row; `GetCutOutline` returns the outline a row cuts.
3. For a custom hole, `CreateCutter` (start from a template cutter's `Points`: `SC_Spall_Rect`, `SC_Spall_Ellipse`,
   `SC_Spall_Splinter`), then `SetResponse` with `Shape` = `Custom` and `Cutter` set.
4. Make a preset with `CreatePreset`: start from `GetLayers` of a shipped preset and change the materials, thicknesses
   or layout. `SetLayers` edits an existing one.
5. `CheckAssets` on everything new; fix every error, read every warning.
6. Test by shooting: `PlacePanel`, then `Shoot` and `Blast`, then `GetPanelInfo`. A cut changes `StateHash` and lowers
   a sheet's `AreaCm2`; `BrokenMembers` lists broken studs. `ResetPanel` (or the editor's undo) takes previews back.
7. `CheckPanels` gives what map check would report.
8. Save the new assets and delete test panels with the engine's asset and actor tools.

## The tools

The toolset is `SpallMCP.SpallToolset` (its tools are called as `SpallMCP.SpallToolset.<Tool>`). In a project with the
DABToolBreach fork, `DABToolBreachEditor.DABBreachToolset` adds `ListWalls`, `SetWallDestructible` and `BakeLevel`.

- The starter library: `ListTemplates`.
- Materials: `ListMaterials`, `CreateMaterial`, `GetResponse`, `SetResponse`, `ClearResponse`, `GetCutOutline`.
- Presets: `ListPresets`, `CreatePreset`, `GetLayers`, `SetLayers`.
- Cutters: `ListCutters`, `CreateCutter`.
- Stimuli: `ListStimuli`, `AddStimulus` and `RemoveStimulus` (both write the project's DefaultGame.ini).
- Panels: `ListPanels`, `PlacePanel`, `Shoot`, `Blast`, `ResetPanel`, `GetPanelInfo`.
- Checks: `CheckPanels`, `CheckAssets`, `FixRenderMaterial`.

Everything else (a material's other properties, duplicating, renaming, saving and deleting assets, deleting actors)
goes through the engine's own toolsets.
