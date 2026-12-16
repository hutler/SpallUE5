#pragma once

// Render material rules (tasks/optimization_plan.md B5). A panel draws three things as instanced static meshes: the
// untouched tiles of a sheet that has been hit (since O2, faces and rims), its support members, and the pieces along cut
// edges. A material drawn that way must be marked "Used with Instanced Static Meshes", or a cooked game draws those parts
// with the engine's default material. The editor's level viewport sets a missing flag by itself and marks the material
// dirty; play in the editor and cooked games never do, so without these checks the problem shows first in a package.
// Asset validation (presets, Spall materials) and map check (panels) report every such material, with a Fix.
// The check is plain data (MissingInstancedUsage: material, part, layer, whether it can be fixed) and the fix a separate
// call (FixInstancedUsage), so other callers - the MCP toolset of B6 - use the same two functions the messages do.

#include "CoreMinimal.h"

class UMaterialInterface;
class USpallMaterial;
class USpallPanelPreset;

/** Which instanced part of a panel draws a material. */
enum class ESpallInstancedPart : uint8
{
	TileFaces,   // a hit sheet's untouched tiles, front and back
	TileRims,    // their sides
	Members,     // support members (studs, joists)
	EdgePieces   // the decoration along cut edges
};

struct SPALL_API FSpallInstancedMaterial
{
	UMaterialInterface* Material = nullptr;
	ESpallInstancedPart Part = ESpallInstancedPart::TileFaces;
	/** The preset layer; INDEX_NONE for a Spall material's own looks. */
	int32 LayerIndex = INDEX_NONE;
	/** Set by MissingInstancedUsage: FixInstancedUsage may change this material (false for engine content). */
	bool bCanFix = true;
};

namespace SpallMaterialRules
{
	/** Every material a panel with Preset draws instanced, as ASpallPanel assigns them: an empty slot is listed as the
	 *  material it falls back to; the engine's default material (an empty face) is left out, it allows every usage. One
	 *  entry per material, part and layer. */
	SPALL_API TArray<FSpallInstancedMaterial> InstancedMaterials(const USpallPanelPreset& Preset);
	/** The same for a Spall material's own looks: its rim and its edge pieces (the face material belongs to presets). */
	SPALL_API TArray<FSpallInstancedMaterial> InstancedMaterials(const USpallMaterial& Material);

	/** True when Material may draw an instanced static mesh in a cooked game. The engine's own test
	 *  (UMaterialInterface::NeedsSetMaterialUsage_Concurrent): the usage flags of the material as assigned - an instance
	 *  carries its parent's plus its own - or a special engine base material; domains without usage flags pass. */
	SPALL_API bool AllowsInstanced(const UMaterialInterface* Material);

	/** False for a material a project cannot change and save (engine content): it needs a copy of its own. */
	SPALL_API bool CanFixInstancedUsage(const UMaterialInterface* Material);

	/** The entries of InstancedMaterials whose material does not allow instancing, with bCanFix filled in. */
	SPALL_API TArray<FSpallInstancedMaterial> MissingInstancedUsage(const USpallPanelPreset& Preset);
	SPALL_API TArray<FSpallInstancedMaterial> MissingInstancedUsage(const USpallMaterial& Material);

	/** The missing entries grouped by material, in first-seen order. */
	SPALL_API TArray<TPair<UMaterialInterface*, TArray<FSpallInstancedMaterial>>> GroupByMaterial(const TArray<FSpallInstancedMaterial>& Missing);

	/** One message for a material missing the flag, naming every part (and layer) that draws it and how to fix it. */
	SPALL_API FText Describe(const UMaterialInterface* Material, const TArray<FSpallInstancedMaterial>& Uses);

#if WITH_EDITOR
	/** Marks Material "Used with Instanced Static Meshes" and its package dirty (save it afterwards). False, with the
	 *  reason, for engine content, or when the flag could not be set. */
	SPALL_API bool FixInstancedUsage(UMaterialInterface* Material, FText* OutWhyNot = nullptr);

	/** The one-click Fix for a message: FixInstancedUsage, and the reason in the map check log when it cannot. */
	SPALL_API TSharedRef<class FActionToken> FixToken(UMaterialInterface* Material);

	/** An error in Context for every material in Missing, with a Fix when it can be fixed; returns how many. */
	SPALL_API int32 AddValidationErrors(class FDataValidationContext& Context, const TArray<FSpallInstancedMaterial>& Missing);
#endif
}
