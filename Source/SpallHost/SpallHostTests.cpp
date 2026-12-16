// Spall.Host.PoC.*: the proof of concept end to end (tasks/poc.md P12). The level Tools/make_content.ps1 builds loads with
// working panels, and in play-in-editor the showcase pawn breaks DABToolBreach walls and every kind of panel.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Components/DynamicMeshComponent.h"
#include "DABWall.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/WorldSettings.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "SpallDebris.h"
#include "SpallGameplayLibrary.h"
#include "UObject/UObjectIterator.h"
#include "SpallGeometry.h"
#include "SpallPanel.h"
#include "SpallMaterial.h"
#include "SpallPanelPreset.h"
#include "SpallSubsystem.h"
#include "Math/RandomStream.h"
#include "ActorFactories/ActorFactory.h"
#include "Builders/CubeBuilder.h"
#include "NavigationSystem.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "SpallTestPawn.h"
#include "Tests/AutomationEditorCommon.h"

namespace SpallHostTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
	const TCHAR* Level = TEXT("/Game/Maps/L_PoC");

	/** The free-standing panel with this preset (by asset name suffix), or null. */
	ASpallPanel* Gallery(UWorld* World, const TCHAR* PresetName)
	{
		for (TActorIterator<ASpallPanel> It(World); It; ++It)
		{
			if (!It->GetOwner() && It->Preset && It->Preset->GetName() == FString::Printf(TEXT("DA_Spall_%s"), PresetName)) { return *It; }
		}
		return nullptr;
	}

	/** Every component on the actor that draws a sheet: tile meshes, whole-sheet boxes, tile instances. */
	int32 SheetComponents(const AActor* Actor)
	{
		TInlineComponentArray<UPrimitiveComponent*> Parts(Actor);
		int32 N = 0;
		for (const UPrimitiveComponent* C : Parts) { N += ASpallPanel::FromSheetComponent(C) ? 1 : 0; }
		return N;
	}

	/** Each sheet drawn exactly once over all of itself: boxes, instances and mesh faces add up to twice its area (both
	 *  faces), to 0.1%. */
	bool SheetsDrawnExactly(const ASpallPanel* Panel)
	{
		for (int32 s = 0; s < Panel->NumSheetLayers(); ++s)
		{
			const double Want = 2.0 * double(Spall::Geo::Area(Panel->GetSheetState(s))) * 1e-4;  // geometry units are 0.1 mm
			if (FMath::Abs(Panel->GetDrawnFaceAreaCm2(s) - Want) > 1e-3 * Want) { return false; }
		}
		return Panel->NumSheetLayers() > 0;
	}

	struct FPlay
	{
		int32 Frames = 0;
		int32 PlayFrames = 0;
	};
}

namespace SHT = SpallHostTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallHostLevelIsBuilt, "Spall.Host.PoC.LevelIsBuilt", SHT::Flags)
bool FSpallHostLevelIsBuilt::RunTest(const FString& Parameters)
{
	UWorld* World = UEditorLoadingAndSavingUtils::LoadMap(SHT::Level);
	if (!TestNotNull(TEXT("L_PoC loads (Tools/make_content.ps1 builds it)"), World)) { return false; }
	int32 Walls = 0, Breakable = 0, Starts = 0;
	for (TActorIterator<ADABWall> It(World); It; ++It) { ++Walls; Breakable += It->bDestructible ? 1 : 0; }
	for (TActorIterator<APlayerStart> It(World); It; ++It) { ++Starts; }
	TestEqual(TEXT("four DAB walls"), Walls, 4);
	TestEqual(TEXT("three of them destructible"), Breakable, 3);
	TestEqual(TEXT("four player starts (a respawn picks a free one)"), Starts, 4);
	TestTrue(TEXT("the level plays with the showcase game mode"), World->GetWorldSettings()->DefaultGameMode == ASpallTestGameMode::StaticClass());
	for (const TCHAR* Name : {TEXT("StudWall"), TEXT("Plank"), TEXT("Plywood"), TEXT("Glass"), TEXT("Metal")})
	{
		ASpallPanel* Panel = SHT::Gallery(World, Name);
		if (!TestNotNull(*FString::Printf(TEXT("gallery panel %s"), Name), Panel)) { continue; }
		// Meshes are transient: a loaded panel must have rebuilt them itself, once, and draw every sheet exactly once.
		TestEqual(*FString::Printf(TEXT("%s: only its own sheet components"), Name), SHT::SheetComponents(Panel), Panel->NumSheetComponents());
		TestTrue(*FString::Printf(TEXT("%s: every sheet drawn exactly once"), Name), SHT::SheetsDrawnExactly(Panel));
		TestTrue(*FString::Printf(TEXT("%s: free-standing, held by the floor only"), Name),
			Panel->Anchors.bMinV && !Panel->Anchors.bMaxV && !Panel->Anchors.bMinU && !Panel->Anchors.bMaxU);
		TestNotEqual(*FString::Printf(TEXT("%s: saved id"), Name), Panel->PanelId, 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallHostPawnBreaksWallsInPIE, "Spall.Host.PoC.PawnBreaksWallsInPIE", SHT::Flags)
bool FSpallHostPawnBreaksWallsInPIE::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("L_PoC loads"), UEditorLoadingAndSavingUtils::LoadMap(SHT::Level))) { return false; }
	const TSharedRef<SHT::FPlay> State = MakeShared<SHT::FPlay>();
	ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]() -> bool
	{
		UWorld* Play = GEditor ? GEditor->PlayWorld.Get() : nullptr;
		if (!Play || !Play->HasBegunPlay())
		{
			if (++State->Frames > 1200) { AddError(TEXT("PIE did not start")); return true; }
			return false;
		}
		if (++State->PlayFrames < 15) { return false; }  // async collision cooks land

		APlayerController* PC = Play->GetFirstPlayerController();
		ASpallTestPawn* Pawn = PC ? Cast<ASpallTestPawn>(PC->GetPawn()) : nullptr;
		if (!TestNotNull(TEXT("the player is the showcase pawn"), Pawn)) { return true; }
		int32 Panels = 0, Doubled = 0;
		for (TActorIterator<ASpallPanel> It(Play); It; ++It)
		{
			++Panels;
			Doubled += SHT::SheetComponents(*It) != It->NumSheetComponents() || !SHT::SheetsDrawnExactly(*It) ? 1 : 0;
		}
		TestEqual(TEXT("eight panels: five in the gallery, three walls"), Panels, 8);
		TestEqual(TEXT("no panel carries stray meshes from the editor copy"), Doubled, 0);

		auto Aim = [Pawn, PC](const FVector& Target)
		{
			FVector Eyes;
			FRotator Unused;
			Pawn->GetActorEyesViewPoint(Eyes, Unused);
			PC->SetControlRotation((Target - Eyes).Rotation());
		};
		auto Under = [Pawn](FHitResult& Hit) { return Pawn->TraceView(Hit); };

		// 1. The front wall, 2 m beside its door: a full hit opens it.
		ADABWall* Front = nullptr;
		for (TActorIterator<ADABWall> It(Play); It; ++It) { if (It->bDestructible && It->bHasInsertion && It->InsertionPreset == TEXT("Door")) { Front = *It; } }
		if (TestNotNull(TEXT("the front wall"), Front) && TestNotNull(TEXT("... became a panel"), Front->SpallPanel.Get()))
		{
			ASpallPanel* Panel = Front->SpallPanel;
			Aim(FVector(-10.0, 200.0, 150.0));
			FHitResult Hit;
			TestTrue(TEXT("the crosshair is on the front wall's panel"), Under(Hit) && Hit.GetActor() == Panel);
			TestTrue(TEXT("RMB: a full hit lands"), Pawn->Fire(ESpallStimulus::Full));
			Panel->WaitForWork();
			TestTrue(TEXT("the wall is open there"), Panel->IsOpenAt(Panel->WorldToPanelUV(Hit.ImpactPoint)));
			TestFalse(TEXT("the HUD line says so"), Pawn->LastAction.IsEmpty());
		}
		// 2. Glass: a low hit holes it (owner, first playtest: it used to vanish at the first shot); a full hit clears it.
		if (ASpallPanel* Glass = SHT::Gallery(Play, TEXT("Glass")))
		{
			Aim(Glass->PanelUVToWorld(FIntPoint(200, 250), 0.f));
			TestTrue(TEXT("glass takes a low hit"), Pawn->Fire(ESpallStimulus::Low));
			Glass->WaitForWork();
			TestEqual(TEXT("the pane stays"), Glass->GetSheetState(0).Components.Num(), 1);
			TestTrue(TEXT("with a hole where it was hit"), Glass->IsOpenAt(FIntPoint(200, 250)));
			Aim(Glass->PanelUVToWorld(FIntPoint(120, 300), 0.f));
			TestTrue(TEXT("glass takes a full hit"), Pawn->Fire(ESpallStimulus::Full));
			Glass->WaitForWork();
			TestEqual(TEXT("a full hit clears the pane"), Glass->GetSheetState(0).Components.Num(), 0);
		}
		// 3. Metal: hits land and change nothing.
		if (ASpallPanel* Metal = SHT::Gallery(Play, TEXT("Metal")))
		{
			const uint64 Before = Metal->GetStateHash();
			Aim(Metal->PanelUVToWorld(FIntPoint(200, 250), 0.f));
			TestTrue(TEXT("metal is hit"), Pawn->Fire(ESpallStimulus::Full));
			Metal->WaitForWork();
			TestEqual(TEXT("metal is unchanged"), Metal->GetStateHash(), Before);
		}
		// 4. The stud wall: a charge blows a hole and breaks studs.
		if (ASpallPanel* Studs = SHT::Gallery(Play, TEXT("StudWall")))
		{
			Aim(Studs->PanelUVToWorld(FIntPoint(300, 300), 0.f));
			TestTrue(TEXT("F: the charge reaches the stud wall"), Pawn->Explode() >= 1);
			Studs->WaitForWork();
			TestTrue(TEXT("open at the centre"), Studs->IsOpenAt(FIntPoint(300, 300)));
			int32 Broken = 0;
			for (int32 m = 0; m < Studs->NumMembers(); ++m) { Broken += Studs->IsMemberBroken(m) ? 1 : 0; }
			TestTrue(TEXT("studs broke"), Broken >= 2);
		}
		// 5. Melee needs to be close.
		TestFalse(TEXT("V from across the yard does nothing"), Pawn->Melee());
		// 6. Planks: a full hit splinters them (owner, first playtest: "planks react only for melee").
		if (ASpallPanel* Plank = SHT::Gallery(Play, TEXT("Plank")))
		{
			const uint64 Before = Plank->GetStateHash();
			Aim(Plank->PanelUVToWorld(FIntPoint(200, 250), 0.f));
			TestTrue(TEXT("RMB: the plank is hit"), Pawn->Fire(ESpallStimulus::Full));
			Plank->WaitForWork();
			TestNotEqual(TEXT("a full hit changes the plank"), Plank->GetStateHash(), Before);
			const uint64 AfterFull = Plank->GetStateHash();
			Aim(Plank->PanelUVToWorld(FIntPoint(120, 120), 0.f));
			TestTrue(TEXT("LMB: the plank is hit"), Pawn->Fire(ESpallStimulus::Medium));
			Plank->WaitForWork();
			TestNotEqual(TEXT("a medium hit changes the plank"), Plank->GetStateHash(), AfterFull);
		}
		// 7. H: a hard breach opens the plywood panel where the crosshair is.
		if (ASpallPanel* Plywood = SHT::Gallery(Play, TEXT("Plywood")))
		{
			Aim(Plywood->PanelUVToWorld(FIntPoint(200, 300), 0.f));
			TestTrue(TEXT("H: the hard breach reaches the plywood"), Pawn->HardBreach() >= 1);
			Plywood->WaitForWork();
			TestTrue(TEXT("open where it was set"), Plywood->IsOpenAt(FIntPoint(200, 300)));
			TestTrue(TEXT("the HUD line names it"), Pawn->LastAction.StartsWith(TEXT("Hard breach")));
		}
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// The navmesh follows a cut (SPEC-spall-gameplay "Navigation", T21): a 6 x 6 m plywood floor 2 m up in a new map with a
// dynamic navmesh (the host's RuntimeGeneration=Dynamic); after a hard breach at its centre the navmesh has no polygon
// there and still has one 2.2 m aside. The tiles cook their collision asynchronously, as in a game.
// ---------------------------------------------------------------------------------------------------------------------

namespace SpallHostTest
{
	struct FNav
	{
		int32 Frames = 0;
		int32 Phase = 0;
		int32 PhaseFrames = 0;
		int32 UpdatesBefore = 0;
		TWeakObjectPtr<ASpallPanel> Floor;
	};

	UNavigationSystemV1* Nav(UWorld* World) { return FNavigationSystem::GetCurrent<UNavigationSystemV1>(World); }

	bool OnNavmesh(UWorld* World, const FVector& Point)
	{
		FNavLocation Out;
		UNavigationSystemV1* N = Nav(World);
		return N && N->ProjectPointToNavigation(Point + FVector(0.0, 0.0, 5.0), Out, FVector(20.0, 20.0, 50.0));
	}

	bool NavBusy(UWorld* World)
	{
		UNavigationSystemV1* N = Nav(World);
		return !N || !N->GetDefaultNavDataInstance() || N->IsNavigationBuildInProgress();
	}

	int32 NavUpdates(const ASpallPanel* Panel)
	{
		int32 Sum = 0;
		TInlineComponentArray<USpallLayerComponent*> Layers(Panel);
		for (const USpallLayerComponent* L : Layers) { Sum += L->NumNavigationUpdates; }
		return Sum;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallHostNavRebuildsAfterCut, "Spall.Host.PoC.NavRebuildsAfterCut", SHT::Flags)
bool FSpallHostNavRebuildsAfterCut::RunTest(const FString& Parameters)
{
	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	if (!TestNotNull(TEXT("a new map"), World)) { return false; }
	USpallPanelPreset* Plywood = LoadObject<USpallPanelPreset>(nullptr, TEXT("/Spall/Presets/DA_Spall_Plywood.DA_Spall_Plywood"));
	if (!TestNotNull(TEXT("the plywood preset (make_content.ps1)"), Plywood)) { return false; }
	// Lying flat with its front face up, its corner at (0, 0, 200).
	FRotator Flat(0.0, 0.0, 90.0);
	if (FRotationMatrix(Flat).GetScaledAxis(EAxis::Y).Z < 0.0) { Flat.Roll = -90.0; }
	const FTransform At(Flat, FVector(0.0, 0.0, 200.0));
	ASpallPanel* Floor = World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), At);
	Floor->WidthCm = 600.f;
	Floor->HeightCm = 600.f;
	Floor->Preset = Plywood;
	Floor->FinishSpawning(At);
	TestTrue(TEXT("the floor faces up"), Floor->PanelNormal().Z > 0.99);
	ANavMeshBoundsVolume* Bounds = World->SpawnActor<ANavMeshBoundsVolume>(Floor->PanelUVToWorld(FIntPoint(600, 600), 0.f), FRotator::ZeroRotator);
	UCubeBuilder* Cube = NewObject<UCubeBuilder>();
	Cube->X = 1000.f;
	Cube->Y = 1000.f;
	Cube->Z = 400.f;
	UActorFactory::CreateBrushForVolumeActor(Bounds, Cube);

	const TSharedRef<SHT::FNav> State = MakeShared<SHT::FNav>();
	ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]() -> bool
	{
		UWorld* Play = GEditor ? GEditor->PlayWorld.Get() : nullptr;
		if (!Play || !Play->HasBegunPlay())
		{
			if (++State->Frames > 1200) { AddError(TEXT("PIE did not start")); return true; }
			return false;
		}
		if (State->Phase == 0)
		{
			for (TActorIterator<ASpallPanel> It(Play); It; ++It) { State->Floor = *It; }
			if (!TestTrue(TEXT("the floor panel plays"), State->Floor.IsValid())) { return true; }
			State->Phase = 1;
			return false;
		}
		ASpallPanel* Floor = State->Floor.Get();
		if (!Floor) { AddError(TEXT("the floor vanished")); return true; }
		const FVector Centre = Floor->PanelUVToWorld(FIntPoint(600, 600), 0.f);
		const FVector Aside = Floor->PanelUVToWorld(FIntPoint(600 + 440, 600), 0.f);  // 220 cm along the floor
		++State->PhaseFrames;
		if (State->Phase == 1)
		{
			// The navmesh is built over the floor (at play start, dynamically).
			if (SHT::NavBusy(Play) || !SHT::OnNavmesh(Play, Centre))
			{
				if (State->PhaseFrames > 1200) { AddError(TEXT("no navmesh over the floor after 1200 frames")); return true; }
				return false;
			}
			TestTrue(TEXT("before: navmesh 2.2 m aside too"), SHT::OnNavmesh(Play, Aside));
			State->UpdatesBefore = SHT::NavUpdates(Floor);
			TestEqual(TEXT("a hard breach 10 cm above the centre reaches the floor"),
				USpallGameplayLibrary::ApplyExplosion(Play, Centre + Floor->PanelNormal() * 10.0, 100.f, ESpallStimulus::HardBreach, nullptr), 1);
			Floor->WaitForWork();
			TestTrue(TEXT("open at the centre"), Floor->IsOpenAt(FIntPoint(600, 600)));
			State->Phase = 2;
			State->PhaseFrames = 0;
			return false;
		}
		// Wait for the collision cooks and the tile rebuilds (bounded), then measure.
		if (State->PhaseFrames < 10 || SHT::NavBusy(Play) || (SHT::OnNavmesh(Play, Centre) && State->PhaseFrames < 600)) { return false; }
		AddInfo(FString::Printf(TEXT("navmesh settled %d frames after the cut; navmesh refreshes %d before it, %d after"), State->PhaseFrames,
			State->UpdatesBefore, SHT::NavUpdates(Floor) - State->UpdatesBefore));
		TestTrue(TEXT("the cut tiles told the navmesh once their collision landed"), SHT::NavUpdates(Floor) > State->UpdatesBefore);
		TestFalse(TEXT("after: no navmesh at the hole's centre"), SHT::OnNavmesh(Play, Centre));
		TestTrue(TEXT("after: navmesh 2.2 m aside still"), SHT::OnNavmesh(Play, Aside));
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
	// Leave the scratch map unsaved.
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([]() { FAutomationEditorCommonUtils::CreateNewMap(); return true; }));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// A semi-breachable floor is never passable (SPEC-spall-panel Spall.Collision.SemiBreachableFloorNeverPassable, T13):
// two 3 x 3 m floors 2 m up, one on wooden joists (DA_Spall_Floor), one on metal joists (DA_Spall_SemiFloor), a
// character standing on each. 50 hard breaches each at the same seeded spots: the wooden floor drops its character,
// the metal one keeps it on top and IsPassable stays false.
// ---------------------------------------------------------------------------------------------------------------------

namespace SpallHostTest
{
	struct FFloors
	{
		int32 Frames = 0;
		int32 Phase = 0;
		int32 PhaseFrames = 0;
		TWeakObjectPtr<ASpallPanel> Wood, Metal;
		TWeakObjectPtr<ACharacter> OnWood, OnMetal;
	};

	ASpallPanel* LayFloor(UWorld* World, const TCHAR* Preset, const FVector& Corner)
	{
		USpallPanelPreset* P = LoadObject<USpallPanelPreset>(nullptr, *FString::Printf(TEXT("/Spall/Presets/DA_Spall_%s.DA_Spall_%s"), Preset, Preset));
		if (!P) { return nullptr; }
		FRotator Flat(0.0, 0.0, 90.0);
		if (FRotationMatrix(Flat).GetScaledAxis(EAxis::Y).Z < 0.0) { Flat.Roll = -90.0; }
		const FTransform At(Flat, Corner);
		ASpallPanel* Floor = World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), At);
		Floor->WidthCm = 300.f;
		Floor->HeightCm = 300.f;
		Floor->Preset = P;
		Floor->FinishSpawning(At);
		return Floor;
	}

	ACharacter* StandOn(UWorld* World, const ASpallPanel* Floor)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ACharacter* C = World->SpawnActor<ACharacter>(ACharacter::StaticClass(), Floor->PanelUVToWorld(FIntPoint(300, 300), 0.f) + FVector(0.0, 0.0, 120.0), FRotator::ZeroRotator, Params);
		if (C)
		{
			C->GetCharacterMovement()->bRunPhysicsWithNoController = true;
			C->GetCharacterMovement()->SetDefaultMovementMode();
		}
		return C;
	}

	void FiftyBreaches(ASpallPanel* Floor)
	{
		FRandomStream Rng(5150);
		for (int32 i = 0; i < 50; ++i)
		{
			FSpallEvent E;
			E.PanelId = Floor->PanelId;
			E.Type = ESpallEventType::Radial;
			E.Stimulus = ESpallStimulus::HardBreach;
			E.Pos = FIntPoint(Rng.RandRange(0, 600), Rng.RandRange(0, 600));
			E.Size = 50;                  // 100 cm
			E.SupportBreakMask = 0xFFFF;  // every joist in reach, as far as its material allows
			Floor->ApplyConfirmed(E);
		}
		Floor->WaitForWork();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallHostSemiBreachableFloorNeverPassable, "Spall.Host.PoC.SemiBreachableFloorNeverPassable", SHT::Flags)
bool FSpallHostSemiBreachableFloorNeverPassable::RunTest(const FString& Parameters)
{
	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	if (!TestNotNull(TEXT("a new map"), World)) { return false; }
	TestNotNull(TEXT("DA_Spall_Floor (make_content.ps1)"), SHT::LayFloor(World, TEXT("Floor"), FVector(0.0, 0.0, 200.0)));
	TestNotNull(TEXT("DA_Spall_SemiFloor (make_content.ps1)"), SHT::LayFloor(World, TEXT("SemiFloor"), FVector(1000.0, 0.0, 200.0)));
	const TSharedRef<SHT::FFloors> State = MakeShared<SHT::FFloors>();
	ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]() -> bool
	{
		UWorld* Play = GEditor ? GEditor->PlayWorld.Get() : nullptr;
		if (!Play || !Play->HasBegunPlay())
		{
			if (++State->Frames > 1200) { AddError(TEXT("PIE did not start")); return true; }
			return false;
		}
		++State->PhaseFrames;
		if (State->Phase == 0)
		{
			if (State->PhaseFrames < 15) { return false; }  // collision cooks land
			for (TActorIterator<ASpallPanel> It(Play); It; ++It)
			{
				(It->Preset && It->Preset->GetName() == TEXT("DA_Spall_SemiFloor") ? State->Metal : State->Wood) = *It;
			}
			if (!TestTrue(TEXT("both floors play"), State->Wood.IsValid() && State->Metal.IsValid())) { return true; }
			State->OnWood = SHT::StandOn(Play, State->Wood.Get());
			State->OnMetal = SHT::StandOn(Play, State->Metal.Get());
			State->Phase = 1;
			State->PhaseFrames = 0;
			return false;
		}
		ASpallPanel* Wood = State->Wood.Get();
		ASpallPanel* Metal = State->Metal.Get();
		ACharacter* OnWood = State->OnWood.Get();
		ACharacter* OnMetal = State->OnMetal.Get();
		if (!Wood || !Metal || !OnWood || !OnMetal) { AddError(TEXT("a floor or a character vanished")); return true; }
		if (State->Phase == 1)
		{
			if (State->PhaseFrames < 60) { return false; }  // they land
			TestTrue(*FString::Printf(TEXT("before: a character stands on the wooden floor (z %.0f)"), OnWood->GetActorLocation().Z), OnWood->GetActorLocation().Z > 250.0);
			TestTrue(*FString::Printf(TEXT("before: one on the metal floor (z %.0f)"), OnMetal->GetActorLocation().Z), OnMetal->GetActorLocation().Z > 250.0);
			SHT::FiftyBreaches(Wood);
			SHT::FiftyBreaches(Metal);
			State->Phase = 2;
			State->PhaseFrames = 0;
			return false;
		}
		if (State->PhaseFrames < 120) { return false; }  // cooks land, bodies fall
		int32 BrokenWood = 0, BrokenMetal = 0;
		for (int32 m = 0; m < Wood->NumMembers(); ++m) { BrokenWood += Wood->IsMemberBroken(m) ? 1 : 0; }
		for (int32 m = 0; m < Metal->NumMembers(); ++m) { BrokenMetal += Metal->IsMemberBroken(m) ? 1 : 0; }
		AddInfo(FString::Printf(TEXT("after 50 breaches: wooden joists broken %d of %d, metal %d of %d; characters at z %.0f (wood), %.0f (metal)"),
			BrokenWood, Wood->NumMembers(), BrokenMetal, Metal->NumMembers(), OnWood->GetActorLocation().Z, OnMetal->GetActorLocation().Z));
		TestEqual(TEXT("no metal joist broke"), BrokenMetal, 0);
		TestTrue(TEXT("the wooden floor is passable"), Wood->IsPassable(70.f, 70.f));
		TestFalse(TEXT("the semi-breachable floor is not"), Metal->IsPassable(70.f, 70.f));
		TestTrue(TEXT("the wooden floor's character fell through"), OnWood->GetActorLocation().Z < 150.0);
		TestTrue(TEXT("the metal floor's character is still on top"), OnMetal->GetActorLocation().Z > 200.0);
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([]() { FAutomationEditorCommonUtils::CreateNewMap(); return true; }));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// The test range (T14, SPEC-spall-editor ShowcaseLevelHasThePanels): seven panels in the five materials, the floors flat
// over pits, the beam in front of the stud wall doing its job.
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallHostShowcaseHasThePanels, "Spall.Host.Showcase.LevelHasThePanels", SHT::Flags)
bool FSpallHostShowcaseHasThePanels::RunTest(const FString& Parameters)
{
	UWorld* World = UEditorLoadingAndSavingUtils::LoadMap(TEXT("/Game/Maps/L_Showcase"));
	if (!TestNotNull(TEXT("L_Showcase loads (make_content.ps1 builds it)"), World)) { return false; }
	TMap<FString, ASpallPanel*> ByPreset;
	int32 Panels = 0;
	for (TActorIterator<ASpallPanel> It(World); It; ++It)
	{
		++Panels;
		if (It->Preset) { ByPreset.Add(It->Preset->GetName().Replace(TEXT("DA_Spall_"), TEXT("")), *It); }
	}
	TestEqual(TEXT("seven panels"), Panels, 7);
	TSet<USpallMaterial*> Materials;
	for (const TCHAR* Name : {TEXT("StudWall"), TEXT("Plank"), TEXT("Glass"), TEXT("Metal"), TEXT("Floor"), TEXT("SemiFloor"), TEXT("Plywood")})
	{
		ASpallPanel* const* Found = ByPreset.Find(Name);
		if (!TestNotNull(*FString::Printf(TEXT("a %s panel"), Name), Found)) { continue; }
		ASpallPanel* P = *Found;
		TestEqual(*FString::Printf(TEXT("%s: only its own sheet components"), Name), SHT::SheetComponents(P), P->NumSheetComponents());
		TestTrue(*FString::Printf(TEXT("%s: every sheet drawn exactly once"), Name), SHT::SheetsDrawnExactly(P));
		for (const FSpallLayerDef& L : P->Preset->Layers) { Materials.Add(L.Material); }
		const bool bFlat = FString(Name) == TEXT("Floor") || FString(Name) == TEXT("SemiFloor") || FString(Name) == TEXT("Plywood");
		if (bFlat)
		{
			TestTrue(*FString::Printf(TEXT("%s lies flat, face up"), Name), P->PanelNormal().Z > 0.99);
			TestEqual(*FString::Printf(TEXT("%s: top level with the ground"), Name), P->PanelUVToWorld(FIntPoint(0, 0), 0.f).Z, 0.0, 0.5);
			TestTrue(*FString::Printf(TEXT("%s: held on all four edges"), Name), P->Anchors.bMinU && P->Anchors.bMaxU && P->Anchors.bMinV && P->Anchors.bMaxV);
			// A pit under it: straight down from just under the panel's centre, past its layers, the first hit is 40 cm down.
			const FVector Centre = P->PanelUVToWorld(FIntPoint(FMath::RoundToInt(P->WidthCm), FMath::RoundToInt(P->HeightCm)), 0.f);
			FHitResult Hit;
			FCollisionQueryParams Q(SCENE_QUERY_STAT(SpallShowcase), false, P);
			const bool bHit = World->LineTraceSingleByChannel(Hit, Centre - FVector(0.0, 0.0, 30.0), Centre - FVector(0.0, 0.0, 200.0), ECC_Visibility, Q);
			TestTrue(*FString::Printf(TEXT("%s: over a pit 40 cm deep"), Name), bHit && FMath::Abs(Hit.ImpactPoint.Z + 40.0) < 1.0);
		}
		else
		{
			TestTrue(*FString::Printf(TEXT("%s stands"), Name), FMath::Abs(P->PanelNormal().Z) < 0.01);
			TestTrue(*FString::Printf(TEXT("%s: free-standing, held by the floor only"), Name), P->Anchors.bMinV && !P->Anchors.bMaxV && !P->Anchors.bMinU && !P->Anchors.bMaxU);
		}
	}
	TestEqual(TEXT("the five materials"), Materials.Num(), 5);
	// The blocker beam in front of the stud wall: a charge on the player's side of it spares the wall; one beside it
	// does not.
	AActor* Beam = nullptr;
	int32 Starts = 0;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		if (It->ActorHasTag(TEXT("Spall.Blocker"))) { Beam = *It; }
		Starts += It->IsA<APlayerStart>() ? 1 : 0;
	}
	TestEqual(TEXT("four player starts (a respawn picks a free one)"), Starts, 4);
	TestTrue(TEXT("the level plays with the showcase game mode"), World->GetWorldSettings()->DefaultGameMode == ASpallTestGameMode::StaticClass());
	ASpallPanel* const* Stud = ByPreset.Find(TEXT("StudWall"));
	if (TestNotNull(TEXT("a blocker beam"), Beam) && Stud)
	{
		const FVector B = Beam->GetActorLocation();
		FSpallEvent E;
		TestFalse(TEXT("a charge behind the beam spares the wall"),
			USpallGameplayLibrary::ResolveExplosion(**Stud, FVector(B.X - 60.0, B.Y, 150.0), 150.f, ESpallStimulus::ExplosionLarge, E));
		TestTrue(TEXT("a charge clear of the beam reaches it"),
			USpallGameplayLibrary::ResolveExplosion(**Stud, FVector(B.X - 60.0, B.Y - 400.0, 150.0), 300.f, ESpallStimulus::ExplosionLarge, E));
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// A character is stopped by an intact wall and walks through the hole a charge makes (SPEC-spall-panel
// Spall.Collision.CharacterBlockedThenWalksThrough, on the PoC level; owner, first playtest: "can pass freely")
// ---------------------------------------------------------------------------------------------------------------------

namespace SpallHostTest
{
	struct FWalk
	{
		int32 Frames = 0;
		int32 PlayFrames = 0;
		int32 Phase = 0;
		double PhaseStart = 0.0;
		TWeakObjectPtr<ACharacter> Walker;
		TWeakObjectPtr<ASpallPanel> Wall;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallHostCharacterBlockedThenWalksThrough, "Spall.Host.PoC.CharacterBlockedThenWalksThrough", SHT::Flags)
bool FSpallHostCharacterBlockedThenWalksThrough::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("L_PoC loads"), UEditorLoadingAndSavingUtils::LoadMap(SHT::Level))) { return false; }
	const TSharedRef<SHT::FWalk> State = MakeShared<SHT::FWalk>();
	ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]() -> bool
	{
		UWorld* Play = GEditor ? GEditor->PlayWorld.Get() : nullptr;
		if (!Play || !Play->HasBegunPlay())
		{
			if (++State->Frames > 1200) { AddError(TEXT("PIE did not start")); return true; }
			return false;
		}
		if (State->Phase == 0)
		{
			if (++State->PlayFrames < 15) { return false; }  // collision cooks land
			// The front wall of the room (its door at world y 0); the walker starts 3 m out, 2 m left of the door.
			for (TActorIterator<ADABWall> It(Play); It; ++It)
			{
				if (It->bDestructible && It->InsertionPreset == TEXT("Door")) { State->Wall = It->SpallPanel; }
			}
			if (!TestTrue(TEXT("the front wall is a panel"), State->Wall.IsValid())) { return true; }
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ACharacter* Walker = Play->SpawnActor<ACharacter>(ACharacter::StaticClass(), FVector(-300.0, -200.0, 100.0), FRotator::ZeroRotator, Params);
			if (!TestNotNull(TEXT("walker"), Walker)) { return true; }
			Walker->GetCharacterMovement()->bRunPhysicsWithNoController = true;
			Walker->GetCharacterMovement()->SetDefaultMovementMode();
			State->Walker = Walker;
			State->Phase = 1;
			State->PhaseStart = Play->GetTimeSeconds();
			return false;
		}
		ACharacter* Walker = State->Walker.Get();
		ASpallPanel* Wall = State->Wall.Get();
		if (!Walker || !Wall) { AddError(TEXT("the walker or the wall vanished")); return true; }
		Walker->AddMovementInput(FVector(1.0, 0.0, 0.0), 1.f);
		const double T = Play->GetTimeSeconds() - State->PhaseStart;
		if (State->Phase == 1)
		{
			if (T < 2.0) { return false; }
			// The wall's front face is at x -10; the capsule's radius is 34.
			const double X = Walker->GetActorLocation().X;
			AddInfo(FString::Printf(TEXT("against the intact wall the walker stopped at x %.1f"), X));
			TestEqual(TEXT("the intact wall stops the walker at its face (x -10 - 34)"), X, -44.0, 3.0);
			// A charge 30 cm out at the walker's spot, radius 150: a hole ~147 cm across reaching the floor.
			FSpallEvent E;
			const FVector Origin = Wall->PanelUVToWorld(Wall->WorldToPanelUV(FVector(-10.0, -200.0, 110.0)), 0.f) + Wall->PanelNormal() * 30.0;
			if (TestTrue(TEXT("the charge reaches the wall"), USpallGameplayLibrary::ResolveExplosion(*Wall, Origin, 150.f, ESpallStimulus::ExplosionLarge, E)))
			{
				Wall->ApplyConfirmed(E);
				Wall->WaitForWork();
			}
			TestTrue(TEXT("open at the walker's height"), Wall->IsOpenAt(Wall->WorldToPanelUV(FVector(-10.0, -200.0, 90.0))));
			State->Phase = 2;
			State->PhaseStart = Play->GetTimeSeconds();
			return false;
		}
		if (T < 2.5) { return false; }
		const double X = Walker->GetActorLocation().X;
		AddInfo(FString::Printf(TEXT("after the breach the walker reached x %.1f"), X));
		TestTrue(TEXT("the walker went through the hole into the room (x > 100)"), X > 100.0);
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Frame times while a wall is shot every frame (owner, first playtest: "some hitches with lot of holes"). The room's
// front wall takes 150 shots, one a frame (Full hits, a charge every tenth), first in 100 cm mesh tiles (the default),
// then as one tile (how it was).
// Everything a hit costs on the game thread lands in these frames, the async collision hand-off included.
// ---------------------------------------------------------------------------------------------------------------------

namespace SpallHostTest
{
	struct FFrames
	{
		int32 Frames = 0;
		int32 PlayFrames = 0;
		int32 Phase = 0;        // 0 settle, 1 tiled, 2 one tile
		int32 Shots = 0;
		int32 Settle = 0;
		double Last = 0.0;
		TArray<double> Tiled, Whole;
		TWeakObjectPtr<ASpallPanel> Wall;
		FRandomStream Rng;
		float OldMaxFPS = 0.f;
	};

	double Pct(TArray<double> V, double Q)
	{
		if (V.Num() == 0) { return 0.0; }
		V.Sort();
		return V[FMath::Clamp(int32(FMath::CeilToDouble(Q * V.Num())) - 1, 0, V.Num() - 1)];
	}
}

// Named SpallCapture.* so it runs with a GPU (test.ps1 -Render): headless frames carry no render cost, and showed no hitch
// either way (2026-10-23: max 2.0-3.6 ms tiled and whole alike).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallHostShootingFrameTimes, "SpallCapture.ShootingFrameTimes", SHT::Flags)
bool FSpallHostShootingFrameTimes::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("L_PoC loads"), UEditorLoadingAndSavingUtils::LoadMap(SHT::Level))) { return false; }
	const TSharedRef<SHT::FFrames> State = MakeShared<SHT::FFrames>();
	ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]() -> bool
	{
		constexpr int32 ShotsPerRun = 150, SettleFrames = 30;
		UWorld* Play = GEditor ? GEditor->PlayWorld.Get() : nullptr;
		if (!Play || !Play->HasBegunPlay())
		{
			if (++State->Frames > 1200) { AddError(TEXT("PIE did not start")); return true; }
			return false;
		}
		const double Now = FPlatformTime::Seconds();
		const double Frame = State->Last > 0.0 ? (Now - State->Last) * 1000.0 : 0.0;
		State->Last = Now;
		if (State->Phase == 0)
		{
			if (++State->PlayFrames < 20) { return false; }
			// The room's front wall: the biggest panel (770 x 320 cm, two sheets, 19 studs), the one a player shoots most.
			for (TActorIterator<ADABWall> It(Play); It; ++It)
			{
				if (It->bDestructible && It->InsertionPreset == TEXT("Door")) { State->Wall = It->SpallPanel; }
			}
			if (!TestTrue(TEXT("the front wall's panel"), State->Wall.IsValid())) { return true; }
			// The editor clamps frames to 120 fps, which hides any work under 8.3 ms; t.MaxFPS wins over that clamp.
			State->OldMaxFPS = GEngine->GetMaxFPS();
			GEngine->SetMaxFPS(1000.f);
			TestEqual(TEXT("it is drawn in 100 cm tiles (8 x 4)"), State->Wall->NumTiles(), 32);
			State->Rng.Initialize(777);
			State->Phase = 1;
			return false;
		}
		ASpallPanel* Wall = State->Wall.Get();
		if (!Wall) { GEngine->SetMaxFPS(State->OldMaxFPS); AddError(TEXT("the wall vanished")); return true; }
		TArray<double>& Out = State->Phase == 1 ? State->Tiled : State->Whole;
		if (Frame > 0.0) { Out.Add(Frame); }  // the frame after a Rebuild is not counted (Last is reset there)
		if (State->Shots < ShotsPerRun)
		{
			// Full hits (RMB), and a charge every tenth shot (F), as the owner played.
			const FIntPoint At(State->Rng.RandRange(40, FMath::RoundToInt(Wall->WidthCm * 2.f) - 40), State->Rng.RandRange(40, 560));
			if (State->Shots % 10 == 9)
			{
				FSpallEvent Blast;
				const FVector Origin = Wall->PanelUVToWorld(At, 0.f) + Wall->PanelNormal() * 40.0;
				if (USpallGameplayLibrary::ResolveExplosion(*Wall, Origin, 100.f, ESpallStimulus::ExplosionLarge, Blast))
				{
					USpallSubsystem::Get(Play)->SubmitEvent(Blast, nullptr, true);
				}
			}
			else
			{
				FSpallEvent E;
				E.PanelId = Wall->PanelId;
				E.Stimulus = ESpallStimulus::Full;
				E.Size = uint8(State->Rng.RandRange(0, 255));
				E.Pos = At;
				USpallSubsystem::Get(Play)->SubmitEvent(E, nullptr, false);
			}
			++State->Shots;
			return false;
		}
		if (++State->Settle < SettleFrames) { return false; }
		if (State->Phase == 1)
		{
			const int32 Tiles = Wall->NumTiles();
			Wall->TileSizeCm = 100000.f;  // one tile: every hit re-uploads and re-cooks the whole sheet
			Wall->Rebuild();
			TestEqual(TEXT("then as one tile"), Wall->NumTiles(), 1);
			TestTrue(TEXT("(and it was tiled before)"), Tiles > 1);
			State->Rng.Initialize(777);
			State->Shots = 0;
			State->Settle = 0;
			State->Phase = 2;
			State->Last = 0.0;
			return false;
		}
		GEngine->SetMaxFPS(State->OldMaxFPS);
		for (const TPair<const TCHAR*, TArray<double>*>& Run : {TPair<const TCHAR*, TArray<double>*>(TEXT("100 cm tiles"), &State->Tiled),
			TPair<const TCHAR*, TArray<double>*>(TEXT("one tile"), &State->Whole)})
		{
			AddInfo(FString::Printf(TEXT("SPALL_FRAMES %s: %d frames, p50 %.2f p95 %.2f p99 %.2f max %.2f ms"), Run.Key, Run.Value->Num(),
				SHT::Pct(*Run.Value, 0.5), SHT::Pct(*Run.Value, 0.95), SHT::Pct(*Run.Value, 0.99), SHT::Pct(*Run.Value, 1.0)));
		}
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Shots make debris and sound in play (SPEC-spall-debris; owner, 2026-10-23: debris and sound hooks)
// ---------------------------------------------------------------------------------------------------------------------

namespace SpallHostTest
{
	int32 ActiveDebrisComponents(UWorld* World)
	{
		int32 N = 0;
		for (TObjectIterator<UNiagaraComponent> It; It; ++It)
		{
			if (It->GetWorld() == World && It->GetAsset() && It->GetAsset()->GetName() == TEXT("NS_Spall_Debris") && It->IsActive()) { ++N; }
		}
		return N;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallHostShotsMakeDebrisAndSound, "Spall.Host.PoC.ShotsMakeDebrisAndSound", SHT::Flags)
bool FSpallHostShotsMakeDebrisAndSound::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("L_PoC loads"), UEditorLoadingAndSavingUtils::LoadMap(SHT::Level))) { return false; }
	const TSharedRef<SHT::FPlay> State = MakeShared<SHT::FPlay>();
	ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]() -> bool
	{
		UWorld* Play = GEditor ? GEditor->PlayWorld.Get() : nullptr;
		if (!Play || !Play->HasBegunPlay())
		{
			if (++State->Frames > 1200) { AddError(TEXT("PIE did not start")); return true; }
			return false;
		}
		if (++State->PlayFrames < 15) { return false; }
		APlayerController* PC = Play->GetFirstPlayerController();
		ASpallTestPawn* Pawn = PC ? Cast<ASpallTestPawn>(PC->GetPawn()) : nullptr;
		USpallDebrisSubsystem* Debris = Play->GetSubsystem<USpallDebrisSubsystem>();
		if (!TestNotNull(TEXT("pawn"), Pawn) || !TestNotNull(TEXT("debris subsystem in play"), Debris)) { return true; }
		auto Aim = [Pawn, PC](const FVector& Target)
		{
			FVector Eyes;
			FRotator Unused;
			Pawn->GetActorEyesViewPoint(Eyes, Unused);
			PC->SetControlRotation((Target - Eyes).Rotation());
		};
		auto Shoot = [&](ASpallPanel* Panel, const FVector& Target, ESpallStimulus S)
		{
			Aim(Target);
			Pawn->Fire(S);
			if (Panel) { Panel->WaitForWork(); }
			return Debris->LastSound.ToString();
		};
		ADABWall* Front = nullptr;
		for (TActorIterator<ADABWall> It(Play); It; ++It) { if (It->bDestructible && It->InsertionPreset == TEXT("Door")) { Front = *It; } }
		if (!TestTrue(TEXT("the front wall's panel"), Front && Front->SpallPanel)) { return true; }

		// The front wall 2 m beside its door: a full hit cuts both sheets and breaks the stud there.
		const int32 Before = Debris->NumBurstsRequested;
		const FString Wall = Shoot(Front->SpallPanel, FVector(-10.0, 200.0, 150.0), ESpallStimulus::Full);
		TestTrue(TEXT("two bursts asked for the cut (front and back sheets)"), Debris->NumBurstsRequested >= Before + 2);
		if (FApp::CanEverRender())
		{
			TestTrue(TEXT("... spawned as live Niagara components of NS_Spall_Debris"), SHT::ActiveDebrisComponents(Play) >= 1);
		}
		else
		{
			// Niagara spawns nothing without a renderer (NiagaraFunctionLibrary checks FApp::CanEverRender); the GPU run's
			// SpallCapture.DebrisInPlay sees the components and photographs them.
			TestEqual(TEXT("headless: nothing spawned (no renderer)"), Debris->NumBurstsSpawned, 0);
		}
		TestTrue(*FString::Printf(TEXT("a broken stud sounds like breaking wood (%s)"), *Wall), Wall == TEXT("Wood_Stud_Break") || Wall == TEXT("Debris_Fall"));
		// Plywood, medium: a hole, its hit sound.
		if (ASpallPanel* Ply = SHT::Gallery(Play, TEXT("Plywood")))
		{
			const FString S = Shoot(Ply, Ply->PanelUVToWorld(FIntPoint(200, 250), 0.f), ESpallStimulus::Medium);
			TestTrue(*FString::Printf(TEXT("plywood sounds like wood being hit (%s)"), *S), S.StartsWith(TEXT("Wood_Hit_")));
		}
		// Metal: nothing changes, it still pings.
		if (ASpallPanel* Metal = SHT::Gallery(Play, TEXT("Metal")))
		{
			const int32 Sounds = Debris->NumSoundsPlayed;
			const FString S = Shoot(Metal, Metal->PanelUVToWorld(FIntPoint(200, 250), 0.f), ESpallStimulus::Full);
			TestTrue(*FString::Printf(TEXT("metal pings (%s)"), *S), S.StartsWith(TEXT("Metal_Hit_")));
			TestEqual(TEXT("... one more sound"), Debris->NumSoundsPlayed, Sounds + 1);
		}
		// Glass: a full hit shatters it, with its shatter sound.
		if (ASpallPanel* Glass = SHT::Gallery(Play, TEXT("Glass")))
		{
			const FString S = Shoot(Glass, Glass->PanelUVToWorld(FIntPoint(200, 250), 0.f), ESpallStimulus::Full);
			TestTrue(*FString::Printf(TEXT("glass shatters audibly (%s)"), *S), S.StartsWith(TEXT("Glass_Shatter_")));
		}
		AddInfo(FString::Printf(TEXT("debris: %d bursts requested, %d spawned, %d sounds, %d live components"),
			Debris->NumBurstsRequested, Debris->NumBurstsSpawned, Debris->NumSoundsPlayed, SHT::ActiveDebrisComponents(Play)));
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
	return true;
}

#endif
