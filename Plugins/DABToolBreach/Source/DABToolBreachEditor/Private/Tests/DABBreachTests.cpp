// DABTool.Breach.*: DABToolBreach's destructible walls (tasks/poc.md P11). A destructible wall hides when play starts
// and a Spall panel of its exact shape, its door or window already cut, takes its place.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/DynamicMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "DABBake.h"
#include "DABBuilderSubsystem.h"
#include "DABColumn.h"
#include "DABWall.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "SpallGameplayLibrary.h"
#include "SpallGeometry.h"
#include "SpallPanel.h"
#include "SpallPanelPreset.h"
#include "Tests/AutomationEditorCommon.h"

namespace DABBreachTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
	using namespace Spall::Geo;

	UWorld* NewMap()
	{
		UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
		GEditor->ResetTransaction(FText::FromString(TEXT("DAB breach test")));
		return World;
	}

	ADABColumn* Column(UWorld* World, double X, double Y)
	{
		return World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FVector(X, Y, 0.0)));
	}

	/** Pillars at (X0, 0) and (X0 + 500, 0) and the wall between them, with a door when asked. */
	ADABWall* DoorWall(UWorld* World, double X0, bool bDoor, ADABColumn** OutB = nullptr)
	{
		UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
		ADABColumn* A = Column(World, X0, 0.0);
		ADABColumn* B = Column(World, X0 + 500.0, 0.0);
		Builder->Link(A, B);
		ADABWall* Wall = Builder->FindWall(A, B);
		if (Wall && bDoor) { Wall->SetInsertionPreset(TEXT("Door")); }
		if (OutB) { *OutB = B; }
		return Wall;
	}

	FCoord Units(double Cm) { return FCoord(FMath::RoundToInt(Cm * 100.0)); }

	/** The area a panel's pristine sheet must have: the outline minus the opening, on the 0.1 mm grid it rounds to. */
	int64 ExpectedArea(const FDABSpallPlan& Plan)
	{
		FRing Outline;
		for (const FVector2D& P : Plan.OutlineCm) { Outline.Pts.Add(FPoint{Units(P.X), Units(P.Y)}); }
		int64 A = FMath::Abs(Area2(Outline)) / 2;
		for (const FBox2D& O : Plan.OpeningsCm)
		{
			A -= int64(Units(O.Max.X) - Units(O.Min.X)) * int64(Units(O.Max.Y) - Units(O.Min.Y));
		}
		return A;
	}
}

namespace DBR = DABBreachTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBreachPlanMatchesWall, "DABTool.Breach.PlanMatchesWall", DBR::Flags)
bool FDABBreachPlanMatchesWall::RunTest(const FString& Parameters)
{
	UWorld* World = DBR::NewMap();
	ADABWall* Wall = DBR::DoorWall(World, 0.0, true);
	if (!TestNotNull(TEXT("wall"), Wall)) { return false; }
	const USpallPanelPreset* Preset = Wall->GetSpallPreset();
	if (!TestNotNull(TEXT("the default preset DA_Spall_DABWall20 (Tools/make_content.ps1)"), Preset)) { return false; }
	TestEqual(TEXT("its thickness matches the wall's"), Preset->TotalThicknessCm(), Wall->Thickness);

	const FDABSpallPlan Plan = Wall->ComputeSpallPlan();
	const FDABWallLayout Layout = Wall->ComputeLayout();
	TestTrue(TEXT("valid"), Plan.bValid);
	// 500 cm between pillar centres, 30 cm pillars: 470 cm visible; 10 + 300 + 10 cm high.
	TestEqual(TEXT("width = the visible span"), Plan.WidthCm, 470.0, 1e-6);
	TestEqual(TEXT("height"), Plan.HeightCm, 320.0, 1e-6);
	if (TestEqual(TEXT("four outline points"), Plan.OutlineCm.Num(), 4))
	{
		TestTrue(TEXT("bottom left"), Plan.OutlineCm[0].Equals(FVector2D(0.0, 0.0), 1e-6));
		TestTrue(TEXT("bottom right"), Plan.OutlineCm[1].Equals(FVector2D(470.0, 0.0), 1e-6));
		TestTrue(TEXT("top right"), Plan.OutlineCm[2].Equals(FVector2D(470.0, 320.0), 1e-6));
		TestTrue(TEXT("top left"), Plan.OutlineCm[3].Equals(FVector2D(0.0, 320.0), 1e-6));
	}
	// The opening is exactly the box the wall's own mesh boolean subtracted.
	const FDABOpeningLayout& Cut = Wall->GetOpening();
	if (TestTrue(TEXT("the wall has its door"), Cut.bValid) && TestEqual(TEXT("one opening"), Plan.OpeningsCm.Num(), 1))
	{
		const FBox2D& O = Plan.OpeningsCm[0];
		TestEqual(TEXT("opening left"), O.Min.X, Cut.Cutter.Min.X - Layout.VisibleStart, 1e-9);
		TestEqual(TEXT("opening right"), O.Max.X, Cut.Cutter.Max.X - Layout.VisibleStart, 1e-9);
		TestEqual(TEXT("opening bottom"), O.Min.Y, Cut.Cutter.Min.Z, 1e-9);
		TestEqual(TEXT("opening top"), O.Max.Y, Cut.Cutter.Max.Z, 1e-9);
		TestTrue(TEXT("the door stands on the interior floor, 10 cm up"), FMath::IsNearlyEqual(O.Min.Y, 10.0, 1e-6));
	}
	// Panel origin at the visible start, its 20 cm centred on the wall: front face 10 cm to the wall's +Y.
	TestEqual(TEXT("panel origin"), Plan.Transform.GetLocation(), FVector(15.0, 10.0, 0.0), 1e-6f);
	TestTrue(TEXT("panel turned like the wall"), Plan.Transform.GetRotation().Equals(Layout.Transform.GetRotation(), 1e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBreachSlopedWallKeepsItsShape, "DABTool.Breach.SlopedWallKeepsItsShape", DBR::Flags)
bool FDABBreachSlopedWallKeepsItsShape::RunTest(const FString& Parameters)
{
	UWorld* World = DBR::NewMap();
	ADABColumn* B = nullptr;
	ADABWall* Wall = DBR::DoorWall(World, 0.0, false, &B);
	if (!TestNotNull(TEXT("wall"), Wall)) { return false; }
	B->Height = 400.f;
	B->RebuildMesh();
	Wall->Rebuild();
	const FDABWallLayout Layout = Wall->ComputeLayout();
	TestTrue(TEXT("the wall slopes"), Layout.IsSloped());
	const FDABSpallPlan Plan = Wall->ComputeSpallPlan();
	if (!TestEqual(TEXT("four outline points"), Plan.OutlineCm.Num(), 4)) { return false; }
	TestEqual(TEXT("top at the A end follows the wall"), Plan.OutlineCm[3].Y, Layout.TopAt(Layout.VisibleStart), 1e-9);
	TestEqual(TEXT("top at the B end follows the wall"), Plan.OutlineCm[2].Y, Layout.TopAt(Layout.VisibleEnd), 1e-9);
	TestTrue(TEXT("and is higher at B"), Plan.OutlineCm[2].Y > Plan.OutlineCm[3].Y + 50.0);
	TestEqual(TEXT("height = the higher top"), Plan.HeightCm, 420.0, 1e-6);

	ASpallPanel* Panel = Wall->BreakIntoPanel();
	if (!TestNotNull(TEXT("panel"), Panel)) { return false; }
	TestEqual(TEXT("the panel's sheet is the sloped outline, exactly"), Area(Panel->GetSheetPristine(0)), DBR::ExpectedArea(Plan));
	// A full hit near the low top-left corner opens a hole there and leaves the rest standing (all four edges hold).
	FSpallEvent E;
	E.PanelId = Panel->PanelId;
	E.Stimulus = ESpallStimulus::Full;
	E.Size = 128;
	E.Pos = FIntPoint(2 * 70, 2 * 300);
	Panel->ApplyConfirmed(E);
	TestTrue(TEXT("the cut runs on a worker (panels spawned for play are async)"), Panel->HasPendingWork());
	Panel->WaitForWork();
	TestTrue(TEXT("open at the hit"), Panel->IsOpenAt(E.Pos));
	TestFalse(TEXT("solid at the centre"), Panel->IsOpenAt(FIntPoint(2 * 235, 2 * 150)));
	TestEqual(TEXT("one piece of sheet remains"), Panel->GetSheetState(0).Components.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBreachDoorSplitsStuds, "DABTool.Breach.DoorSplitsStuds", DBR::Flags)
bool FDABBreachDoorSplitsStuds::RunTest(const FString& Parameters)
{
	UWorld* World = DBR::NewMap();
	ADABWall* Wall = DBR::DoorWall(World, 0.0, true);
	if (!TestNotNull(TEXT("wall"), Wall)) { return false; }
	const FDABSpallPlan Plan = Wall->ComputeSpallPlan();
	ASpallPanel* Panel = Wall->BreakIntoPanel();
	if (!TestNotNull(TEXT("panel"), Panel) || !TestEqual(TEXT("one opening"), Plan.OpeningsCm.Num(), 1)) { return false; }
	TestTrue(TEXT("the wall hides"), !Wall->Mesh->IsVisible());
	TestEqual(TEXT("... and no longer blocks"), int32(Wall->Mesh->GetCollisionEnabled()), int32(ECollisionEnabled::NoCollision));
	TestTrue(TEXT("BreakIntoPanel twice gives the same panel"), Wall->BreakIntoPanel() == Panel);
	TestEqual(TEXT("the sheet lost exactly the door"), Area(Panel->GetSheetPristine(0)), DBR::ExpectedArea(Plan));
	// DA_Spall_DABWall20: 4 cm studs every 40 cm from 20 cm across 470 cm = 12.
	TestEqual(TEXT("12 studs"), Panel->NumMembers(), 12);
	const FBox2D& Door = Plan.OpeningsCm[0];
	int32 Inside = 0;
	for (int32 m = 0; m < Panel->NumMembers(); ++m)
	{
		const double C = 20.0 + 40.0 * m;
		const bool bInDoor = C - 2.0 >= Door.Min.X && C + 2.0 <= Door.Max.X;
		const int32 Want = bInDoor ? (Door.Min.Y > 0.0 ? 1 : 0) + (Door.Max.Y < Plan.HeightCm ? 1 : 0) : 1;
		Inside += bInDoor ? 1 : 0;
		TestEqual(*FString::Printf(TEXT("stud %d at %.0f cm: pieces"), m, C), Panel->GetMemberInstances(m).Num(), Want);
	}
	TestTrue(TEXT("some studs cross the door (else this test proves nothing)"), Inside >= 2);
	TestEqual(TEXT("instances: one per piece"), Panel->GetSupportComponent()->GetInstanceCount(), 12 + Inside);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBreachTopHeldOnlyUnderACeiling, "DABTool.Breach.TopHeldOnlyUnderACeiling", DBR::Flags)
bool FDABBreachTopHeldOnlyUnderACeiling::RunTest(const FString& Parameters)
{
	// Owner, 2026-10-23: walls are held by their pillars and the floor, the top only under a ceiling.
	UWorld* World = DBR::NewMap();
	ADABWall* Wall = DBR::DoorWall(World, 0.0, false);
	if (!TestNotNull(TEXT("wall"), Wall)) { return false; }
	TestFalse(TEXT("open sky above: the top holds nothing"), Wall->IsTopHeld());
	ASpallPanel* Panel = Wall->BreakIntoPanel();
	if (!TestNotNull(TEXT("panel"), Panel)) { return false; }
	TestTrue(TEXT("held by pillar A"), Panel->Anchors.bMinU);
	TestTrue(TEXT("held by pillar B"), Panel->Anchors.bMaxU);
	TestTrue(TEXT("held by the floor"), Panel->Anchors.bMinV);
	TestFalse(TEXT("not by the top"), Panel->Anchors.bMaxV);

	// A 10 cm slab 10 cm above the wall's 320 cm top, the length of the wall.
	ADABWall* Covered = DBR::DoorWall(World, 2000.0, false);
	AStaticMeshActor* Slab = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(),
		FTransform(FQuat::Identity, FVector(2250.0, 0.0, 335.0), FVector(6.0, 1.0, 0.1)));
	Slab->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	TestTrue(TEXT("a ceiling slab just above: the top holds"), Covered->IsTopHeld());
	ASpallPanel* Under = Covered->BreakIntoPanel();
	TestTrue(TEXT("... and the panel's top edge is held"), Under && Under->Anchors.bMaxV);

	Wall->SpallTopHold = EDABSpallTopHold::Held;
	TestTrue(TEXT("Held overrides the open sky"), Wall->IsTopHeld());
	Covered->SpallTopHold = EDABSpallTopHold::Free;
	TestFalse(TEXT("Free overrides the slab"), Covered->IsTopHeld());
	return true;
}

// ---------------------------------------------------------------------------------------------------
// Baked: a cooked game has no walls, so the bake places the destructible wall's panel in the level
// ---------------------------------------------------------------------------------------------------

namespace DABBreachTest
{
	int32 CountPanels(UWorld* World)
	{
		int32 N = 0;
		for (TActorIterator<ASpallPanel> It(World); It; ++It) { N += IsValid(*It) ? 1 : 0; }
		return N;
	}

	bool HasBodyMesh(const ADABWall* Wall)
	{
		for (const AStaticMeshActor* Baked : DABBake::FindBakedActors(Wall))
		{
			if (Baked->ActorHasTag(TEXT("DAB.BakedPart.Mesh"))) { return true; }
		}
		return false;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBreachBakePlacesPanel, "DABTool.Breach.BakePlacesPanelForDestructibleWall", DBR::Flags)
bool FDABBreachBakePlacesPanel::RunTest(const FString& Parameters)
{
	UWorld* World = DBR::NewMap();
	ADABWall* Wall = DBR::DoorWall(World, 0.0, true);
	if (!TestNotNull(TEXT("wall"), Wall)) { return false; }
	Wall->bDestructible = true;
	const FDABSpallPlan Plan = Wall->ComputeSpallPlan();
	if (!TestEqual(TEXT("the plan has the door"), Plan.OpeningsCm.Num(), 1)) { return false; }

	const FDABBakeResult Result = DABBake::BakeAll(World);
	TestEqual(TEXT("no errors"), Result.Errors.Num(), 0);
	TestEqual(TEXT("one Spall panel"), Result.Panels.Num(), 1);
	ASpallPanel* Panel = DABBake::FindBakedPanel(Wall);
	if (!TestNotNull(TEXT("the wall's baked panel"), Panel)) { return false; }
	TestTrue(TEXT("it is the result's"), Result.Panels.Num() == 1 && Result.Panels[0] == Panel);
	TestEqual(TEXT("the wall's panel id (the same in every world)"), Panel->PanelId, Wall->GetEffectiveSpallPanelId());
	TestTrue(TEXT("tagged as a baked panel"), Panel->ActorHasTag(ADABWall::BakedSpallPanelTag));
	TestTrue(TEXT("its preset"), Panel->Preset == Wall->GetSpallPreset());
	TestEqual(TEXT("width"), double(Panel->WidthCm), Plan.WidthCm, 1e-3);
	TestEqual(TEXT("height"), double(Panel->HeightCm), Plan.HeightCm, 1e-3);
	TestEqual(TEXT("in the wall's place"), Panel->GetActorLocation(), Plan.Transform.GetLocation(), 1e-3f);
	TestTrue(TEXT("turned like it"), Panel->GetActorQuat().Equals(Plan.Transform.GetRotation(), 1e-6));
	if (TestEqual(TEXT("one opening"), Panel->OpeningsCm.Num(), 1))
	{
		TestTrue(TEXT("the door, exactly"), Panel->OpeningsCm[0] == Plan.OpeningsCm[0]);
	}
	TestEqual(TEXT("its sheet lost exactly the door"), Area(Panel->GetSheetPristine(0)), DBR::ExpectedArea(Plan));
	TestTrue(TEXT("held by pillars and floor, not the open sky"), Panel->Anchors.bMinU && Panel->Anchors.bMaxU && Panel->Anchors.bMinV && !Panel->Anchors.bMaxV);
	TestFalse(TEXT("no static mesh of the wall's body"), DBR::HasBodyMesh(Wall));
	TestTrue(TEXT("the wall itself is hidden, like any baked source"), Wall->bHiddenEd);
	TestEqual(TEXT("up to date"), int32(DABBake::GetBakeState(Wall)), int32(EDABBakeState::UpToDate));
	TestEqual(TEXT("a cook would pass (pillars baked too)"), DABBake::CookProblems(World->PersistentLevel).Num(), 0);
	TestTrue(TEXT("selecting the panel selects its wall"), DABBake::SourcesOf({ Panel }).Contains(Wall));

	// Move the door: out of date; a re-bake updates the same panel.
	Wall->InsertionHorizontalOffset = 60.f;
	Wall->Rebuild();
	TestEqual(TEXT("a moved door: out of date"), int32(DABBake::GetBakeState(Wall)), int32(EDABBakeState::OutOfDate));
	TestEqual(TEXT("... and a cook would fail"), DABBake::CookProblems(World->PersistentLevel).Num(), 1);
	DABBake::Bake({ Wall });
	TestTrue(TEXT("re-baked into the same panel"), DABBake::FindBakedPanel(Wall) == Panel);
	TestEqual(TEXT("its door moved with the wall's"), Panel->OpeningsCm.Num() == 1 ? Panel->OpeningsCm[0].Min.X : -1.0,
		Wall->ComputeSpallPlan().OpeningsCm[0].Min.X, 1e-6);
	TestEqual(TEXT("up to date again"), int32(DABBake::GetBakeState(Wall)), int32(EDABBakeState::UpToDate));

	// Not destructible any more: a static mesh of its body stands for it, and the panel goes.
	Wall->bDestructible = false;
	TestEqual(TEXT("no longer destructible: out of date"), int32(DABBake::GetBakeState(Wall)), int32(EDABBakeState::OutOfDate));
	DABBake::Bake({ Wall });
	TestNull(TEXT("the panel went"), DABBake::FindBakedPanel(Wall));
	TestTrue(TEXT("a static mesh of the body came"), DBR::HasBodyMesh(Wall));
	TestEqual(TEXT("up to date"), int32(DABBake::GetBakeState(Wall)), int32(EDABBakeState::UpToDate));

	// Destructible again, then unbaked: nothing baked is left, and the wall shows.
	Wall->bDestructible = true;
	DABBake::Bake({ Wall });
	TestFalse(TEXT("destructible again: the body mesh went"), DBR::HasBodyMesh(Wall));
	TestNotNull(TEXT("... and a panel came"), DABBake::FindBakedPanel(Wall));
	DABBake::Unbake({ Wall });
	TestNull(TEXT("unbaked: no panel"), DABBake::FindBakedPanel(Wall));
	TestFalse(TEXT("the wall shows again"), Wall->bHiddenEd);
	TestEqual(TEXT("not baked"), int32(DABBake::GetBakeState(Wall)), int32(EDABBakeState::NotBaked));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBreachWallTakesOverItsBakedPanel, "DABTool.Breach.WallTakesOverItsBakedPanel", DBR::Flags)
bool FDABBreachWallTakesOverItsBakedPanel::RunTest(const FString& Parameters)
{
	// In play-in-editor a baked level holds both the (hidden) wall and its baked panel: the wall must take the panel
	// over, not spawn a second one with the same id.
	UWorld* World = DBR::NewMap();
	ADABWall* Wall = DBR::DoorWall(World, 0.0, true);
	ADABWall* Unbaked = DBR::DoorWall(World, 2000.0, false);
	if (!TestNotNull(TEXT("walls"), Wall) || !TestNotNull(TEXT("walls"), Unbaked)) { return false; }
	Wall->bDestructible = true;
	DABBake::Bake({ Wall });
	ASpallPanel* Baked = DABBake::FindBakedPanel(Wall);
	if (!TestNotNull(TEXT("baked panel"), Baked)) { return false; }
	TestTrue(TEXT("the wall finds it"), Wall->FindBakedSpallPanel() == Baked);
	const int32 Before = DBR::CountPanels(World);
	TestTrue(TEXT("breaking takes over the baked panel"), Wall->BreakIntoPanel() == Baked);
	TestEqual(TEXT("no second panel"), DBR::CountPanels(World), Before);
	TestTrue(TEXT("the wall hides"), !Wall->Mesh->IsVisible());
	// A wall with no baked panel still spawns its own, even next to one with a different id.
	TestNull(TEXT("the unbaked wall has no baked panel"), Unbaked->FindBakedSpallPanel());
	ASpallPanel* Own = Unbaked->BreakIntoPanel();
	TestTrue(TEXT("it spawns its own"), Own && Own != Baked);
	TestEqual(TEXT("one more panel"), DBR::CountPanels(World), Before + 1);
	return true;
}

// ---------------------------------------------------------------------------------------------------
// In play: the wall becomes a panel, keeps its id, and a shot goes through it
// ---------------------------------------------------------------------------------------------------

namespace DABBreachTest
{
	constexpr double X0 = 3000.0;   // away from the origin, where PIE puts the player's own pawn

	struct FPlayState
	{
		int32 EditorId = 0;
		int64 WantArea = 0;
		int32 Frames = 0;
		int32 PlayFrames = 0;
		int32 Phase = 0;
		TWeakObjectPtr<ASpallPanel> Panel;
		FVector From, To;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBreachWallBecomesPanelInPIE, "DABTool.Breach.WallBecomesPanelInPIE", DBR::Flags)
bool FDABBreachWallBecomesPanelInPIE::RunTest(const FString& Parameters)
{
	const TSharedRef<DBR::FPlayState> State = MakeShared<DBR::FPlayState>();
	UWorld* World = DBR::NewMap();
	ADABColumn* B = nullptr;
	ADABWall* Breakable = DBR::DoorWall(World, DBR::X0, true, &B);
	ADABColumn* C = DBR::Column(World, DBR::X0 + 500.0, 400.0);
	UDABBuilderSubsystem::Get(World)->Link(B, C);
	ADABWall* Solid = UDABBuilderSubsystem::Get(World)->FindWall(B, C);
	if (!TestNotNull(TEXT("walls"), Breakable) || !TestNotNull(TEXT("second wall"), Solid)) { return false; }
	Breakable->bDestructible = true;
	State->EditorId = Breakable->GetEffectiveSpallPanelId();
	State->WantArea = DBR::ExpectedArea(Breakable->ComputeSpallPlan());
	// A shot 120 cm beside the door's centre, 150 cm up, straight through the wall from its +Y side.
	State->From = FVector(DBR::X0 + 250.0 + 120.0, 200.0, 150.0);
	State->To = FVector(DBR::X0 + 250.0 + 120.0, -200.0, 150.0);

	ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]() -> bool
	{
		UWorld* Play = GEditor ? GEditor->PlayWorld.Get() : nullptr;
		if (!Play || !Play->HasBegunPlay())
		{
			if (++State->Frames > 1200) { AddError(TEXT("PIE did not start")); return true; }
			return false;
		}
		auto Trace = [Play, State](FHitResult& Hit)
		{
			return Play->LineTraceSingleByChannel(Hit, State->From, State->To, ECC_Visibility, FCollisionQueryParams(SCENE_QUERY_STAT(DABBreach), true));
		};
		if (State->Phase == 0)
		{
			// Let async collision cooking land.
			if (++State->PlayFrames < 10) { return false; }
			int32 Panels = 0, Walls = 0;
			ADABWall* PlayBreakable = nullptr;
			ADABWall* PlaySolid = nullptr;
			for (TActorIterator<ASpallPanel> It(Play); It; ++It) { ++Panels; }
			for (TActorIterator<ADABWall> It(Play); It; ++It)
			{
				++Walls;
				(It->bDestructible ? PlayBreakable : PlaySolid) = *It;
			}
			TestEqual(TEXT("two walls in play"), Walls, 2);
			TestEqual(TEXT("one panel: only the destructible wall became one"), Panels, 1);
			if (!TestNotNull(TEXT("the destructible wall"), PlayBreakable) || !TestNotNull(TEXT("its panel"), PlayBreakable->SpallPanel.Get()))
			{
				return true;
			}
			ASpallPanel* Panel = PlayBreakable->SpallPanel;
			State->Panel = Panel;
			TestEqual(TEXT("the panel's id is the editor wall's (same on every machine)"), Panel->PanelId, State->EditorId);
			TestFalse(TEXT("the destructible wall no longer shows"), PlayBreakable->Mesh->IsVisible());
			TestEqual(TEXT("... nor blocks"), int32(PlayBreakable->Mesh->GetCollisionEnabled()), int32(ECollisionEnabled::NoCollision));
			TestTrue(TEXT("the other wall still blocks"), PlaySolid && PlaySolid->Mesh->GetCollisionEnabled() != ECollisionEnabled::NoCollision);
			TestEqual(TEXT("the door is cut, exactly"), Area(Panel->GetSheetPristine(0)), State->WantArea);
			FHitResult Hit;
			const bool bHit = Trace(Hit);
			TestTrue(TEXT("the shot hits the panel"), bHit && ASpallPanel::FromSheetComponent(Hit.GetComponent()) == Panel);
			if (bHit)
			{
				TestTrue(TEXT("ApplyHit takes it"), USpallGameplayLibrary::ApplyHit(Hit, ESpallStimulus::Full, 128, State->To - State->From, nullptr));
				Panel->WaitForWork();
				const FIntPoint UV = Panel->WorldToPanelUV(Hit.ImpactPoint);
				TestTrue(TEXT("open there now"), Panel->IsOpenAt(UV));
			}
			State->Phase = 1;
			State->Frames = 0;
			return false;
		}
		// Phase 1: a few frames for the new collision to cook, then the same shot passes.
		if (++State->Frames < 15) { return false; }
		FHitResult Hit;
		const bool bHit = Trace(Hit);
		const bool bOnPanel = bHit && Hit.GetActor() == State->Panel.Get();
		TestFalse(TEXT("the same shot now passes through the hole"), bOnPanel);
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
	return true;
}

#endif
