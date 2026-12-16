#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"

#include "DABBuilderSubsystem.generated.h"

class ADABColumn;
class ADABWall;
class UDABBuilderSubsystem;

/** A room as SyncRooms found it. */
struct FDABRoom
{
	/** Its pillars around the room, counter-clockwise seen from above. */
	TArray<TWeakObjectPtr<ADABColumn>> Pillars;
	/** Plan area of the pillar-centre loop, cm^2. */
	double Area = 0.0;
};

DECLARE_MULTICAST_DELEGATE_OneParam(FOnDABRoomsSynced, UDABBuilderSubsystem*);

/**
 * Keeps an editor world's DAB pieces consistent: links mirrored on both pillars, exactly one wall per
 * link, walls rebuilt when their pillars change. Owns no state of its own: the pillars' LinkedColumns and
 * the wall actors are the truth, so undo restores everything and this only rebuilds meshes afterwards.
 * Every spawn and destroy runs inside the caller's transaction (or one it opens), so it undoes as one step.
 * Editor worlds only.
 */
UCLASS()
class DABTOOLBREACH_API UDABBuilderSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/** The builder of the object's world, or null outside editor worlds. */
	static UDABBuilderSubsystem* Get(const UObject* WorldContextObject);

	/** Get for scripts (Python cannot reach world subsystems directly; DABToolBreach's level script uses this). */
	UFUNCTION(BlueprintCallable, Category = "DAB", meta = (DisplayName = "Get DAB Builder"))
	static UDABBuilderSubsystem* GetBuilder(const UObject* WorldContextObject) { return Get(WorldContextObject); }

	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

	/** Links two pillars and spawns their wall, as one undo step. False when the pair cannot be linked. */
	UFUNCTION(BlueprintCallable, Category = "DAB")
	bool Link(ADABColumn* A, ADABColumn* B);

	/** Unlinks two pillars and removes their wall, as one undo step. False when they were not linked. */
	UFUNCTION(BlueprintCallable, Category = "DAB")
	bool Unlink(ADABColumn* A, ADABColumn* B);

	UFUNCTION(BlueprintCallable, Category = "DAB")
	ADABWall* FindWall(const ADABColumn* A, const ADABColumn* B) const;

	UFUNCTION(BlueprintCallable, Category = "DAB")
	TArray<ADABWall*> GetWallsOf(const ADABColumn* Column) const;

	UFUNCTION(BlueprintCallable, Category = "DAB")
	TArray<ADABWall*> GetAllWalls() const;

	/**
	 * Makes the world match Column's own LinkedColumns: mirrors each entry on the other pillar and spawns
	 * missing walls; a wall whose other pillar is no longer listed is removed with the other side's entry.
	 */
	void SyncLinks(ADABColumn* Column);

	void RebuildWallsOf(const ADABColumn* Column);

	/** A pillar is being deleted: remove its walls and its entry on every neighbour. */
	void OnColumnDestroyed(ADABColumn* Column);

	/** A wall is being deleted: if the user did it, unlink its pillars. */
	void OnWallDestroyed(ADABWall* Wall);

	/** Whether First may be linked to Second (both valid, distinct, in this world). */
	bool CanLink(const ADABColumn* First, const ADABColumn* Second) const;

	/**
	 * Finds the rooms (closed loops of linked pillars), counts them, collects the level warnings, and marks walls
	 * shared by two rooms as partitions. Rooms make no geometry: floor and ceiling generation was removed (owner,
	 * 2026-10-22). During an undo or redo it only counts; the transaction restores the partition flags itself.
	 */
	void SyncRooms();

	/** Problems that belong to no single actor (crossing links, skipped rooms), refreshed by SyncRooms. */
	const TArray<FString>& GetLevelWarnings() const { return LevelWarnings; }

	/** Closed rooms found by the last SyncRooms. */
	int32 GetRoomCount() const { return RoomCount; }

	/** The rooms found by the last SyncRooms. */
	const TArray<FDABRoom>& GetRooms() const { return Rooms; }

	/**
	 * Broadcast at the end of every SyncRooms that is not part of an undo or redo: after any pillar edit, move, link
	 * change or delete. The editor's room volumes follow their rooms from here.
	 */
	static FOnDABRoomsSynced OnRoomsSynced;

private:
	int32 RoomCount = 0;
	TArray<FDABRoom> Rooms;
	TArray<FString> LevelWarnings;

	ADABWall* SpawnWall(ADABColumn* A, ADABColumn* B);
	void DestroyWall(ADABWall* Wall);
	static void AddLinkEntry(ADABColumn* Owner, ADABColumn* Other);
	static void RemoveLinkEntry(ADABColumn* Owner, ADABColumn* Other);

	/** The wall this subsystem is destroying right now, so its Destroyed() does not read as a user delete. */
	ADABWall* WallBeingDestroyed = nullptr;
};
