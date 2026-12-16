#pragma once

// Spall's tools for an LLM over the editor's MCP server (tasks/optimization_plan.md B6). Generic work stays with the
// engine's toolsets: property get/set (ObjectTools), asset duplicate, rename, save and delete, actor delete.

#include "CoreMinimal.h"
#include "SpallTypes.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "SpallToolset.generated.h"

class ASpallPanel;
class UMaterialInterface;
class USpallCutter;
class USpallMaterial;
class USpallPanelPreset;

/** A stimulus: what a weapon or gadget does to a surface. */
USTRUCT()
struct FSpallStimulusInfo
{
	GENERATED_BODY()

	/** The name the tools take. Built in: Low, Medium, High, Full, Melee, ExplosionSmall, ExplosionLarge, HardBreach. */
	UPROPERTY()
	FString Name;

	/** The value events carry: 0-7 built in, 8 and up the project's stimuli in list order. */
	UPROPERTY()
	int32 Value = 0;

	UPROPERTY()
	bool bBuiltIn = true;

	/** A project stimulus: the built-in whose row a material without a row for this stimulus answers with. */
	UPROPERTY()
	FString LikeBuiltIn;

	/** False: only the server makes it (melee and explosions are like this); a client's report is refused. */
	UPROPERTY()
	bool bClientMayReport = true;
};

/** One sheet layer of a panel. */
/** One asset of the starter library (B10): the plugin's own, to copy, never to edit. */
USTRUCT()
struct FSpallTemplateInfo
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UObject> Asset;

	/** Material, Preset or Cutter. */
	UPROPERTY()
	FString Kind;

	/** What it is for and what to change in a copy. */
	UPROPERTY()
	FString Description;
};

USTRUCT()
struct FSpallSheetInfo
{
	GENERATED_BODY()

	/** Index into the preset's layers. */
	UPROPERTY()
	int32 LayerIndex = 0;

	UPROPERTY()
	TObjectPtr<USpallMaterial> Material;

	/** Material left in this sheet, cm2. */
	UPROPERTY()
	double AreaCm2 = 0.0;

	/** The untouched sheet (its openings already out), cm2. */
	UPROPERTY()
	double PristineAreaCm2 = 0.0;

	/** Separate pieces of the sheet still standing. */
	UPROPERTY()
	int32 Pieces = 0;

	/** Holes inside those pieces. */
	UPROPERTY()
	int32 Holes = 0;

	/** Outline vertices of the sheet's state. */
	UPROPERTY()
	int32 Vertices = 0;
};

/** A panel's current state. */
USTRUCT()
struct FSpallPanelInfo
{
	GENERATED_BODY()

	/** Unique in the level; events address the panel by it. */
	UPROPERTY()
	int32 PanelId = 0;

	UPROPERTY()
	TObjectPtr<USpallPanelPreset> Preset;

	UPROPERTY()
	float WidthCm = 0.f;

	UPROPERTY()
	float HeightCm = 0.f;

	/** 64-bit hash of every sheet and member, in hexadecimal: it changes with every cut. */
	UPROPERTY()
	FString StateHash;

	UPROPERTY()
	TArray<FSpallSheetInfo> Sheets;

	/** Members (studs, joists) of the support layer. */
	UPROPERTY()
	int32 NumMembers = 0;

	/** Indices of the broken members. */
	UPROPERTY()
	TArray<int32> BrokenMembers;

	/** Preview hits and blasts applied since the panel was placed or reset (undo removes them). */
	UPROPERTY()
	int32 PreviewEvents = 0;
};

/** One problem a check found. */
USTRUCT()
struct FSpallIssue
{
	GENERATED_BODY()

	/** The panel or asset the problem is about. */
	UPROPERTY()
	TObjectPtr<UObject> Subject;

	/** False: a warning (the asset or panel still works). */
	UPROPERTY()
	bool bError = true;

	UPROPERTY()
	FString Message;

	/** Set when FixRenderMaterial on this material resolves the problem. */
	UPROPERTY()
	TObjectPtr<UMaterialInterface> FixableMaterial;
};

/**
 * Spall destruction content in the editor: Spall materials (how each stimulus cuts a surface), panel presets (layer
 * stacks), custom hole shapes (cutters) and the project's stimuli; panels placed in the editor level, shot and blasted as
 * undoable previews and read back; and the problems map check and asset validation report, as data. Lengths are in cm.
 */
UCLASS()
class SPALLMCP_API USpallToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	// ---- Materials -------------------------------------------------------------------------------------------------

	/**
	 * Returns every Spall material: the plugin's own under /Spall (templates) and the project's.
	 * @return The materials, sorted by path.
	 */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static TArray<USpallMaterial*> ListMaterials();

	/**
	 * Returns the starter library: the plugin's own materials, presets and cutters with what each is for. Copy one
	 * (CreateMaterial with it as the template; GetLayers then CreatePreset; its Points then CreateCutter) rather than
	 * editing it: a plugin update replaces them.
	 * @return Materials, then presets, then cutters, each sorted by name.
	 */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static TArray<FSpallTemplateInfo> ListTemplates();

	/**
	 * Creates a Spall material (not saved), a copy of Template.
	 * @param AssetPath Long package path of the new asset, e.g. /Game/Spall/Materials/PM_Concrete. Not under /Spall.
	 * @param Template The material to copy. Null: the class defaults (drywall-like).
	 * @return The new material.
	 */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static USpallMaterial* CreateMaterial(const FString& AssetPath, USpallMaterial* Template);

	/**
	 * Returns the response a material gives a stimulus. A project stimulus without its own row gets its LikeBuiltIn row.
	 * @param Stimulus A stimulus name (ListStimuli).
	 */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static FSpallResponse GetResponse(USpallMaterial* Material, const FString& Stimulus);

	/**
	 * Sets the response a material gives a stimulus (one undo step). A project stimulus gets its own row.
	 * @param Stimulus A stimulus name (ListStimuli).
	 * @param Response Sizes are cutter radii in cm (half-length for Rect, Splinter and Custom). Cutter is used only by
	 *                 the Custom shape.
	 */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static void SetResponse(USpallMaterial* Material, const FString& Stimulus, const FSpallResponse& Response);

	/**
	 * Removes a material's own row for a project stimulus (one undo step); it then answers with its LikeBuiltIn row.
	 * @param Stimulus A project stimulus name.
	 */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static void ClearResponse(USpallMaterial* Material, const FString& Stimulus);

	/**
	 * Returns the outline a material's response cuts for one hit, centred on the hit point.
	 * @param Stimulus A stimulus name (ListStimuli).
	 * @param HitSize 0-255: 0 cuts the response's minimum size, 255 its maximum.
	 * @param Direction 0-255: turns of the shot in the panel plane (64 = a quarter turn).
	 * @return Outline points in cm, U to the right and V up; ragged edges as for a hit with seed 1 (each real hit tears
	 *         its own way).
	 */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static TArray<FVector2D> GetCutOutline(USpallMaterial* Material, const FString& Stimulus, int32 HitSize, int32 Direction);

	// ---- Panel presets ---------------------------------------------------------------------------------------------

	/**
	 * Returns every panel preset: the plugin's own under /Spall (templates) and the project's.
	 * @return The presets, sorted by path.
	 */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static TArray<USpallPanelPreset*> ListPresets();

	/**
	 * Creates a panel preset (not saved).
	 * @param AssetPath Long package path of the new asset, e.g. /Game/Spall/Presets/DA_BrickWall. Not under /Spall.
	 * @param Layers Front to back. A sheet's RenderMaterial must have the layer's Material as its physical material and be
	 *               "Used with Instanced Static Meshes"; at most one Support layer, at most 16 members.
	 * @return The new preset.
	 */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static USpallPanelPreset* CreatePreset(const FString& AssetPath, const TArray<FSpallLayerDef>& Layers);

	/** Returns a preset's layers, front to back. */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static TArray<FSpallLayerDef> GetLayers(USpallPanelPreset* Preset);

	/**
	 * Replaces a preset's layers (one undo step); panels using it rebuild.
	 * @param Layers Front to back.
	 */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static void SetLayers(USpallPanelPreset* Preset, const TArray<FSpallLayerDef>& Layers);

	// ---- Cutters ---------------------------------------------------------------------------------------------------

	/** Returns every Spall cutter (custom hole shape), sorted by path. */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static TArray<USpallCutter*> ListCutters();

	/**
	 * Creates a cutter (not saved): a hole outline a response with the Custom shape cuts.
	 * @param AssetPath Long package path of the new asset, e.g. /Game/Spall/Cutters/SC_Star. Not under /Spall.
	 * @param Points 3-64 points, one simple ring, per mille of the hole: X along the shot (1000 = the response's size), Y
	 *               across it (1000 = size / aspect), each within -1000..1000; no edge shorter than 10.
	 * @param bJagged The response's jaggedness tears this outline too; needs every edge to turn the same way round the
	 *                origin.
	 * @return The new cutter.
	 */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static USpallCutter* CreateCutter(const FString& AssetPath, const TArray<FIntPoint>& Points, bool bJagged);

	// ---- Stimuli ---------------------------------------------------------------------------------------------------

	/** Returns the built-in stimuli and the project's own, in value order. */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static TArray<FSpallStimulusInfo> ListStimuli();

	/**
	 * Adds a project stimulus and writes the list to the project's DefaultGame.ini. Server and clients must share the list.
	 * @param Name Unique, not a built-in name.
	 * @param LikeBuiltIn The built-in stimulus whose row materials without a row for this one answer with.
	 * @param bClientMayReport False: only the server may make it.
	 * @return The new stimulus.
	 */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static FSpallStimulusInfo AddStimulus(const FString& Name, const FString& LikeBuiltIn, bool bClientMayReport);

	/**
	 * Removes a project stimulus and writes the list to DefaultGame.ini. The stimuli after it move down one value, so
	 * events recorded with the old list no longer mean the same.
	 */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static void RemoveStimulus(const FString& Name);

	// ---- Panels ----------------------------------------------------------------------------------------------------

	/** Returns the Spall panels in the editor level. */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static TArray<ASpallPanel*> ListPanels();

	/**
	 * Places a panel in the editor level (one undo step) with a fresh id. Its plane is the actor's XZ plane: width along
	 * X, height along Z, the front facing +Y.
	 */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static ASpallPanel* PlacePanel(USpallPanelPreset* Preset, const FTransform& Transform, float WidthCm, float HeightCm);

	/**
	 * Shoots a panel as an undoable editor preview and waits for the cut.
	 * @param Stimulus A stimulus name (ListStimuli).
	 * @param PointCm Where it hits, in cm from the panel's bottom-left corner (U to the right, V up).
	 * @param HitSize 0-255: 0 cuts the response's minimum size, 255 its maximum.
	 * @param Direction 0-255: turns of the shot in the panel plane.
	 * @param bFromBack The hit comes from the back face (it meets the last layer first).
	 */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static void Shoot(ASpallPanel* Panel, const FString& Stimulus, FVector2D PointCm, int32 HitSize, int32 Direction, bool bFromBack);

	/**
	 * Blasts a panel as an undoable editor preview and waits for the cut.
	 * @param CentreCm The point of the panel facing the blast, in cm from its bottom-left corner.
	 * @param StandoffCm How far in front of the panel the charge goes off.
	 * @param RadiusCm The blast's radius.
	 * @param Stimulus A stimulus name, usually ExplosionSmall or ExplosionLarge.
	 */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static void Blast(ASpallPanel* Panel, FVector2D CentreCm, float StandoffCm, float RadiusCm, const FString& Stimulus);

	/** Undoes every preview hit and blast on a panel (one undo step). */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static void ResetPanel(ASpallPanel* Panel);

	/** Returns a panel's current state. */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static FSpallPanelInfo GetPanelInfo(ASpallPanel* Panel);

	// ---- Checks ----------------------------------------------------------------------------------------------------

	/** Returns what map check reports for these panels: errors and warnings. */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static TArray<FSpallIssue> CheckPanels(const TArray<ASpallPanel*>& Panels);

	/**
	 * Returns what asset validation reports for these assets: errors and warnings. Spall materials, presets and cutters
	 * get Spall's checks; any other asset its own validation.
	 */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static TArray<FSpallIssue> CheckAssets(const TArray<UObject*>& Assets);

	/** Marks a render material "Used with Instanced Static Meshes" (an issue's FixableMaterial), as validation's Fix does. */
	UFUNCTION(meta = (AICallable), Category = "Spall")
	static void FixRenderMaterial(UMaterialInterface* Material);
};

namespace SpallToolset
{
	/** Tests only: false keeps AddStimulus and RemoveStimulus from writing DefaultGame.ini. */
	SPALLMCP_API extern bool bWriteStimulusConfig;
}
