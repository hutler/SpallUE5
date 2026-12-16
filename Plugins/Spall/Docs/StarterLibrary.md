# Spall starter library

Made from the plugin's own assets by the editor command `Spall.Library.WriteDoc` (`Tools/make_content.py` runs it);
do not edit it by hand. The plugin's content under `/Spall` is this library, and a plugin update replaces it: copy an
asset into your project (right-click > Duplicate as new, or create a Spall Material, Panel Preset or Cutter and pick it
as the template) and change the copy. Copies keep the description; rewrite it for your own.

## Materials

What each stimulus does to the material, its sounds, debris and edge pieces.

### Drywall

`/Spall/Materials/PM_Spall_Drywall`

Plasterboard over studs, Siege's soft wall. Bullets tear small ragged holes, a Full shot or a hard breach also breaks the studs under it, blasts tear big ragged holes; paper-and-gypsum edges, white dust. Copy it for any soft sheet (plaster, fibreboard, thin panelling): change the hole sizes for thicker boards, then the look and the sounds.

| Stimulus | Response | Shape | Size (cm) | Aspect | Goes through | Breaks members | Jaggedness |
|---|---|---|---|---|---|---|---|
| Low | Cut | Ellipse | 1-2 | 1 | yes | no | 0.2 |
| Medium | Cut | Ellipse | 3-5 | 1 | yes | no | 0.3 |
| High | Cut | Ellipse | 5-8 | 1 | yes | no | 0.35 |
| Full | Cut | Ellipse | 6-10 | 1 | yes | yes | 0.4 |
| Melee | Cut | Ellipse | 12 | 1 | yes | no | 0.45 |
| ExplosionSmall | Cut | Radial | 20-60 | 1 | yes | no | 0.5 |
| ExplosionLarge | Cut | Radial | 40-120 | 1 | yes | no | 0.5 |
| HardBreach | Cut | Ellipse | 40 | 1 | yes | yes | 0.3 |

Sounds: 2 hit, 2 break. Debris: 40 chunks a square metre, meshes Flake0, Flake1, Flake2, dust. Edge pieces: every 3.5 cm. A bullet keeps 85% of its damage through it.

### Glass

`/Spall/Materials/PM_Spall_Glass`

A pane. Small arms hole it; a Full shot, melee or any explosive shatters the whole piece under the hit, which falls out; bullets keep 95% of their damage. No dust, shard edges. Copy it for windows and screens; for laminated glass give the Shatter rows Cut instead.

| Stimulus | Response | Shape | Size (cm) | Aspect | Goes through | Breaks members | Jaggedness |
|---|---|---|---|---|---|---|---|
| Low | Cut | Ellipse | 0.6-1.2 | 1 | yes | no | 0.15 |
| Medium | Cut | Ellipse | 1-2 | 1 | yes | no | 0.15 |
| High | Cut | Ellipse | 2-3 | 1 | yes | no | 0.2 |
| Full | Shatter | - | - | - | yes | no | - |
| Melee | Shatter | - | - | - | yes | no | - |
| ExplosionSmall | Shatter | - | - | - | yes | no | - |
| ExplosionLarge | Shatter | - | - | - | yes | no | - |
| HardBreach | Shatter | - | - | - | yes | no | - |

Sounds: 2 hit, 2 break. Debris: 60 chunks a square metre, meshes Shard0, Shard1, Shard2, no dust. Edge pieces: every 3 cm. A bullet keeps 95% of its damage through it.

### Metal

`/Spall/Materials/PM_Spall_Metal`

Steel plate: nothing breaks it and no bullet goes through, it only sounds; the semi-breachable floor's joists. Copy it for any surface that must stay whole but still answer a hit; give it Cut rows for thin sheet metal.

| Stimulus | Response | Shape | Size (cm) | Aspect | Goes through | Breaks members | Jaggedness |
|---|---|---|---|---|---|---|---|
| Low | None | - | - | - | no | no | - |
| Medium | None | - | - | - | no | no | - |
| High | None | - | - | - | no | no | - |
| Full | None | - | - | - | no | no | - |
| Melee | None | - | - | - | no | no | - |
| ExplosionSmall | None | - | - | - | no | no | - |
| ExplosionLarge | None | - | - | - | no | no | - |
| HardBreach | None | - | - | - | no | no | - |

Sounds: 2 hit, 0 break. Debris: 10 chunks a square metre, meshes Scrap0, Scrap1, no dust. Edge pieces: none. A bullet keeps 0% of its damage through it.

### Plank

`/Spall/Materials/PM_Spall_Plank`

Solid timber boards. Bullets split long holes along the grain (Splinter, aspect 3-5), blasts tear along the boards, studs and joists made of it break at Full and in explosions; a bullet keeps 55% of its damage. Copy it for board walls, crates and doors: larger sizes for thin wood, smaller for hardwood.

| Stimulus | Response | Shape | Size (cm) | Aspect | Goes through | Breaks members | Jaggedness |
|---|---|---|---|---|---|---|---|
| Low | Cut | Splinter | 3-6 | 3 | yes | no | 0 |
| Medium | Cut | Splinter | 5-10 | 4 | yes | no | 0 |
| High | Cut | Splinter | 10-20 | 5 | yes | no | 0 |
| Full | Cut | Splinter | 12-24 | 5 | yes | yes | 0 |
| Melee | Cut | Rect | 10 | 2 | yes | no | 0 |
| ExplosionSmall | Cut | Radial | 20-60 | 2 | yes | no | 0.55 |
| ExplosionLarge | Cut | Radial | 40-120 | 2 | yes | no | 0.55 |
| HardBreach | Cut | Ellipse | 40 | 1 | yes | yes | 0.4 |

Sounds: 2 hit, 2 break. Debris: 25 chunks a square metre, meshes Splinter0, Splinter1, Splinter2, dust. Edge pieces: every 3 cm. A bullet keeps 55% of its damage through it.

### Plywood

`/Spall/Materials/PM_Spall_Plywood`

Layered wood sheet (decking, hoarding). Small arms make round torn holes, heavier hits splinter; the floor presets' decking. Copy it for OSB, MDF or chipboard: change the look, the sounds and the chunk meshes.

| Stimulus | Response | Shape | Size (cm) | Aspect | Goes through | Breaks members | Jaggedness |
|---|---|---|---|---|---|---|---|
| Low | Cut | Ellipse | 1-2 | 1 | yes | no | 0.3 |
| Medium | Cut | Ellipse | 2-4 | 1 | yes | no | 0.35 |
| High | Cut | Splinter | 6-12 | 3 | yes | no | 0 |
| Full | Cut | Splinter | 8-14 | 3 | yes | yes | 0 |
| Melee | Cut | Rect | 10 | 2 | yes | no | 0 |
| ExplosionSmall | Cut | Radial | 20-60 | 1.5 | yes | no | 0.45 |
| ExplosionLarge | Cut | Radial | 40-120 | 1.5 | yes | no | 0.45 |
| HardBreach | Cut | Ellipse | 40 | 1 | yes | yes | 0.35 |

Sounds: 2 hit, 2 break. Debris: 30 chunks a square metre, meshes Splinter2, Flake2, Splinter0, dust. Edge pieces: every 3.5 cm. A bullet keeps 70% of its damage through it.

## Panel presets

Layer stacks, front to back.

### DABWall20

`/Spall/Presets/DA_Spall_DABWall20`

The same stud wall at 20 cm, DABTool's default wall thickness, so baked DABTool walls break like this. Copy it when your DABTool walls use another thickness.

| Layer | Kind | Material | Thickness (cm) | Members |
|---|---|---|---|---|
| 1 | Sheet | Drywall | 1.25 | - |
| 2 | Support | Plank | 17.5 | 4 cm wide, every 40 cm from 20 cm |
| 3 | Sheet | Drywall | 1.25 | - |

20 cm thick in all.

### Floor

`/Spall/Presets/DA_Spall_Floor`

A breachable floor, laid flat front face up: 2 cm plywood decking, 20 cm wooden joists every 40 cm, a plasterboard ceiling. A charge breaks the joists and players fall through. Copy it for other floors and ceilings.

| Layer | Kind | Material | Thickness (cm) | Members |
|---|---|---|---|---|
| 1 | Sheet | Plywood | 2 | - |
| 2 | Support | Plank | 20 | 5 cm wide, every 40 cm from 20 cm |
| 3 | Sheet | Drywall | 1.25 | - |

23.25 cm thick in all.

### Glass

`/Spall/Presets/DA_Spall_Glass`

One 1 cm pane: windows and glass doors. Copy it for thicker or laminated glass (with a copied glass material).

| Layer | Kind | Material | Thickness (cm) | Members |
|---|---|---|---|---|
| 1 | Sheet | Glass | 1 | - |

1 cm thick in all.

### Metal

`/Spall/Presets/DA_Spall_Metal`

One 1 cm steel plate that nothing breaks: shutters, cover that must hold. Copy it for armoured panels.

| Layer | Kind | Material | Thickness (cm) | Members |
|---|---|---|---|---|
| 1 | Sheet | Metal | 1 | - |

1 cm thick in all.

### Plank

`/Spall/Presets/DA_Spall_Plank`

One 2.5 cm layer of timber boards, no studs: fences, crates, board-up. Copy it to change the thickness or the wood.

| Layer | Kind | Material | Thickness (cm) | Members |
|---|---|---|---|---|
| 1 | Sheet | Plank | 2.5 | - |

2.5 cm thick in all.

### Plywood

`/Spall/Presets/DA_Spall_Plywood`

One 2 cm plywood sheet, no studs: hoarding, cabinets, temporary walls. Copy it to change the thickness or the sheet material.

| Layer | Kind | Material | Thickness (cm) | Members |
|---|---|---|---|---|
| 1 | Sheet | Plywood | 2 | - |

2 cm thick in all.

### SemiFloor

`/Spall/Presets/DA_Spall_SemiFloor`

The same floor over metal joists, which never break: shoot through it, never fall through (semi-breachable). Copy it for floors that may be holed but not opened.

| Layer | Kind | Material | Thickness (cm) | Members |
|---|---|---|---|---|
| 1 | Sheet | Plywood | 2 | - |
| 2 | Support | Metal | 20 | 5 cm wide, every 40 cm from 20 cm |
| 3 | Sheet | Drywall | 1.25 | - |

23.25 cm thick in all.

### StudWall

`/Spall/Presets/DA_Spall_StudWall`

11.5 cm interior wall: plasterboard, 9 cm wooden studs every 40 cm, plasterboard (Siege's soft wall). The default for a new panel. Copy it for other partitions: change the stud depth and spacing or the sheets' materials.

| Layer | Kind | Material | Thickness (cm) | Members |
|---|---|---|---|---|
| 1 | Sheet | Drywall | 1.25 | - |
| 2 | Support | Plank | 9 | 4 cm wide, every 40 cm from 20 cm |
| 3 | Sheet | Drywall | 1.25 | - |

11.5 cm thick in all.

## Cutters

Hole outlines for a response whose shape is Custom: X along the shot (1000 = the response's size), Y across it
(1000 = size / aspect).

### Ellipse

`/Spall/Cutters/SC_Spall_Ellipse`

The built-in Ellipse as a cutter: 32 points on a circle, torn by the row's jaggedness like the built-in one. Copy it and move points to make round shapes of your own (a notch, a bulge).

32 points, torn by the row's jaggedness; X -1000..1000, Y -1000..1000 (per mille of the hole's size).

### Rect

`/Spall/Cutters/SC_Spall_Rect`

The built-in Rect as a cutter: the square that cuts exactly what Rect cuts (the row's size along the shot, size / aspect across). Copy it to make angular shapes: slots, crosses, steps.

4 points, not torn; X -1000..1000, Y -1000..1000 (per mille of the hole's size).

### Splinter

`/Spall/Cutters/SC_Spall_Splinter`

The built-in Splinter's look as a fixed outline: 10 points at uneven distances. Use it with an aspect of 3 or more for long sliver holes; unlike the built-in it does not vary from hit to hit (the row's jaggedness does not tear it).

10 points, not torn; X -980..1000, Y -808..856 (per mille of the hole's size).

