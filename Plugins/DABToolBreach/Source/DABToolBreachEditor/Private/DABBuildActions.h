#pragma once

#include "CoreMinimal.h"
#include "DABTypes.h"

class ADABColumn;
class ADABWall;
class AActor;
class UWorld;

/** One line of the builder panel's warnings list. */
struct FDABWarning
{
	TWeakObjectPtr<AActor> Actor;
	FString Message;
};

struct FDABLevelSummary
{
	int32 Columns = 0;
	int32 Walls = 0;
	int32 Rooms = 0;
	int32 Openings = 0;
	/** DAB actors standing hidden behind a baked mesh. */
	int32 Baked = 0;
	/** Of those, the ones changed since their bake (a cook would fail on them). */
	int32 OutOfDate = 0;
	/** Volumes made for rooms (DABRoomVolumes). */
	int32 RoomVolumes = 0;
};

/** Where a pillar placed with the cursor goes. */
struct FDABPlacement
{
	/** The new pillar's base: its actor location. */
	FVector Location = FVector::ZeroVector;
	/** The pillar it stands on, or null when it stands on the ground or other geometry. A stacked pillar takes this
	 *  one's size, buffers, turn and material. */
	TWeakObjectPtr<ADABColumn> StackOn;
};

/**
 * What the DAB Builder's tools and buttons do, without any UI: the interactive tools only turn mouse rays into
 * these calls, so everything here is testable headless. Each editing call is one undo step.
 */
namespace DABBuildActions
{
	/** The point on the editor's grid (XY) when grid snapping is on; unchanged otherwise. */
	FVector SnapToGrid(const FVector& Point);

	/**
	 * The first surface along a ray that a pillar can stand on: any geometry facing up (walls' tops, platforms,
	 * floors, baked meshes), passing through side faces and ceilings. Pillars themselves are left out (see
	 * FindPlacement). The plane Z = 0 when nothing is hit; false if the ray points away from both.
	 */
	bool RayToGround(UWorld* World, const FRay& Ray, FVector& OutPoint);

	/**
	 * Where a click puts a pillar: on top of the pillar the ray hits first (centred on it, no grid snapping), or
	 * else on RayToGround's surface, snapped to the grid. False if the ray meets neither.
	 */
	bool FindPlacement(UWorld* World, const FRay& Ray, FDABPlacement& Out);

	/** The pillar a ray hits first (by its box, so collision settings do not matter), or null. */
	ADABColumn* FindColumnUnder(UWorld* World, const FRay& Ray);

	/** The wall a ray hits first (by its box) and where, or null. */
	ADABWall* FindWallUnder(UWorld* World, const FRay& Ray, FVector& OutHit);

	/** Spawns a pillar standing at the point, snapped to the grid (one undo step). */
	ADABColumn* PlaceColumn(UWorld* World, const FVector& Point);

	/** Spawns a pillar where FindPlacement said, sized like the one it stacks on if any (one undo step). */
	ADABColumn* PlaceColumn(UWorld* World, const FDABPlacement& Placement);

	/**
	 * A copy of each pillar (size, buffers, turn, material) standing where it stands, linked to it: one undo step, or
	 * part of the caller's (the Shift-drag of the move gizmo, which then carries the copies away and draws the walls).
	 * Returns the copies in the order of the sources.
	 */
	TArray<ADABColumn*> CopyAndLinkColumns(UWorld* World, const TArray<ADABColumn*>& Sources);

	/** Links consecutive pillars of the list (A-B, B-C, ...) in one undo step. Returns how many links are new. */
	int32 LinkInOrder(UWorld* World, const TArray<ADABColumn*>& Columns);

	/** Unlinks every linked pair among the pillars in one undo step. Returns how many links were removed. */
	int32 UnlinkAmong(UWorld* World, const TArray<ADABColumn*>& Columns);

	TArray<ADABColumn*> GetSelectedColumns();
	TArray<ADABWall*> GetSelectedWalls();

	/**
	 * Splits each wall with a new pillar in its middle, one undo step (owner, 2026-10-23). The pillar stands where the
	 * wall's edges are halfway, so a sloped wall keeps its line; it is turned along the wall and sized like the wall's
	 * first pillar. The wall gives way to two walls that keep its thickness, alignment, flip and materials; a door or
	 * window in it is removed, and a baked wall is unbaked first. Selects and returns the new pillars.
	 */
	TArray<ADABColumn*> InsertPillars(UWorld* World, const TArray<ADABWall*>& Walls);

	/** Removes the door or window from each wall that has one, one undo step (owner, 2026-10-23). Returns how many. */
	int32 RemoveInsertions(const TArray<ADABWall*>& Walls);

	/** The selected walls, and the walls whose door or window actor is selected. */
	TArray<ADABWall*> GetSelectedOpeningWalls();

	/**
	 * A wall's door or window actor deleted by hand (the editor's delete): the wall drops the opening, in the same undo
	 * step, instead of putting the actor back. Bound to the engine's level-actor-deleted event by the editor module.
	 */
	void HandleDeletedActor(AActor* Actor);

	/**
	 * The project's DAB settings or an insertion preset Data Asset changed (Project Settings, the asset editor): every
	 * pillar and wall of the editor worlds is rebuilt, and walls swap their door or window actors, so nothing shows a
	 * preset's old frame mesh, material or actor. Interactive drags wait for the final value. Bound to
	 * FCoreUObjectDelegates::OnObjectPropertyChanged by the editor module.
	 */
	void HandleSettingsChanged(UObject* Object, FPropertyChangedEvent& Event);

	/** One undo step each; empty lists do nothing and open no transaction. */
	void FlipWalls(const TArray<ADABWall*>& Walls);
	void SetWallThickness(const TArray<ADABWall*>& Walls, float Thickness);
	void ApplyInsertionPreset(const TArray<ADABWall*>& Walls, FName Preset);

	/** Rebuilds every DAB pillar, wall and room in the world (meshes only, nothing is recorded). */
	void RegenerateAll(UWorld* World);

	/** The InsertionHorizontalOffset that puts an opening's centre under this world point. */
	float HorizontalOffsetAt(const ADABWall* Wall, const FVector& WorldPoint);

	/** Puts the preset into the wall centred under the point (clamped), one undo step. */
	bool PlaceInsertionAt(ADABWall* Wall, FName Preset, const FVector& WorldPoint);

	/** Preset names of one kind, settings rows first. */
	TArray<FName> GetPresetNames(EDABInsertionKind Kind);

	/** The level's problems: crossing links and skipped rooms, then every pillar's, wall's and room's warnings. */
	TArray<FDABWarning> CollectWarnings(UWorld* World);

	FDABLevelSummary Summarize(UWorld* World);
}

/**
 * The Chain tool's logic: each click places a pillar (or picks the pillar under the cursor) and links it to the
 * previous one; clicking the chain's first pillar closes the loop and ends the chain. One undo step per click.
 */
struct FDABChainBuilder
{
	enum class EResult : uint8
	{
		Started,
		Extended,
		Closed,
		Ignored
	};

	TWeakObjectPtr<ADABColumn> First;
	TWeakObjectPtr<ADABColumn> Last;
	int32 Pillars = 0;

	EResult Click(UWorld* World, const FVector& GroundPoint, ADABColumn* HitColumn);
	void Reset();
	bool IsActive() const { return Last.IsValid(); }
};
