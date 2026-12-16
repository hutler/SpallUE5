// Room volumes (owner, 2026-10-22): a volume per room along the wall centreline, from the lowest pillar base to the
// highest pillar top, made by the Volume tool or from the selection, and following its pillars.
// Helpers are qualified (DRV::) because unity builds merge the test files.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DABBuildActions.h"
#include "DABBuilderMode.h"
#include "DABBuilderSubsystem.h"
#include "DABColumn.h"
#include "DABRoomVolumes.h"
#include "DABWall.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "DABToolSettings.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/TriggerVolume.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Volume.h"
#include "Misc/ConfigCacheIni.h"
#include "Sound/AudioVolume.h"
#include "Tests/AutomationEditorCommon.h"

namespace DABRoomVolumeTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	UWorld* NewMap()
	{
		UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
		GEditor->ResetTransaction(FText::FromString(TEXT("DAB test")));
		return World;
	}

	/** Pillars at the corners, linked all round. */
	TArray<ADABColumn*> Loop(UWorld* World, const TArray<FVector2D>& Corners)
	{
		TArray<ADABColumn*> P;
		for (const FVector2D& C : Corners)
		{
			P.Add(World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FVector(C.X, C.Y, 0.0))));
		}
		for (int32 I = 0; I < P.Num(); ++I)
		{
			UDABBuilderSubsystem::Get(World)->Link(P[I], P[(I + 1) % P.Num()]);
		}
		return P;
	}

	TArray<FVector2D> Square() { return { { 0, 0 }, { 500, 0 }, { 500, 400 }, { 0, 400 } }; }

	TArray<TSubclassOf<AVolume>> Trigger() { return { ATriggerVolume::StaticClass() }; }

	/**
	 * The project's volume sets and the user's room volume settings (active set, switch), put back afterwards. Every
	 * test here holds one: it switches volumes on, since the user may have switched them off (bug 47).
	 */
	struct FSetsGuard
	{
		TArray<FDABRoomVolumeSet> Sets = GetDefault<UDABToolSettings>()->RoomVolumeSets;
		FString Active;
		bool bHadActive = GConfig->GetString(TEXT("DABTool.RoomVolumes"), TEXT("ActiveSet"), Active, GEditorPerProjectIni);
		bool bWasEnabled = DABRoomVolumes::IsEnabled();
		FSetsGuard()
		{
			GConfig->SetBool(TEXT("DABTool.RoomVolumes"), TEXT("Enabled"), true, GEditorPerProjectIni);
		}
		~FSetsGuard()
		{
			GetMutableDefault<UDABToolSettings>()->RoomVolumeSets = Sets;
			// Written back, never removed: a removed key stayed in the saved file (an empty value means "the first set").
			GConfig->SetString(TEXT("DABTool.RoomVolumes"), TEXT("ActiveSet"), bHadActive ? *Active : TEXT(""), GEditorPerProjectIni);
			GConfig->SetBool(TEXT("DABTool.RoomVolumes"), TEXT("Enabled"), bWasEnabled, GEditorPerProjectIni);
			// The editor may have saved the file during the test; save it again so the test's value never stays on disk.
			GConfig->Flush(false, GEditorPerProjectIni);
		}
	};

	FDABRoomVolumeSet Set(const TCHAR* Name, const TArray<UClass*>& Classes)
	{
		FDABRoomVolumeSet Out;
		Out.Name = Name;
		for (UClass* Class : Classes)
		{
			Out.Classes.Add(TSoftClassPtr<AVolume>(Class));
		}
		return Out;
	}

	TSet<UClass*> ClassesOf(UWorld* World)
	{
		TSet<UClass*> Out;
		for (const AVolume* Volume : DABRoomVolumes::GetRoomVolumes(World))
		{
			Out.Add(Volume->GetClass());
		}
		return Out;
	}

	void Transact(TFunctionRef<void()> Body)
	{
		GEditor->BeginTransaction(TEXT("DABTest"), FText::FromString(TEXT("DAB test step")), nullptr);
		Body();
		GEditor->EndTransaction();
	}

	/** A finished drag of the move gizmo, as the level editor ends one. */
	void Move(ADABColumn* Column, const FVector& To)
	{
		Transact([&]() { Column->Modify(); Column->SetActorLocation(To); Column->PostEditMove(true); });
	}

	void SetHeight(ADABColumn* Column, float Height)
	{
		Transact([&]()
		{
			FProperty* Property = FindFProperty<FProperty>(ADABColumn::StaticClass(), GET_MEMBER_NAME_CHECKED(ADABColumn, Height));
			Column->Modify();
			Column->PreEditChange(Property);
			Column->Height = Height;
			FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
			Column->PostEditChangeProperty(Event);
		});
	}

	FBox Box(const AVolume* Volume)
	{
		return Volume->GetComponentsBoundingBox(true);
	}

	/** The room that has this pillar, or INDEX_NONE. */
	int32 RoomWith(UWorld* World, const ADABColumn* Pillar)
	{
		const TArray<FDABRoom>& Rooms = UDABBuilderSubsystem::Get(World)->GetRooms();
		return Rooms.IndexOfByPredicate([Pillar](const FDABRoom& Room) { return Room.Pillars.Contains(Pillar); });
	}

	bool HasWarningFor(UWorld* World, const AActor* Actor)
	{
		return DABBuildActions::CollectWarnings(World).ContainsByPredicate([Actor](const FDABWarning& W) { return W.Actor.Get() == Actor && W.Message.Contains(TEXT("room is gone")); });
	}

	void SelectOnly(const TArray<AActor*>& Actors)
	{
		GEditor->SelectNone(false, true);
		for (AActor* Actor : Actors)
		{
			GEditor->SelectActor(Actor, true, false);
		}
		GEditor->NoteSelectionChange();
	}
}

namespace DRV = DABRoomVolumeTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABRoomVolumeMake, "DABTool.RoomVolumes.ARoomGetsAVolumeAlongItsCentreline", DRV::Flags)
bool FDABRoomVolumeMake::RunTest(const FString& Parameters)
{
	const DRV::FSetsGuard Guard;
	UWorld* World = DRV::NewMap();
	DRV::Loop(World, DRV::Square());
	if (!TestEqual(TEXT("one room"), UDABBuilderSubsystem::Get(World)->GetRooms().Num(), 1))
	{
		return false;
	}
	AVolume* Volume = DABRoomVolumes::MakeVolume(World, 0, ATriggerVolume::StaticClass());
	if (!TestNotNull(TEXT("a volume"), Volume))
	{
		return false;
	}
	TestTrue(TEXT("of the class asked for"), Volume->GetClass() == ATriggerVolume::StaticClass());
	TestTrue(TEXT("tagged as a room volume"), Volume->Tags.Contains(DABRoomVolumes::VolumeTag));
	TestEqual(TEXT("placed at the loop's centre, on the floor line"), Volume->GetActorLocation(), FVector(250.0, 200.0, 0.0), 1e-3f);
	const FBox B = DRV::Box(Volume);
	TestEqual(TEXT("bounds: from the pillar centres and bases"), B.Min, FVector(0.0, 0.0, 0.0), 1e-2f);
	TestEqual(TEXT("bounds: to the pillar centres and tops (10 + 300 + 10)"), B.Max, FVector(500.0, 400.0, 320.0), 1e-2f);
	TestTrue(TEXT("the middle of the room is inside"), Volume->EncompassesPoint(FVector(250.0, 200.0, 160.0)));
	TestTrue(TEXT("so is the inner half of a corner pillar"), Volume->EncompassesPoint(FVector(5.0, 5.0, 5.0)));
	TestFalse(TEXT("beyond the centreline is not"), Volume->EncompassesPoint(FVector(-5.0, 200.0, 160.0)));
	TestFalse(TEXT("above the pillar tops is not"), Volume->EncompassesPoint(FVector(250.0, 200.0, 330.0)));

	TestTrue(TEXT("one volume of a class per room"), DABRoomVolumes::MakeVolume(World, 0, ATriggerVolume::StaticClass()) == Volume);
	AVolume* Audio = DABRoomVolumes::MakeVolume(World, 0, AAudioVolume::StaticClass());
	TestTrue(TEXT("another class makes another"), Audio && Audio != Volume && Audio->IsA<AAudioVolume>());
	TestEqual(TEXT("the summary counts them"), DABBuildActions::Summarize(World).RoomVolumes, 2);
	TestEqual(TEXT("no warnings"), DABBuildActions::CollectWarnings(World).Num(), 0);

	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestFalse(TEXT("undo: the audio volume is gone"), World->GetCurrentLevel()->Actors.Contains(Audio));
	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestFalse(TEXT("undo: the trigger volume is gone"), World->GetCurrentLevel()->Actors.Contains(Volume));
	TestEqual(TEXT("undo: none left"), DABRoomVolumes::GetRoomVolumes(World).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABRoomVolumeSets, "DABTool.RoomVolumes.ASetMakesOneVolumeOfEachClass", DRV::Flags)
bool FDABRoomVolumeSets::RunTest(const FString& Parameters)
{
	const DRV::FSetsGuard Guard;
	UDABToolSettings* Settings = GetMutableDefault<UDABToolSettings>();
	Settings->RoomVolumeSets = {
		DRV::Set(TEXT("Lit"), { ATriggerVolume::StaticClass(), APostProcessVolume::StaticClass(), ATriggerVolume::StaticClass() }),
		DRV::Set(TEXT("Quiet"), { AAudioVolume::StaticClass() }),
		DRV::Set(TEXT("Empty"), {}) };
	GConfig->SetString(TEXT("DABTool.RoomVolumes"), TEXT("ActiveSet"), TEXT("Sentinel"), GEditorPerProjectIni);
	DABRoomVolumes::SetActiveSet(TEXT("Lit"));
	TestEqual(TEXT("the active set"), DABRoomVolumes::GetActiveSet(), FName(TEXT("Lit")));
	FString Stored;
	TestTrue(TEXT("kept per user"), GConfig->GetString(TEXT("DABTool.RoomVolumes"), TEXT("ActiveSet"), Stored, GEditorPerProjectIni) && Stored == TEXT("Lit"));
	const TArray<TSubclassOf<AVolume>> Lit = DABRoomVolumes::GetActiveClasses();
	TestTrue(TEXT("its classes, each once, in order"), Lit.Num() == 2 && Lit[0] == ATriggerVolume::StaticClass() && Lit[1] == APostProcessVolume::StaticClass());

	UWorld* World = DRV::NewMap();
	DRV::Loop(World, DRV::Square());
	TestEqual(TEXT("one volume of each class"), DABRoomVolumes::MakeVolumes(World, 0, Lit).Num(), 2);
	TestTrue(TEXT("a trigger and a post-process volume"), DRV::ClassesOf(World).Num() == 2 && DRV::ClassesOf(World).Contains(APostProcessVolume::StaticClass()));
	TestTrue(TEXT("one undo step"), GEditor->UndoTransaction() && DABRoomVolumes::GetRoomVolumes(World).Num() == 0);
	TestTrue(TEXT("redo"), GEditor->RedoTransaction() && DABRoomVolumes::GetRoomVolumes(World).Num() == 2);
	TestEqual(TEXT("the set again: the same two"), DABRoomVolumes::MakeVolumes(World, 0, Lit).Num(), 2);
	TestEqual(TEXT("still two"), DABRoomVolumes::GetRoomVolumes(World).Num(), 2);

	DABRoomVolumes::SetActiveSet(TEXT("Quiet"));
	TestEqual(TEXT("another set adds its class"), DABRoomVolumes::MakeVolumes(World, 0, DABRoomVolumes::GetActiveClasses()).Num(), 1);
	TestTrue(TEXT("three classes in the room"), DRV::ClassesOf(World).Num() == 3 && DRV::ClassesOf(World).Contains(AAudioVolume::StaticClass()));
	DABRoomVolumes::SetActiveSet(TEXT("Empty"));
	TestEqual(TEXT("an empty set makes nothing"), DABRoomVolumes::MakeVolumes(World, 0, DABRoomVolumes::GetActiveClasses()).Num(), 0);
	TestEqual(TEXT("still three"), DABRoomVolumes::GetRoomVolumes(World).Num(), 3);

	DABRoomVolumes::SetActiveSet(TEXT("Gone"));
	TestEqual(TEXT("a set that is gone: the first one"), DABRoomVolumes::GetActiveSet(), FName(TEXT("Lit")));
	Settings->RoomVolumeSets.Reset();
	TestTrue(TEXT("no sets at all: a trigger"), DABRoomVolumes::GetActiveClasses().Num() == 1 && DABRoomVolumes::GetActiveClasses()[0] == ATriggerVolume::StaticClass());
	TestTrue(TEXT("no sets at all: no active set"), DABRoomVolumes::GetActiveSet().IsNone());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABRoomVolumeOnOff, "DABTool.RoomVolumes.SwitchedOffTheyWaitAndClearRemovesThem", DRV::Flags)
bool FDABRoomVolumeOnOff::RunTest(const FString& Parameters)
{
	const DRV::FSetsGuard Guard;
	UWorld* World = DRV::NewMap();
	const TArray<ADABColumn*> P = DRV::Loop(World, DRV::Square());
	DABRoomVolumes::SetEnabled(true, World);
	AVolume* Volume = DABRoomVolumes::MakeVolume(World, 0, ATriggerVolume::StaticClass());
	if (!TestNotNull(TEXT("a volume"), Volume))
	{
		return false;
	}
	auto SaysSwitchedOff = [World, Volume]()
	{
		return DABBuildActions::CollectWarnings(World).ContainsByPredicate([Volume](const FDABWarning& W) { return W.Actor.Get() == Volume && W.Message.Contains(TEXT("switched off")); });
	};
	const UDABBuilderMode* Mode = GetDefault<UDABBuilderMode>();
	TestTrue(TEXT("on: the Volume tool may start"), Mode->ShouldToolStartBeAllowed(UDABBuilderMode::RoomVolumeToolName));

	DABRoomVolumes::SetEnabled(false, World);
	TestFalse(TEXT("switched off"), DABRoomVolumes::IsEnabled());
	TestFalse(TEXT("off: the Volume tool may not start"), Mode->ShouldToolStartBeAllowed(UDABBuilderMode::RoomVolumeToolName));
	TestTrue(TEXT("off: other tools still may"), Mode->ShouldToolStartBeAllowed(UDABBuilderMode::ColumnToolName));
	DRV::Move(P[2], FVector(700.0, 400.0, 0.0));
	TestEqual(TEXT("off: the volume waits"), DRV::Box(Volume).Max, FVector(500.0, 400.0, 320.0), 1e-2f);
	TestTrue(TEXT("off: and the warnings say so"), SaysSwitchedOff());

	DABRoomVolumes::SetEnabled(true, World);
	TestEqual(TEXT("on again: it catches up"), DRV::Box(Volume).Max, FVector(700.0, 400.0, 320.0), 1e-2f);
	TestFalse(TEXT("on again: no warning"), SaysSwitchedOff());
	const int32 Steps = GEditor->Trans->GetQueueLength();
	DABRoomVolumes::SetEnabled(true, World);
	TestEqual(TEXT("on with nothing behind: no undo step"), GEditor->Trans->GetQueueLength(), Steps);

	// A pillar put into a wall joins the room, and the volume takes it (five pillars now).
	const TArray<ADABColumn*> Inserted = DABBuildActions::InsertPillars(World, { UDABBuilderSubsystem::Get(World)->FindWall(P[0], P[1]) });
	const int32 PillarTags = Volume->Tags.FilterByPredicate([](const FName& Tag) { return Tag.ToString().StartsWith(TEXT("DAB.RoomPillar.")); }).Num();
	TestTrue(TEXT("insert: the volume follows the five-pillar room"), Inserted.Num() == 1 && DABRoomVolumes::FindRoomOf(World, Volume) == 0 && PillarTags == 5);

	TestNotNull(TEXT("a second volume"), DABRoomVolumes::MakeVolume(World, 0, AAudioVolume::StaticClass()));
	TestEqual(TEXT("clear: both go"), DABRoomVolumes::ClearVolumes(World), 2);
	TestEqual(TEXT("clear: none left"), DABRoomVolumes::GetRoomVolumes(World).Num(), 0);
	TestEqual(TEXT("clear again: nothing to do"), DABRoomVolumes::ClearVolumes(World), 0);
	TestTrue(TEXT("clear: one undo step"), GEditor->UndoTransaction() && DABRoomVolumes::GetRoomVolumes(World).Num() == 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABRoomVolumeConcave, "DABTool.RoomVolumes.AConcaveRoomIsNotFilledIn", DRV::Flags)
bool FDABRoomVolumeConcave::RunTest(const FString& Parameters)
{
	const DRV::FSetsGuard Guard;
	UWorld* World = DRV::NewMap();
	// An L: the square 0..600 without its corner 300..600 x 300..600.
	DRV::Loop(World, { { 0, 0 }, { 600, 0 }, { 600, 300 }, { 300, 300 }, { 300, 600 }, { 0, 600 } });
	AVolume* Volume = DABRoomVolumes::MakeVolume(World, 0, ATriggerVolume::StaticClass());
	if (!TestNotNull(TEXT("a volume"), Volume))
	{
		return false;
	}
	TestEqual(TEXT("bounds min"), DRV::Box(Volume).Min, FVector(0.0, 0.0, 0.0), 1e-2f);
	TestEqual(TEXT("bounds max"), DRV::Box(Volume).Max, FVector(600.0, 600.0, 320.0), 1e-2f);
	TestTrue(TEXT("one arm is inside"), Volume->EncompassesPoint(FVector(450.0, 150.0, 160.0)));
	TestTrue(TEXT("the other arm too"), Volume->EncompassesPoint(FVector(150.0, 450.0, 160.0)));
	TestTrue(TEXT("and the corner between them"), Volume->EncompassesPoint(FVector(150.0, 150.0, 160.0)));
	TestFalse(TEXT("the missing corner is not"), Volume->EncompassesPoint(FVector(450.0, 450.0, 160.0)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABRoomVolumeFollow, "DABTool.RoomVolumes.AVolumeFollowsItsPillarsInTheSameUndoStep", DRV::Flags)
bool FDABRoomVolumeFollow::RunTest(const FString& Parameters)
{
	const DRV::FSetsGuard Guard;
	UWorld* World = DRV::NewMap();
	const TArray<ADABColumn*> P = DRV::Loop(World, DRV::Square());
	AVolume* Volume = DABRoomVolumes::MakeVolume(World, 0, ATriggerVolume::StaticClass());
	if (!TestNotNull(TEXT("a volume"), Volume))
	{
		return false;
	}
	// The corner at (500, 400) dragged to (700, 400): (600, 300) is inside the new outline only.
	DRV::Move(P[2], FVector(700.0, 400.0, 0.0));
	TestEqual(TEXT("moved: bounds max"), DRV::Box(Volume).Max, FVector(700.0, 400.0, 320.0), 1e-2f);
	TestTrue(TEXT("moved: the new part is inside"), Volume->EncompassesPoint(FVector(600.0, 300.0, 160.0)));
	TestEqual(TEXT("moved: still one volume"), DABRoomVolumes::GetRoomVolumes(World).Num(), 1);
	TestTrue(TEXT("undo the move"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo: bounds max back"), DRV::Box(Volume).Max, FVector(500.0, 400.0, 320.0), 1e-2f);
	TestFalse(TEXT("undo: the new part is outside again"), Volume->EncompassesPoint(FVector(600.0, 300.0, 160.0)));
	TestTrue(TEXT("redo"), GEditor->RedoTransaction());
	TestEqual(TEXT("redo: bounds max"), DRV::Box(Volume).Max, FVector(700.0, 400.0, 320.0), 1e-2f);
	TestTrue(TEXT("redo: inside again"), Volume->EncompassesPoint(FVector(600.0, 300.0, 160.0)));

	// A taller pillar raises the top: 10 + 400 + 10.
	DRV::SetHeight(P[0], 400.f);
	TestEqual(TEXT("taller pillar: top"), DRV::Box(Volume).Max.Z, 420.0, 1e-2);
	TestTrue(TEXT("undo the height"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo: top back"), DRV::Box(Volume).Max.Z, 320.0, 1e-2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABRoomVolumeSloped, "DABTool.RoomVolumes.ATallerPillarSlopesTheVolumesTop", DRV::Flags)
bool FDABRoomVolumeSloped::RunTest(const FString& Parameters)
{
	const DRV::FSetsGuard Guard;
	UWorld* World = DRV::NewMap();
	const TArray<ADABColumn*> P = DRV::Loop(World, DRV::Square());
	AVolume* Volume = DABRoomVolumes::MakeVolume(World, 0, ATriggerVolume::StaticClass());
	if (!TestNotNull(TEXT("a volume"), Volume))
	{
		return false;
	}
	// The corner pillar at (500, 400) made 520 tall (10 + 500 + 10): the top climbs to it from 320 at the other three.
	DRV::SetHeight(P[2], 500.f);
	TestEqual(TEXT("top at the tall pillar"), DRV::Box(Volume).Max.Z, 520.0, 1e-2);
	TestEqual(TEXT("bottom still at the bases"), DRV::Box(Volume).Min.Z, 0.0, 1e-2);
	TestTrue(TEXT("high up by the tall pillar: inside"), Volume->EncompassesPoint(FVector(480.0, 380.0, 480.0)));
	TestFalse(TEXT("as high by a short one: outside"), Volume->EncompassesPoint(FVector(20.0, 20.0, 500.0)));
	TestTrue(TEXT("under the short one's top: inside"), Volume->EncompassesPoint(FVector(20.0, 20.0, 300.0)));
	// Along the side from (500, 0) to (500, 400) the top runs from 320 to 520, as that wall's does: 420 half-way.
	TestTrue(TEXT("on that side just under 420: inside"), Volume->EncompassesPoint(FVector(495.0, 200.0, 410.0)));
	TestFalse(TEXT("on that side just over 420: outside"), Volume->EncompassesPoint(FVector(495.0, 200.0, 430.0)));
	// The corner at (500, 0) as tall too: the volume's lowest and highest points stay, yet that side is now level at 520.
	DRV::SetHeight(P[1], 500.f);
	TestTrue(TEXT("second tall pillar: that side is high all along"), Volume->EncompassesPoint(FVector(495.0, 200.0, 500.0)));
	TestTrue(TEXT("undo the second height"), GEditor->UndoTransaction());
	TestFalse(TEXT("undo: that side slopes again"), Volume->EncompassesPoint(FVector(495.0, 200.0, 500.0)));
	TestTrue(TEXT("undo the height"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo: level at 320 again"), DRV::Box(Volume).Max.Z, 320.0, 1e-2);
	TestFalse(TEXT("undo: high up by that pillar is outside"), Volume->EncompassesPoint(FVector(480.0, 380.0, 480.0)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABRoomVolumeBroken, "DABTool.RoomVolumes.ABrokenRoomKeepsItsVolumeAndWarns", DRV::Flags)
bool FDABRoomVolumeBroken::RunTest(const FString& Parameters)
{
	const DRV::FSetsGuard Guard;
	UWorld* World = DRV::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	const TArray<ADABColumn*> P = DRV::Loop(World, DRV::Square());
	AVolume* Volume = DABRoomVolumes::MakeVolume(World, 0, ATriggerVolume::StaticClass());
	if (!TestNotNull(TEXT("a volume"), Volume))
	{
		return false;
	}
	Builder->Unlink(P[3], P[0]);
	TestEqual(TEXT("open: no room"), Builder->GetRooms().Num(), 0);
	TestTrue(TEXT("open: the volume warns"), DRV::HasWarningFor(World, Volume));
	DRV::Move(P[1], FVector(600.0, 0.0, 0.0));
	TestEqual(TEXT("open: it keeps its last shape"), DRV::Box(Volume).Max, FVector(500.0, 400.0, 320.0), 1e-2f);
	Builder->Link(P[3], P[0]);
	TestEqual(TEXT("closed again: it follows"), DRV::Box(Volume).Max, FVector(600.0, 400.0, 320.0), 1e-2f);
	TestFalse(TEXT("closed again: no warning"), DRV::HasWarningFor(World, Volume));

	// A pillar put into one of its walls joins the room, and the volume follows it.
	Builder->Unlink(P[0], P[1]);
	ADABColumn* Middle = World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FVector(300.0, 0.0, 0.0)));
	Builder->Link(P[0], Middle);
	Builder->Link(Middle, P[1]);
	TestEqual(TEXT("five pillars: one room"), Builder->GetRooms().Num(), 1);
	TestEqual(TEXT("the volume takes the room"), DABRoomVolumes::FindRoomOf(World, Volume), 0);
	DRV::Move(Middle, FVector(300.0, -100.0, 0.0));
	TestEqual(TEXT("the new pillar pulls the volume out"), DRV::Box(Volume).Min, FVector(0.0, -100.0, 0.0), 1e-2f);
	TestFalse(TEXT("and no warning"), DRV::HasWarningFor(World, Volume));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABRoomVolumeSelection, "DABTool.RoomVolumes.FromTheSelectionAndOnStackedFloors", DRV::Flags)
bool FDABRoomVolumeSelection::RunTest(const FString& Parameters)
{
	const DRV::FSetsGuard Guard;
	UWorld* World = DRV::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	// Two rooms side by side sharing the wall 1-4: A = 0 1 4 5 (x 0..500), B = 1 2 3 4 (x 500..1000).
	const FVector2D Corners[] = { { 0, 0 }, { 500, 0 }, { 1000, 0 }, { 1000, 400 }, { 500, 400 }, { 0, 400 } };
	TArray<ADABColumn*> P;
	for (const FVector2D& C : Corners)
	{
		P.Add(World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FVector(C.X, C.Y, 0.0))));
	}
	const int32 Links[][2] = { { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 4 }, { 4, 5 }, { 5, 0 }, { 1, 4 } };
	for (const auto& L : Links)
	{
		Builder->Link(P[L[0]], P[L[1]]);
	}
	if (!TestEqual(TEXT("two rooms"), Builder->GetRooms().Num(), 2))
	{
		return false;
	}

	DRV::SelectOnly({ P[0], P[1], P[5] });
	TestEqual(TEXT("three of A's pillars: nothing"), DABRoomVolumes::MakeForSelection(World, DRV::Trigger()).Num(), 0);
	DRV::SelectOnly({ P[0], P[1], P[4], P[5] });
	const TArray<AVolume*> A = DABRoomVolumes::MakeForSelection(World, DRV::Trigger());
	if (TestEqual(TEXT("A's four pillars: one volume"), A.Num(), 1))
	{
		TestEqual(TEXT("A's volume: min"), DRV::Box(A[0]).Min, FVector(0.0, 0.0, 0.0), 1e-2f);
		TestEqual(TEXT("A's volume: max"), DRV::Box(A[0]).Max, FVector(500.0, 400.0, 320.0), 1e-2f);
	}
	DRV::SelectOnly({ Builder->FindWall(P[1], P[2]), Builder->FindWall(P[2], P[3]), Builder->FindWall(P[3], P[4]), Builder->FindWall(P[4], P[1]) });
	const TArray<AVolume*> B = DABRoomVolumes::MakeForSelection(World, DRV::Trigger());
	if (TestEqual(TEXT("B's four walls: one volume"), B.Num(), 1))
	{
		TestEqual(TEXT("B's volume: min"), DRV::Box(B[0]).Min, FVector(500.0, 0.0, 0.0), 1e-2f);
		TestEqual(TEXT("B's volume: max"), DRV::Box(B[0]).Max, FVector(1000.0, 400.0, 320.0), 1e-2f);
	}
	TestEqual(TEXT("all rooms: both, made already"), DABRoomVolumes::MakeForAllRooms(World, DRV::Trigger()).Num(), 2);
	TestEqual(TEXT("still two volumes"), DABRoomVolumes::GetRoomVolumes(World).Num(), 2);
	TestTrue(TEXT("one undo step for the selection's volumes"), GEditor->UndoTransaction() && DABRoomVolumes::GetRoomVolumes(World).Num() == 1);

	// A second floor on pillars stacked on A: its volume starts where A's ends.
	TArray<ADABColumn*> High;
	for (const int32 I : { 0, 1, 4, 5 })
	{
		FDABPlacement Placement;
		DABBuildActions::FindPlacement(World, FRay(P[I]->GetActorLocation() + FVector(0.0, 0.0, 2000.0), FVector(0.0, 0.0, -1.0)), Placement);
		High.Add(DABBuildActions::PlaceColumn(World, Placement));
	}
	for (int32 I = 0; I < 4; ++I)
	{
		Builder->Link(High[I], High[(I + 1) % 4]);
	}
	const int32 Upper = DRV::RoomWith(World, High[0]);
	if (!TestTrue(TEXT("the upper floor is a room"), Upper != INDEX_NONE))
	{
		return false;
	}
	AVolume* Top = DABRoomVolumes::MakeVolume(World, Upper, ATriggerVolume::StaticClass());
	if (TestNotNull(TEXT("upper volume"), Top))
	{
		TestEqual(TEXT("upper volume: from the floor line"), DRV::Box(Top).Min, FVector(0.0, 0.0, 320.0), 1e-2f);
		TestEqual(TEXT("upper volume: to the upper pillar tops"), DRV::Box(Top).Max, FVector(500.0, 400.0, 640.0), 1e-2f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABRoomVolumeUnder, "DABTool.RoomVolumes.TheToolFindsTheRoomUnderTheCursor", DRV::Flags)
bool FDABRoomVolumeUnder::RunTest(const FString& Parameters)
{
	const DRV::FSetsGuard Guard;
	UWorld* World = DRV::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	const TArray<ADABColumn*> Low = DRV::Loop(World, DRV::Square());
	TArray<ADABColumn*> High;
	for (const ADABColumn* Below : Low)
	{
		FDABPlacement Placement;
		DABBuildActions::FindPlacement(World, FRay(Below->GetActorLocation() + FVector(0.0, 0.0, 2000.0), FVector(0.0, 0.0, -1.0)), Placement);
		High.Add(DABBuildActions::PlaceColumn(World, Placement));
	}
	for (int32 I = 0; I < 4; ++I)
	{
		Builder->Link(High[I], High[(I + 1) % 4]);
	}
	const int32 Lower = DRV::RoomWith(World, Low[0]);
	const int32 Upper = DRV::RoomWith(World, High[0]);
	if (!TestTrue(TEXT("two floors, two rooms"), Lower != INDEX_NONE && Upper != INDEX_NONE && Lower != Upper))
	{
		return false;
	}
	const FVector Down(0.0, 0.0, -1.0);
	TestEqual(TEXT("from above: the upper floor"), DABRoomVolumes::FindRoomUnder(World, FRay(FVector(250.0, 200.0, 2000.0), Down)), Upper);
	TestEqual(TEXT("from the side, low: the lower floor"), DABRoomVolumes::FindRoomUnder(World, FRay(FVector(-500.0, 200.0, 100.0), FVector(1.0, 0.0, 0.0))), Lower);
	TestEqual(TEXT("from the side, high: the upper floor"), DABRoomVolumes::FindRoomUnder(World, FRay(FVector(-500.0, 200.0, 500.0), FVector(1.0, 0.0, 0.0))), Upper);
	TestEqual(TEXT("from inside the lower room: that room"), DABRoomVolumes::FindRoomUnder(World, FRay(FVector(250.0, 200.0, 100.0), Down)), Lower);
	TestEqual(TEXT("beside the building: none"), DABRoomVolumes::FindRoomUnder(World, FRay(FVector(900.0, 200.0, 2000.0), Down)), INDEX_NONE);
	TestEqual(TEXT("past it from the side: none"), DABRoomVolumes::FindRoomUnder(World, FRay(FVector(-500.0, 900.0, 100.0), FVector(1.0, 0.0, 0.0))), INDEX_NONE);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
