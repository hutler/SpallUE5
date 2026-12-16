# Creates (or rebuilds) the content of both plugins in this host. Run through Tools/make_content.ps1, never by hand in a
# live editor session that has the assets open.
#   /DABToolBreach/M_DAB_Default, M_DAB_Glass - the fork's own materials, made exactly as DABTool's make_content.py
#                                               makes them (the fork does not copy DABTool's .uasset files).
#   /Spall/Materials/PM_Spall_*                 - the material library: what each stimulus does (SPEC-spall-panel table;
#                                               LIBRARY below is the data, Spall.Material.LibraryBehavesAsSpecified
#                                               restates it in C++ and compares every field).
#   /Spall/Materials/M_Spall_*                  - flat render materials for faces and rims, each pointing at its PM.
#   /Spall/Presets/DA_Spall_*                   - panel presets (layer stacks), one of them DABTool's 20 cm wall.
#   /Spall/Cutters/SC_Spall_*                   - the built-in hole shapes as cutters to copy (B10: Ellipse, Rect, Splinter).
#   All of /Spall is the starter library (B10): made through the same factories as the Content Browser's create menu
#   (B1), each asset with a Description (NOTES below), and Plugins/Spall/Docs/StarterLibrary.md written from them at the
#   end (editor command Spall.Library.WriteDoc).
#   /Spall/Meshes/SM_Spall_Chunk_*              - debris chunk meshes (B8), written by the editor command
#                                               Spall.Debris.MakeChunkMeshes from fixed seeds (flakes, splinters,
#                                               shards, scraps); CHUNKS below says which material throws which.
#   /Spall/Textures/T_Spall_*                   - imported from RawAssets/Textures (made once by the owner's Studio from
#                                               docs/art/studio_images.json, fixed seeds; nothing here draws them).
#   /Game/Maps/L_PoC, L_Showcase                - the proof-of-concept level and the test range (rebuilt every run).
import glob
import math
import os

import unreal

FORK_ROOT = "/DABToolBreach"
SPALL_MATERIALS = "/Spall/Materials"
SPALL_PRESETS = "/Spall/Presets"
SPALL_CUTTERS = "/Spall/Cutters"
SPALL_TEXTURES = "/Spall/Textures"
RAW_TEXTURES = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "RawAssets", "Textures")


def _save(asset, path):
    if not unreal.EditorLoadingAndSavingUtils.save_packages([asset.get_outermost()], False):
        raise RuntimeError(f"could not save {path}")
    print(f"SPALL_CONTENT saved {path}")


def _material(root, name):
    path = f"{root}/{name}.{name}"
    material = unreal.load_asset(path)
    if material is None:
        tools = unreal.AssetToolsHelpers.get_asset_tools()
        material = tools.create_asset(name, root, unreal.Material, unreal.MaterialFactoryNew())
    if material is None:
        raise RuntimeError(f"could not create {path}")
    unreal.MaterialEditingLibrary.delete_all_material_expressions(material)
    return material, path


def _connect(material, expression_class, prop, x, y, **props):
    mel = unreal.MaterialEditingLibrary
    expression = mel.create_material_expression(material, expression_class, x, y)
    for key, value in props.items():
        expression.set_editor_property(key, value)
    if not mel.connect_material_property(expression, "", prop):
        raise RuntimeError(f"could not connect {prop}")
    return expression


def make_fork_default():
    material, path = _material(FORK_ROOT, "M_DAB_Default")
    _connect(material, unreal.MaterialExpressionConstant3Vector, unreal.MaterialProperty.MP_BASE_COLOR, -400, 0,
             constant=unreal.LinearColor(0.32, 0.32, 0.32, 1.0))
    _connect(material, unreal.MaterialExpressionConstant, unreal.MaterialProperty.MP_ROUGHNESS, -400, 200, r=0.85)
    unreal.MaterialEditingLibrary.recompile_material(material)
    _save(material, path)


def make_fork_glass():
    material, path = _material(FORK_ROOT, "M_DAB_Glass")
    material.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    _connect(material, unreal.MaterialExpressionConstant3Vector, unreal.MaterialProperty.MP_BASE_COLOR, -400, 0,
             constant=unreal.LinearColor(0.55, 0.72, 0.80, 1.0))
    _connect(material, unreal.MaterialExpressionConstant, unreal.MaterialProperty.MP_OPACITY, -400, 200, r=0.25)
    _connect(material, unreal.MaterialExpressionConstant, unreal.MaterialProperty.MP_ROUGHNESS, -400, 300, r=0.05)
    unreal.MaterialEditingLibrary.recompile_material(material)
    _save(material, path)


# ---- Spall ----------------------------------------------------------------------------------------------------------

K = unreal.SpallResponseKind
SH = unreal.SpallCutterShape


def _row(kind, shape=None, lo=1.0, hi=None, aspect=1.0, supports=False, merge=1.5, penetrates=True, jag=0.0):
    return {"kind": kind, "shape": shape or SH.ELLIPSE, "min_size_cm": lo, "max_size_cm": hi if hi is not None else lo,
            "aspect": aspect, "penetrates": penetrates, "breaks_supports": supports, "merge_radius_cm": merge,
            "jaggedness": jag}


def cut(shape, lo, hi=None, aspect=1.0, supports=False, merge=1.5, jag=0.0):
    return _row(K.CUT, shape, lo, hi, aspect, supports, merge, jag=jag)


def blast(lo, hi, aspect=1.0, jag=0.5):
    """A Radial cut shaped by the material: aspect stretches it along the panel's width (wood along its boards)."""
    return cut(SH.RADIAL, lo, hi, aspect, jag=jag)


NONE = _row(K.NONE, penetrates=False, merge=0.0)
SHATTER = _row(K.SHATTER, merge=0.0)
E, SPL, RECT = SH.ELLIPSE, SH.SPLINTER, SH.RECT

# Rows in ESpallStimulus order: Low, Medium, High, Full, Melee, ExplosionSmall, ExplosionLarge, HardBreach.
# Owner's first playtest (2026-10-23): "glass disappear immediately, planks react only for melee". Small arms now hole
# planks, plywood and glass; glass shatters whole only from Full, melee and explosives.
# Owner (2026-10-23): "make holes more natural, not just round; explosions ignore the material and cut a perfect circle".
# Holes are torn (jag: 0 a clean polygon .. 0.6 very ragged) and blasts take the material's shape: wood stretches along
# its boards, drywall tears raggedly, glass holes stay nearly round.
LIBRARY = {
    "Drywall": [cut(E, 1, 2, merge=0.0, jag=0.2), cut(E, 3, 5, jag=0.3), cut(E, 5, 8, jag=0.35),
                cut(E, 6, 10, supports=True, jag=0.4), cut(E, 12, jag=0.45),
                blast(20, 60, jag=0.5), blast(40, 120, jag=0.5), cut(E, 40, supports=True, jag=0.3)],
    "Plank": [cut(SPL, 3, 6, 3), cut(SPL, 5, 10, 4), cut(SPL, 10, 20, 5), cut(SPL, 12, 24, 5, supports=True), cut(RECT, 10, aspect=2),
              blast(20, 60, 2.0, 0.55), blast(40, 120, 2.0, 0.55), cut(E, 40, supports=True, jag=0.4)],
    "Plywood": [cut(E, 1, 2, jag=0.3), cut(E, 2, 4, jag=0.35), cut(SPL, 6, 12, 3), cut(SPL, 8, 14, 3, supports=True),
                cut(RECT, 10, aspect=2), blast(20, 60, 1.5, 0.45), blast(40, 120, 1.5, 0.45), cut(E, 40, supports=True, jag=0.35)],
    "Glass": [cut(E, 0.6, 1.2, jag=0.15), cut(E, 1, 2, jag=0.15), cut(E, 2, 3, jag=0.2)] + [SHATTER] * 5,
    "Metal": [NONE] * 8,
}

# The starter library's notes (B10, USpallMaterial/USpallPanelPreset/USpallCutter.Description): what each asset is for and
# what to change in a copy. They show in the create menu's template list and in Plugins/Spall/Docs/StarterLibrary.md.
NOTES = {
    "PM_Spall_Drywall": "Plasterboard over studs, Siege's soft wall. Bullets tear small ragged holes, a Full shot or a hard "
                        "breach also breaks the studs under it, blasts tear big ragged holes; paper-and-gypsum edges, white dust. "
                        "Copy it for any soft sheet (plaster, fibreboard, thin panelling): change the hole sizes for thicker "
                        "boards, then the look and the sounds.",
    "PM_Spall_Plank": "Solid timber boards. Bullets split long holes along the grain (Splinter, aspect 3-5), blasts tear "
                      "along the boards, studs and joists made of it break at Full and in explosions; a bullet keeps 55% of "
                      "its damage. Copy it for board walls, crates and doors: larger sizes for thin wood, smaller for "
                      "hardwood.",
    "PM_Spall_Plywood": "Layered wood sheet (decking, hoarding). Small arms make round torn holes, heavier hits splinter; "
                        "the floor presets' decking. Copy it for OSB, MDF or chipboard: change the look, the sounds and "
                        "the chunk meshes.",
    "PM_Spall_Glass": "A pane. Small arms hole it; a Full shot, melee or any explosive shatters the whole piece under the "
                      "hit, which falls out; bullets keep 95% of their damage. No dust, shard edges. Copy it for windows "
                      "and screens; for laminated glass give the Shatter rows Cut instead.",
    "PM_Spall_Metal": "Steel plate: nothing breaks it and no bullet goes through, it only sounds; the semi-breachable "
                      "floor's joists. Copy it for any surface that must stay whole but still answer a hit; give it Cut "
                      "rows for thin sheet metal.",
    "DA_Spall_StudWall": "11.5 cm interior wall: plasterboard, 9 cm wooden studs every 40 cm, plasterboard (Siege's soft "
                         "wall). The default for a new panel. Copy it for other partitions: change the stud depth and "
                         "spacing or the sheets' materials.",
    "DA_Spall_DABWall20": "The same stud wall at 20 cm, DABTool's default wall thickness, so baked DABTool walls break like "
                          "this. Copy it when your DABTool walls use another thickness.",
    "DA_Spall_Plank": "One 2.5 cm layer of timber boards, no studs: fences, crates, board-up. Copy it to change the "
                      "thickness or the wood.",
    "DA_Spall_Plywood": "One 2 cm plywood sheet, no studs: hoarding, cabinets, temporary walls. Copy it to change the "
                        "thickness or the sheet material.",
    "DA_Spall_Glass": "One 1 cm pane: windows and glass doors. Copy it for thicker or laminated glass (with a copied "
                      "glass material).",
    "DA_Spall_Metal": "One 1 cm steel plate that nothing breaks: shutters, cover that must hold. Copy it for armoured "
                      "panels.",
    "DA_Spall_Floor": "A breachable floor, laid flat front face up: 2 cm plywood decking, 20 cm wooden joists every 40 cm, "
                      "a plasterboard ceiling. A charge breaks the joists and players fall through. Copy it for other "
                      "floors and ceilings.",
    "DA_Spall_SemiFloor": "The same floor over metal joists, which never break: shoot through it, never fall through "
                          "(semi-breachable). Copy it for floors that may be holed but not opened.",
    "SC_Spall_Ellipse": "The built-in Ellipse as a cutter: 32 points on a circle, torn by the row's jaggedness like the "
                        "built-in one. Copy it and move points to make round shapes of your own (a notch, a bulge).",
    "SC_Spall_Rect": "The built-in Rect as a cutter: the square that cuts exactly what Rect cuts (the row's size along the "
                     "shot, size / aspect across). Copy it to make angular shapes: slots, crosses, steps.",
    "SC_Spall_Splinter": "The built-in Splinter's look as a fixed outline: 10 points at uneven distances. Use it with an "
                         "aspect of 3 or more for long sliver holes; unlike the built-in it does not vary from hit to hit "
                         "(the row's jaggedness does not tear it).",
}

# Cutter templates (B10): the built-in hole shapes as outlines in per mille of the hole (X along the shot, Y across).
CUTTERS = {
    "Rect": ([(1000, -1000), (1000, 1000), (-1000, 1000), (-1000, -1000)], False),
    "Ellipse": ([(round(1000 * math.cos(2 * math.pi * k / 32)), round(1000 * math.sin(2 * math.pi * k / 32))) for k in range(32)], True),
    "Splinter": ([(round(1000 * r * math.cos(2 * math.pi * k / 10)), round(1000 * r * math.sin(2 * math.pi * k / 10)))
                  for k, r in enumerate([1.0, 0.62, 0.9, 0.55, 0.8, 0.98, 0.58, 0.85, 0.6, 0.92])], False),
}

# Edge pieces along the edges a cut makes (Siege's torn paper, splinters, shards): the engine's 1 m cube, scaled so X
# points into the hole, Y runs along the edge and Z out of the face; one about every `spacing` cm; drawn with `look`.
EDGE_MESH = "/Engine/BasicShapes/Cube.Cube"
# Wallbangs (USpallMaterial.PenetrationKeep): the share of a bullet's damage left after one intact layer or member.
KEEP = {"Drywall": 0.85, "Plank": 0.55, "Plywood": 0.7, "Glass": 0.95, "Metal": 0.0}

EDGES = {
    "Drywall": {"look": "Drywall_Rim", "spacing": 3.5, "scale": (0.03, 0.02, 0.002), "range": (0.4, 1.3), "tilt": (5.0, 40.0)},
    "Plank": {"look": "Plank_Rim", "spacing": 3.0, "scale": (0.06, 0.006, 0.006), "range": (0.5, 1.5), "tilt": (10.0, 45.0)},
    "Plywood": {"look": "Plywood_Rim", "spacing": 3.5, "scale": (0.045, 0.008, 0.004), "range": (0.5, 1.4), "tilt": (10.0, 40.0)},
    "Glass": {"look": "Glass", "spacing": 3.0, "scale": (0.02, 0.015, 0.002), "range": (0.5, 1.3), "tilt": (0.0, 12.0)},
}

# Procedural audio generated by make_sounds.py.
SPALL_SOUNDS = "/Spall/Sounds"
FEEDBACK = {
    "Drywall": {"hit": ["Drywall_Hit_1", "Drywall_Hit_2"], "break": ["Drywall_Blast", "Debris_Fall"],
                "debris": (0.80, 0.79, 0.76), "dust": (0.85, 0.82, 0.75, 0.35), "density": 40.0},
    "Plank": {"hit": ["Wood_Hit_1", "Wood_Hit_2"], "break": ["Wood_Stud_Break", "Debris_Fall"],
              "debris": (0.55, 0.38, 0.22), "dust": (0.60, 0.50, 0.38, 0.20), "density": 25.0},
    "Plywood": {"hit": ["Wood_Hit_1", "Wood_Hit_2"], "break": ["Wood_Stud_Break", "Debris_Fall"],
                "debris": (0.70, 0.56, 0.36), "dust": (0.70, 0.60, 0.45, 0.20), "density": 30.0},
    "Glass": {"hit": ["Glass_Hole_1", "Glass_Hole_2"], "break": ["Glass_Shatter_1", "Glass_Shatter_2"],
              "debris": (0.75, 0.85, 0.90), "dust": (1.0, 1.0, 1.0, 0.0), "density": 60.0},
    "Metal": {"hit": ["Metal_Hit_1", "Metal_Hit_2"], "break": [],
              "debris": (0.40, 0.42, 0.45), "dust": (1.0, 1.0, 1.0, 0.0), "density": 10.0},
}

# Chunk meshes per material (B8): the debris effect draws a burst's chunks with these in turn (at most four).
SPALL_MESHES = "/Spall/Meshes"
CHUNKS = {
    "Drywall": ["Flake0", "Flake1", "Flake2"],
    "Plank": ["Splinter0", "Splinter1", "Splinter2"],
    "Plywood": ["Splinter2", "Flake2", "Splinter0"],   # layered sheet: slabs and splinters
    "Glass": ["Shard0", "Shard1", "Shard2"],
    "Metal": ["Scrap0", "Scrap1"],
}


def _sounds(names):
    out = []
    for name in names:
        sound = unreal.load_asset(f"{SPALL_SOUNDS}/{name}.{name}")
        if sound is None:
            raise RuntimeError(f"missing sound {SPALL_SOUNDS}/{name} (import RawAssets/Sounds once)")
        out.append(sound)
    return out


# Faces and rims: (base colour, roughness, metallic, opacity or None). Rims show the material's core.
LOOKS = {
    "Drywall": ((0.80, 0.79, 0.76), 0.9, 0.0, None), "Drywall_Rim": ((0.93, 0.89, 0.76), 1.0, 0.0, None),
    "Plank": ((0.42, 0.27, 0.15), 0.8, 0.0, None), "Plank_Rim": ((0.72, 0.56, 0.36), 0.9, 0.0, None),
    "Plywood": ((0.62, 0.47, 0.29), 0.8, 0.0, None), "Plywood_Rim": ((0.82, 0.70, 0.47), 0.9, 0.0, None),
    "Glass": ((0.55, 0.72, 0.80), 0.05, 0.0, 0.3),
    "Metal": ((0.40, 0.42, 0.45), 0.4, 1.0, None),
    "Stud": ((0.58, 0.42, 0.26), 0.85, 0.0, None),
}
LOOK_PHYS = {"Drywall_Rim": "Drywall", "Plank_Rim": "Plank", "Plywood_Rim": "Plywood", "Stud": "Plank"}
# The Studio texture each look samples (glass stays a flat tint). The flat colours above remain the debris colours.
LOOK_TEXTURES = {"Drywall": "T_Spall_Drywall_D", "Drywall_Rim": "T_Spall_Drywall_Core_D", "Plank": "T_Spall_Plank_D",
                 "Plank_Rim": "T_Spall_Plank_Core_D", "Plywood": "T_Spall_Plywood_D", "Plywood_Rim": "T_Spall_Plywood_Core_D",
                 "Metal": "T_Spall_Metal_D", "Stud": "T_Spall_Stud_D"}
# Texture repeat per material, cm: one copy of a 1024 px photo per this much panel (the photos do not tile seamlessly).
UV_SCALE = {"Drywall": 200.0, "Plank": 150.0, "Plywood": 200.0, "Glass": 100.0, "Metal": 200.0}


def import_sounds():
    directory = os.path.join(os.path.dirname(RAW_TEXTURES), "Sounds")
    names = {name for row in FEEDBACK.values() for kind in ("hit", "break") for name in row[kind]}
    tasks = []
    for name in sorted(names):
        task = unreal.AssetImportTask()
        task.filename = os.path.join(directory, name + ".wav")
        task.destination_path = SPALL_SOUNDS
        task.automated = True
        task.replace_existing = True
        task.save = True
        tasks.append(task)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)
    if not all(task.imported_object_paths for task in tasks):
        raise RuntimeError("Could not import all procedural sounds")


def import_textures():
    """Imports every RawAssets/Textures/*.png into /Spall/Textures (replacing what is there)."""
    files = sorted(glob.glob(os.path.join(RAW_TEXTURES, "T_Spall_*.png")))
    if not files:
        raise RuntimeError(f"no textures in {RAW_TEXTURES} (run Studio on docs/art/studio_images.json)")
    tasks = []
    for f in files:
        task = unreal.AssetImportTask()
        task.set_editor_property("filename", f)
        task.set_editor_property("destination_path", SPALL_TEXTURES)
        task.set_editor_property("automated", True)
        task.set_editor_property("replace_existing", True)
        task.set_editor_property("save", True)
        tasks.append(task)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)
    for f in files:
        name = os.path.splitext(os.path.basename(f))[0]
        texture = unreal.load_asset(f"{SPALL_TEXTURES}/{name}.{name}")
        if texture is None:
            raise RuntimeError(f"texture {name} did not import")
        # The photos do not tile: mirrored repeats meet edge to edge instead of showing a seam at every UVScaleCm.
        texture.set_editor_property("address_x", unreal.TextureAddress.TA_MIRROR)
        texture.set_editor_property("address_y", unreal.TextureAddress.TA_MIRROR)
        _save(texture, f"{SPALL_TEXTURES}/{name}")


def _asset(root, name, cls, factory):
    path = f"{root}/{name}.{name}"
    asset = unreal.load_asset(path)
    if asset is None:
        asset = unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, root, cls, factory)
    if asset is None:
        raise RuntimeError(f"could not create {path}")
    return asset, path


def make_spall_physical(name, rows):
    factory = unreal.SpallMaterialFactory()  # the create menu's factory (B1); no template: the library starts from nothing
    factory.set_editor_property("template", None)
    material, path = _asset(SPALL_MATERIALS, f"PM_Spall_{name}", unreal.SpallMaterial, factory)
    material.set_editor_property("description", NOTES[f"PM_Spall_{name}"])
    responses = []
    for row in rows:
        response = unreal.SpallResponse()
        for key, value in row.items():
            response.set_editor_property(key, value)
        responses.append(response)
    material.set_editor_property("responses", responses)
    material.set_editor_property("sound_tag", name)
    feedback = FEEDBACK[name]
    material.set_editor_property("hit_sounds", _sounds(feedback["hit"]))
    material.set_editor_property("break_sounds", _sounds(feedback["break"]))
    material.set_editor_property("debris_color", unreal.LinearColor(*feedback["debris"], 1.0))
    material.set_editor_property("dust_color", unreal.LinearColor(*feedback["dust"]))
    material.set_editor_property("chunks_per_square_metre", feedback["density"])
    material.set_editor_property("chunk_meshes", [unreal.load_asset(f"{SPALL_MESHES}/SM_Spall_Chunk_{c}.SM_Spall_Chunk_{c}")
                                                  for c in CHUNKS[name]])
    material.set_editor_property("uv_scale_cm", UV_SCALE[name])
    material.set_editor_property("penetration_keep", KEEP[name])
    _save(material, path)
    return material


def make_spall_look(name, physical):
    color, roughness, metallic, opacity = LOOKS[name]
    material, path = _material(SPALL_MATERIALS, f"M_Spall_{name}")
    if opacity is not None:
        material.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
        _connect(material, unreal.MaterialExpressionConstant, unreal.MaterialProperty.MP_OPACITY, -400, 300, r=opacity)
    else:
        material.set_editor_property("blend_mode", unreal.BlendMode.BLEND_OPAQUE)
    texture = LOOK_TEXTURES.get(name)
    if texture:
        _connect(material, unreal.MaterialExpressionTextureSample, unreal.MaterialProperty.MP_BASE_COLOR, -400, 0,
                 texture=unreal.load_asset(f"{SPALL_TEXTURES}/{texture}.{texture}"))
    else:
        _connect(material, unreal.MaterialExpressionConstant3Vector, unreal.MaterialProperty.MP_BASE_COLOR, -400, 0,
                 constant=unreal.LinearColor(color[0], color[1], color[2], 1.0))
    _connect(material, unreal.MaterialExpressionConstant, unreal.MaterialProperty.MP_ROUGHNESS, -400, 150, r=roughness)
    _connect(material, unreal.MaterialExpressionConstant, unreal.MaterialProperty.MP_METALLIC, -400, 220, r=metallic)
    material.set_editor_property("phys_material", physical)
    # Edge pieces and studs draw through instanced meshes; without this flag the engine swaps in its checker material.
    material.set_editor_property("used_with_instanced_static_meshes", True)
    unreal.MaterialEditingLibrary.recompile_material(material)
    _save(material, path)
    return material


def _layer(kind, physical, thickness, render, spacing=40.0, width=4.0, first=20.0):
    layer = unreal.SpallLayerDef()
    layer.set_editor_property("kind", kind)
    layer.set_editor_property("material", physical)
    layer.set_editor_property("thickness_cm", thickness)
    layer.set_editor_property("render_material", render)
    layout = unreal.SpallSupportLayoutDef()
    layout.set_editor_property("spacing_cm", spacing)
    layout.set_editor_property("width_cm", width)
    layout.set_editor_property("first_center_cm", first)
    layout.set_editor_property("along_v", True)
    layer.set_editor_property("layout", layout)
    return layer


def make_spall_preset(name, layers):
    factory = unreal.SpallPanelPresetFactory()
    factory.set_editor_property("template", None)
    preset, path = _asset(SPALL_PRESETS, f"DA_Spall_{name}", unreal.SpallPanelPreset, factory)
    preset.set_editor_property("layers", layers)
    preset.set_editor_property("description", NOTES[f"DA_Spall_{name}"])
    _save(preset, path)


def make_spall_cutter(name, points, jagged):
    factory = unreal.SpallCutterFactory()
    factory.set_editor_property("template", None)
    cutter, path = _asset(SPALL_CUTTERS, f"SC_Spall_{name}", unreal.SpallCutter, factory)
    cutter.set_editor_property("points", [unreal.IntPoint(x, y) for x, y in points])
    cutter.set_editor_property("jagged", jagged)
    cutter.set_editor_property("description", NOTES[f"SC_Spall_{name}"])
    _save(cutter, path)


def write_library_page():
    """Plugins/Spall/Docs/StarterLibrary.md from the assets just written (B10)."""
    page = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "Plugins", "Spall", "Docs", "StarterLibrary.md")
    before = os.path.getmtime(page) if os.path.exists(page) else 0.0
    unreal.SystemLibrary.execute_console_command(None, "Spall.Library.WriteDoc")
    if not os.path.exists(page) or os.path.getmtime(page) < before:
        raise RuntimeError(f"Spall.Library.WriteDoc did not write {page}")
    unreal.log(f"SPALL_CONTENT wrote {page}")


def make_spall():
    import_sounds()
    import_textures()
    for name, (points, jagged) in CUTTERS.items():
        make_spall_cutter(name, points, jagged)
    unreal.SystemLibrary.execute_console_command(None, "Spall.Debris.MakeChunkMeshes")
    for chunk in sorted({c for names in CHUNKS.values() for c in names}):
        if unreal.load_asset(f"{SPALL_MESHES}/SM_Spall_Chunk_{chunk}.SM_Spall_Chunk_{chunk}") is None:
            raise RuntimeError(f"Spall.Debris.MakeChunkMeshes wrote no SM_Spall_Chunk_{chunk}")
    physical = {name: make_spall_physical(name, rows) for name, rows in LIBRARY.items()}
    looks = {name: make_spall_look(name, physical[LOOK_PHYS.get(name, name)]) for name in LOOKS}
    edge_mesh = unreal.load_asset(EDGE_MESH)
    for name in LIBRARY:
        if name in ("Drywall", "Plank", "Plywood"):
            physical[name].set_editor_property("rim_material", looks[f"{name}_Rim"])
        edges = EDGES.get(name)
        physical[name].set_editor_property("edge_mesh", edge_mesh if edges else None)
        if edges:
            physical[name].set_editor_property("edge_material", looks[edges["look"]])
            physical[name].set_editor_property("edge_spacing_cm", edges["spacing"])
            physical[name].set_editor_property("edge_scale", unreal.Vector(*edges["scale"]))
            physical[name].set_editor_property("edge_scale_range", unreal.Vector2D(*edges["range"]))
            physical[name].set_editor_property("edge_tilt_degrees", unreal.Vector2D(*edges["tilt"]))
        _save(physical[name], f"{SPALL_MATERIALS}/PM_Spall_{name}")
    sheet, support = unreal.SpallLayerKind.SHEET, unreal.SpallLayerKind.SUPPORT

    def drywall():
        return _layer(sheet, physical["Drywall"], 1.25, looks["Drywall"])

    def studs(depth):
        return _layer(support, physical["Plank"], depth, looks["Stud"])

    make_spall_preset("StudWall", [drywall(), studs(9.0), drywall()])          # 11.5 cm, a Siege soft wall
    make_spall_preset("DABWall20", [drywall(), studs(17.5), drywall()])        # 20 cm, DABTool's default wall
    make_spall_preset("Plank", [_layer(sheet, physical["Plank"], 2.5, looks["Plank"])])
    make_spall_preset("Plywood", [_layer(sheet, physical["Plywood"], 2.0, looks["Plywood"])])
    make_spall_preset("Glass", [_layer(sheet, physical["Glass"], 1.0, looks["Glass"])])
    make_spall_preset("Metal", [_layer(sheet, physical["Metal"], 1.0, looks["Metal"])])
    # Floors (lay the panel flat, front face up): plywood decking over joists over a drywall ceiling. Wood joists break
    # at Full and in explosions; metal ones never, which makes the floor semi-breachable: shoot through, never fall
    # through (SPEC.md 3).
    floor_deck = _layer(sheet, physical["Plywood"], 2.0, looks["Plywood"])
    ceiling = _layer(sheet, physical["Drywall"], 1.25, looks["Drywall"])
    make_spall_preset("Floor", [floor_deck, _layer(support, physical["Plank"], 20.0, looks["Stud"], width=5.0), ceiling])
    make_spall_preset("SemiFloor", [floor_deck, _layer(support, physical["Metal"], 20.0, looks["Metal"], width=5.0), ceiling])
    write_library_page()


# ---- The proof-of-concept level --------------------------------------------------------------------------------------

POC_LEVEL = "/Game/Maps/L_PoC"


def _spawn(cls, location, yaw=0.0, pitch=0.0):
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    actor = actors.spawn_actor_from_class(cls, unreal.Vector(*location), unreal.Rotator(roll=0.0, pitch=pitch, yaw=yaw))
    if actor is None:
        raise RuntimeError(f"could not spawn {cls}")
    return actor


def _label(text, location, yaw):
    actor = _spawn(unreal.TextRenderActor, location, yaw)
    component = actor.text_render
    component.set_editor_property("text", text)
    component.set_editor_property("world_size", 28.0)
    component.set_editor_property("horizontal_alignment", unreal.HorizTextAligment.EHTA_CENTER)
    component.set_editor_property("text_render_color", unreal.Color(r=20, g=20, b=20, a=255))
    return actor


def make_poc_level():
    """Floor, light, a DABToolBreach room with three destructible walls (door, window, sloped) and one solid wall,
    and a row of free-standing panels, one per preset, labelled. The player starts 8 m in front of the room."""
    if unreal.EditorAssetLibrary.does_asset_exist(POC_LEVEL):
        unreal.EditorAssetLibrary.delete_asset(POC_LEVEL)
    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if not levels.new_level(POC_LEVEL):
        raise RuntimeError(f"could not create {POC_LEVEL}")
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()

    floor = _spawn(unreal.StaticMeshActor, (0.0, -600.0, -5.0))
    floor.static_mesh_component.set_static_mesh(unreal.load_asset("/Engine/BasicShapes/Cube.Cube"))
    floor.static_mesh_component.set_material(0, unreal.load_asset(f"{FORK_ROOT}/M_DAB_Default.M_DAB_Default"))
    floor.set_actor_scale3d(unreal.Vector(40.0, 40.0, 0.1))
    # From behind the player start (who faces +X): the faces of the walls and the gallery turned to the player are lit.
    sun = _spawn(unreal.DirectionalLight, (0.0, 0.0, 800.0), yaw=35.0, pitch=-40.0)
    sun.light_component.set_editor_property("intensity", 6.0)
    sun.light_component.set_editor_property("atmosphere_sun_light", True)
    sky = _spawn(unreal.SkyLight, (0.0, 0.0, 600.0))
    sky.light_component.set_editor_property("real_time_capture", True)
    sky.light_component.set_editor_property("mobility", unreal.ComponentMobility.MOVABLE)
    _spawn(unreal.SkyAtmosphere, (0.0, 0.0, 0.0))
    _spawn(unreal.ExponentialHeightFog, (0.0, 0.0, 0.0))
    # Four starts: a respawn picks a free one (the network demo's small game).
    for x, y in ((-800.0, 0.0), (-800.0, 450.0), (-800.0, -450.0), (-1100.0, 0.0)):
        _spawn(unreal.PlayerStart, (x, y, 100.0))

    # The room: front wall (door) faces the player, side walls (window, sloped), back wall solid.
    builder = unreal.DABBuilderSubsystem.get_builder(world)
    if builder is None:
        raise RuntimeError("no DAB builder in the new level")
    pillars = [_spawn(unreal.DABColumn, (x, y, 0.0)) for x, y in ((0.0, -400.0), (0.0, 400.0), (600.0, 400.0), (600.0, -400.0))]
    pillars[3].set_editor_property("height", 400.0)
    for a, b in ((0, 1), (1, 2), (2, 3), (3, 0)):
        if not builder.link(pillars[a], pillars[b]):
            raise RuntimeError(f"could not link pillars {a} and {b}")
    front = builder.find_wall(pillars[0], pillars[1])
    front.set_insertion_preset("Door")
    side = builder.find_wall(pillars[1], pillars[2])
    side.set_insertion_preset("Window")
    sloped = builder.find_wall(pillars[3], pillars[0])
    for wall in (front, side, sloped):
        wall.set_editor_property("destructible", True)
    _label("DABToolBreach walls: door, window and sloped break; the back wall does not", (-10.0, 0.0, 380.0), 180.0)

    # The material gallery, facing the player (panel +Y = world -X at yaw 90).
    gallery = (("StudWall", 300.0, 300.0), ("Plank", 200.0, 250.0), ("Plywood", 200.0, 250.0), ("Glass", 200.0, 250.0),
               ("Metal", 200.0, 250.0))
    y = -2300.0
    for name, width, height in gallery:
        panel = _spawn(unreal.SpallPanel, (-200.0, y, 0.0), yaw=90.0)
        panel.set_editor_property("width_cm", width)
        panel.set_editor_property("height_cm", height)
        panel.set_editor_property("preset", unreal.load_asset(f"{SPALL_PRESETS}/DA_Spall_{name}.DA_Spall_{name}"))
        # Free-standing: only the floor holds it (owner, 2026-10-23); its top and sides hold nothing.
        anchors = unreal.SpallAnchors()
        for edge, held in (("min_u", False), ("max_u", False), ("min_v", True), ("max_v", False)):
            anchors.set_editor_property(edge, held)
        panel.set_editor_property("anchors", anchors)
        _label(name, (-210.0, y + width / 2.0, height + 30.0), 180.0)
        y += width + 120.0

    settings = world.get_world_settings()
    settings.set_editor_property("default_game_mode", unreal.SpallTestGameMode)
    # Bake the DAB building: a cooked game has no DAB actors, only what their bake left (and the cook refuses a level
    # with unbaked ones). A destructible wall bakes into its Spall panel, so the room still breaks in a packaged game;
    # in play-in-editor each wall takes its baked panel over.
    unreal.SystemLibrary.execute_console_command(world, "dab.BakeAll")
    baked = [a for a in unreal.EditorLevelLibrary.get_all_level_actors()
             if isinstance(a, unreal.SpallPanel) and "DAB.BakedSpallPanel" in [str(t) for t in a.tags]]
    if len(baked) != 3:
        raise RuntimeError(f"the bake made {len(baked)} Spall panels for the room's three destructible walls")
    if not unreal.EditorLoadingAndSavingUtils.save_dirty_packages(False, True):  # the baked static meshes
        raise RuntimeError("could not save the baked meshes")
    print(f"SPALL_CONTENT baked the DAB room: {len(baked)} destructible walls became Spall panels")
    if not levels.save_current_level():
        raise RuntimeError(f"could not save {POC_LEVEL}")
    print(f"SPALL_CONTENT saved {POC_LEVEL}")


# ---- The test range (T14) ---------------------------------------------------------------------------------------------

SHOWCASE_LEVEL = "/Game/Maps/L_Showcase"


def _box(lo, hi, material):
    """A static cube filling the box lo..hi (cm)."""
    centre = [(a + b) / 2.0 for a, b in zip(lo, hi)]
    actor = _spawn(unreal.StaticMeshActor, centre)
    actor.static_mesh_component.set_static_mesh(unreal.load_asset("/Engine/BasicShapes/Cube.Cube"))
    actor.static_mesh_component.set_material(0, material)
    actor.set_actor_scale3d(unreal.Vector(*[(b - a) / 100.0 for a, b in zip(lo, hi)]))
    return actor


def _ground(x0, x1, y0, y1, pits, top, bottom):
    """Ground from top down to bottom over x0..x1 x y0..y1, with the pits (x0, x1, y0, y1) left open: cut into strips at
    every pit edge along x, each strip filled except where a pit crosses it."""
    xs = sorted({x0, x1} | {p[0] for p in pits} | {p[1] for p in pits})
    pieces = []
    for xa, xb in zip(xs, xs[1:]):
        open_ys = sorted((p[2], p[3]) for p in pits if p[0] <= xa and p[1] >= xb)
        y = y0
        for ya, yb in open_ys:
            if ya > y:
                pieces.append((xa, xb, y, ya))
            y = max(y, yb)
        if y < y1:
            pieces.append((xa, xb, y, y1))
    material = unreal.load_asset(f"{FORK_ROOT}/M_DAB_Default.M_DAB_Default")
    for xa, xb, ya, yb in pieces:
        _box((xa, ya, bottom), (xb, yb, top), material)
    return len(pieces)


def _flat_panel(preset, pit, width, height):
    """A panel lying flat over a pit, front face up and level with the ground (its layers below), held on all four
    edges (the pit's rim)."""
    panel = _spawn(unreal.SpallPanel, (0.0, 0.0, 0.0))
    panel.set_actor_rotation(unreal.Rotator(roll=90.0, pitch=0.0, yaw=0.0), False)
    if panel.get_actor_right_vector().z < 0.0:
        panel.set_actor_rotation(unreal.Rotator(roll=-90.0, pitch=0.0, yaw=0.0), False)
    panel.set_editor_property("width_cm", width)
    panel.set_editor_property("height_cm", height)
    panel.set_editor_property("preset", unreal.load_asset(f"{SPALL_PRESETS}/DA_Spall_{preset}.DA_Spall_{preset}"))
    anchors = unreal.SpallAnchors()
    for edge in ("min_u", "max_u", "min_v", "max_v"):
        anchors.set_editor_property(edge, True)
    panel.set_editor_property("anchors", anchors)
    # Put the panel's footprint on the pit: where do its corners land with the panel at the origin?
    xf = panel.get_actor_transform()
    a = xf.transform_location(unreal.Vector(0.0, 0.0, 0.0))
    b = xf.transform_location(unreal.Vector(width, 0.0, height))
    panel.set_actor_location(unreal.Vector(pit[0] - min(a.x, b.x), pit[2] - min(a.y, b.y), 0.0), False, False)
    return panel


def make_showcase_level():
    """The test range (SPEC.md 99, T14): seven panels in the five materials. On the walk from the player start: a plywood
    hatch, a floor on wooden joists and a semi-breachable floor on metal joists, each over a 40 cm pit (a character can
    step back out); then a row of standing panels (stud wall, plank, glass, metal) with a blocker beam in front of the
    stud wall (Spall.Blocker: a charge behind it spares the wall)."""
    if unreal.EditorAssetLibrary.does_asset_exist(SHOWCASE_LEVEL):
        unreal.EditorAssetLibrary.delete_asset(SHOWCASE_LEVEL)
    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if not levels.new_level(SHOWCASE_LEVEL):
        raise RuntimeError(f"could not create {SHOWCASE_LEVEL}")
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()

    hatch_pit = (-560.0, -410.0, -75.0, 75.0)
    floor_pit = (-250.0, 50.0, -150.0, 150.0)
    semi_pit = (250.0, 550.0, -150.0, 150.0)
    pits = [hatch_pit, floor_pit, semi_pit]
    _ground(-1500.0, 1500.0, -2100.0, 1000.0, pits, 0.0, -100.0)
    floor_material = unreal.load_asset(f"{FORK_ROOT}/M_DAB_Default.M_DAB_Default")
    for p in pits:
        _box((p[0], p[2], -100.0), (p[1], p[3], -40.0), floor_material)   # the pit bottoms, 40 cm down

    sun = _spawn(unreal.DirectionalLight, (0.0, 0.0, 800.0), yaw=35.0, pitch=-40.0)
    sun.light_component.set_editor_property("intensity", 6.0)
    sun.light_component.set_editor_property("atmosphere_sun_light", True)
    sky = _spawn(unreal.SkyLight, (0.0, 0.0, 600.0))
    sky.light_component.set_editor_property("real_time_capture", True)
    sky.light_component.set_editor_property("mobility", unreal.ComponentMobility.MOVABLE)
    _spawn(unreal.SkyAtmosphere, (0.0, 0.0, 0.0))
    _spawn(unreal.ExponentialHeightFog, (0.0, 0.0, 0.0))
    for x, y in ((-900.0, 0.0), (-900.0, 500.0), (-900.0, -500.0), (-1200.0, 0.0)):
        _spawn(unreal.PlayerStart, (x, y, 100.0))

    _flat_panel("Plywood", hatch_pit, 150.0, 150.0)
    _label("Hatch (plywood)", (-485.0, -110.0, 40.0), 180.0)
    _flat_panel("Floor", floor_pit, 300.0, 300.0)
    _label("Floor, wooden joists: breach it and fall in", (-100.0, -190.0, 40.0), 180.0)
    _flat_panel("SemiFloor", semi_pit, 300.0, 300.0)
    _label("Semi-breachable floor, metal joists: shoot through, never fall through", (400.0, -190.0, 40.0), 180.0)

    standing = (("StudWall", 300.0, 300.0), ("Plank", 200.0, 250.0), ("Glass", 200.0, 250.0), ("Metal", 200.0, 250.0))
    y = -2000.0
    for name, width, height in standing:
        panel = _spawn(unreal.SpallPanel, (1000.0, y, 0.0), yaw=90.0)
        panel.set_editor_property("width_cm", width)
        panel.set_editor_property("height_cm", height)
        panel.set_editor_property("preset", unreal.load_asset(f"{SPALL_PRESETS}/DA_Spall_{name}.DA_Spall_{name}"))
        anchors = unreal.SpallAnchors()
        for edge, held in (("min_u", False), ("max_u", False), ("min_v", True), ("max_v", False)):
            anchors.set_editor_property(edge, held)
        panel.set_editor_property("anchors", anchors)
        _label(name, (990.0, y + width / 2.0, height + 30.0), 180.0)
        if name == "StudWall":
            beam = _box((880.0, y + 135.0, 0.0), (910.0, y + 165.0, 320.0), unreal.load_asset(f"{SPALL_MATERIALS}/M_Spall_Metal.M_Spall_Metal"))
            beam.tags = [unreal.Name("Spall.Blocker")]
            _label("Blocker beam: a charge behind it spares the wall", (870.0, y + 150.0, 360.0), 180.0)
        y += width + 300.0

    settings = world.get_world_settings()
    settings.set_editor_property("default_game_mode", unreal.SpallTestGameMode)
    if not levels.save_current_level():
        raise RuntimeError(f"could not save {SHOWCASE_LEVEL}")
    print(f"SPALL_CONTENT saved {SHOWCASE_LEVEL}")


try:
    make_fork_default()
    make_fork_glass()
    make_spall()
    make_poc_level()
    make_showcase_level()   # the last asset written
    print("SPALL_CONTENT_OK")
except Exception as error:  # the wrapper greps for this line and fails the run
    unreal.log_error(f"SPALL_CONTENT_FAILED {error}")
