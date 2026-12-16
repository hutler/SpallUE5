#pragma once

// DABToolBreach's tools for an LLM over the editor's MCP server (Spall's tasks/optimization_plan.md B6): the fork's
// existing calls, so a DAB wall can be made destructible with a Spall preset and baked into Spall panels. Here, not in
// the SpallMCP plugin, because the fork never ships next to the real DABTool.

#include "CoreMinimal.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "DABBreachToolset.generated.h"

class ADABWall;
class ASpallPanel;
class USpallPanelPreset;

/** What a bake of the editor level did. */
USTRUCT()
struct FDABBakeSummary
{
	GENERATED_BODY()

	/** The Spall panel placed or updated for each destructible wall. */
	UPROPERTY()
	TArray<TObjectPtr<ASpallPanel>> Panels;

	/** Pillars and walls baked. */
	UPROPERTY()
	int32 Sources = 0;

	/** One line per part that could not be baked. */
	UPROPERTY()
	TArray<FString> Errors;
};

/**
 * DAB walls that break with Spall: make a wall destructible with a Spall panel preset (at play the wall becomes a Spall
 * panel of its shape, its door or window already cut), and bake the editor level so a cooked game, which has no DAB
 * walls, gets those panels.
 */
UCLASS()
class UDABBreachToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/** Returns the DAB walls in the editor level. */
	UFUNCTION(meta = (AICallable), Category = "DABToolBreach")
	static TArray<ADABWall*> ListWalls();

	/**
	 * Makes a wall destructible with a Spall preset, or solid again (one undo step). Bake the level afterwards.
	 * @param Preset The panel's layer stack. Null: Spall's DA_Spall_DABWall20 (drywall, studs, drywall).
	 * @param bDestructible False makes the wall solid again (Preset is then ignored).
	 */
	UFUNCTION(meta = (AICallable), Category = "DABToolBreach")
	static void SetWallDestructible(ADABWall* Wall, USpallPanelPreset* Preset, bool bDestructible);

	/** Bakes every pillar and wall of the editor level: destructible walls become Spall panels, the rest static meshes. */
	UFUNCTION(meta = (AICallable), Category = "DABToolBreach")
	static FDABBakeSummary BakeLevel();
};
