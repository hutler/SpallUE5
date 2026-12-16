// M3 automation tests: rooms from the pillar graph (pure), the room outline (pure), then rooms on real pillars in
// an editor world: closing and opening loops, partitions, crossings, undo. Rooms make no geometry: floor and
// ceiling generation was removed (owner, 2026-10-22).
// Helpers are qualified (DRT::) because unity builds merge this file with the other test files.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/DynamicMeshComponent.h"
#include "DABBuildActions.h"
#include "DABBuilderSubsystem.h"
#include "DABColumn.h"
#include "DABGeometry.h"
#include "DABGraph.h"
#include "DABToolSettings.h"
#include "DABWall.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GeometryScript/MeshQueryFunctions.h"
#include "Materials/MaterialInterface.h"
#include "Tests/AutomationEditorCommon.h"
#include "UDynamicMesh.h"

namespace DABRoomTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	TArray<FVector2D> Square() { return { { 0, 0 }, { 500, 0 }, { 500, 400 }, { 0, 400 } }; }

	bool HasEdge(const FDABGraphFace& Face, int32 A, int32 B)
	{
		for (int32 I = 0; I < Face.Nodes.Num(); ++I)
		{
			const int32 U = Face.Nodes[I];
			const int32 V = Face.Nodes[(I + 1) % Face.Nodes.Num()];
			if ((U == A && V == B) || (U == B && V == A))
			{
				return true;
			}
		}
		return false;
	}

	/** Per material slot 0-2: area and last normal. */
	struct FSlots
	{
		double Area[3] = { 0, 0, 0 };
		FVector Normal[3];
		int32 Triangles = 0;
	};

	FSlots Read(const UDynamicMesh* Mesh)
	{
		FSlots S;
		Mesh->ProcessMesh([&S](const UE::Geometry::FDynamicMesh3& M)
		{
			const UE::Geometry::FDynamicMeshMaterialAttribute* Ids = M.Attributes()->GetMaterialID();
			for (const int32 Tid : M.TriangleIndicesItr())
			{
				const int32 Id = Ids->GetValue(Tid);
				++S.Triangles;
				if (Id >= 0 && Id < 3)
				{
					S.Area[Id] += M.GetTriArea(Tid);
					S.Normal[Id] = FVector(M.GetTriNormal(Tid));
				}
			}
		});
		return S;
	}

	FBox Bounds(UDynamicMeshComponent* Component)
	{
		return UGeometryScriptLibrary_MeshQueryFunctions::GetMeshBoundingBox(Component->GetDynamicMesh());
	}

	UWorld* NewMap()
	{
		UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
		GEditor->ResetTransaction(FText::FromString(TEXT("DAB test")));
		return World;
	}

	ADABColumn* Column(UWorld* World, double X, double Y)
	{
		return World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FVector(X, Y, 0.0)));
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

	void Move(ADABColumn* Column, const FVector& To)
	{
		Transact([&]() { Column->Modify(); Column->SetActorLocation(To); Column->PostEditMove(true); });
	}

	/** Four pillars on the 500 x 400 rectangle, linked all round (the last link closes the room). */
	TArray<ADABColumn*> Room(UWorld* World, bool bClose = true)
	{
		TArray<ADABColumn*> P;
		for (const FVector2D& Corner : Square())
		{
			P.Add(Column(World, Corner.X, Corner.Y));
		}
		UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
		Builder->Link(P[0], P[1]);
		Builder->Link(P[1], P[2]);
		Builder->Link(P[2], P[3]);
		if (bClose)
		{
			Builder->Link(P[3], P[0]);
		}
		return P;
	}

	/** Every actor of a DABTool class in the world: rooms must add none. */
	int32 CountDABActors(UWorld* World)
	{
		int32 Count = 0;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			Count += (IsValid(*It) && !It->IsActorBeingDestroyed() && It->GetClass()->GetOutermost()->GetName() == TEXT("/Script/DABToolBreach")) ? 1 : 0;
		}
		return Count;
	}

	UMaterialInterface* WorldGrid() { return LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial")); }
	UMaterialInterface* EngineDefault() { return LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/DefaultMaterial.DefaultMaterial")); }
}

namespace DRT = DABRoomTest;

// ---------------------------------------------------------------------------------------------------
// Pure: rooms in the graph
// ---------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABGraphSquare, "DABTool.Rooms.GraphSquareIsOneRoom", DRT::Flags)
bool FDABGraphSquare::RunTest(const FString& Parameters)
{
	const TArray<FVector2D> P = DRT::Square();
	// Edges given in mixed directions on purpose.
	const FDABGraphResult R = DABGraph::FindRooms(P, { { 0, 1 }, { 2, 1 }, { 2, 3 }, { 0, 3 } });
	if (!TestEqual(TEXT("one room"), R.Faces.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("four pillars"), R.Faces[0].Nodes.Num(), 4);
	TestEqual(TEXT("area 500 x 400"), R.Faces[0].Area, 200000.0, 1e-6);
	TArray<FVector2D> Polygon;
	for (const int32 Node : R.Faces[0].Nodes)
	{
		Polygon.Add(P[Node]);
	}
	TestTrue(TEXT("counter-clockwise"), DABGraph::SignedArea(Polygon) > 0.0);
	TestEqual(TEXT("no crossings"), R.Crossings.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABGraphCases, "DABTool.Rooms.GraphFindsExactlyTheRooms", DRT::Flags)
bool FDABGraphCases::RunTest(const FString& Parameters)
{
	{
		const TArray<FVector2D> P = { { 0, 0 }, { 500, 0 }, { 1000, 0 }, { 1000, 400 }, { 500, 400 }, { 0, 400 } };
		const FDABGraphResult R = DABGraph::FindRooms(P, { { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 4 }, { 4, 5 }, { 5, 0 }, { 1, 4 } });
		TestEqual(TEXT("two rooms sharing a wall"), R.Faces.Num(), 2);
		TestEqual(TEXT("the shared wall is walked by both"), DABGraph::CountFacesWithEdge(R.Faces, 1, 4), 2);
		TestEqual(TEXT("an outside wall by one"), DABGraph::CountFacesWithEdge(R.Faces, 0, 1), 1);
		for (const FDABGraphFace& Face : R.Faces)
		{
			TestEqual(TEXT("each 500 x 400"), Face.Area, 200000.0, 1e-6);
		}
	}
	{
		const TArray<FVector2D> P = { { 0, 0 }, { 600, 0 }, { 600, 300 }, { 300, 300 }, { 300, 600 }, { 0, 600 } };
		const FDABGraphResult R = DABGraph::FindRooms(P, { { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 4 }, { 4, 5 }, { 5, 0 } });
		TestTrue(TEXT("L-shape: one room of six pillars"), R.Faces.Num() == 1 && R.Faces[0].Nodes.Num() == 6);
		TestTrue(TEXT("L-shape: area 600x300 + 300x300"), R.Faces.Num() == 1 && FMath::IsNearlyEqual(R.Faces[0].Area, 270000.0, 1e-6));
	}
	{
		const FDABGraphResult R = DABGraph::FindRooms(DRT::Square(), { { 0, 1 }, { 1, 2 }, { 2, 3 } });
		TestEqual(TEXT("open chain: no room"), R.Faces.Num(), 0);
	}
	{
		TArray<FVector2D> P = DRT::Square();
		for (const FVector2D& Corner : DRT::Square())
		{
			P.Add(Corner + FVector2D(2000, 0));
		}
		const FDABGraphResult R = DABGraph::FindRooms(P, { { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 }, { 0, 2 }, { 1, 3 }, { 4, 5 }, { 5, 6 }, { 6, 7 }, { 7, 4 } });
		TestEqual(TEXT("crossing diagonals: only the clean square is a room"), R.Faces.Num(), 1);
		TestTrue(TEXT("crossing diagonals: the clean square"), R.Faces.Num() == 1 && R.Faces[0].Nodes.Contains(4));
		TestEqual(TEXT("crossing diagonals: reported"), R.Crossings.Num(), 1);
	}
	{
		TArray<FVector2D> P = DRT::Square();
		P.Add({ 250, 200 });
		const FDABGraphResult R = DABGraph::FindRooms(P, { { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 }, { 0, 4 } });
		TestTrue(TEXT("a wall sticking into the room: still one room of four"), R.Faces.Num() == 1 && R.Faces[0].Nodes.Num() == 4);
	}
	{
		const FDABGraphResult R = DABGraph::FindRooms(DRT::Square(), { { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 }, { 0, 2 } });
		TestEqual(TEXT("one diagonal: two triangles"), R.Faces.Num(), 2);
		for (const FDABGraphFace& Face : R.Faces)
		{
			TestEqual(TEXT("each half the square"), Face.Area, 100000.0, 1e-6);
		}
	}
	{
		const TArray<FVector2D> P = { { 0, 0 }, { 500, 0 }, { 250, 0 } };
		const FDABGraphResult R = DABGraph::FindRooms(P, { { 0, 1 }, { 0, 2 } });
		TestEqual(TEXT("overlapping links: reported"), R.Crossings.Num(), 1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABRoomOutline, "DABTool.Rooms.OutlineFollowsTheWallFaces", DRT::Flags)
bool FDABRoomOutline::RunTest(const FString& Parameters)
{
	{
		const DABGeometry::FRoomPolygon R = DABGeometry::ComputeRoomPolygon(DRT::Square(), { 10, 10, 10, 10 });
		TestTrue(TEXT("20 cm walls: valid"), R.bValid);
		TestEqual(TEXT("20 cm walls: area 480 x 380"), R.Area, 182400.0, 1e-6);
		if (TestEqual(TEXT("20 cm walls: four corners"), R.Points.Num(), 4))
		{
			TestTrue(TEXT("first corner at (10, 10)"), R.Points[0].Equals(FVector2D(10, 10), 1e-6));
			TestTrue(TEXT("third corner at (490, 390)"), R.Points[2].Equals(FVector2D(490, 390), 1e-6));
		}
	}
	{
		const DABGeometry::FRoomPolygon R = DABGeometry::ComputeRoomPolygon(DRT::Square(), { 10, 10, 15, 10 });
		TestEqual(TEXT("one wall flush outside (face 15 cm in): area 480 x 375"), R.Area, 180000.0, 1e-6);
	}
	{
		// A straight run through a middle pillar whose two walls differ: the outline steps.
		const TArray<FVector2D> Loop = { { 0, 0 }, { 250, 0 }, { 500, 0 }, { 500, 400 }, { 0, 400 } };
		const DABGeometry::FRoomPolygon R = DABGeometry::ComputeRoomPolygon(Loop, { 10, 20, 10, 10, 10 });
		TestEqual(TEXT("step: six points"), R.Points.Num(), 6);
		TestEqual(TEXT("step: area"), R.Area, 182400.0 - 240.0 * 10.0, 1e-6);
	}
	{
		const TArray<FVector2D> Tiny = { { 0, 0 }, { 30, 0 }, { 30, 30 }, { 0, 30 } };
		const DABGeometry::FRoomPolygon R = DABGeometry::ComputeRoomPolygon(Tiny, { 20, 20, 20, 20 });
		TestFalse(TEXT("walls thicker than the room: invalid"), R.bValid);
		TestEqual(TEXT("walls thicker than the room: says so"), R.Warnings.Num(), 1);
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------
// Rooms on real pillars
// ---------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABClosingLoop, "DABTool.Rooms.ClosingALoopMakesOneRoomAndUndoRemovesIt", DRT::Flags)
bool FDABClosingLoop::RunTest(const FString& Parameters)
{
	UWorld* World = DRT::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	TArray<ADABColumn*> P = DRT::Room(World, false);
	TestEqual(TEXT("three walls, no room yet"), Builder->GetRoomCount(), 0);

	TMap<ADABWall*, TPair<bool, FVector>> Before;
	for (ADABWall* Wall : Builder->GetAllWalls())
	{
		Before.Add(Wall, { Wall->bFlipSides, Wall->GetActorTransform().TransformVectorNoScale(DRT::Read(Wall->Mesh->GetDynamicMesh()).Normal[0]) });
	}

	Builder->Link(P[3], P[0]);
	TestEqual(TEXT("closing the loop: one room"), Builder->GetRoomCount(), 1);
	TestEqual(TEXT("no level warnings"), Builder->GetLevelWarnings().Num(), 0);
	TestEqual(TEXT("a room makes no geometry: four pillars and four walls are every DAB actor"), DRT::CountDABActors(World), 8);
	for (const TPair<ADABWall*, TPair<bool, FVector>>& Entry : Before)
	{
		ADABWall* Wall = Entry.Key;
		TestEqual(TEXT("closing a room flips no wall"), Wall->bFlipSides, Entry.Value.Key);
		TestEqual(TEXT("closing a room keeps every Outer face where it was"),
			Wall->GetActorTransform().TransformVectorNoScale(DRT::Read(Wall->Mesh->GetDynamicMesh()).Normal[0]), Entry.Value.Value, 1e-4f);
		TestFalse(TEXT("an outside wall is no partition"), Wall->bIsPartition);
	}

	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo: no room"), Builder->GetRoomCount(), 0);
	TestTrue(TEXT("redo"), GEditor->RedoTransaction());
	TestEqual(TEXT("redo: the room again"), Builder->GetRoomCount(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABPartition, "DABTool.Rooms.SharedWallIsAPartitionWithInnerOnBothFaces", DRT::Flags)
bool FDABPartition::RunTest(const FString& Parameters)
{
	UWorld* World = DRT::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	const FVector2D Corners[] = { { 0, 0 }, { 500, 0 }, { 1000, 0 }, { 1000, 400 }, { 500, 400 }, { 0, 400 } };
	TArray<ADABColumn*> P;
	for (const FVector2D& C : Corners)
	{
		P.Add(DRT::Column(World, C.X, C.Y));
	}
	const int32 Links[][2] = { { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 4 }, { 4, 5 }, { 5, 0 }, { 1, 4 } };
	for (const auto& L : Links)
	{
		Builder->Link(P[L[0]], P[L[1]]);
	}
	TestEqual(TEXT("two rooms"), Builder->GetRoomCount(), 2);
	TestEqual(TEXT("rooms make no geometry: six pillars and seven walls are every DAB actor"), DRT::CountDABActors(World), 13);

	ADABWall* Shared = Builder->FindWall(P[1], P[4]);
	ADABWall* Outside = Builder->FindWall(P[0], P[1]);
	TestTrue(TEXT("the shared wall is a partition"), Shared->bIsPartition);
	TestFalse(TEXT("an outside wall is not"), Outside->bIsPartition);

	for (ADABWall* Wall : { Shared, Outside })
	{
		DRT::EditProperty(Wall, GET_MEMBER_NAME_CHECKED(ADABWall, OuterMaterial), [&]() { Wall->OuterMaterial = DRT::WorldGrid(); });
		DRT::EditProperty(Wall, GET_MEMBER_NAME_CHECKED(ADABWall, InnerMaterial), [&]() { Wall->InnerMaterial = DRT::EngineDefault(); });
	}
	TestTrue(TEXT("partition: the Outer face shows the Inner material"), Shared->Mesh->GetMaterial(0) == DRT::EngineDefault());
	TestTrue(TEXT("partition: the Inner face too"), Shared->Mesh->GetMaterial(1) == DRT::EngineDefault());
	TestTrue(TEXT("outside wall: Outer stays Outer"), Outside->Mesh->GetMaterial(0) == DRT::WorldGrid());
	DRT::EditProperty(Shared, GET_MEMBER_NAME_CHECKED(ADABWall, bPartitionInnerBothSides), [&]() { Shared->bPartitionInnerBothSides = false; });
	TestTrue(TEXT("opted out: the partition's Outer face shows Outer"), Shared->Mesh->GetMaterial(0) == DRT::WorldGrid());

	Builder->Unlink(P[1], P[4]);
	TestEqual(TEXT("removing the partition merges the rooms"), Builder->GetRoomCount(), 1);
	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo: two rooms again"), Builder->GetRoomCount(), 2);
	ADABWall* Restored = Builder->FindWall(P[1], P[4]);
	TestTrue(TEXT("undo: the partition flag is back"), Restored && Restored->bIsPartition);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABCrossing, "DABTool.Rooms.CrossingLinksGetNoRoomAndSayWhy", DRT::Flags)
bool FDABCrossing::RunTest(const FString& Parameters)
{
	UWorld* World = DRT::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	TArray<ADABColumn*> P = DRT::Room(World);
	TestEqual(TEXT("a room"), Builder->GetRoomCount(), 1);

	// Pull pillar 2 across so the link 1-2 crosses 3-0.
	DRT::Move(P[2], FVector(-200.0, 200.0, 0.0));
	TestEqual(TEXT("crossing: no room"), Builder->GetRoomCount(), 0);
	TestTrue(TEXT("crossing: the level says why"), Builder->GetLevelWarnings().Num() == 1 && Builder->GetLevelWarnings()[0].Contains(TEXT("cross")));
	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo: the room is back"), Builder->GetRoomCount(), 1);

	Builder->Link(P[0], P[2]);
	TestEqual(TEXT("a diagonal splits it into two rooms"), Builder->GetRoomCount(), 2);
	Builder->Link(P[1], P[3]);
	TestEqual(TEXT("the second diagonal crosses the first: no rooms"), Builder->GetRoomCount(), 0);
	TestEqual(TEXT("and one warning"), Builder->GetLevelWarnings().Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABGraphFloors, "DABTool.Rooms.GraphFloorsAboveEachOtherAreSeparateRooms", DRT::Flags)
bool FDABGraphFloors::RunTest(const FString& Parameters)
{
	// Two 500 x 400 squares with the same corners in plan: nodes 0-3 below, 4-7 above.
	TArray<FVector2D> Points = DRT::Square();
	Points.Append(DRT::Square());
	TArray<FIntPoint> Edges = { { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 }, { 4, 5 }, { 5, 6 }, { 6, 7 }, { 7, 4 } };
	TArray<FVector2D> Spans;
	for (int32 I = 0; I < 8; ++I)
	{
		Spans.Add(I < 4 ? FVector2D(0.0, 320.0) : FVector2D(320.0, 640.0));
	}

	// In plan alone every link lies on one of the other square's and touches two more.
	const FDABGraphResult Flat = DABGraph::FindRooms(Points, Edges);
	TestEqual(TEXT("one floor: 4 x 3 conflicts"), Flat.Crossings.Num(), 12);
	TestEqual(TEXT("one floor: no rooms"), Flat.Faces.Num(), 0);

	const FDABGraphResult Floors = DABGraph::FindRooms(Points, Edges, Spans);
	TestEqual(TEXT("two floors meeting at z 320: nothing conflicts"), Floors.Crossings.Num(), 0);
	if (TestEqual(TEXT("two floors: two rooms"), Floors.Faces.Num(), 2))
	{
		for (const FDABGraphFace& Face : Floors.Faces)
		{
			const bool bLow = Face.Nodes.Contains(0);
			TestEqual(TEXT("each room 500 x 400"), Face.Area, 200000.0, 1e-6);
			TestTrue(TEXT("each room on one floor"), Face.Nodes.Num() == 4 && Face.Nodes.ContainsByPredicate([bLow](int32 Node) { return (Node < 4) != bLow; }) == false);
		}
	}

	// Heights that overlap: the walls really are in each other. Pairs come back in the caller's edge indices.
	TArray<FVector2D> Overlapping = Spans;
	for (int32 I = 4; I < 8; ++I)
	{
		Overlapping[I] = FVector2D(100.0, 420.0);
	}
	const FDABGraphResult Inside = DABGraph::FindRooms(Points, Edges, Overlapping);
	TestEqual(TEXT("overlapping heights: 12 conflicts"), Inside.Crossings.Num(), 12);
	TestTrue(TEXT("the link 0-1 and the one on it, 4-5"), Inside.Crossings.Contains(FIntPoint(0, 4)));
	TestEqual(TEXT("overlapping heights: no rooms"), Inside.Faces.Num(), 0);

	// A pillar linked to the one standing on it (same spot, the spans only touch): no wall, left out, and the
	// indices of the links after it still come back right.
	Edges.Insert(FIntPoint(0, 4), 0);
	Spans.Insert(FVector2D(320.0, 320.0), 0);
	Overlapping.Insert(FVector2D(320.0, 320.0), 0);
	const FDABGraphResult Linked = DABGraph::FindRooms(Points, Edges, Spans);
	TestEqual(TEXT("linked up the stack: still two rooms"), Linked.Faces.Num(), 2);
	TestEqual(TEXT("linked up the stack: nothing conflicts"), Linked.Crossings.Num(), 0);
	TestTrue(TEXT("indices after a left-out link"), DABGraph::FindRooms(Points, Edges, Overlapping).Crossings.Contains(FIntPoint(1, 5)));

	// A lower corner linked to the opposite upper corner: in plan a diagonal through both rooms, but the pillars share
	// no height, so there is no wall and both rooms stay whole.
	Edges.Add(FIntPoint(0, 6));
	Spans.Add(FVector2D(320.0, 320.0));
	const FDABGraphResult Diagonal = DABGraph::FindRooms(Points, Edges, Spans);
	TestEqual(TEXT("a link with no shared height: still two rooms"), Diagonal.Faces.Num(), 2);
	TestEqual(TEXT("each still 500 x 400"), Diagonal.Faces.Num() == 2 ? Diagonal.Faces[0].Area + Diagonal.Faces[1].Area : 0.0, 400000.0, 1e-6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABSecondFloor, "DABTool.Rooms.ASecondFloorOnStackedPillarsIsItsOwnRoom", DRT::Flags)
bool FDABSecondFloor::RunTest(const FString& Parameters)
{
	UWorld* World = DRT::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	const TArray<ADABColumn*> Low = DRT::Room(World);
	TArray<ADABColumn*> High;
	for (const ADABColumn* Below : Low)
	{
		FDABPlacement Placement;
		const FVector Top = Below->GetActorLocation() + FVector(0.0, 0.0, 2000.0);
		DABBuildActions::FindPlacement(World, FRay(Top, FVector(0.0, 0.0, -1.0)), Placement);
		High.Add(DABBuildActions::PlaceColumn(World, Placement));
	}
	if (!TestTrue(TEXT("four pillars stacked"), High.Num() == 4 && !High.Contains(nullptr)))
	{
		return false;
	}
	TestEqual(TEXT("stacked on the corner pillar (10 + 300 + 10)"), High[0]->GetActorLocation(), FVector(0.0, 0.0, 320.0), 1e-3f);
	// Linked starting one corner later than the floor below, as in the owner's level.
	Builder->Link(High[1], High[2]);
	Builder->Link(High[2], High[3]);
	Builder->Link(High[3], High[0]);
	Builder->Link(High[0], High[1]);
	TestEqual(TEXT("two rooms, one per floor"), Builder->GetRoomCount(), 2);
	TestEqual(TEXT("no level warnings"), Builder->GetLevelWarnings().Num(), 0);

	Builder->Link(Low[0], High[0]);
	TestEqual(TEXT("a pillar linked to the one on it: still two rooms"), Builder->GetRoomCount(), 2);
	TestEqual(TEXT("and no level warnings"), Builder->GetLevelWarnings().Num(), 0);

	// A third ring at z 100 runs through both floors: those walls really are in each other.
	TArray<ADABColumn*> Middle;
	for (const FVector2D& Corner : DRT::Square())
	{
		Middle.Add(World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FVector(Corner.X, Corner.Y, 100.0))));
	}
	for (int32 I = 0; I < 4; ++I)
	{
		Builder->Link(Middle[I], Middle[(I + 1) % 4]);
	}
	TestEqual(TEXT("a ring through both floors: no rooms"), Builder->GetRoomCount(), 0);
	TestEqual(TEXT("12 conflicts with each floor"), Builder->GetLevelWarnings().Num(), 24);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABRoomEdits, "DABTool.Rooms.EditsKeepOrBreakTheRoomAndUndo", DRT::Flags)
bool FDABRoomEdits::RunTest(const FString& Parameters)
{
	UWorld* World = DRT::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	TArray<ADABColumn*> P = DRT::Room(World);

	// Widen the room by 100 cm (two pillars, one undo step): still one room.
	DRT::Transact([&]()
	{
		for (ADABColumn* Column : { P[1], P[2] })
		{
			Column->Modify();
			Column->SetActorLocation(Column->GetActorLocation() + FVector(100.0, 0.0, 0.0));
			Column->PostEditMove(true);
		}
	});
	TestEqual(TEXT("wider: still one room"), Builder->GetRoomCount(), 1);

	// Wall thickness, side and alignment never change a room.
	ADABWall* Wall = Builder->FindWall(P[0], P[1]);
	DRT::EditProperty(Wall, GET_MEMBER_NAME_CHECKED(ADABWall, Thickness), [&]() { Wall->Thickness = 40.f; });
	Wall->FlipSides();
	DRT::EditProperty(Wall, GET_MEMBER_NAME_CHECKED(ADABWall, Alignment), [&]() { Wall->Alignment = EDABWallAlignment::Inner; });
	TestEqual(TEXT("a 40 cm, flipped, Inner-flush wall: still one room"), Builder->GetRoomCount(), 1);
	TestFalse(TEXT("... and still no partition"), Wall->bIsPartition);

	DRT::Transact([&]() { World->EditorDestroyActor(P[2], true); });
	TestEqual(TEXT("deleting a pillar: no room"), Builder->GetRoomCount(), 0);
	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo: the room is back"), Builder->GetRoomCount(), 1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
