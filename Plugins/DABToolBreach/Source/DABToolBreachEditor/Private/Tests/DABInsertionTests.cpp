// M2 automation tests: openings (boolean cut, reveal slot, clamping, procedural frame) as pure maths, then
// insertions on real walls in an editor world: presets and preset assets, frame meshes, insertion actors,
// the drag handle, undo. Helpers are qualified (DIT::) on purpose: unity builds merge this file with
// DABWallTests.cpp, whose helpers have the same names.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetRegistryModule.h"
#include "DABBuildActions.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DABBuilderSubsystem.h"
#include "DABColumn.h"
#include "DABExampleDoor.h"
#include "DABExampleWindow.h"
#include "DABFitTestActor.h"
#include "DABGeometry.h"
#include "DABInsertionActor.h"
#include "DABInsertionComponent.h"
#include "DABInsertionPresetAsset.h"
#include "DABToolSettings.h"
#include "DABWall.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/Selection.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GeometryScript/MeshQueryFunctions.h"
#include "Tests/AutomationEditorCommon.h"
#include "UDynamicMesh.h"
#include "UObject/Package.h"

namespace DABInsertionTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	FDABPillarFootprint Pillar(double X, double Y, double FloorBuffer = 10.0)
	{
		FDABPillarFootprint P;
		P.Center = FVector2D(X, Y);
		P.BaseZ = 0.0;
		P.FloorZ = FloorBuffer;
		P.CeilingZ = FloorBuffer + 300.0;
		P.TopZ = FloorBuffer + 300.0 + 10.0;
		return P;
	}

	FDABWallLayout Wall500(double FloorBuffer = 10.0)
	{
		FDABWallInput In;
		In.A = Pillar(0, 0, FloorBuffer);
		In.B = Pillar(500, 0, FloorBuffer);
		return DABGeometry::ComputeWallLayout(In);
	}

	FDABOpeningInput Opening(double Width, double Height, double Sill, EDABInsertionKind Kind, EDABFrameMode Frame = EDABFrameMode::None, double Offset = 0.0)
	{
		FDABOpeningInput O;
		O.bEnabled = true;
		O.Width = Width;
		O.Height = Height;
		O.Sill = Sill;
		O.Kind = Kind;
		O.FrameMode = Frame;
		O.HorizontalOffset = Offset;
		return O;
	}

	/** Per slot 0-4: triangle count, area, bounds; whether every reveal face is axis-aligned; a threshold face. */
	struct FStats
	{
		int32 Count[5] = { 0, 0, 0, 0, 0 };
		double Area[5] = { 0, 0, 0, 0, 0 };
		FBox Bounds[5] = { FBox(ForceInit), FBox(ForceInit), FBox(ForceInit), FBox(ForceInit), FBox(ForceInit) };
		bool bRevealAxisAligned = true;
		bool bThreshold = false;
		float Volume = 0.f;
	};

	FStats Read(UDynamicMesh* Mesh, double ThresholdZ = -1000.0)
	{
		FStats S;
		Mesh->ProcessMesh([&S, ThresholdZ](const UE::Geometry::FDynamicMesh3& M)
		{
			const UE::Geometry::FDynamicMeshMaterialAttribute* Ids = M.Attributes()->GetMaterialID();
			for (const int32 Tid : M.TriangleIndicesItr())
			{
				const int32 Id = Ids->GetValue(Tid);
				if (Id < 0 || Id > 4)
				{
					continue;
				}
				++S.Count[Id];
				S.Area[Id] += M.GetTriArea(Tid);
				FVector3d A, B, C;
				M.GetTriVertices(Tid, A, B, C);
				S.Bounds[Id] += FVector(A);
				S.Bounds[Id] += FVector(B);
				S.Bounds[Id] += FVector(C);
				if (Id == 3)
				{
					const FVector3d N = M.GetTriNormal(Tid);
					if (FMath::Max(FMath::Abs(N.X), FMath::Abs(N.Z)) < 0.999)
					{
						S.bRevealAxisAligned = false;
					}
					if (N.Z > 0.999 && FMath::IsNearlyEqual(A.Z, ThresholdZ, 1e-3) && FMath::IsNearlyEqual(B.Z, ThresholdZ, 1e-3))
					{
						S.bThreshold = true;
					}
				}
			}
		});
		float Area = 0.f;
		UGeometryScriptLibrary_MeshQueryFunctions::GetMeshVolumeArea(Mesh, Area, S.Volume);
		return S;
	}

	FStats Build(const FDABWallLayout& Layout, const FDABOpeningLayout& Opening, double ThresholdZ = -1000.0)
	{
		UDynamicMesh* Mesh = NewObject<UDynamicMesh>();
		DABGeometry::BuildWall(*Mesh, Layout, &Opening, 100.f);
		return Read(Mesh, ThresholdZ);
	}

	UWorld* NewMap()
	{
		UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
		GEditor->ResetTransaction(FText::FromString(TEXT("DAB test")));
		return World;
	}

	/** Two pillars 500 cm apart along X, linked: the standard wall. */
	ADABWall* LinkedWall(UWorld* World, ADABColumn** OutA = nullptr, ADABColumn** OutB = nullptr)
	{
		ADABColumn* A = World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FVector(0.0, 0.0, 0.0)));
		ADABColumn* B = World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FVector(500.0, 0.0, 0.0)));
		UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
		Builder->Link(A, B);
		if (OutA) { *OutA = A; }
		if (OutB) { *OutB = B; }
		return Builder->FindWall(A, B);
	}

	/** A 500 cm wall along X at height Y, its own pair of pillars (LinkedWall always stands at Y = 0). */
	ADABWall* WallAt(UWorld* World, double Y)
	{
		ADABColumn* A = World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FVector(0.0, Y, 0.0)));
		ADABColumn* B = World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FVector(500.0, Y, 0.0)));
		UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
		Builder->Link(A, B);
		return Builder->FindWall(A, B);
	}

	/** A door preset whose actor is the Actor Fit test door (a 10 x 100 x 220 cm box off its pivot). */
	FDABInsertionPreset FitPreset(const TCHAR* Name, EDABActorFit Fit, float Margin, float Yaw = 0.f)
	{
		FDABInsertionPreset Preset;
		Preset.Name = Name;
		Preset.Kind = EDABInsertionKind::Door;
		Preset.Width = 90.f;
		Preset.Height = 210.f;
		Preset.DefaultSill = 0.f;
		Preset.FrameMode = EDABFrameMode::None;
		Preset.ActorClass = TSoftClassPtr<AActor>(ADABFitTestActor::StaticClass());
		Preset.ActorFit = Fit;
		Preset.ActorFitMargin = Margin;
		Preset.ActorYaw = Yaw;
		return Preset;
	}

	/** Where the test door's box ended up in the world. */
	FBox BoxOf(const ADABWall* Wall)
	{
		const ADABFitTestActor* Door = Cast<ADABFitTestActor>(Wall->InsertionActor.Get());
		return Door ? Door->Box->CalcBounds(Door->Box->GetComponentTransform()).GetBox() : FBox(ForceInit);
	}

	void Transact(TFunctionRef<void()> Body)
	{
		GEditor->BeginTransaction(TEXT("DABTest"), FText::FromString(TEXT("DAB test step")), nullptr);
		Body();
		GEditor->EndTransaction();
	}

	void EditProperty(UObject* Object, FName PropertyName, TFunctionRef<void()> Change)
	{
		Transact([&]()
		{
			FProperty* Property = FindFProperty<FProperty>(Object->GetClass(), PropertyName);
			check(Property);
			Object->Modify();
			Object->PreEditChange(Property);
			Change();
			FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
			Object->PostEditChangeProperty(Event);
		});
	}

	template <typename T>
	int32 CountLive(UWorld* World)
	{
		int32 Count = 0;
		for (TActorIterator<T> It(World); It; ++It)
		{
			if (IsValid(*It) && !It->IsActorBeingDestroyed())
			{
				++Count;
			}
		}
		return Count;
	}

	UMaterialInterface* Neutral()
	{
		return LoadObject<UMaterialInterface>(nullptr, UDABToolSettings::DefaultMaterialPath);
	}

	/** An in-memory preset asset the asset registry knows about (never saved). */
	UDABInsertionPresetAsset* MakePresetAsset(const TCHAR* AssetName, const FDABInsertionPreset& Preset)
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Game/DABTest/%s"), AssetName));
		UDABInsertionPresetAsset* Asset = NewObject<UDABInsertionPresetAsset>(Package, AssetName, RF_Public | RF_Standalone | RF_Transactional);
		Asset->Preset = Preset;
		FAssetRegistryModule::AssetCreated(Asset);
		return Asset;
	}

	void DropPresetAsset(UDABInsertionPresetAsset* Asset)
	{
		FAssetRegistryModule::AssetDeleted(Asset);
		Asset->ClearFlags(RF_Public | RF_Standalone);
		Asset->MarkAsGarbage();
	}
}

namespace DIT = DABInsertionTest;

// ---------------------------------------------------------------------------------------------------
// Pure opening maths
// ---------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABWindowCut, "DABTool.Geometry.WindowCutIsExactAndRevealIsSlot3", DIT::Flags)
bool FDABWindowCut::RunTest(const FString& Parameters)
{
	const FDABWallLayout L = DIT::Wall500();
	TestEqual(TEXT("interior floor at 10"), L.FloorZ, 10.0, 1e-6);
	TestEqual(TEXT("interior ceiling at 310"), L.CeilingZ, 310.0, 1e-6);
	TestEqual(TEXT("visible span starts at the pillar face"), L.VisibleStart, -235.0, 1e-6);
	TestEqual(TEXT("visible span ends at the pillar face"), L.VisibleEnd, 235.0, 1e-6);

	const FDABOpeningLayout O = DABGeometry::ComputeOpening(L, DIT::Opening(120, 120, 90, EDABInsertionKind::Window));
	TestTrue(TEXT("valid"), O.bValid);
	TestEqual(TEXT("no warnings"), O.Warnings.Num(), 0);
	TestEqual(TEXT("centre"), O.CentreX, 0.0, 1e-6);
	TestEqual(TEXT("bottom = floor 10 + sill 90"), O.BottomZ, 100.0, 1e-6);
	TestEqual(TEXT("cutter min"), O.Cutter.Min, FVector(-60.0, -11.0, 100.0), 1e-4f);
	TestEqual(TEXT("cutter max"), O.Cutter.Max, FVector(60.0, 11.0, 220.0), 1e-4f);

	const DIT::FStats S = DIT::Build(L, O);
	TestEqual(TEXT("volume = wall - 120 x 120 x 20"), double(S.Volume), 3033600.0 - 288000.0, 2745.6);
	TestEqual(TEXT("reveal area = 4 faces of 120 x 20"), S.Area[3], 9600.0, 0.5);
	TestTrue(TEXT("every reveal face is a side, the top or the bottom of the hole"), S.bRevealAxisAligned);
	TestEqual(TEXT("Outer face area = 474 x 320 - the hole"), S.Area[0], 474.0 * 320.0 - 14400.0, 0.5);
	TestEqual(TEXT("Inner face area = 474 x 320 - the hole"), S.Area[1], 474.0 * 320.0 - 14400.0, 0.5);
	TestEqual(TEXT("reveal bounds min"), S.Bounds[3].Min, FVector(-60.0, -10.0, 100.0), 1e-3f);
	TestEqual(TEXT("reveal bounds max"), S.Bounds[3].Max, FVector(60.0, 10.0, 220.0), 1e-3f);
	TestEqual(TEXT("no frame triangles"), S.Count[4], 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABDoorFloor, "DABTool.Geometry.DoorStopsAtTheInteriorFloor", DIT::Flags)
bool FDABDoorFloor::RunTest(const FString& Parameters)
{
	{
		const FDABWallLayout L = DIT::Wall500();
		const FDABOpeningLayout O = DABGeometry::ComputeOpening(L, DIT::Opening(90, 210, 0, EDABInsertionKind::Door));
		TestEqual(TEXT("door bottom at the interior floor"), O.BottomZ, 10.0, 1e-6);
		const DIT::FStats S = DIT::Build(L, O, 10.0);
		TestEqual(TEXT("volume = wall - 90 x 210 x 20"), double(S.Volume), 3033600.0 - 378000.0, 2655.6);
		TestEqual(TEXT("reveal area: sides, head and the threshold"), S.Area[3], 2.0 * 210 * 20 + 2.0 * 90 * 20, 0.5);
		TestTrue(TEXT("the floor buffer under the door is solid: a threshold face at z 10"), S.bThreshold);
	}
	{
		// No floor buffer: the door reaches the wall's bottom, so the cutter goes 1 cm below it (no coplanar faces).
		const FDABWallLayout L = DIT::Wall500(0.0);
		TestEqual(TEXT("no buffer: wall height 310"), L.Height, 310.0, 1e-6);
		const FDABOpeningLayout O = DABGeometry::ComputeOpening(L, DIT::Opening(90, 210, 0, EDABInsertionKind::Door));
		TestEqual(TEXT("no buffer: cutter below the wall"), O.Cutter.Min.Z, -1.0, 1e-6);
		const DIT::FStats S = DIT::Build(L, O, 0.0);
		TestEqual(TEXT("no buffer: volume"), double(S.Volume), 474.0 * 20 * 310 - 378000.0, 2560.8);
		TestEqual(TEXT("no buffer: reveal area, no threshold"), S.Area[3], 2.0 * 210 * 20 + 90.0 * 20, 0.5);
		TestFalse(TEXT("no buffer: no threshold face"), S.bThreshold);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABOpeningClamps, "DABTool.Geometry.OpeningClampsAndSaysSo", DIT::Flags)
bool FDABOpeningClamps::RunTest(const FString& Parameters)
{
	const FDABWallLayout L = DIT::Wall500();
	struct FCase
	{
		const TCHAR* Name;
		FDABOpeningInput In;
		double Offset;
		double Width;
		double Height;
		double Sill;
		int32 Warnings;
	};
	// Visible span -235..235, 1 cm margin to each pillar, interior 300 cm above the floor.
	const FCase Cases[] = {
		{ TEXT("past pillar A"), DIT::Opening(120, 120, 90, EDABInsertionKind::Window, EDABFrameMode::None, -1000), -174, 120, 120, 90, 1 },
		{ TEXT("past pillar B"), DIT::Opening(120, 120, 90, EDABInsertionKind::Window, EDABFrameMode::None, 1000), 174, 120, 120, 90, 1 },
		{ TEXT("wider than the wall"), DIT::Opening(600, 120, 90, EDABInsertionKind::Window), 0, 468, 120, 90, 1 },
		{ TEXT("taller than the room"), DIT::Opening(120, 400, 90, EDABInsertionKind::Window), 0, 120, 300, 0, 2 },
		{ TEXT("sill below the floor"), DIT::Opening(120, 120, -20, EDABInsertionKind::Window), 0, 120, 120, 0, 1 },
		{ TEXT("top above the ceiling"), DIT::Opening(120, 120, 250, EDABInsertionKind::Window), 0, 120, 120, 180, 1 },
	};
	for (const FCase& Case : Cases)
	{
		const FDABOpeningLayout O = DABGeometry::ComputeOpening(L, Case.In);
		TestTrue(FString::Printf(TEXT("%s: valid"), Case.Name), O.bValid);
		TestEqual(FString::Printf(TEXT("%s: offset"), Case.Name), O.HorizontalOffset, Case.Offset, 1e-6);
		TestEqual(FString::Printf(TEXT("%s: width"), Case.Name), O.Width, Case.Width, 1e-6);
		TestEqual(FString::Printf(TEXT("%s: height"), Case.Name), O.Height, Case.Height, 1e-6);
		TestEqual(FString::Printf(TEXT("%s: sill"), Case.Name), O.Sill, Case.Sill, 1e-6);
		TestEqual(FString::Printf(TEXT("%s: warnings"), Case.Name), O.Warnings.Num(), Case.Warnings);
	}

	FDABWallInput Tight;
	Tight.A = DIT::Pillar(0, 0);
	Tight.B = DIT::Pillar(31, 0);
	const FDABOpeningLayout None = DABGeometry::ComputeOpening(DABGeometry::ComputeWallLayout(Tight), DIT::Opening(90, 210, 0, EDABInsertionKind::Door));
	TestFalse(TEXT("a 1 cm wall gets no opening"), None.bValid);
	TestEqual(TEXT("a 1 cm wall says so"), None.Warnings.Num(), 1);

	FDABOpeningInput Off = DIT::Opening(90, 210, 0, EDABInsertionKind::Door);
	Off.bEnabled = false;
	TestFalse(TEXT("disabled: no opening"), DABGeometry::ComputeOpening(L, Off).bValid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABProceduralFrame, "DABTool.Geometry.ProceduralFrameSurroundsTheOpening", DIT::Flags)
bool FDABProceduralFrame::RunTest(const FString& Parameters)
{
	const FDABWallLayout L = DIT::Wall500();
	{
		// Window, 5 cm frame, 2 cm deeper than the wall: the wall is cut to the frame's outline and the frame fills it.
		const FDABOpeningLayout O = DABGeometry::ComputeOpening(L, DIT::Opening(120, 120, 90, EDABInsertionKind::Window, EDABFrameMode::Procedural));
		TestEqual(TEXT("window: cutter min"), O.Cutter.Min, FVector(-65.0, -11.0, 95.0), 1e-4f);
		TestEqual(TEXT("window: cutter max"), O.Cutter.Max, FVector(65.0, 11.0, 225.0), 1e-4f);
		TestEqual(TEXT("window: four frame pieces"), O.FramePieces.Num(), 4);
		const DIT::FStats S = DIT::Build(L, O);
		TestEqual(TEXT("window: volume = wall - 130 x 130 x 20 + frame 2500 x 22"), double(S.Volume), 3033600.0 - 338000.0 + 55000.0, 2750.6);
		TestEqual(TEXT("window: frame triangles (4 boxes)"), S.Count[4], 48);
		TestEqual(TEXT("window: frame bounds min"), S.Bounds[4].Min, FVector(-65.0, -11.0, 95.0), 1e-3f);
		TestEqual(TEXT("window: frame bounds max"), S.Bounds[4].Max, FVector(65.0, 11.0, 225.0), 1e-3f);
		TestEqual(TEXT("window: reveal = the frame outline's 4 faces"), S.Area[3], 4.0 * 130 * 20, 0.5);
		const FDABOpeningLayout Pushed = DABGeometry::ComputeOpening(L, DIT::Opening(120, 120, 90, EDABInsertionKind::Window, EDABFrameMode::Procedural, -1000));
		TestEqual(TEXT("window: clamping keeps the frame off the pillar"), Pushed.HorizontalOffset, -169.0, 1e-6);
	}
	{
		const FDABOpeningLayout O = DABGeometry::ComputeOpening(L, DIT::Opening(90, 210, 0, EDABInsertionKind::Door, EDABFrameMode::Procedural));
		TestEqual(TEXT("door: three frame pieces (no sill piece)"), O.FramePieces.Num(), 3);
		TestEqual(TEXT("door: cutter starts at the floor"), O.Cutter.Min.Z, 10.0, 1e-6);
		TestEqual(TEXT("door: cutter top = 10 + 210 + 5"), O.Cutter.Max.Z, 225.0, 1e-6);
		TestEqual(TEXT("door: frame triangles (3 boxes)"), DIT::Build(L, O).Count[4], 36);
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------
// Insertions on walls in an editor world
// ---------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABPresetOnWall, "DABTool.Insertions.PresetAppliesSizesAndCutsTheWall", DIT::Flags)
bool FDABPresetOnWall::RunTest(const FString& Parameters)
{
	UWorld* World = DIT::NewMap();
	ADABWall* Wall = DIT::LinkedWall(World);
	if (!TestNotNull(TEXT("wall"), Wall))
	{
		return false;
	}

	Wall->SetInsertionPreset(TEXT("Window"));
	TestTrue(TEXT("insertion on"), Wall->bHasInsertion);
	TestEqual(TEXT("width from preset"), Wall->InsertionWidth, 120.f);
	TestEqual(TEXT("height from preset"), Wall->InsertionHeight, 120.f);
	TestEqual(TEXT("sill from preset"), Wall->InsertionVerticalOffset, 90.f);
	TestTrue(TEXT("opening cut"), Wall->GetOpening().bValid);
	TestEqual(TEXT("no warnings"), Wall->Warnings.Num(), 0);
	DIT::FStats S = DIT::Read(Wall->Mesh->GetDynamicMesh());
	TestTrue(TEXT("reveal faces present"), S.Count[3] > 0);
	TestEqual(TEXT("procedural frame (4 boxes)"), S.Count[4], 48);
	for (int32 Slot = 0; Slot < 5; ++Slot)
	{
		TestTrue(FString::Printf(TEXT("slot %d is M_DAB_Default"), Slot), DIT::Neutral() && Wall->Mesh->GetMaterial(Slot) == DIT::Neutral());
	}
	TestTrue(TEXT("handle visible"), Wall->InsertionHandle->GetVisibleFlag());
	TestEqual(TEXT("handle extent"), Wall->InsertionHandle->GetUnscaledBoxExtent(), FVector(60.0, 11.0, 60.0), 1e-4f);
	TestEqual(TEXT("handle at the opening centre (10 + 90 + 60)"), Wall->InsertionHandle->GetRelativeLocation(), FVector(0.0, 0.0, 160.0), 1e-4f);
	TestNull(TEXT("no actor for a plain window"), Wall->InsertionActor.Get());

	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestFalse(TEXT("undo: insertion off"), Wall->bHasInsertion);
	S = DIT::Read(Wall->Mesh->GetDynamicMesh());
	TestEqual(TEXT("undo: no reveal"), S.Count[3], 0);
	TestEqual(TEXT("undo: no frame"), S.Count[4], 0);
	TestFalse(TEXT("undo: handle hidden"), Wall->InsertionHandle->GetVisibleFlag());

	TestTrue(TEXT("redo"), GEditor->RedoTransaction());
	DIT::EditProperty(Wall, GET_MEMBER_NAME_CHECKED(ADABWall, InsertionPreset), [&]() { Wall->InsertionPreset = TEXT("Door"); });
	TestEqual(TEXT("picking Door: width"), Wall->InsertionWidth, 90.f);
	TestEqual(TEXT("picking Door: height"), Wall->InsertionHeight, 210.f);
	TestEqual(TEXT("picking Door: sill"), Wall->InsertionVerticalOffset, 0.f);
	TestEqual(TEXT("picking Door: three-sided frame"), DIT::Read(Wall->Mesh->GetDynamicMesh()).Count[4], 36);

	// Ticking the box on a wall with no preset picks the first one.
	ADABWall* Other = DIT::LinkedWall(World);
	DIT::EditProperty(Other, GET_MEMBER_NAME_CHECKED(ADABWall, bHasInsertion), [&]() { Other->bHasInsertion = true; });
	TestEqual(TEXT("first preset picked"), Other->InsertionPreset, FName(TEXT("Door")));
	TestEqual(TEXT("first preset's width"), Other->InsertionWidth, 90.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABExampleActors, "DABTool.Insertions.ExampleActorsAreSpawnedPlacedConfiguredAndUndone", DIT::Flags)
bool FDABExampleActors::RunTest(const FString& Parameters)
{
	UWorld* World = DIT::NewMap();
	ADABColumn* A = nullptr;
	ADABColumn* B = nullptr;
	ADABWall* Wall = DIT::LinkedWall(World, &A, &B);

	Wall->SetInsertionPreset(TEXT("Door (example actor)"));
	ADABExampleDoor* Door = Cast<ADABExampleDoor>(Wall->InsertionActor.Get());
	if (!TestNotNull(TEXT("an example door was spawned"), Door))
	{
		return false;
	}
	TestEqual(TEXT("exactly one door"), DIT::CountLive<ADABExampleDoor>(World), 1);
	TestTrue(TEXT("attached to the wall"), Door->GetAttachParentActor() == Wall);
	TestEqual(TEXT("at the opening's bottom centre"), Door->GetActorLocation(), FVector(250.0, 0.0, 10.0), 1e-3f);
	TestEqual(TEXT("X out of the Outer face (left of A -> B)"), Door->GetActorForwardVector(), FVector(0.0, -1.0, 0.0), 1e-4f);
	TestEqual(TEXT("configured: width"), Door->LastInfo.Width, 90.f);
	TestEqual(TEXT("configured: height"), Door->LastInfo.Height, 210.f);
	TestEqual(TEXT("configured: wall thickness"), Door->LastInfo.WallThickness, 20.f);
	TestTrue(TEXT("configured: the wall and its pillars"), Door->LastInfo.Wall == Wall && Door->LastInfo.ColumnA == A && Door->LastInfo.ColumnB == B);
	TestEqual(TEXT("leaf sized to the opening"), Door->Leaf->GetRelativeScale3D(), FVector(0.04, 0.88, 2.09), 1e-4f);
	TestTrue(TEXT("managed tag"), Door->Tags.Contains(FName(TEXT("DAB.Managed"))));

	DIT::EditProperty(Wall, GET_MEMBER_NAME_CHECKED(ADABWall, bHasInsertion), [&]() { Wall->bHasInsertion = false; });
	TestEqual(TEXT("insertion off: door gone"), DIT::CountLive<ADABExampleDoor>(World), 0);
	TestNull(TEXT("insertion off: no pointer"), Wall->InsertionActor.Get());
	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo: door back"), DIT::CountLive<ADABExampleDoor>(World), 1);
	TestTrue(TEXT("undo: the wall points at it"), IsValid(Wall->InsertionActor) && Wall->InsertionActor->IsA<ADABExampleDoor>());

	DIT::EditProperty(Wall, GET_MEMBER_NAME_CHECKED(ADABWall, InsertionPreset), [&]() { Wall->InsertionPreset = TEXT("Window (example actor)"); });
	TestEqual(TEXT("switched preset: no door"), DIT::CountLive<ADABExampleDoor>(World), 0);
	TestEqual(TEXT("switched preset: one window"), DIT::CountLive<ADABExampleWindow>(World), 1);
	if (ADABExampleWindow* Window = Cast<ADABExampleWindow>(Wall->InsertionActor.Get()))
	{
		TestEqual(TEXT("window configured to 120 wide"), Window->LastInfo.Width, 120.f);
		TestEqual(TEXT("window at the sill (10 + 90)"), Window->GetActorLocation().Z, 100.0, 1e-3);
	}

	UDABBuilderSubsystem::Get(World)->Unlink(A, B);
	TestEqual(TEXT("unlink: the window goes with its wall"), DIT::CountLive<ADABExampleWindow>(World), 0);
	TestTrue(TEXT("undo unlink"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo unlink: the window is back"), DIT::CountLive<ADABExampleWindow>(World), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABHandleDrag, "DABTool.Insertions.HandleDragWritesClampedOffsets", DIT::Flags)
bool FDABHandleDrag::RunTest(const FString& Parameters)
{
	UWorld* World = DIT::NewMap();
	ADABWall* Wall = DIT::LinkedWall(World);
	Wall->SetInsertionPreset(TEXT("Window"));
	UDABInsertionComponent* Handle = Wall->InsertionHandle;

	auto Drag = [&](const FVector& To)
	{
		DIT::Transact([&]() { Handle->Modify(); Handle->SetRelativeLocation(To); Handle->PostEditComponentMove(true); });
	};

	// Sill = 200 - floor 10 - half the 120 cm height.
	Drag(FVector(100.0, 50.0, 200.0));
	TestEqual(TEXT("drag: horizontal offset"), Wall->InsertionHorizontalOffset, 100.f);
	TestEqual(TEXT("drag: sill"), Wall->InsertionVerticalOffset, 130.f);
	TestEqual(TEXT("drag: handle snapped onto the wall"), Handle->GetRelativeLocation(), FVector(100.0, 0.0, 200.0), 1e-4f);

	// Far away: clamped to 235 - 1 - frame 5 - 60 along, 300 - frame 5 - 120 up.
	Drag(FVector(5000.0, 0.0, 5000.0));
	TestEqual(TEXT("far drag: offset clamped"), Wall->InsertionHorizontalOffset, 169.f);
	TestEqual(TEXT("far drag: sill clamped"), Wall->InsertionVerticalOffset, 175.f);
	TestEqual(TEXT("far drag: handle at the clamped place"), Handle->GetRelativeLocation(), FVector(169.0, 0.0, 245.0), 1e-4f);

	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo: offset"), Wall->InsertionHorizontalOffset, 100.f);
	TestEqual(TEXT("undo: sill"), Wall->InsertionVerticalOffset, 130.f);
	TestEqual(TEXT("undo: handle"), Handle->GetRelativeLocation(), FVector(100.0, 0.0, 200.0), 1e-4f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABPresetAssets, "DABTool.Insertions.PresetAssetsAndAMissingActorClass", DIT::Flags)
bool FDABPresetAssets::RunTest(const FString& Parameters)
{
	FProperty* PresetProperty = FindFProperty<FProperty>(ADABWall::StaticClass(), GET_MEMBER_NAME_CHECKED(ADABWall, InsertionPreset));
	const FString OptionsFunction = PresetProperty ? PresetProperty->GetMetaData(TEXT("GetOptions")) : FString();
	TestEqual(TEXT("the preset dropdown asks GetInsertionPresetNames"), OptionsFunction, FString(TEXT("GetInsertionPresetNames")));
	TestNotNull(TEXT("which is a UFUNCTION on the wall"), ADABWall::StaticClass()->FindFunctionByName(*OptionsFunction));

	FDABInsertionPreset Porthole;
	Porthole.Name = TEXT("Porthole");
	Porthole.Kind = EDABInsertionKind::Window;
	Porthole.Width = 60.f;
	Porthole.Height = 60.f;
	Porthole.DefaultSill = 120.f;
	Porthole.FrameMode = EDABFrameMode::None;
	Porthole.ActorClass = TSoftClassPtr<AActor>(FSoftObjectPath(TEXT("/Game/DABTest/BP_Missing.BP_Missing_C")));
	UDABInsertionPresetAsset* Asset = DIT::MakePresetAsset(TEXT("DA_Porthole"), Porthole);

	UWorld* World = DIT::NewMap();
	ADABWall* Wall = DIT::LinkedWall(World);
	TestTrue(TEXT("the asset preset is offered"), Wall->GetInsertionPresetNames().Contains(FName(TEXT("Porthole"))));
	TestTrue(TEXT("built-ins come first"), Wall->GetInsertionPresetNames()[0] == FName(TEXT("Door")));

	Wall->SetInsertionPreset(TEXT("Porthole"));
	TestEqual(TEXT("asset preset: width"), Wall->InsertionWidth, 60.f);
	TestEqual(TEXT("asset preset: sill"), Wall->InsertionVerticalOffset, 120.f);
	TestNull(TEXT("missing class: no actor"), Wall->InsertionActor.Get());
	TestTrue(TEXT("missing class: the hole is still cut"), DIT::Read(Wall->Mesh->GetDynamicMesh()).Count[3] > 0);
	TestTrue(TEXT("missing class: one warning that says so"), Wall->Warnings.Num() == 1 && Wall->Warnings[0].Contains(TEXT("could not be found")));

	DIT::DropPresetAsset(Asset);
	Wall->Rebuild();
	TestTrue(TEXT("preset gone: the opening keeps its size and warns"), Wall->GetOpening().bValid && Wall->Warnings.Num() == 1 && Wall->Warnings[0].Contains(TEXT("not found")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABFrameMeshAndOwnSize, "DABTool.Insertions.FrameMeshAndActorChosenSize", DIT::Flags)
bool FDABFrameMeshAndOwnSize::RunTest(const FString& Parameters)
{
	FDABInsertionPreset CubeFrame;
	CubeFrame.Name = TEXT("Cube frame");
	CubeFrame.Width = 100.f;
	CubeFrame.Height = 200.f;
	CubeFrame.FrameMode = EDABFrameMode::StaticMesh;
	CubeFrame.FrameMesh = TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(TEXT("/Engine/BasicShapes/Cube.Cube")));
	UDABInsertionPresetAsset* FrameAsset = DIT::MakePresetAsset(TEXT("DA_CubeFrame"), CubeFrame);

	FDABInsertionPreset OwnSize;
	OwnSize.Name = TEXT("Own size door");
	OwnSize.ActorClass = TSoftClassPtr<AActor>(ADABExampleDoor::StaticClass());
	OwnSize.bOpeningSizeFromActor = true;
	UDABInsertionPresetAsset* OwnAsset = DIT::MakePresetAsset(TEXT("DA_OwnSizeDoor"), OwnSize);

	UWorld* World = DIT::NewMap();
	ADABWall* Wall = DIT::LinkedWall(World);
	Wall->SetInsertionPreset(TEXT("Cube frame"));
	DIT::EditProperty(Wall, GET_MEMBER_NAME_CHECKED(ADABWall, InsertionWidth), [&]() { Wall->InsertionWidth = 50.f; });
	TestTrue(TEXT("frame mesh shown"), Wall->FrameMesh->IsVisible());
	TestTrue(TEXT("frame mesh is the preset's"), Wall->FrameMesh->GetStaticMesh() == CubeFrame.FrameMesh.LoadSynchronous());
	TestEqual(TEXT("frame mesh at the opening's bottom centre"), Wall->FrameMesh->GetRelativeLocation(), FVector(0.0, 0.0, 10.0), 1e-4f);
	TestEqual(TEXT("frame mesh scaled from 100 x 200 to 50 x 200"), Wall->FrameMesh->GetRelativeScale3D(), FVector(0.5, 1.0, 1.0), 1e-4f);
	TestEqual(TEXT("a mesh frame cuts only the opening (no procedural frame)"), DIT::Read(Wall->Mesh->GetDynamicMesh()).Count[4], 0);

	Wall->SetInsertionPreset(TEXT("Own size door"));
	TestFalse(TEXT("plain preset: frame mesh hidden"), Wall->FrameMesh->IsVisible());
	ADABExampleDoor* Door = Cast<ADABExampleDoor>(Wall->InsertionActor.Get());
	if (TestNotNull(TEXT("own-size door spawned"), Door))
	{
		TestEqual(TEXT("door not asking: the wall's width"), Wall->GetOpening().Width, 90.0, 1e-6);
		Door->bUseOwnSize = true;
		Door->OwnSize = FVector2D(100.0, 220.0);
		Wall->Rebuild();
		TestEqual(TEXT("door asking: its width"), Wall->GetOpening().Width, 100.0, 1e-6);
		TestEqual(TEXT("door asking: its height"), Wall->GetOpening().Height, 220.0, 1e-6);
		TestEqual(TEXT("door told the size it asked for"), Door->LastInfo.Width, 100.f);
	}

	DIT::DropPresetAsset(FrameAsset);
	DIT::DropPresetAsset(OwnAsset);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABDoorSwing, "DABTool.Insertions.ExampleDoorSwingsInward", DIT::Flags)
bool FDABDoorSwing::RunTest(const FString& Parameters)
{
	UWorld* World = DIT::NewMap();
	for (const EDABHingeSide Side : { EDABHingeSide::Left, EDABHingeSide::Right })
	{
		const TCHAR* Name = Side == EDABHingeSide::Left ? TEXT("left hinge") : TEXT("right hinge");
		ADABExampleDoor* Door = World->SpawnActor<ADABExampleDoor>(ADABExampleDoor::StaticClass(), FTransform::Identity);
		FDABOpeningInfo Info;
		Info.Width = 90.f;
		Info.Height = 210.f;
		Info.HingeSide = Side;
		DABInsertionCalls::Configure(Door, Info);

		Door->SetDoorOpen(true);
		Door->Tick(1.0f);
		TestEqual(FString::Printf(TEXT("%s: hinge yaw open"), Name), double(Door->Hinge->GetRelativeRotation().Yaw), Side == EDABHingeSide::Left ? -90.0 : 90.0, 1e-3);
		TestTrue(FString::Printf(TEXT("%s: the leaf swung inward (to -X)"), Name), Door->Leaf->GetComponentLocation().X < -40.0);
		Door->SetDoorOpen(false);
		Door->Tick(1.0f);
		TestEqual(FString::Printf(TEXT("%s: closed again"), Name), double(Door->Hinge->GetRelativeRotation().Yaw), 0.0, 1e-3);
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------
// Removing openings (owner, 2026-10-23: "we forgot to add possibility to delete insertions")
// ---------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABRemoveOpenings, "DABTool.Insertions.RemoveOpeningClearsWallsInOneUndoStep", DIT::Flags)
bool FDABRemoveOpenings::RunTest(const FString& Parameters)
{
	UWorld* World = DIT::NewMap();
	ADABWall* WithDoor = DIT::WallAt(World, 0.0);
	ADABWall* WithWindow = DIT::WallAt(World, 1000.0);
	ADABWall* Plain = DIT::WallAt(World, 2000.0);
	if (!TestTrue(TEXT("three walls"), WithDoor && WithWindow && Plain))
	{
		return false;
	}
	WithDoor->SetInsertionPreset(TEXT("Door (example actor)"));
	WithWindow->SetInsertionPreset(TEXT("Window"));
	TestEqual(TEXT("before: one door actor"), DIT::CountLive<ADABExampleDoor>(World), 1);

	TestEqual(TEXT("removed from the two walls that have one"), DABBuildActions::RemoveInsertions({ WithDoor, WithWindow, Plain }), 2);
	for (ADABWall* Wall : { WithDoor, WithWindow })
	{
		const FString Name = Wall == WithDoor ? TEXT("door wall") : TEXT("window wall");
		TestFalse(Name + TEXT(": insertion off"), Wall->bHasInsertion);
		TestFalse(Name + TEXT(": no opening"), Wall->GetOpening().bValid);
		const DIT::FStats S = DIT::Read(Wall->Mesh->GetDynamicMesh());
		TestEqual(Name + TEXT(": no reveal"), S.Count[3], 0);
		TestEqual(Name + TEXT(": no frame"), S.Count[4], 0);
		TestFalse(Name + TEXT(": handle hidden"), Wall->InsertionHandle->GetVisibleFlag());
	}
	TestEqual(TEXT("the door actor went with its opening"), DIT::CountLive<ADABExampleDoor>(World), 0);
	TestNull(TEXT("no pointer left"), WithDoor->InsertionActor.Get());
	TestEqual(TEXT("the preset name stays (ticking the box brings it back)"), WithDoor->InsertionPreset, FName(TEXT("Door (example actor)")));

	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestTrue(TEXT("one undo brings both back"), WithDoor->bHasInsertion && WithWindow->bHasInsertion);
	TestTrue(TEXT("undo: openings cut again"), WithDoor->GetOpening().bValid && WithWindow->GetOpening().bValid);
	TestEqual(TEXT("undo: the door actor is back"), DIT::CountLive<ADABExampleDoor>(World), 1);
	TestTrue(TEXT("undo: the wall points at it"), IsValid(WithDoor->InsertionActor) && WithDoor->InsertionActor->IsA<ADABExampleDoor>());
	TestEqual(TEXT("undo: the window wall's frame again"), DIT::Read(WithWindow->Mesh->GetDynamicMesh()).Count[4], 48);

	TestTrue(TEXT("redo"), GEditor->RedoTransaction());
	TestTrue(TEXT("redo: both gone again"), !WithDoor->bHasInsertion && !WithWindow->bHasInsertion);
	TestEqual(TEXT("redo: no door actor"), DIT::CountLive<ADABExampleDoor>(World), 0);

	const int32 Before = GEditor->Trans->GetQueueLength();
	TestEqual(TEXT("walls with nothing to remove: none removed"), DABBuildActions::RemoveInsertions({ WithDoor, WithWindow, Plain }), 0);
	TestEqual(TEXT("nothing removed: no undo step"), GEditor->Trans->GetQueueLength(), Before);
	TestEqual(TEXT("an empty list"), DABBuildActions::RemoveInsertions({}), 0);

	DIT::EditProperty(WithDoor, GET_MEMBER_NAME_CHECKED(ADABWall, bHasInsertion), [&]() { WithDoor->bHasInsertion = true; });
	TestEqual(TEXT("ticking Has Insertion again: the same preset"), WithDoor->InsertionPreset, FName(TEXT("Door (example actor)")));
	TestEqual(TEXT("ticking Has Insertion again: its door actor"), DIT::CountLive<ADABExampleDoor>(World), 1);
	TestTrue(TEXT("ticking Has Insertion again: the opening is cut"), WithDoor->GetOpening().bValid);
	TestEqual(TEXT("ticking Has Insertion again: the door's width"), WithDoor->InsertionWidth, 90.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABRemoveBySelection, "DABTool.Insertions.RemoveOpeningFindsWallsFromSelectedDoors", DIT::Flags)
bool FDABRemoveBySelection::RunTest(const FString& Parameters)
{
	UWorld* World = DIT::NewMap();
	ADABWall* First = DIT::WallAt(World, 0.0);
	ADABWall* Second = DIT::WallAt(World, 1000.0);
	ADABWall* Third = DIT::WallAt(World, 2000.0);
	First->SetInsertionPreset(TEXT("Door (example actor)"));
	Second->SetInsertionPreset(TEXT("Window (example actor)"));
	Third->SetInsertionPreset(TEXT("Door"));

	auto Select = [](std::initializer_list<AActor*> Actors)
	{
		GEditor->SelectNone(false, true);
		for (AActor* Actor : Actors)
		{
			GEditor->SelectActor(Actor, true, false);
		}
	};
	auto Found = [](const TArray<ADABWall*>& Walls) { return TSet<ADABWall*>(Walls); };

	Select({ First->InsertionActor.Get() });
	TestTrue(TEXT("a selected door names its wall"), Found(DABBuildActions::GetSelectedOpeningWalls()).Array() == TArray<ADABWall*>{ First });
	Select({ First, First->InsertionActor.Get() });
	TestEqual(TEXT("a wall and its own door: the wall once"), DABBuildActions::GetSelectedOpeningWalls().Num(), 1);
	Select({ Third, Second->InsertionActor.Get() });
	const TSet<ADABWall*> Mixed = Found(DABBuildActions::GetSelectedOpeningWalls());
	TestTrue(TEXT("a wall plus another wall's window: both walls"), Mixed.Num() == 2 && Mixed.Contains(Third) && Mixed.Contains(Second));

	TestEqual(TEXT("the panel's Remove on that selection"), DABBuildActions::RemoveInsertions(DABBuildActions::GetSelectedOpeningWalls()), 2);
	TestTrue(TEXT("the unrelated selected wall stays selected"), Third->IsSelected());
	TestEqual(TEXT("the removed window leaves the selection"), GEditor->GetSelectedActors()->Num(), 1);
	TestTrue(TEXT("those two lost their openings, the first kept its door"), !Third->bHasInsertion && !Second->bHasInsertion && First->bHasInsertion);
	TestEqual(TEXT("the window actor is gone"), DIT::CountLive<ADABExampleWindow>(World), 0);
	TestEqual(TEXT("the door actor stays"), DIT::CountLive<ADABExampleDoor>(World), 1);
	GEditor->SelectNone(true, true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABDeleteDoorActor, "DABTool.Insertions.DeletingTheDoorActorRemovesTheOpening", DIT::Flags)
bool FDABDeleteDoorActor::RunTest(const FString& Parameters)
{
	UWorld* World = DIT::NewMap();
	ADABColumn* A = nullptr;
	ADABColumn* B = nullptr;
	ADABWall* Wall = DIT::LinkedWall(World, &A, &B);
	Wall->SetInsertionPreset(TEXT("Door (example actor)"));
	AActor* Door = Wall->InsertionActor.Get();
	if (!TestNotNull(TEXT("a door actor"), Door))
	{
		return false;
	}

	// As the Delete key does: the selection deleted inside one transaction.
	GEditor->SelectNone(false, true);
	GEditor->SelectActor(Door, true, false);
	DIT::Transact([&]() { GEditor->edactDeleteSelected(World, true, false, false); });
	TestEqual(TEXT("the door actor is gone"), DIT::CountLive<ADABExampleDoor>(World), 0);
	TestFalse(TEXT("the wall dropped its opening"), Wall->bHasInsertion);
	TestFalse(TEXT("no opening cut"), Wall->GetOpening().bValid);
	TestNull(TEXT("no pointer left"), Wall->InsertionActor.Get());
	DIT::EditProperty(Wall, GET_MEMBER_NAME_CHECKED(ADABWall, Thickness), [&]() { Wall->Thickness = 25.f; });
	TestEqual(TEXT("a later edit does not put a door back"), DIT::CountLive<ADABExampleDoor>(World), 0);
	TestTrue(TEXT("undo the edit"), GEditor->UndoTransaction());

	TestTrue(TEXT("undo the delete"), GEditor->UndoTransaction());
	TestTrue(TEXT("undo: the opening is back"), Wall->bHasInsertion && Wall->GetOpening().bValid);
	TestEqual(TEXT("undo: one door actor"), DIT::CountLive<ADABExampleDoor>(World), 1);
	TestTrue(TEXT("undo: the wall points at it"), IsValid(Wall->InsertionActor) && Wall->InsertionActor->IsA<ADABExampleDoor>());

	// The wall's own destroys are not hand deletes: a preset swap keeps the opening, an unlink takes the actor along.
	DIT::EditProperty(Wall, GET_MEMBER_NAME_CHECKED(ADABWall, InsertionPreset), [&]() { Wall->InsertionPreset = TEXT("Window (example actor)"); });
	TestTrue(TEXT("preset swap: still an opening"), Wall->bHasInsertion);
	TestEqual(TEXT("preset swap: one window"), DIT::CountLive<ADABExampleWindow>(World), 1);
	TestEqual(TEXT("preset swap: no door"), DIT::CountLive<ADABExampleDoor>(World), 0);
	UDABBuilderSubsystem::Get(World)->Unlink(A, B);
	TestEqual(TEXT("unlink: the window goes with its wall"), DIT::CountLive<ADABExampleWindow>(World), 0);
	GEditor->SelectNone(true, true);
	return true;
}

// ---------------------------------------------------------------------------------------------------
// Actor Fit (owner, 2026-10-23: a custom door that did not match its opening)
// ---------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABFitOpeningToActor, "DABTool.Insertions.ActorFitCutsTheOpeningToTheActor", DIT::Flags)
bool FDABFitOpeningToActor::RunTest(const FString& Parameters)
{
	UDABInsertionPresetAsset* Asset = DIT::MakePresetAsset(TEXT("DA_FitOpening"), DIT::FitPreset(TEXT("Fit opening"), EDABActorFit::OpeningFitsActor, 1.f));
	UWorld* World = DIT::NewMap();
	ADABWall* Wall = DIT::LinkedWall(World);
	Wall->SetInsertionPreset(TEXT("Fit opening"));
	ADABFitTestActor* Door = Cast<ADABFitTestActor>(Wall->InsertionActor.Get());
	if (!TestNotNull(TEXT("the test door was spawned"), Door) || !TestNotNull(TEXT("with the cube"), Door->Box->GetStaticMesh().Get()))
	{
		DIT::DropPresetAsset(Asset);
		return false;
	}
	TestEqual(TEXT("the engine cube is 100 cm, centred"), Door->Box->GetStaticMesh()->GetBoundingBox(), FBox(FVector(-50.0), FVector(50.0)));

	// 100 wide + 1 cm each side, 220 high + 1 cm at the top; the 600 cm trigger sphere does not count.
	TestEqual(TEXT("opening width from the actor"), double(Wall->GetOpening().Width), 102.0, 1e-3);
	TestEqual(TEXT("opening height from the actor"), double(Wall->GetOpening().Height), 221.0, 1e-3);
	TestEqual(TEXT("no warnings"), Wall->Warnings.Num(), 0);
	// Centred by its box, not its pivot: along the wall around x = 250, across it around y = 0, standing on the floor (10).
	const FBox Placed = DIT::BoxOf(Wall);
	TestEqual(TEXT("the door's box: min"), Placed.Min, FVector(200.0, -5.0, 10.0), 0.01f);
	TestEqual(TEXT("the door's box: max"), Placed.Max, FVector(300.0, 5.0, 230.0), 0.01f);
	TestEqual(TEXT("not stretched"), Door->GetActorScale3D(), FVector::OneVector, 1e-4f);

	DIT::EditProperty(Wall, GET_MEMBER_NAME_CHECKED(ADABWall, InsertionHorizontalOffset), [&]() { Wall->InsertionHorizontalOffset = 50.f; });
	TestEqual(TEXT("slid 50 along the wall: the door follows"), DIT::BoxOf(Wall).Min.X, 250.0, 0.01);
	TestEqual(TEXT("slid: still 102 wide"), double(Wall->GetOpening().Width), 102.0, 1e-3);

	Door->Box->SetVisibility(false);
	Wall->Rebuild();
	TestTrue(TEXT("nothing visible: a warning says so"), Wall->Warnings.Num() == 1 && Wall->Warnings[0].Contains(TEXT("nothing visible to measure")));
	TestEqual(TEXT("nothing visible: the preset's width"), double(Wall->GetOpening().Width), 90.0, 1e-3);
	TestEqual(TEXT("nothing visible: the preset's height"), double(Wall->GetOpening().Height), 210.0, 1e-3);
	DIT::DropPresetAsset(Asset);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABFitActorToOpening, "DABTool.Insertions.ActorFitStretchesTheActorToTheOpening", DIT::Flags)
bool FDABFitActorToOpening::RunTest(const FString& Parameters)
{
	TArray<UDABInsertionPresetAsset*> Assets = {
		DIT::MakePresetAsset(TEXT("DA_FitActor"), DIT::FitPreset(TEXT("Fit actor"), EDABActorFit::ActorFitsOpening, 0.f)),
		DIT::MakePresetAsset(TEXT("DA_FitActorMargin"), DIT::FitPreset(TEXT("Fit actor margin"), EDABActorFit::ActorFitsOpening, 2.f)),
		DIT::MakePresetAsset(TEXT("DA_FitActorTurned"), DIT::FitPreset(TEXT("Fit actor turned"), EDABActorFit::ActorFitsOpening, 0.f, 90.f)) };
	UWorld* World = DIT::NewMap();

	ADABWall* Wall = DIT::WallAt(World, 0.0);
	Wall->SetInsertionPreset(TEXT("Fit actor"));
	TestEqual(TEXT("the opening keeps the preset's width"), double(Wall->GetOpening().Width), 90.0, 1e-3);
	FBox Placed = DIT::BoxOf(Wall);
	TestEqual(TEXT("stretched to 90 x 210: min"), Placed.Min, FVector(205.0, -5.0, 10.0), 0.01f);
	TestEqual(TEXT("stretched to 90 x 210: max"), Placed.Max, FVector(295.0, 5.0, 220.0), 0.01f);
	TestEqual(TEXT("the actor's scale"), Wall->InsertionActor->GetActorScale3D(), FVector(1.0, 0.9, 210.0 / 220.0), 1e-4f);

	// The wall's own Insertion Width resizes the door on that wall, and undo takes it back.
	DIT::EditProperty(Wall, GET_MEMBER_NAME_CHECKED(ADABWall, InsertionWidth), [&]() { Wall->InsertionWidth = 120.f; });
	Placed = DIT::BoxOf(Wall);
	TestEqual(TEXT("120 wide on this wall: min x"), Placed.Min.X, 190.0, 0.01);
	TestEqual(TEXT("120 wide on this wall: max x"), Placed.Max.X, 310.0, 0.01);
	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	Placed = DIT::BoxOf(Wall);
	TestEqual(TEXT("undo: 90 again, min x"), Placed.Min.X, 205.0, 0.01);
	TestEqual(TEXT("undo: 90 again, max x"), Placed.Max.X, 295.0, 0.01);

	ADABWall* WithMargin = DIT::WallAt(World, 1000.0);
	WithMargin->SetInsertionPreset(TEXT("Fit actor margin"));
	Placed = DIT::BoxOf(WithMargin);
	TestEqual(TEXT("2 cm margin: min"), Placed.Min, FVector(207.0, 995.0, 10.0), 0.01f);
	TestEqual(TEXT("2 cm margin: max"), Placed.Max, FVector(293.0, 1005.0, 218.0), 0.01f);

	// Turned 90 degrees, the box is 10 along the wall and 100 deep: stretched 9 times along the wall, depth untouched.
	ADABWall* Turned = DIT::WallAt(World, 2000.0);
	Turned->SetInsertionPreset(TEXT("Fit actor turned"));
	Placed = DIT::BoxOf(Turned);
	TestEqual(TEXT("turned: min"), Placed.Min, FVector(205.0, 1950.0, 10.0), 0.01f);
	TestEqual(TEXT("turned: max"), Placed.Max, FVector(295.0, 2050.0, 220.0), 0.01f);

	for (UDABInsertionPresetAsset* Asset : Assets)
	{
		DIT::DropPresetAsset(Asset);
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------
// Preset edits reach the walls (owner, 2026-10-23: a cleared frame mesh left "leftovers" and an empty-named warning)
// ---------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABPresetEditsReachWalls, "DABTool.Insertions.PresetEditsReachTheWallsWithNoLeftovers", DIT::Flags)
bool FDABPresetEditsReachWalls::RunTest(const FString& Parameters)
{
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UMaterialInterface* Grid = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial"));
	UMaterialInterface* Override = DIT::Neutral();
	if (!TestNotNull(TEXT("engine cube"), Cube) || !TestNotNull(TEXT("engine grid material"), Grid) || !TestNotNull(TEXT("the plugin's neutral material"), Override)
		|| !TestTrue(TEXT("the cube's own material is not the override"), Cube->GetMaterial(0) != Override))
	{
		return false;
	}
	FDABInsertionPreset Framed;
	Framed.Name = TEXT("Edited frame");
	Framed.FrameMode = EDABFrameMode::StaticMesh;
	Framed.FrameMesh = Cube;
	Framed.FrameMaterial = Override;
	UDABInsertionPresetAsset* Asset = DIT::MakePresetAsset(TEXT("DA_EditedFrame"), Framed);
	// As the asset editor does: one property edit of the preset, in a transaction. No wall is rebuilt by hand below.
	auto EditPreset = [&](TFunctionRef<void(FDABInsertionPreset&)> Change)
	{
		DIT::EditProperty(Asset, GET_MEMBER_NAME_CHECKED(UDABInsertionPresetAsset, Preset), [&]() { Change(Asset->Preset); });
	};

	UWorld* World = DIT::NewMap();
	ADABWall* Wall = DIT::LinkedWall(World);
	Wall->SetInsertionPreset(TEXT("Edited frame"));
	TestTrue(TEXT("the frame mesh shows"), Wall->FrameMesh->IsVisible() && Wall->FrameMesh->GetStaticMesh() == Cube);
	TestTrue(TEXT("with the preset's material"), Wall->FrameMesh->GetMaterial(0) == Override);

	EditPreset([](FDABInsertionPreset& Preset) { Preset.FrameMaterial.Reset(); });
	TestTrue(TEXT("material cleared: the mesh's own material, no leftover override"), Wall->FrameMesh->GetMaterial(0) == Cube->GetMaterial(0));
	TestEqual(TEXT("material cleared: no override left on the component"), Wall->FrameMesh->OverrideMaterials.Num(), 0);

	EditPreset([](FDABInsertionPreset& Preset) { Preset.FrameMesh.Reset(); });
	TestFalse(TEXT("mesh cleared: no frame shows"), Wall->FrameMesh->IsVisible());
	TestNull(TEXT("mesh cleared: no mesh left on the component"), Wall->FrameMesh->GetStaticMesh().Get());
	TestTrue(TEXT("mesh cleared: one warning naming the preset and what to do"), Wall->Warnings.Num() == 1
		&& Wall->Warnings[0].Contains(TEXT("'Edited frame' has a static mesh frame but no frame mesh"))
		&& !Wall->Warnings[0].Contains(TEXT("''")));

	EditPreset([](FDABInsertionPreset& Preset) { Preset.FrameMesh = TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(TEXT("/Game/DABTest/SM_Missing.SM_Missing"))); });
	TestTrue(TEXT("a mesh that is gone: the warning names its path"), Wall->Warnings.Num() == 1
		&& Wall->Warnings[0].Contains(TEXT("'/Game/DABTest/SM_Missing.SM_Missing' could not be loaded")));

	EditPreset([](FDABInsertionPreset& Preset) { Preset.FrameMode = EDABFrameMode::None; });
	TestEqual(TEXT("frame mode None: no warning"), Wall->Warnings.Num(), 0);

	// The actor follows the preset too: given, cleared, and the clearing undone.
	EditPreset([](FDABInsertionPreset& Preset) { Preset.ActorClass = TSoftClassPtr<AActor>(ADABExampleDoor::StaticClass()); });
	TestEqual(TEXT("actor class given: the wall spawns its door"), DIT::CountLive<ADABExampleDoor>(World), 1);
	EditPreset([](FDABInsertionPreset& Preset) { Preset.ActorClass.Reset(); });
	TestEqual(TEXT("actor class cleared: no door left"), DIT::CountLive<ADABExampleDoor>(World), 0);
	TestNull(TEXT("actor class cleared: no pointer left"), Wall->InsertionActor.Get());
	TestTrue(TEXT("undo the clearing"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo: the door is back"), DIT::CountLive<ADABExampleDoor>(World), 1);
	TestTrue(TEXT("undo: the wall points at it"), IsValid(Wall->InsertionActor) && Wall->InsertionActor->IsA<ADABExampleDoor>());

	// The project settings (Project Settings edits the class default object; here the event is sent as it does,
	// without writing the config file).
	UDABToolSettings* Settings = GetMutableDefault<UDABToolSettings>();
	const TSoftObjectPtr<UMaterialInterface> OldOuter = Settings->WallOuterMaterial;
	FProperty* OuterProperty = FindFProperty<FProperty>(UDABToolSettings::StaticClass(), GET_MEMBER_NAME_CHECKED(UDABToolSettings, WallOuterMaterial));
	auto Broadcast = [&](EPropertyChangeType::Type Type)
	{
		FPropertyChangedEvent Event(OuterProperty, Type);
		FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(Settings, Event);
	};
	Settings->WallOuterMaterial = Grid;
	Broadcast(EPropertyChangeType::Interactive);
	TestTrue(TEXT("settings mid-drag: walls wait"), Wall->Mesh->GetMaterial(0) == DIT::Neutral());
	Broadcast(EPropertyChangeType::ValueSet);
	TestTrue(TEXT("settings set: the wall's Outer face takes the new default"), Wall->Mesh->GetMaterial(0) == Grid);
	Settings->WallOuterMaterial = OldOuter;
	Broadcast(EPropertyChangeType::ValueSet);
	TestTrue(TEXT("settings back: the old default again"), Wall->Mesh->GetMaterial(0) == DIT::Neutral());

	DIT::DropPresetAsset(Asset);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
