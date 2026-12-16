// M5 automation tests: the bake (DABBake), headless. Assets go to /Temp so a test never writes into Content.
// Helpers are qualified (DBK::) because unity builds merge the test files.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/DynamicMeshComponent.h"
#include "DABBake.h"
#include "DABBuildActions.h"
#include "DABBuilderSubsystem.h"
#include "DABColumn.h"
#include "DABToolSettings.h"
#include "DABWall.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "SDABBuilderPanel.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshResources.h"
#include "Tests/AutomationEditorCommon.h"
#include "UDynamicMesh.h"

namespace DABBakeTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	UWorld* NewMap()
	{
		UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
		GEditor->ResetTransaction(FText::FromString(TEXT("DAB test")));
		return World;
	}

	ADABColumn* Column(UWorld* World, double X, double Y, const TCHAR* Label)
	{
		ADABColumn* Column = World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FVector(X, Y, 0.0)));
		Column->SetActorLabel(Label);
		return Column;
	}

	/** Baked assets go to /Temp/DABBakeTest/<Name> for the duration (never saved), and the setting comes back. */
	struct FBakeFolder
	{
		FString Was;
		FString Path;
		explicit FBakeFolder(const TCHAR* Name)
			: Was(GetDefault<UDABToolSettings>()->BakeFolder.Path), Path(FString(TEXT("/Temp/DABBakeTest/")) + Name)
		{
			GetMutableDefault<UDABToolSettings>()->BakeFolder.Path = Path;
		}
		~FBakeFolder() { GetMutableDefault<UDABToolSettings>()->BakeFolder.Path = Was; }
	};

	void Transact(TFunctionRef<void()> Body)
	{
		GEditor->BeginTransaction(TEXT("DABTest"), FText::FromString(TEXT("DAB test step")), nullptr);
		Body();
		GEditor->EndTransaction();
	}

	/** The title of the step undo would take back next. */
	FString NextUndo()
	{
		const int32 Index = GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount() - 1;
		const FTransaction* Transaction = Index >= 0 ? GEditor->Trans->GetTransaction(Index) : nullptr;
		return Transaction ? Transaction->GetTitle().ToString() : FString();
	}

	TMap<int32, int32> TrianglesPerMaterial(UDynamicMeshComponent* Component)
	{
		TMap<int32, int32> Out;
		Component->GetDynamicMesh()->ProcessMesh([&Out](const UE::Geometry::FDynamicMesh3& Mesh)
		{
			const UE::Geometry::FDynamicMeshMaterialAttribute* Ids = Mesh.Attributes()->GetMaterialID();
			for (const int32 Triangle : Mesh.TriangleIndicesItr())
			{
				Out.FindOrAdd(Ids->GetValue(Triangle))++;
			}
		});
		return Out;
	}

	TMap<int32, int32> TrianglesPerMaterial(const UStaticMesh* Mesh)
	{
		TMap<int32, int32> Out;
		for (const FStaticMeshSection& Section : Mesh->GetRenderData()->LODResources[0].Sections)
		{
			if (Section.NumTriangles > 0)
			{
				Out.FindOrAdd(Section.MaterialIndex) += Section.NumTriangles;
			}
		}
		return Out;
	}

	FString Describe(const TMap<int32, int32>& Counts)
	{
		TArray<int32> Keys;
		Counts.GenerateKeyArray(Keys);
		Keys.Sort();
		FString Out;
		for (const int32 Key : Keys)
		{
			Out += FString::Printf(TEXT("%d:%d "), Key, Counts[Key]);
		}
		return Out;
	}

	UStaticMesh* AssetFor(const AActor* Source, const UDynamicMeshComponent* Component)
	{
		const FString Package = DABBake::AssetPackageName(Source, Component);
		return FindObject<UStaticMesh>(nullptr, *(Package + TEXT(".") + FPackageName::GetShortName(Package)));
	}

	AStaticMeshActor* BakedPart(const AActor* Source, const FString& Part)
	{
		const FName Tag(*(FString(TEXT("DAB.BakedPart.")) + Part));
		for (AStaticMeshActor* Baked : DABBake::FindBakedActors(Source))
		{
			if (Baked->ActorHasTag(Tag))
			{
				return Baked;
			}
		}
		return nullptr;
	}

	bool IsShown(const AActor* Source)
	{
		return !Source->bHiddenEd && !Source->IsHidden() && Source->GetActorEnableCollision();
	}

	bool IsHiddenByBake(const AActor* Source)
	{
		return Source->bHiddenEd && Source->IsHidden() && !Source->GetActorEnableCollision();
	}
}

namespace DBK = DABBakeTest;

// ---------------------------------------------------------------------------------------------------
// What a baked mesh contains
// ---------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBakeSlots, "DABTool.Bake.SlotsMaterialsAndTrianglesSurvive", DBK::Flags)
bool FDABBakeSlots::RunTest(const FString& Parameters)
{
	const DBK::FBakeFolder Folder(TEXT("Slots"));
	UWorld* World = DBK::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	const TArray<ADABColumn*> P = { DBK::Column(World, 0, 0, TEXT("P1")), DBK::Column(World, 500, 0, TEXT("P2")),
		DBK::Column(World, 500, 400, TEXT("P3")), DBK::Column(World, 0, 400, TEXT("P4")) };
	DABBuildActions::LinkInOrder(World, { P[0], P[1], P[2], P[3], P[0] });
	ADABWall* DoorWall = Builder->FindWall(P[0], P[1]);
	DoorWall->SetInsertionPreset(TEXT("Door"));
	// A material of its own on one slot, so "the slot keeps its material" is not just "everything is the default".
	UMaterialInterface* Glass = LoadObject<UMaterialInterface>(nullptr, TEXT("/DABToolBreach/M_DAB_Glass.M_DAB_Glass"));
	DoorWall->OuterMaterial = Glass;
	DoorWall->Rebuild();
	if (!TestEqual(TEXT("four walls"), Builder->GetAllWalls().Num(), 4) || !TestNotNull(TEXT("glass material"), Glass))
	{
		return false;
	}

	const FDABBakeResult Result = DABBake::BakeAll(World);
	TestEqual(TEXT("no errors"), Result.Errors.Num(), 0);
	TestEqual(TEXT("sources: 4 pillars, 4 walls"), Result.Sources, 8);
	TestEqual(TEXT("meshes: one per source"), Result.Meshes.Num(), 8);
	TestEqual(TEXT("baked actors: one per mesh"), Result.Actors.Num(), 8);

	const FString Level = FPackageName::GetShortName(World->GetOutermost()->GetName());
	TestEqual(TEXT("asset name from the folder, the level's whole path (an unsaved level is under /Temp) and the label"),
		DABBake::AssetPackageName(P[0], P[0]->Mesh), Folder.Path + TEXT("/Temp/") + Level + TEXT("/SM_P1"));
	// Two levels with one name in two folders never share assets.
	TestEqual(TEXT("level folder: /Game is left out"), DABBake::LevelFolder(TEXT("/Game/Maps/Town/Main")), FString(TEXT("Maps/Town/Main")));
	TestEqual(TEXT("level folder: another Main elsewhere"), DABBake::LevelFolder(TEXT("/Game/Maps/City/Main")), FString(TEXT("Maps/City/Main")));
	TestEqual(TEXT("level folder: another mount keeps its name"), DABBake::LevelFolder(TEXT("/MyPlugin/Levels/Big Hall")), FString(TEXT("MyPlugin/Levels/Big_Hall")));

	int32 Checked = 0;
	for (AActor* Source : DABBake::AllSources(World))
	{
		TArray<UDynamicMeshComponent*> Components;
		Source->GetComponents<UDynamicMeshComponent>(Components);
		const TArray<FName> Slots = DABBake::SlotNames(Source);
		for (UDynamicMeshComponent* Component : Components)
		{
			const FString What = Source->GetActorLabel() + TEXT(".") + Component->GetName();
			const UStaticMesh* Mesh = DBK::AssetFor(Source, Component);
			if (!TestNotNull(*(What + TEXT(": asset")), Mesh))
			{
				continue;
			}
			// Slot names in order, each holding what the source showed in that slot.
			TArray<FName> MeshSlots;
			for (const FStaticMaterial& Material : Mesh->GetStaticMaterials())
			{
				MeshSlots.Add(Material.MaterialSlotName);
			}
			TestTrue(*(What + TEXT(": slot names in order")), MeshSlots == Slots);
			for (int32 Slot = 0; Slot < FMath::Min(Slots.Num(), Mesh->GetStaticMaterials().Num()); ++Slot)
			{
				TestTrue(*FString::Printf(TEXT("%s: slot %d material"), *What, Slot), Mesh->GetStaticMaterials()[Slot].MaterialInterface == Component->GetMaterial(Slot));
			}
			// Lightmap UVs are on by default: a second UV channel, and the mesh lights from it, not from the tiling UVs.
			// (GetNumUVChannels reads the source mesh; the lightmap channel exists only in the built render data.)
			TestEqual(*(What + TEXT(": two UV channels when built")), int32(Mesh->GetRenderData()->LODResources[0].VertexBuffers.StaticMeshVertexBuffer.GetNumTexCoords()), 2);
			TestEqual(*(What + TEXT(": lightmap from channel 1")), Mesh->GetLightMapCoordinateIndex(), 1);
			TestEqual(*(What + TEXT(": lightmap resolution of an imported mesh")), Mesh->GetLightMapResolution(), 64);
			// Per material ID, the same triangles.
			const TMap<int32, int32> Before = DBK::TrianglesPerMaterial(Component);
			const TMap<int32, int32> After = DBK::TrianglesPerMaterial(Mesh);
			TestEqual(*(What + TEXT(": triangles per material ID")), DBK::Describe(After), DBK::Describe(Before));
			// Where the source was.
			const FString Part = Component->GetName();
			const AStaticMeshActor* Baked = DBK::BakedPart(Source, Part);
			if (TestNotNull(*(What + TEXT(": baked actor")), Baked))
			{
				TestTrue(*(What + TEXT(": at the source's transform")), Baked->GetActorTransform().Equals(Component->GetComponentTransform(), 1e-4));
				TestTrue(*(What + TEXT(": shows the asset")), Baked->GetStaticMeshComponent()->GetStaticMesh() == Mesh);
			}
			++Checked;
		}
		TestTrue(*(Source->GetActorLabel() + TEXT(": hidden in the editor and in game, no collision")), DBK::IsHiddenByBake(Source));
	}
	TestEqual(TEXT("every generated mesh checked"), Checked, 8);

	// The door wall really has every slot, so slots 3 and 4 were compared on real triangles.
	const TMap<int32, int32> DoorIds = DBK::TrianglesPerMaterial(DoorWall->Mesh);
	TestTrue(TEXT("the door wall has reveal (3) and frame (4) triangles"), DoorIds.FindRef(3) > 0 && DoorIds.FindRef(4) > 0);
	const UStaticMesh* DoorMesh = DBK::AssetFor(DoorWall, DoorWall->Mesh);
	TestTrue(TEXT("the door wall's Outer slot is the glass"), DoorMesh && DoorMesh->GetStaticMaterials()[0].MaterialInterface == Glass);
	return true;
}

// ---------------------------------------------------------------------------------------------------
// Collision
// ---------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBakeCollision, "DABTool.Bake.CollisionKeepsTheDoorWalkable", DBK::Flags)
bool FDABBakeCollision::RunTest(const FString& Parameters)
{
	const DBK::FBakeFolder Folder(TEXT("Collision"));
	UWorld* World = DBK::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	ADABColumn* A = DBK::Column(World, 0, 0, TEXT("A"));
	ADABColumn* B = DBK::Column(World, 500, 0, TEXT("B"));
	Builder->Link(A, B);
	ADABWall* Wall = Builder->FindWall(A, B);
	Wall->SetInsertionPreset(TEXT("Door"));
	DABBake::BakeAll(World);
	const AStaticMeshActor* BakedWall = DBK::BakedPart(Wall, TEXT("Mesh"));
	const AStaticMeshActor* BakedPillar = DBK::BakedPart(A, TEXT("Mesh"));
	if (!TestNotNull(TEXT("baked wall"), BakedWall) || !TestNotNull(TEXT("baked pillar"), BakedPillar))
	{
		return false;
	}

	// UE's default character: radius 34, half height 88, feet 1 cm above the door's threshold (z 10).
	const FCollisionShape Capsule = FCollisionShape::MakeCapsule(34.f, 88.f);
	// Simple collision, as a walking character sees it. The engine's default query parameters trace the COMPLEX
	// triangles, which would pass through the door whatever the wall's collision setup is.
	FCollisionQueryParams Simple(SCENE_QUERY_STAT(DABBakeTest), false);
	const double Z = 10.0 + 1.0 + 88.0;
	FHitResult Hit;
	TestFalse(TEXT("a character fits through the 90 cm door"),
		World->SweepSingleByChannel(Hit, FVector(250.0, -150.0, Z), FVector(250.0, 150.0, Z), FQuat::Identity, ECC_Pawn, Capsule, Simple));

	const bool bBlocked = World->SweepSingleByChannel(Hit, FVector(120.0, -150.0, Z), FVector(120.0, 150.0, Z), FQuat::Identity, ECC_Pawn, Capsule, Simple);
	TestTrue(TEXT("beside the door the wall blocks"), bBlocked);
	TestTrue(TEXT("... the baked wall, not its hidden source"), Hit.GetActor() == BakedWall);
	TestEqual(TEXT("... at its Outer face (y -10)"), Hit.ImpactPoint.Y, -10.0, 0.5);

	// The hidden source no longer collides: with the baked wall ignored, nothing stops the sweep.
	FCollisionQueryParams IgnoreBaked = Simple;
	IgnoreBaked.AddIgnoredActor(BakedWall);
	TestFalse(TEXT("the hidden source wall does not collide"),
		World->SweepSingleByChannel(Hit, FVector(120.0, -150.0, Z), FVector(120.0, 150.0, Z), FQuat::Identity, ECC_Pawn, Capsule, IgnoreBaked));

	// Pillars collide as one box: its face at y -15.
	TestTrue(TEXT("a trace hits the pillar"), World->LineTraceSingleByChannel(Hit, FVector(0.0, -100.0, 100.0), FVector(0.0, 100.0, 100.0), ECC_Visibility, Simple));
	TestTrue(TEXT("... the baked pillar"), Hit.GetActor() == BakedPillar);
	TestEqual(TEXT("... at its face (y -15)"), Hit.ImpactPoint.Y, -15.0, 0.5);
	const UStaticMesh* PillarMesh = BakedPillar->GetStaticMeshComponent()->GetStaticMesh();
	TestEqual(TEXT("the pillar's collision is one box"), PillarMesh->GetBodySetup()->AggGeom.BoxElems.Num(), 1);
	TestTrue(TEXT("the wall's collision is its triangles"),
		BakedWall->GetStaticMeshComponent()->GetStaticMesh()->GetBodySetup()->CollisionTraceFlag == CTF_UseComplexAsSimple);
	return true;
}

// ---------------------------------------------------------------------------------------------------
// Re-bake, undo, unbake
// ---------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABRebake, "DABTool.Bake.RebakeOverwritesTheSameAssetAndActor", DBK::Flags)
bool FDABRebake::RunTest(const FString& Parameters)
{
	const DBK::FBakeFolder Folder(TEXT("Rebake"));
	UWorld* World = DBK::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	ADABColumn* A = DBK::Column(World, 0, 0, TEXT("A"));
	ADABColumn* B = DBK::Column(World, 500, 0, TEXT("B"));
	Builder->Link(A, B);
	ADABWall* Wall = Builder->FindWall(A, B);

	const FDABBakeResult First = DABBake::Bake({ Wall });
	if (!TestEqual(TEXT("first bake: one mesh"), First.Meshes.Num(), 1) || !TestEqual(TEXT("first bake: one actor"), First.Actors.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("first bake: 20 cm thick"), First.Meshes[0]->GetBoundingBox().GetSize().Y, 20.0, 1e-3);
	TestTrue(TEXT("the baked actor leads back to its source"), DABBake::SourcesOf({ First.Actors[0] }) == TArray<AActor*>({ Wall }));

	// Edit the (hidden) source, bake again: the same asset and the same actor, with the new shape.
	DABBuildActions::SetWallThickness({ Wall }, 40.f);
	const FDABBakeResult Second = DABBake::Bake(DABBake::SourcesOf({ First.Actors[0] }));
	if (!TestEqual(TEXT("re-bake: one mesh"), Second.Meshes.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("re-bake: the same asset"), Second.Meshes[0] == First.Meshes[0]);
	TestTrue(TEXT("re-bake: the same actor, no second one"), DABBake::FindBakedActors(Wall) == TArray<AStaticMeshActor*>({ First.Actors[0] }));
	TestEqual(TEXT("re-bake: 40 cm thick"), Second.Meshes[0]->GetBoundingBox().GetSize().Y, 40.0, 1e-3);
	TestEqual(TEXT("re-bake: triangles per material ID follow"), DBK::Describe(DBK::TrianglesPerMaterial(Second.Meshes[0])),
		DBK::Describe(DBK::TrianglesPerMaterial(Wall->Mesh)));
	TestTrue(TEXT("still one asset for this wall"), DBK::AssetFor(Wall, Wall->Mesh) == First.Meshes[0]);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBakeUndo, "DABTool.Bake.OneUndoStepAndUnbakeRestores", DBK::Flags)
bool FDABBakeUndo::RunTest(const FString& Parameters)
{
	const DBK::FBakeFolder Folder(TEXT("Undo"));
	UWorld* World = DBK::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	ADABColumn* A = DBK::Column(World, 0, 0, TEXT("A"));
	ADABColumn* B = DBK::Column(World, 500, 0, TEXT("B"));
	Builder->Link(A, B);
	ADABWall* Wall = Builder->FindWall(A, B);
	Wall->SetInsertionPreset(TEXT("Door (example actor)"));
	AActor* Door = Wall->InsertionActor;
	if (!TestNotNull(TEXT("the example door"), Door) || !TestTrue(TEXT("the door starts on its wall"), Door->GetAttachParentActor() == Wall))
	{
		return false;
	}
	const FTransform DoorAt = Door->GetActorTransform();

	const int32 Before = GEditor->Trans->GetQueueLength();
	TestEqual(TEXT("bake nothing: nothing happens"), DABBake::Bake({}).Sources, 0);
	TestEqual(TEXT("bake nothing: no undo step"), GEditor->Trans->GetQueueLength(), Before);

	DABBake::Bake({ Wall });
	TestEqual(TEXT("bake: one undo step"), DBK::NextUndo(), FString(TEXT("DAB: Bake")));
	TestEqual(TEXT("bake: one baked actor"), DABBake::FindBakedActors(Wall).Num(), 1);
	TestTrue(TEXT("bake: source hidden"), DBK::IsHiddenByBake(Wall));
	TestNull(TEXT("bake: the door is detached"), Door->GetAttachParentActor());
	TestTrue(TEXT("bake: ... and kept by the bake"), Door->ActorHasTag(ADABWall::BakedInsertionTag));
	TestTrue(TEXT("bake: ... where it was"), Door->GetActorTransform().Equals(DoorAt, 1e-3));

	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo: no baked actor"), DABBake::FindBakedActors(Wall).Num(), 0);
	TestTrue(TEXT("undo: source shown"), DBK::IsShown(Wall));
	TestTrue(TEXT("undo: the door is back on its wall"), Door->GetAttachParentActor() == Wall && !Door->ActorHasTag(ADABWall::BakedInsertionTag));

	DABBake::Bake({ Wall });
	TestEqual(TEXT("unbake: one source"), DABBake::Unbake({ Wall }), 1);
	TestEqual(TEXT("unbake: one undo step"), DBK::NextUndo(), FString(TEXT("DAB: Unbake")));
	TestEqual(TEXT("unbake: no baked actor"), DABBake::FindBakedActors(Wall).Num(), 0);
	TestTrue(TEXT("unbake: source shown"), DBK::IsShown(Wall));
	TestTrue(TEXT("unbake: the door is back on its wall"), Door->GetAttachParentActor() == Wall && !Door->ActorHasTag(ADABWall::BakedInsertionTag));
	TestTrue(TEXT("unbake: ... where it was"), Door->GetActorTransform().Equals(DoorAt, 1e-3));
	const int32 AfterUnbake = GEditor->Trans->GetQueueLength();
	TestEqual(TEXT("unbake what is not baked: nothing"), DABBake::Unbake({ Wall }), 0);
	TestEqual(TEXT("unbake what is not baked: no undo step"), GEditor->Trans->GetQueueLength(), AfterUnbake);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBakeKeepsDoor, "DABTool.Bake.DoorStaysWhenTheSourceWallIsDeleted", DBK::Flags)
bool FDABBakeKeepsDoor::RunTest(const FString& Parameters)
{
	const DBK::FBakeFolder Folder(TEXT("KeepsDoor"));
	UWorld* World = DBK::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	ADABColumn* A = DBK::Column(World, 0, 0, TEXT("A"));
	ADABColumn* B = DBK::Column(World, 500, 0, TEXT("B"));
	ADABColumn* C = DBK::Column(World, 0, 1000, TEXT("C"));
	ADABColumn* D = DBK::Column(World, 500, 1000, TEXT("D"));
	Builder->Link(A, B);
	Builder->Link(C, D);
	ADABWall* Baked = Builder->FindWall(A, B);
	ADABWall* Plain = Builder->FindWall(C, D);
	Baked->SetInsertionPreset(TEXT("Door (example actor)"));
	Plain->SetInsertionPreset(TEXT("Door (example actor)"));
	AActor* BakedDoor = Baked->InsertionActor;
	AActor* PlainDoor = Plain->InsertionActor;
	if (!TestNotNull(TEXT("doors"), BakedDoor) || !TestNotNull(TEXT("doors"), PlainDoor))
	{
		return false;
	}
	DABBake::Bake({ Baked });

	DBK::Transact([&]() { World->EditorDestroyActor(Baked, true); });
	TestTrue(TEXT("deleting a baked source wall leaves its door"), IsValid(BakedDoor) && !BakedDoor->IsActorBeingDestroyed());
	DBK::Transact([&]() { World->EditorDestroyActor(Plain, true); });
	TestFalse(TEXT("deleting an unbaked wall still takes its door"), IsValid(PlainDoor) && !PlainDoor->IsActorBeingDestroyed());

	// Rebuilding a baked wall moves its door along but does not take it back.
	GEditor->UndoTransaction();
	GEditor->UndoTransaction();
	ADABWall* Back = Builder->FindWall(A, B);
	if (TestNotNull(TEXT("undo: the baked wall is back"), Back))
	{
		Back->Rebuild();
		TestNull(TEXT("a rebuild does not re-attach a baked door"), BakedDoor->GetAttachParentActor());
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------
// The panel's view of a bake
// ---------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBakeSummaryTest, "DABTool.Bake.SummaryCountsBakedAndWarnsWhenTheMeshIsGone", DBK::Flags)
bool FDABBakeSummaryTest::RunTest(const FString& Parameters)
{
	const DBK::FBakeFolder Folder(TEXT("Summary"));
	UWorld* World = DBK::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	ADABColumn* A = DBK::Column(World, 0, 0, TEXT("A"));
	ADABColumn* B = DBK::Column(World, 500, 0, TEXT("B"));
	Builder->Link(A, B);
	ADABWall* Wall = Builder->FindWall(A, B);
	const TSharedRef<SDABBuilderPanel> Panel = SNew(SDABBuilderPanel).World(World);
	TestEqual(TEXT("before: no baked count"), Panel->GetSummaryText().ToString(), FString(TEXT("2 pillars, 1 wall, 0 rooms, 0 doors and windows")));

	DABBake::BakeAll(World);
	Panel->RefreshNow();
	TestEqual(TEXT("after: three baked"), Panel->GetSummaryText().ToString(), FString(TEXT("2 pillars, 1 wall, 0 rooms, 0 doors and windows, 3 baked")));
	TestEqual(TEXT("after: no warnings"), DABBuildActions::CollectWarnings(World).Num(), 0);

	// Delete the wall's baked mesh by hand: the hidden source would show nothing, so it is named.
	AStaticMeshActor* BakedWall = DBK::BakedPart(Wall, TEXT("Mesh"));
	if (!TestNotNull(TEXT("baked wall"), BakedWall))
	{
		return false;
	}
	DBK::Transact([&]() { World->EditorDestroyActor(BakedWall, true); });
	const TArray<FDABWarning> Warnings = DABBuildActions::CollectWarnings(World);
	TestTrue(TEXT("one warning, on the wall"), Warnings.Num() == 1 && Warnings[0].Actor.Get() == Wall);
	TestTrue(TEXT("... saying how to get it back"), Warnings.Num() == 1 && Warnings[0].Message.Contains(TEXT("Unbake")));
	TestEqual(TEXT("unbake brings back a source whose mesh is gone"), DABBake::Unbake({ Wall }), 1);
	TestTrue(TEXT("... shown"), DBK::IsShown(Wall));
	TestEqual(TEXT("... and the warning is gone"), DABBuildActions::CollectWarnings(World).Num(), 0);
	return true;
}

// ---------------------------------------------------------------------------------------------------
// Cooked games: only baked meshes, and the cook refuses what is not baked
// ---------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBakeCooked, "DABTool.Bake.CookedGamesGetOnlyBakedMeshes", DBK::Flags)
bool FDABBakeCooked::RunTest(const FString& Parameters)
{
	const DBK::FBakeFolder Folder(TEXT("Cooked"));
	UWorld* World = DBK::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	ADABColumn* A = DBK::Column(World, 0, 0, TEXT("A"));
	ADABColumn* B = DBK::Column(World, 500, 0, TEXT("B"));
	Builder->Link(A, B);
	ADABWall* Wall = Builder->FindWall(A, B);
	Wall->SetInsertionPreset(TEXT("Door (example actor)"));
	AActor* Door = Wall->InsertionActor;
	if (!TestNotNull(TEXT("door"), Door))
	{
		return false;
	}
	// A cook leaves out what loads neither on a client nor on a server; game views hide only editor-only actors.
	TestTrue(TEXT("pillars never load in a game: a cook leaves them out"), !A->NeedsLoadForClient() && !A->NeedsLoadForServer());
	TestTrue(TEXT("walls neither"), !Wall->NeedsLoadForClient() && !Wall->NeedsLoadForServer());
	TestTrue(TEXT("their components neither"), !Wall->Mesh->NeedsLoadForClient() && !Wall->Mesh->NeedsLoadForServer());
	TestFalse(TEXT("pillars are not editor-only actors: play-in-editor and Game View still draw them"), A->IsEditorOnly());
	TestFalse(TEXT("walls neither"), Wall->IsEditorOnly());
	TestTrue(TEXT("a door or window actor ships with the game"), !Door->IsEditorOnly() && Door->NeedsLoadForClient());

	TestTrue(TEXT("unbaked: the cook check names every pillar and the wall"),
		DABBake::CookProblems(World->PersistentLevel) == TArray<FString>({ TEXT("A is not baked"), TEXT("B is not baked"), Wall->GetActorLabel() + TEXT(" is not baked") }));
	DABBake::BakeAll(World);
	TestEqual(TEXT("baked: nothing for the cook to refuse"), DABBake::CookProblems(World->PersistentLevel).Num(), 0);
	const AStaticMeshActor* Baked = DBK::BakedPart(Wall, TEXT("Mesh"));
	TestTrue(TEXT("the baked wall ships"), Baked && !Baked->IsEditorOnly() && Baked->NeedsLoadForClient());
	TestTrue(TEXT("... in the wall's own level"), Baked && Baked->GetLevel() == Wall->GetLevel());

	// A pillar added after the bake is not baked: the cook names it.
	DBK::Column(World, 1000, 0, TEXT("C"));
	TestTrue(TEXT("a new pillar: named"), DABBake::CookProblems(World->PersistentLevel) == TArray<FString>({ TEXT("C is not baked") }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBakeStale, "DABTool.Bake.KnowsWhenABakeIsOutOfDate", DBK::Flags)
bool FDABBakeStale::RunTest(const FString& Parameters)
{
	const DBK::FBakeFolder Folder(TEXT("Stale"));
	UWorld* World = DBK::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	ADABColumn* A = DBK::Column(World, 0, 0, TEXT("A"));
	ADABColumn* B = DBK::Column(World, 500, 0, TEXT("B"));
	Builder->Link(A, B);
	ADABWall* Wall = Builder->FindWall(A, B);
	TestTrue(TEXT("before a bake: not baked"), DABBake::GetBakeState(Wall) == EDABBakeState::NotBaked);
	DABBake::BakeAll(World);
	TestTrue(TEXT("baked: up to date"), DABBake::GetBakeState(Wall) == EDABBakeState::UpToDate && DABBake::GetBakeState(A) == EDABBakeState::UpToDate);

	// Geometry.
	DABBuildActions::SetWallThickness({ Wall }, 25.f);
	TestTrue(TEXT("thicker: out of date"), DABBake::GetBakeState(Wall) == EDABBakeState::OutOfDate);
	TestTrue(TEXT("... the pillars are not"), DABBake::GetBakeState(A) == EDABBakeState::UpToDate);
	const TSharedRef<SDABBuilderPanel> Panel = SNew(SDABBuilderPanel).World(World);
	TestEqual(TEXT("the summary says so"), Panel->GetSummaryText().ToString(), FString(TEXT("2 pillars, 1 wall, 0 rooms, 0 doors and windows, 3 baked (1 out of date)")));
	const TArray<FDABWarning> Warnings = DABBuildActions::CollectWarnings(World);
	TestTrue(TEXT("one warning, on the wall, saying bake again"), Warnings.Num() == 1 && Warnings[0].Actor.Get() == Wall && Warnings[0].Message.Contains(TEXT("changed since it was baked")));
	TestTrue(TEXT("the cook check names it"), DABBake::CookProblems(World->PersistentLevel) == TArray<FString>({ Wall->GetActorLabel() + TEXT(" changed since it was baked") }));
	GEditor->UndoTransaction();
	TestTrue(TEXT("undone: the same geometry, up to date again"), DABBake::GetBakeState(Wall) == EDABBakeState::UpToDate);

	// Material.
	Wall->OuterMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/DABToolBreach/M_DAB_Glass.M_DAB_Glass"));
	Wall->Rebuild();
	TestTrue(TEXT("another material: out of date"), DABBake::GetBakeState(Wall) == EDABBakeState::OutOfDate);
	DABBake::Bake({ Wall });
	TestTrue(TEXT("baked again: up to date"), DABBake::GetBakeState(Wall) == EDABBakeState::UpToDate);

	// Place: moving a pillar moves the wall too.
	GEditor->BeginTransaction(TEXT("DABTest"), FText::FromString(TEXT("move")), nullptr);
	B->Modify();
	B->SetActorLocation(FVector(600.0, 0.0, 0.0));
	B->PostEditMove(true);
	GEditor->EndTransaction();
	TestTrue(TEXT("a pillar moved: it and its wall are out of date"),
		DABBake::GetBakeState(B) == EDABBakeState::OutOfDate && DABBake::GetBakeState(Wall) == EDABBakeState::OutOfDate);
	TestTrue(TEXT("... the other pillar is not"), DABBake::GetBakeState(A) == EDABBakeState::UpToDate);

	// A door added after the bake.
	DABBake::BakeAll(World);
	Wall->SetInsertionPreset(TEXT("Door"));
	TestTrue(TEXT("a door added: out of date"), DABBake::GetBakeState(Wall) == EDABBakeState::OutOfDate);

	// A wall with an opening rebuilt from the same inputs is the same mesh (the boolean is deterministic).
	DABBake::BakeAll(World);
	Wall->Rebuild();
	TestTrue(TEXT("a door wall rebuilt: still up to date"), DABBake::GetBakeState(Wall) == EDABBakeState::UpToDate);

	// UVs: another tile size changes no position, only the UVs.
	{
		const float WasTile = GetDefault<UDABToolSettings>()->UVTileSize;
		GetMutableDefault<UDABToolSettings>()->UVTileSize = 50.f;
		ON_SCOPE_EXIT { GetMutableDefault<UDABToolSettings>()->UVTileSize = WasTile; Wall->Rebuild(); };
		Wall->Rebuild();
		TestTrue(TEXT("another UV tile size: out of date"), DABBake::GetBakeState(Wall) == EDABBakeState::OutOfDate);
	}
	TestTrue(TEXT("tile size back: up to date"), DABBake::GetBakeState(Wall) == EDABBakeState::UpToDate);

	// Bake settings: the same wall would bake with other collision.
	{
		const EDABCollisionMode WasMode = GetDefault<UDABToolSettings>()->WallCollision;
		GetMutableDefault<UDABToolSettings>()->WallCollision = EDABCollisionMode::NoCollision;
		ON_SCOPE_EXIT { GetMutableDefault<UDABToolSettings>()->WallCollision = WasMode; };
		TestTrue(TEXT("other wall collision in the settings: out of date"), DABBake::GetBakeState(Wall) == EDABBakeState::OutOfDate);
	}

	// An undo past a re-bake: the asset keeps what the re-bake wrote (asset writes are not undoable).
	DABBuildActions::SetWallThickness({ Wall }, 22.f);
	DABBake::Bake({ Wall });
	GEditor->UndoTransaction();
	GEditor->UndoTransaction();
	TestEqual(TEXT("back to 20 cm"), Wall->Thickness, 20.f);
	TestTrue(TEXT("undone past a re-bake: out of date, the asset holds the 22 cm wall"), DABBake::GetBakeState(Wall) == EDABBakeState::OutOfDate);
	DABBake::Bake({ Wall });
	TestTrue(TEXT("baked again: up to date"), DABBake::GetBakeState(Wall) == EDABBakeState::UpToDate);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBakeNothing, "DABTool.Bake.ASourceWithNoGeometryNeverBlocksTheCook", DBK::Flags)
bool FDABBakeNothing::RunTest(const FString& Parameters)
{
	const DBK::FBakeFolder Folder(TEXT("Nothing"));
	UWorld* World = DBK::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	// Pillars 25 cm apart overlap: the wall between them has no geometry.
	ADABColumn* A = DBK::Column(World, 0, 0, TEXT("A"));
	ADABColumn* B = DBK::Column(World, 25, 0, TEXT("B"));
	Builder->Link(A, B);
	ADABWall* Close = Builder->FindWall(A, B);
	if (!TestNotNull(TEXT("the wall actor"), Close) || !TestEqual(TEXT("... with no triangles"), Close->Mesh->GetDynamicMesh()->GetTriangleCount(), 0))
	{
		return false;
	}
	TestTrue(TEXT("nothing to bake"), DABBake::GetBakeState(Close) == EDABBakeState::NothingToBake);
	const FDABBakeResult Result = DABBake::BakeAll(World);
	TestEqual(TEXT("the bake says so"), Result.NothingToBake, 1);
	TestEqual(TEXT("no errors"), Result.Errors.Num(), 0);
	TestFalse(TEXT("it is not hidden (nothing stands in for it)"), Close->bHiddenEd);
	TestEqual(TEXT("the cook does not refuse it"), DABBake::CookProblems(World->PersistentLevel).Num(), 0);

	// A baked wall that loses its geometry: one bake removes its old baked actor and shows it again.
	ADABColumn* C = DBK::Column(World, 1000, 0, TEXT("C"));
	ADABColumn* D = DBK::Column(World, 1500, 0, TEXT("D"));
	Builder->Link(C, D);
	ADABWall* Wall = Builder->FindWall(C, D);
	DABBake::BakeAll(World);
	TestEqual(TEXT("baked: one baked actor"), DABBake::FindBakedActors(Wall).Num(), 1);
	GEditor->BeginTransaction(TEXT("DABTest"), FText::FromString(TEXT("move")), nullptr);
	D->Modify();
	D->SetActorLocation(FVector(1020.0, 0.0, 0.0));
	D->PostEditMove(true);
	GEditor->EndTransaction();
	TestEqual(TEXT("the wall lost its geometry"), Wall->Mesh->GetDynamicMesh()->GetTriangleCount(), 0);
	TestTrue(TEXT("... its old bake is out of date"), DABBake::GetBakeState(Wall) == EDABBakeState::OutOfDate);
	DABBake::BakeAll(World);
	TestEqual(TEXT("baked again: no baked actor left"), DABBake::FindBakedActors(Wall).Num(), 0);
	TestTrue(TEXT("... nothing to bake"), DABBake::GetBakeState(Wall) == EDABBakeState::NothingToBake);
	TestFalse(TEXT("... shown again"), Wall->bHiddenEd);
	TestEqual(TEXT("the cook does not refuse the level"), DABBake::CookProblems(World->PersistentLevel).Num(), 0);
	return true;
}

// ---------------------------------------------------------------------------------------------------
// A character walks through a baked door in PIE
// ---------------------------------------------------------------------------------------------------

namespace DABBakeTest
{
	struct FWalkState
	{
		TSharedPtr<FBakeFolder> Folder;
		TWeakObjectPtr<ACharacter> Through;
		TWeakObjectPtr<ACharacter> Beside;
		double StartTime = -1.0;
		int32 Frames = 0;
	};

	/** The building sits away from the origin, where PIE puts the player's own pawn. */
	constexpr double X0 = 3000.0;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBakePIE, "DABTool.Bake.DoorIsWalkableInPIE", DBK::Flags)
bool FDABBakePIE::RunTest(const FString& Parameters)
{
	const TSharedRef<DBK::FWalkState> State = MakeShared<DBK::FWalkState>();
	State->Folder = MakeShared<DBK::FBakeFolder>(TEXT("PIE"));
	UWorld* World = DBK::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	ADABColumn* A = DBK::Column(World, DBK::X0, 0, TEXT("A"));
	ADABColumn* B = DBK::Column(World, DBK::X0 + 500.0, 0, TEXT("B"));
	Builder->Link(A, B);
	Builder->FindWall(A, B)->SetInsertionPreset(TEXT("Door"));
	// A floor to walk on: the engine cube as a 30 x 30 m plate, its top at z 0 (where the pillars stand).
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	AStaticMeshActor* Floor = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(),
		FTransform(FQuat::Identity, FVector(DBK::X0 + 250.0, 0.0, -5.0), FVector(30.0, 30.0, 0.1)));
	if (!TestNotNull(TEXT("engine cube"), Cube) || !TestNotNull(TEXT("floor"), Floor))
	{
		return false;
	}
	Floor->GetStaticMeshComponent()->SetStaticMesh(Cube);
	const FDABBakeResult Baked = DABBake::BakeAll(World);
	TestEqual(TEXT("baked two pillars and the wall"), Baked.Sources, 3);

	ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]() -> bool
	{
		UWorld* Play = GEditor ? GEditor->PlayWorld.Get() : nullptr;
		if (!Play || !Play->HasBegunPlay())
		{
			if (++State->Frames > 1200)
			{
				AddError(TEXT("PIE did not start"));
				return true;
			}
			return false;
		}
		if (State->StartTime < 0.0)
		{
			// Two characters of UE's default size walk +Y for two seconds: one at the door, one 1.3 m beside it.
			auto Spawn = [Play](double X)
			{
				FActorSpawnParameters Params;
				Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				ACharacter* Walker = Play->SpawnActor<ACharacter>(ACharacter::StaticClass(), FVector(X, -250.0, 100.0), FRotator(0.0, 90.0, 0.0), Params);
				if (Walker)
				{
					// No controller: let it move anyway, and give it the walking/falling mode a possession would.
					Walker->GetCharacterMovement()->bRunPhysicsWithNoController = true;
					Walker->GetCharacterMovement()->SetDefaultMovementMode();
				}
				return Walker;
			};
			State->Through = Spawn(DBK::X0 + 250.0);
			State->Beside = Spawn(DBK::X0 + 120.0);
			State->StartTime = Play->GetTimeSeconds();
			State->Frames = 0;
			if (!TestTrue(TEXT("characters spawned in PIE"), State->Through.IsValid() && State->Beside.IsValid()))
			{
				return true;
			}
			return false;
		}
		if (!State->Through.IsValid() || !State->Beside.IsValid())
		{
			AddError(TEXT("a character vanished"));
			return true;
		}
		State->Through->AddMovementInput(FVector(0.0, 1.0, 0.0), 1.f);
		State->Beside->AddMovementInput(FVector(0.0, 1.0, 0.0), 1.f);
		if (Play->GetTimeSeconds() - State->StartTime < 2.0 && ++State->Frames < 20000)
		{
			return false;
		}
		const FVector Through = State->Through->GetActorLocation();
		const FVector Beside = State->Beside->GetActorLocation();
		AddInfo(FString::Printf(TEXT("after %.2f s and %d frames: through the door at %s, beside it at %s"),
			Play->GetTimeSeconds() - State->StartTime, State->Frames, *Through.ToString(), *Beside.ToString()));
		TestTrue(TEXT("the character at the door walked through it into the room (y > 150)"), Through.Y > 150.0);
		TestEqual(TEXT("... standing on the floor (capsule centre at z 88)"), Through.Z, 88.0, 3.0);
		TestEqual(TEXT("the character beside the door stopped at the wall's Outer face (y -10 - 34)"), Beside.Y, -44.0, 2.0);
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBakeStack, "DABTool.Bake.ABakedPillarStillTakesAPillarOnTop", DBK::Flags)
bool FDABBakeStack::RunTest(const FString& Parameters)
{
	UWorld* World = DBK::NewMap();
	const DBK::FBakeFolder Folder(TEXT("Stack"));
	ADABColumn* Pillar = DBK::Column(World, 0.0, 0.0, TEXT("Pillar"));
	if (!TestEqual(TEXT("baked"), DABBake::Bake({ Pillar }).Actors.Num(), 1))
	{
		return false;
	}
	// The baked mesh is hit at the pillar's top, at the same distance as the hidden pillar's box: the pillar wins.
	const FRay Ray(FVector(5.0, 5.0, 2000.0), FVector(0.0, 0.0, -1.0));
	FVector Ground;
	TestTrue(TEXT("the trace finds the baked mesh"), DABBuildActions::RayToGround(World, Ray, Ground));
	TestEqual(TEXT("at the top of the pillar (10 + 300 + 10)"), Ground.Z, 320.0, 1e-2);
	FDABPlacement Placement;
	TestTrue(TEXT("a placement"), DABBuildActions::FindPlacement(World, Ray, Placement));
	TestTrue(TEXT("stacks on the baked pillar"), Placement.StackOn.Get() == Pillar);
	TestEqual(TEXT("centred on its top"), Placement.Location, FVector(0.0, 0.0, 320.0), 1e-3f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBakeInsert, "DABTool.Bake.InsertingAPillarUnbakesTheWallFirst", DBK::Flags)
bool FDABBakeInsert::RunTest(const FString& Parameters)
{
	UWorld* World = DBK::NewMap();
	const DBK::FBakeFolder Folder(TEXT("Insert"));
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	ADABColumn* A = DBK::Column(World, 0.0, 0.0, TEXT("A"));
	ADABColumn* B = DBK::Column(World, 500.0, 0.0, TEXT("B"));
	Builder->Link(A, B);
	ADABWall* Wall = Builder->FindWall(A, B);
	auto BakedActors = [World]()
	{
		int32 Count = 0;
		for (TActorIterator<AStaticMeshActor> It(World); It; ++It)
		{
			Count += It->Tags.Contains(DABBake::BakedActorTag) ? 1 : 0;
		}
		return Count;
	};
	DABBake::Bake({ Wall });
	if (!TestTrue(TEXT("the wall is baked"), DABBake::IsBaked(Wall) && BakedActors() == 1))
	{
		return false;
	}
	const TArray<ADABColumn*> New = DABBuildActions::InsertPillars(World, { Wall });
	TestEqual(TEXT("a pillar"), New.Num(), 1);
	TestEqual(TEXT("its baked mesh went with it"), BakedActors(), 0);
	if (New.Num() == 1)
	{
		TestFalse(TEXT("the halves are not baked"), DABBake::IsBaked(Builder->FindWall(A, New[0])) || DABBake::IsBaked(Builder->FindWall(New[0], B)));
	}
	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	ADABWall* Back = Builder->FindWall(A, B);
	TestTrue(TEXT("undo: the wall is back, baked"), Back && DABBake::IsBaked(Back) && BakedActors() == 1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
