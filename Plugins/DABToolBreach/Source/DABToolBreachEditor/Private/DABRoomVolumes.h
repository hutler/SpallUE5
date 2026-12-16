#pragma once

#include "CoreMinimal.h"
#include "Templates/SubclassOf.h"

class AVolume;
class UWorld;
struct FDABRoom;
struct FDABWarning;

/**
 * Room volumes (owner, 2026-10-22): an ordinary engine volume of any class, shaped like a room - the pillar-centre
 * loop (the walls' centreline, so neighbouring rooms touch with no gap), each corner from its pillar's base to its top,
 * so the top and bottom slope with the walls between pillars of different heights (stacked floors meet at the floor
 * line). A volume follows its room: after every room sync it is
 * reshaped if its pillars moved or changed, in the same undo step; when its room is gone it keeps its last shape and
 * the warnings list says so. It remembers its room by tags: `DAB.RoomVolume`, one `DAB.RoomPillar.<pillar GUID>`
 * per pillar in loop order, and `DAB.RoomShape.<fingerprint>`. Volumes ship in a cooked game like any other actor.
 */
namespace DABRoomVolumes
{
	extern const FName VolumeTag;

	/** A room's volume: the loop in world XY (counter-clockwise from above), each corner's pillar base and top, and their extremes. */
	struct FShape
	{
		TArray<FVector2D> Loop;
		TArray<double> Bottoms;
		TArray<double> Tops;
		double BottomZ = 0.0;
		double TopZ = 0.0;
		bool IsValid() const
		{
			if (Loop.Num() < 3 || Bottoms.Num() != Loop.Num() || Tops.Num() != Loop.Num())
			{
				return false;
			}
			for (int32 I = 0; I < Loop.Num(); ++I)
			{
				if (Tops[I] - Bottoms[I] < 1.0)
				{
					return false;
				}
			}
			return true;
		}
	};

	FShape ShapeOf(const FDABRoom& Room);

	/** The room (an index into the subsystem's rooms) whose volume a ray enters first, or INDEX_NONE. The test uses the
	 *  volume's flat bounds (lowest base to highest top), so over a sloped room it also catches the space above the slope. */
	int32 FindRoomUnder(UWorld* World, const FRay& Ray);

	/** Every room volume in the world. */
	TArray<AVolume*> GetRoomVolumes(UWorld* World);

	/**
	 * The room a volume belongs to now, or INDEX_NONE when it is gone: the room with exactly its pillars, else the one
	 * holding most of them (at least three; a pillar put into one of its walls joins the room, and the volume follows).
	 */
	int32 FindRoomOf(UWorld* World, const AVolume* Volume);

	/** A volume of the class for the room, one undo step. The room's volume of that class, if it has one, instead. */
	AVolume* MakeVolume(UWorld* World, int32 RoomIndex, TSubclassOf<AVolume> Class);

	/** One volume of each class for the room (MakeVolume each), one undo step. */
	TArray<AVolume*> MakeVolumes(UWorld* World, int32 RoomIndex, const TArray<TSubclassOf<AVolume>>& Classes);

	/** The volumes of each class for every room whose pillars are all selected (a selected wall counts as its two pillars); one undo step. */
	TArray<AVolume*> MakeForSelection(UWorld* World, const TArray<TSubclassOf<AVolume>>& Classes);

	/** The volumes of each class for every room; one undo step. */
	TArray<AVolume*> MakeForAllRooms(UWorld* World, const TArray<TSubclassOf<AVolume>>& Classes);

	// ---- Sets (Project Settings > Plugins > DAB Tool > Room volumes) ----

	TArray<FName> GetSetNames();

	/** The set the panel picked, kept per user (EditorPerProjectUserSettings); the first set when that one is gone. */
	FName GetActiveSet();
	void SetActiveSet(FName SetName);

	/** The loadable volume classes of a set, each once, in its order. A project with no sets at all gets Trigger. */
	TArray<TSubclassOf<AVolume>> GetClasses(FName SetName);
	TArray<TSubclassOf<AVolume>> GetActiveClasses();

	// ---- On/off (owner, 2026-10-23), kept per user like the active set ----

	/** Room volumes switched on: they can be made and they follow their rooms. On unless switched off. */
	bool IsEnabled();

	/** Switching on reshapes every volume that went out of date while they were off (one undo step if any did). */
	void SetEnabled(bool bEnabled, UWorld* World);

	/** Deletes every room volume in the world, one undo step. Returns how many went. */
	int32 ClearVolumes(UWorld* World);

	/** Reshapes the volumes whose room changed. Bound to every room sync; never inside an undo or redo, nor while switched off. */
	void Refresh(UWorld* World);

	/** One warning per volume whose room is gone, and, while switched off, per volume its room has left behind. */
	void CollectWarnings(UWorld* World, TArray<FDABWarning>& Out);
}
