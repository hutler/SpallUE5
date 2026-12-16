// M1 automation tests: the wall layout maths (pure, exact numbers) and the pillar/wall actors in an editor
// world (links, mirroring, spawn and destroy, rebuilds, undo and redo). Run with Tools/test.ps1.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/DynamicMeshComponent.h"
#include "DABBuilderSubsystem.h"
#include "DABColumn.h"
#include "DABExampleDoor.h"
#include "Components/StaticMeshComponent.h"
#include "GeometryScript/MeshAssetFunctions.h"
#include "DABGeometry.h"
#include "DABToolSettings.h"
#include "DABWall.h"
#include "Engine/StaticMesh.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Editor.h"
#include "Engine/Selection.h"
#include "Engine/World.h"
#include "GeometryScript/MeshQueryFunctions.h"
#include "Materials/Material.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Tests/AutomationEditorCommon.h"
#include "UDynamicMesh.h"

namespace DABWallTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	FDABPillarFootprint Pillar(double X, double Y, double Yaw = 0.0, double Half = 15.0, double Base = 0.0, double Top = 320.0)
	{
		FDABPillarFootprint P;
		P.Center = FVector2D(X, Y);
		P.YawDegrees = Yaw;
		P.HalfX = Half;
		P.HalfY = Half;
		P.BaseZ = Base;
		P.TopZ = Top;
		return P;
	}

	FDABWallInput Input(const FDABPillarFootprint& A, const FDABPillarFootprint& B, double Thickness = 20.0,
		EDABWallAlignment Alignment = EDABWallAlignment::Centre, bool bFlip = false)
	{
		FDABWallInput In;
		In.A = A;
		In.B = B;
		In.Thickness = Thickness;
		In.Alignment = Alignment;
		In.bFlipSides = bFlip;
		return In;
	}

	bool CornersInside(const FDABWallLayout& Layout, const FDABWallInput& In)
	{
		return DABGeometry::IsInsideFootprint(In.A, Layout.EndCapCorners[0]) && DABGeometry::IsInsideFootprint(In.A, Layout.EndCapCorners[1])
			&& DABGeometry::IsInsideFootprint(In.B, Layout.EndCapCorners[2]) && DABGeometry::IsInsideFootprint(In.B, Layout.EndCapCorners[3]);
	}

	/** Per material slot 0-2: triangle count, the (last) triangle normal, and the UV bounds. */
	struct FSlotStats
	{
		int32 Count[3] = { 0, 0, 0 };
		int32 Other = 0;
		FVector Normal[3];
		FBox2D UVBounds[3] = { FBox2D(ForceInit), FBox2D(ForceInit), FBox2D(ForceInit) };
	};

	FSlotStats ReadSlots(const UDynamicMesh* Mesh)
	{
		FSlotStats Stats;
		Mesh->ProcessMesh([&Stats](const UE::Geometry::FDynamicMesh3& M)
		{
			const UE::Geometry::FDynamicMeshMaterialAttribute* Ids = M.Attributes()->GetMaterialID();
			const UE::Geometry::FDynamicMeshUVOverlay* UVs = M.Attributes()->PrimaryUV();
			for (const int32 Tid : M.TriangleIndicesItr())
			{
				const int32 Id = Ids ? Ids->GetValue(Tid) : -1;
				if (Id < 0 || Id > 2)
				{
					++Stats.Other;
					continue;
				}
				++Stats.Count[Id];
				Stats.Normal[Id] = FVector(M.GetTriNormal(Tid));
				if (UVs && UVs->IsSetTriangle(Tid))
				{
					const UE::Geometry::FIndex3i Tri = UVs->GetTriangle(Tid);
					for (int32 K = 0; K < 3; ++K)
					{
						const FVector2f UV = UVs->GetElement(Tri[K]);
						Stats.UVBounds[Id] += FVector2D(UV.X, UV.Y);
					}
				}
			}
		});
		return Stats;
	}

	FBox LocalBox(const ADABWall* Wall)
	{
		return UGeometryScriptLibrary_MeshQueryFunctions::GetMeshBoundingBox(Wall->Mesh->GetDynamicMesh());
	}

	UWorld* NewMap()
	{
		UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
		GEditor->ResetTransaction(FText::FromString(TEXT("DAB test")));
		return World;
	}

	ADABColumn* SpawnColumn(UWorld* World, double X, double Y)
	{
		return World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FVector(X, Y, 0.0)));
	}

	/** One undo step, the way the editor wraps a user action. */
	void Transact(TFunctionRef<void()> Body)
	{
		GEditor->BeginTransaction(TEXT("DABTest"), FText::FromString(TEXT("DAB test step")), nullptr);
		Body();
		GEditor->EndTransaction();
	}

	/** A details-panel edit: one transaction, Modify, PreEditChange, change, PostEditChangeProperty. */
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

	UMaterialInterface* Neutral()
	{
		return LoadObject<UMaterialInterface>(nullptr, UDABToolSettings::DefaultMaterialPath);
	}
}

using namespace DABWallTest;

// ---------------------------------------------------------------------------------------------------
// Pure layout maths
// ---------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABWallSquarePillars, "DABTool.Geometry.WallBetweenSquarePillarsIsAnExactBox", Flags)
bool FDABWallSquarePillars::RunTest(const FString& Parameters)
{
	// 30 cm pillars 500 cm apart, 20 cm wall: faces at 15 and 485, end caps 2 cm inside -> 474 long.
	const FDABWallInput In = Input(Pillar(0, 0), Pillar(500, 0));
	const FDABWallLayout L = DABGeometry::ComputeWallLayout(In);
	TestTrue(TEXT("valid"), L.bValid);
	TestEqual(TEXT("no warnings"), L.Warnings.Num(), 0);
	TestEqual(TEXT("XStart"), L.XStart, -237.0, 1e-6);
	TestEqual(TEXT("XEnd"), L.XEnd, 237.0, 1e-6);
	TestEqual(TEXT("YMin"), L.YMin, -10.0, 1e-6);
	TestEqual(TEXT("YMax"), L.YMax, 10.0, 1e-6);
	TestEqual(TEXT("Height = 10 + 300 + 10"), L.Height, 320.0, 1e-6);
	TestEqual(TEXT("Outer is local -Y"), L.OuterSign, -1.0);
	TestEqual(TEXT("location"), L.Transform.GetLocation(), FVector(250.0, 0.0, 0.0), 1e-6f);
	TestEqual(TEXT("yaw"), L.Transform.Rotator().Yaw, 0.0, 1e-6);
	TestTrue(TEXT("end caps inside both pillars"), CornersInside(L, In));

	UDynamicMesh* Mesh = NewObject<UDynamicMesh>();
	DABGeometry::BuildWall(*Mesh, L, 100.f);
	TestEqual(TEXT("triangles"), Mesh->GetTriangleCount(), 12);
	const FBox Box = UGeometryScriptLibrary_MeshQueryFunctions::GetMeshBoundingBox(Mesh);
	TestEqual(TEXT("box min"), Box.Min, FVector(-237.0, -10.0, 0.0), 1e-4f);
	TestEqual(TEXT("box max"), Box.Max, FVector(237.0, 10.0, 320.0), 1e-4f);
	float Area = 0.f, Volume = 0.f;
	UGeometryScriptLibrary_MeshQueryFunctions::GetMeshVolumeArea(Mesh, Area, Volume);
	TestEqual(TEXT("volume 474 x 20 x 320"), Volume, 3033600.f, 2.f);

	const FSlotStats Slots = ReadSlots(Mesh);
	TestEqual(TEXT("Outer triangles"), Slots.Count[0], 2);
	TestEqual(TEXT("Inner triangles"), Slots.Count[1], 2);
	TestEqual(TEXT("Edge triangles"), Slots.Count[2], 8);
	TestEqual(TEXT("no other slots"), Slots.Other, 0);
	TestEqual(TEXT("Outer normal (local)"), Slots.Normal[0], FVector(0.0, -1.0, 0.0), 1e-4f);
	TestEqual(TEXT("Inner normal (local)"), Slots.Normal[1], FVector(0.0, 1.0, 0.0), 1e-4f);
	// UE is left-handed: walking +X with Z up, the left hand points to -Y.
	TestEqual(TEXT("Outer faces the left of A -> B (world)"), L.Transform.TransformVectorNoScale(Slots.Normal[0]), FVector(0.0, -1.0, 0.0), 1e-4f);

	const FVector2D UVSize = Slots.UVBounds[0].GetSize();
	const bool bUVs = (FMath::IsNearlyEqual(UVSize.X, 4.74, 1e-3) && FMath::IsNearlyEqual(UVSize.Y, 3.20, 1e-3))
		|| (FMath::IsNearlyEqual(UVSize.X, 3.20, 1e-3) && FMath::IsNearlyEqual(UVSize.Y, 4.74, 1e-3));
	TestTrue(FString::Printf(TEXT("Outer face UVs span 4.74 x 3.20 tiles of 100 cm (got %.4f x %.4f)"), UVSize.X, UVSize.Y), bUVs);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABWallFlipAlign, "DABTool.Geometry.WallFlipAndAlignment", Flags)
bool FDABWallFlipAlign::RunTest(const FString& Parameters)
{
	const FDABPillarFootprint A = Pillar(0, 0);
	const FDABPillarFootprint B = Pillar(500, 0);

	{
		const FDABWallLayout L = DABGeometry::ComputeWallLayout(Input(A, B, 20.0, EDABWallAlignment::Centre, true));
		TestEqual(TEXT("flipped: Outer is local +Y"), L.OuterSign, 1.0);
		UDynamicMesh* Mesh = NewObject<UDynamicMesh>();
		DABGeometry::BuildWall(*Mesh, L);
		TestEqual(TEXT("flipped: Outer normal"), ReadSlots(Mesh).Normal[0], FVector(0.0, 1.0, 0.0), 1e-4f);
	}

	struct FCase
	{
		const TCHAR* Name;
		EDABWallAlignment Alignment;
		bool bFlip;
		double YMin;
		double YMax;
	};
	// Flush with a 30 cm pillar: the face lines up at 15. A flush face would z-fight with the pillar's face
	// over the overlap, so flush walls stop exactly at the pillar face: 470 long instead of 474.
	const FCase Cases[] = {
		{ TEXT("Outer"), EDABWallAlignment::Outer, false, -15.0, 5.0 },
		{ TEXT("Outer flipped"), EDABWallAlignment::Outer, true, -5.0, 15.0 },
		{ TEXT("Inner"), EDABWallAlignment::Inner, false, -5.0, 15.0 },
		{ TEXT("Inner flipped"), EDABWallAlignment::Inner, true, -15.0, 5.0 },
	};
	for (const FCase& Case : Cases)
	{
		const FDABWallInput In = Input(A, B, 20.0, Case.Alignment, Case.bFlip);
		const FDABWallLayout L = DABGeometry::ComputeWallLayout(In);
		TestTrue(FString::Printf(TEXT("%s: valid"), Case.Name), L.bValid);
		TestEqual(FString::Printf(TEXT("%s: no warnings"), Case.Name), L.Warnings.Num(), 0);
		TestEqual(FString::Printf(TEXT("%s: YMin"), Case.Name), L.YMin, Case.YMin, 1e-6);
		TestEqual(FString::Printf(TEXT("%s: YMax"), Case.Name), L.YMax, Case.YMax, 1e-6);
		TestEqual(FString::Printf(TEXT("%s: XStart at the pillar face"), Case.Name), L.XStart, -235.0, 1e-6);
		TestEqual(FString::Printf(TEXT("%s: XEnd at the pillar face"), Case.Name), L.XEnd, 235.0, 1e-6);
		TestTrue(FString::Printf(TEXT("%s: end caps inside"), Case.Name), CornersInside(L, In));
	}

	{
		// 40 cm wall on 30 cm pillars: cannot be flush, ends show beside both pillars. Three warnings, still built.
		const FDABWallLayout L = DABGeometry::ComputeWallLayout(Input(A, B, 40.0, EDABWallAlignment::Outer));
		TestTrue(TEXT("thick: valid"), L.bValid);
		TestEqual(TEXT("thick: warnings (alignment + two ends)"), L.Warnings.Num(), 3);
		TestEqual(TEXT("thick: centred YMin"), L.YMin, -20.0, 1e-6);
		TestEqual(TEXT("thick: centred YMax"), L.YMax, 20.0, 1e-6);
		TestEqual(TEXT("thick: XStart from the centreline exit"), L.XStart, -237.0, 1e-6);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABWallAngles, "DABTool.Geometry.WallAtAnAngleStaysInsideItsPillars", Flags)
bool FDABWallAngles::RunTest(const FString& Parameters)
{
	{
		// 45 degrees between axis-aligned pillars: a cap 2 cm past where the CENTRELINE leaves the pillar
		// would poke a corner out (by about 5.6 cm). The cap pulls in until both side lines are still inside:
		// each side line leaves at 15/sin45 - 10 = 11.213, so the cap sits at 9.213 from the centre.
		const FDABWallInput In = Input(Pillar(0, 0), Pillar(300, 300));
		const FDABWallLayout L = DABGeometry::ComputeWallLayout(In);
		const double S = FMath::Sqrt(0.5);
		const double End = 15.0 / S - 10.0 - DABGeometry::PillarOverlap;
		const double Length = 300.0 * FMath::Sqrt(2.0);
		TestTrue(TEXT("45: valid"), L.bValid);
		TestEqual(TEXT("45: no warnings"), L.Warnings.Num(), 0);
		TestEqual(TEXT("45: XStart"), L.XStart, -0.5 * Length + End, 1e-6);
		TestEqual(TEXT("45: XEnd"), L.XEnd, 0.5 * Length - End, 1e-6);
		TestEqual(TEXT("45: yaw"), L.Transform.Rotator().Yaw, 45.0, 1e-6);
		TestTrue(TEXT("45: end caps inside"), CornersInside(L, In));
	}

	for (const double Yaw : { 15.0, 30.0, 45.0, 60.0 })
	{
		const FDABWallInput In = Input(Pillar(0, 0, Yaw), Pillar(400, 0, 0.0));
		const FDABWallLayout L = DABGeometry::ComputeWallLayout(In);
		TestTrue(FString::Printf(TEXT("pillar yaw %.0f: valid"), Yaw), L.bValid);
		TestEqual(FString::Printf(TEXT("pillar yaw %.0f: no warnings"), Yaw), L.Warnings.Num(), 0);
		TestTrue(FString::Printf(TEXT("pillar yaw %.0f: end caps inside"), Yaw), CornersInside(L, In));
	}
	{
		const FDABWallInput In = Input(Pillar(0, 0, 45.0), Pillar(250, 120, 20.0));
		const FDABWallLayout L = DABGeometry::ComputeWallLayout(In);
		TestTrue(TEXT("both rotated: valid"), L.bValid);
		TestTrue(TEXT("both rotated: end caps inside"), CornersInside(L, In));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABWallEdgeCases, "DABTool.Geometry.WallEdgeCases", Flags)
bool FDABWallEdgeCases::RunTest(const FString& Parameters)
{
	{
		const FDABWallLayout L = DABGeometry::ComputeWallLayout(Input(Pillar(0, 0), Pillar(0, 0)));
		TestFalse(TEXT("same spot: no wall"), L.bValid);
		TestEqual(TEXT("same spot: one warning"), L.Warnings.Num(), 1);
	}
	{
		const FDABWallLayout L = DABGeometry::ComputeWallLayout(Input(Pillar(0, 0), Pillar(25, 0)));
		TestFalse(TEXT("overlapping pillars: no wall"), L.bValid);
		TestTrue(TEXT("overlapping pillars: says too close"), L.Warnings.Num() == 1 && L.Warnings[0].Contains(TEXT("too close")));
	}
	{
		// 1 cm between the faces: the wall is that gap plus 2 cm into each pillar.
		const FDABWallLayout L = DABGeometry::ComputeWallLayout(Input(Pillar(0, 0), Pillar(31, 0)));
		TestTrue(TEXT("1 cm gap: valid"), L.bValid);
		TestEqual(TEXT("1 cm gap: length"), L.GetLength(), 5.0, 1e-6);
	}
	{
		// A shorter pillar B (0..300): the top runs from A's top down to B's (owner, 2026-10-22).
		const FDABWallLayout L = DABGeometry::ComputeWallLayout(Input(Pillar(0, 0), Pillar(500, 0, 0.0, 15.0, 0.0, 300.0)));
		TestTrue(TEXT("lower pillar: valid"), L.bValid);
		TestEqual(TEXT("lower pillar: no warnings"), L.Warnings.Num(), 0);
		TestTrue(TEXT("lower pillar: sloped"), L.IsSloped());
		TestEqual(TEXT("lower pillar: height to the taller top"), L.Height, 320.0, 1e-6);
		TestEqual(TEXT("lower pillar: top at A"), L.TopAt(-250.0), 320.0, 1e-6);
		TestEqual(TEXT("lower pillar: top half-way"), L.TopAt(0.0), 310.0, 1e-6);
		TestEqual(TEXT("lower pillar: top at B"), L.TopAt(250.0), 300.0, 1e-6);
		TestEqual(TEXT("lower pillar: bottom level"), L.BottomAt(250.0), 0.0, 1e-6);
	}
	{
		// A raised pillar B (10..330): bottom and top both rise towards B; the origin stays at the lower base.
		const FDABWallLayout L = DABGeometry::ComputeWallLayout(Input(Pillar(0, 0), Pillar(500, 0, 0.0, 15.0, 10.0, 330.0)));
		TestEqual(TEXT("raised pillar: no warnings"), L.Warnings.Num(), 0);
		TestEqual(TEXT("raised pillar: height 0..330"), L.Height, 330.0, 1e-6);
		TestEqual(TEXT("raised pillar: wall origin at the lower base"), L.Transform.GetLocation().Z, 0.0, 1e-6);
		TestEqual(TEXT("raised pillar: bottom at B"), L.BottomAt(250.0), 10.0, 1e-6);
		TestEqual(TEXT("raised pillar: top at B"), L.TopAt(250.0), 330.0, 1e-6);
	}
	{
		// Pillars that share no height (B 400..720 over A's 0..320): a slanting wall between them.
		const FDABWallLayout L = DABGeometry::ComputeWallLayout(Input(Pillar(0, 0), Pillar(500, 0, 0.0, 15.0, 400.0, 720.0)));
		TestTrue(TEXT("no shared height: still a wall"), L.bValid);
		TestEqual(TEXT("no shared height: height 0..720"), L.Height, 720.0, 1e-6);
		TestEqual(TEXT("no shared height: bottom at B"), L.BottomAt(250.0), 400.0, 1e-6);
	}
	{
		const FDABWallLayout L = DABGeometry::ComputeWallLayout(Input(Pillar(0, 0), Pillar(500, 0)));
		TestFalse(TEXT("equal pillars: level"), L.IsSloped());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABWallSloped, "DABTool.Geometry.WallBetweenPillarsOfDifferentHeightsSlopes", Flags)
bool FDABWallSloped::RunTest(const FString& Parameters)
{
	// A 0..320 at x 0, B 0..520 at x 500: the top climbs 200 over 500, so at the end caps (2 cm inside the
	// 30 cm pillars, local x -237 and 237) it stands at 320 + 200 * 13 / 500 = 325.2 and 320 + 200 * 487 / 500 = 514.8.
	FDABPillarFootprint A = Pillar(0, 0);
	FDABPillarFootprint B = Pillar(500, 0, 0.0, 15.0, 0.0, 520.0);
	A.FloorZ = 10.0;
	A.CeilingZ = 310.0;
	B.FloorZ = 10.0;
	B.CeilingZ = 510.0;
	const FDABWallLayout L = DABGeometry::ComputeWallLayout(Input(A, B));
	TestTrue(TEXT("valid"), L.bValid);
	TestEqual(TEXT("no warnings"), L.Warnings.Num(), 0);

	UDynamicMesh* Mesh = NewObject<UDynamicMesh>();
	DABGeometry::BuildWall(*Mesh, L, 100.f);
	TestEqual(TEXT("a box's 12 triangles"), Mesh->GetTriangleCount(), 12);
	const FBox Box = UGeometryScriptLibrary_MeshQueryFunctions::GetMeshBoundingBox(Mesh);
	TestEqual(TEXT("box min"), Box.Min, FVector(-237.0, -10.0, 0.0), 1e-4f);
	TestEqual(TEXT("box max"), Box.Max, FVector(237.0, 10.0, 514.8), 1e-4f);
	double TopAtA = 0.0;
	double TopAtB = 0.0;
	Mesh->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& M)
	{
		for (const int32 Vid : M.VertexIndicesItr())
		{
			const FVector3d P = M.GetVertex(Vid);
			(P.X < 0.0 ? TopAtA : TopAtB) = FMath::Max(P.X < 0.0 ? TopAtA : TopAtB, P.Z);
		}
	});
	TestEqual(TEXT("top at A's end cap"), TopAtA, 325.2, 1e-4);
	TestEqual(TEXT("top at B's end cap"), TopAtB, 514.8, 1e-4);
	float Area = 0.f, Volume = 0.f;
	UGeometryScriptLibrary_MeshQueryFunctions::GetMeshVolumeArea(Mesh, Area, Volume);
	TestEqual(TEXT("volume: 474 long x (325.2 + 514.8) / 2 high x 20 thick"), Volume, 3981600.f, 4.f);

	const FSlotStats Slots = ReadSlots(Mesh);
	TestEqual(TEXT("Outer triangles"), Slots.Count[0], 2);
	TestEqual(TEXT("Inner triangles"), Slots.Count[1], 2);
	TestEqual(TEXT("Edge triangles (ends, top, bottom)"), Slots.Count[2], 8);
	TestEqual(TEXT("Outer normal"), Slots.Normal[0], FVector(0.0, -1.0, 0.0), 1e-4f);
	FVector TopNormal = FVector::ZeroVector;
	FVector ShadingNormal = FVector::ZeroVector;
	Mesh->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& M)
	{
		const UE::Geometry::FDynamicMeshNormalOverlay* Normals = M.Attributes()->PrimaryNormals();
		for (const int32 Tid : M.TriangleIndicesItr())
		{
			if (M.GetTriNormal(Tid).Z > 0.5)
			{
				TopNormal = FVector(M.GetTriNormal(Tid));
				if (Normals && Normals->IsSetTriangle(Tid))
				{
					ShadingNormal = FVector(Normals->GetElement(Normals->GetTriangle(Tid)[0]));
				}
			}
		}
	});
	TestEqual(TEXT("the top faces up the slope: (-200, 0, 500) normalised"), TopNormal, FVector(-0.371391, 0.0, 0.928477), 1e-5f);
	TestEqual(TEXT("and is shaded that way (the stored normal, not the box's straight up)"), ShadingNormal, FVector(-0.371391, 0.0, 0.928477), 1e-4f);

	// An opening keeps to the span both pillars share (10..310 here), exactly as in a level wall that tall.
	FDABOpeningInput Window;
	Window.bEnabled = true;
	Window.Width = 120.0;
	Window.Height = 120.0;
	Window.Sill = 250.0;
	Window.Kind = EDABInsertionKind::Window;
	const FDABOpeningLayout O = DABGeometry::ComputeOpening(L, Window);
	FDABPillarFootprint LevelB = B;
	LevelB.TopZ = 320.0;
	LevelB.CeilingZ = 310.0;
	const FDABOpeningLayout Level = DABGeometry::ComputeOpening(DABGeometry::ComputeWallLayout(Input(A, LevelB)), Window);
	TestTrue(TEXT("opening valid"), O.bValid);
	TestEqual(TEXT("sill clamped under the shared ceiling (300 - 120)"), O.Sill, 180.0, 1e-6);
	TestEqual(TEXT("bottom as in the level wall"), O.BottomZ, Level.BottomZ, 1e-6);
	DABGeometry::BuildWall(*Mesh, L, &O, 100.f);
	TestEqual(TEXT("cut: the top still climbs to 514.8"), UGeometryScriptLibrary_MeshQueryFunctions::GetMeshBoundingBox(Mesh).Max.Z, 514.8, 1e-3);
	return true;
}

// ---------------------------------------------------------------------------------------------------
// Actors in an editor world
// ---------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABNewPillar, "DABTool.Walls.ANewPillarTakesTheSettings", Flags)
bool FDABNewPillar::RunTest(const FString& Parameters)
{
	UWorld* World = NewMap();
	ADABColumn* Column = SpawnColumn(World, 0, 0);
	if (!TestNotNull(TEXT("spawned"), Column))
	{
		return false;
	}
	TestEqual(TEXT("Width"), Column->Width, 30.f);
	TestEqual(TEXT("Length"), Column->Length, 30.f);
	TestEqual(TEXT("Height (interior)"), Column->Height, 300.f);
	TestEqual(TEXT("FloorBuffer"), Column->FloorBuffer, 10.f);
	TestEqual(TEXT("CeilingBuffer"), Column->CeilingBuffer, 10.f);
	TestEqual(TEXT("total height"), Column->GetTotalHeight(), 320.f);
	TestEqual(TEXT("interior floor at 10"), Column->GetFloorZ(), 10.0, 1e-6);
	const FBox Box = UGeometryScriptLibrary_MeshQueryFunctions::GetMeshBoundingBox(Column->Mesh->GetDynamicMesh());
	TestEqual(TEXT("mesh min"), Box.Min, FVector(-15.0, -15.0, 0.0), 1e-4f);
	TestEqual(TEXT("mesh max"), Box.Max, FVector(15.0, 15.0, 320.0), 1e-4f);
	TestTrue(TEXT("material is M_DAB_Default"), Neutral() && Column->Mesh->GetMaterial(0) == Neutral());
	TestNotNull(TEXT("builder exists in the editor world"), UDABBuilderSubsystem::Get(World));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABLinkUndoRedo, "DABTool.Walls.LinkSpawnsOneWallAndUndoRedoFollow", Flags)
bool FDABLinkUndoRedo::RunTest(const FString& Parameters)
{
	UWorld* World = NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	ADABColumn* A = SpawnColumn(World, 0, 0);
	ADABColumn* B = SpawnColumn(World, 500, 0);
	if (!TestNotNull(TEXT("builder"), Builder) || !A || !B)
	{
		return false;
	}

	TestTrue(TEXT("Link returns true"), Builder->Link(A, B));
	TArray<ADABWall*> Walls = Builder->GetAllWalls();
	if (!TestEqual(TEXT("one wall"), Walls.Num(), 1))
	{
		return false;
	}
	ADABWall* Wall = Walls[0];
	TestTrue(TEXT("wall starts at A"), Wall->ColumnA == A && Wall->ColumnB == B);
	TestTrue(TEXT("A lists B only"), A->LinkedColumns.Num() == 1 && A->LinkedColumns[0] == B);
	TestTrue(TEXT("B lists A only (mirrored)"), B->LinkedColumns.Num() == 1 && B->LinkedColumns[0] == A);
	TestEqual(TEXT("wall location"), Wall->GetActorLocation(), FVector(250.0, 0.0, 0.0), 1e-4f);
	TestEqual(TEXT("wall box min"), LocalBox(Wall).Min, FVector(-237.0, -10.0, 0.0), 1e-4f);
	TestEqual(TEXT("wall box max"), LocalBox(Wall).Max, FVector(237.0, 10.0, 320.0), 1e-4f);
	TestEqual(TEXT("wall thickness from settings"), Wall->Thickness, 20.f);
	for (int32 Slot = 0; Slot < 3; ++Slot)
	{
		TestTrue(FString::Printf(TEXT("slot %d is M_DAB_Default"), Slot), Neutral() && Wall->Mesh->GetMaterial(Slot) == Neutral());
	}
	TestTrue(TEXT("label"), Wall->GetActorLabel().StartsWith(TEXT("DABWall_")));
	TestEqual(TEXT("outliner folder"), Wall->GetFolderPath(), FName(TEXT("DAB/Walls")));
	TestEqual(TEXT("no warnings"), Wall->Warnings.Num(), 0);

	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo: no wall"), Builder->GetAllWalls().Num(), 0);
	TestEqual(TEXT("undo: A unlinked"), A->LinkedColumns.Num(), 0);
	TestEqual(TEXT("undo: B unlinked"), B->LinkedColumns.Num(), 0);

	TestTrue(TEXT("redo"), GEditor->RedoTransaction());
	Walls = Builder->GetAllWalls();
	if (TestEqual(TEXT("redo: one wall"), Walls.Num(), 1))
	{
		TestEqual(TEXT("redo: triangles"), Walls[0]->Mesh->GetDynamicMesh()->GetTriangleCount(), 12);
		TestEqual(TEXT("redo: wall box min"), LocalBox(Walls[0]).Min, FVector(-237.0, -10.0, 0.0), 1e-4f);
	}
	TestTrue(TEXT("redo: mirrored again"), A->LinkedColumns.Contains(B) && B->LinkedColumns.Contains(A));

	Builder->Link(A, B);
	TestEqual(TEXT("linking twice keeps one wall"), Builder->GetAllWalls().Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABDetailsLinks, "DABTool.Walls.DetailsPanelLinkEditsAreMirroredAndUndoable", Flags)
bool FDABDetailsLinks::RunTest(const FString& Parameters)
{
	UWorld* World = NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	ADABColumn* A = SpawnColumn(World, 0, 0);
	ADABColumn* B = SpawnColumn(World, 0, 400);
	const FName Links = GET_MEMBER_NAME_CHECKED(ADABColumn, LinkedColumns);

	EditProperty(A, Links, [&]() { A->LinkedColumns.Add(B); });
	TestEqual(TEXT("picking B in A's list: one wall"), Builder->GetAllWalls().Num(), 1);
	TestTrue(TEXT("B lists A"), B->LinkedColumns.Contains(A));

	EditProperty(A, Links, [&]() { A->LinkedColumns.Add(nullptr); A->LinkedColumns.Add(A); });
	TestEqual(TEXT("an empty slot and a self-link are ignored"), Builder->GetAllWalls().Num(), 1);

	EditProperty(B, Links, [&]() { B->LinkedColumns.Remove(A); });
	TestEqual(TEXT("removing A from B's list: no wall"), Builder->GetAllWalls().Num(), 0);
	TestFalse(TEXT("A no longer lists B"), A->LinkedColumns.Contains(B));

	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo: wall back"), Builder->GetAllWalls().Num(), 1);
	TestTrue(TEXT("undo: both lists back"), A->LinkedColumns.Contains(B) && B->LinkedColumns.Contains(A));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABUnlinkDelete, "DABTool.Walls.UnlinkAndDeleteAreUndoable", Flags)
bool FDABUnlinkDelete::RunTest(const FString& Parameters)
{
	UWorld* World = NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	ADABColumn* A = SpawnColumn(World, 0, 0);
	ADABColumn* B = SpawnColumn(World, 500, 0);
	Builder->Link(A, B);

	ADABWall* SelectedWall = Builder->FindWall(A, B);
	if (!TestNotNull(TEXT("wall to unlink"), SelectedWall)) { return false; }
	GEditor->SelectNone(false, true);
	GEditor->SelectActor(SelectedWall, true, true);
	TestTrue(TEXT("wall selected before unlink"), SelectedWall->IsSelected());
	TestTrue(TEXT("Unlink returns true"), Builder->Unlink(A, B));
	TestEqual(TEXT("unlink clears the removed wall from selection"), GEditor->GetSelectedActors()->Num(), 0);
	TestEqual(TEXT("unlink: no wall"), Builder->GetAllWalls().Num(), 0);
	TestTrue(TEXT("unlink: lists empty"), A->LinkedColumns.Num() == 0 && B->LinkedColumns.Num() == 0);
	TestFalse(TEXT("unlinking again returns false"), Builder->Unlink(A, B));
	GEditor->SelectNone(true, true);
	TestTrue(TEXT("undo unlink"), GEditor->UndoTransaction());
	TArray<ADABWall*> Walls = Builder->GetAllWalls();
	if (TestEqual(TEXT("undo unlink: wall back"), Walls.Num(), 1))
	{
		TestTrue(TEXT("undo unlink: wall selected again"), Walls[0]->IsSelected());
		TestEqual(TEXT("undo unlink: triangles"), Walls[0]->Mesh->GetDynamicMesh()->GetTriangleCount(), 12);
		TestEqual(TEXT("undo unlink: wall box min"), LocalBox(Walls[0]).Min, FVector(-237.0, -10.0, 0.0), 1e-4f);
	}

	GEditor->SelectNone(true, true);

	// Delete pillar B: its wall goes, and A forgets it.
	Transact([&]() { World->EditorDestroyActor(B, true); });
	TestEqual(TEXT("delete pillar: no wall"), Builder->GetAllWalls().Num(), 0);
	TestFalse(TEXT("delete pillar: A forgets B"), A->LinkedColumns.Contains(B));
	TestTrue(TEXT("undo delete pillar"), GEditor->UndoTransaction());
	TestTrue(TEXT("undo delete pillar: B is back"), IsValid(B) && !B->IsActorBeingDestroyed());
	Walls = Builder->GetAllWalls();
	if (TestEqual(TEXT("undo delete pillar: wall back"), Walls.Num(), 1))
	{
		TestTrue(TEXT("undo delete pillar: wall joins A and B"), Walls[0]->Joins(A, B));
		TestEqual(TEXT("undo delete pillar: wall box max"), LocalBox(Walls[0]).Max, FVector(237.0, 10.0, 320.0), 1e-4f);
	}
	TestTrue(TEXT("undo delete pillar: lists back"), A->LinkedColumns.Contains(B) && B->LinkedColumns.Contains(A));

	// Delete the wall itself: that unlinks the pillars.
	ADABWall* Wall = Builder->FindWall(A, B);
	if (!TestNotNull(TEXT("wall to delete"), Wall))
	{
		return false;
	}
	Transact([&]() { World->EditorDestroyActor(Wall, true); });
	TestEqual(TEXT("delete wall: no wall"), Builder->GetAllWalls().Num(), 0);
	TestTrue(TEXT("delete wall: pillars unlinked"), !A->LinkedColumns.Contains(B) && !B->LinkedColumns.Contains(A));
	TestTrue(TEXT("undo delete wall"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo delete wall: wall back"), Builder->GetAllWalls().Num(), 1);
	TestTrue(TEXT("undo delete wall: pillars linked"), A->LinkedColumns.Contains(B) && B->LinkedColumns.Contains(A));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABEditsRebuild, "DABTool.Walls.PillarAndWallEditsRebuildAndUndo", Flags)
bool FDABEditsRebuild::RunTest(const FString& Parameters)
{
	UWorld* World = NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	ADABColumn* A = SpawnColumn(World, 0, 0);
	ADABColumn* B = SpawnColumn(World, 500, 0);
	Builder->Link(A, B);
	ADABWall* Wall = Builder->FindWall(A, B);
	if (!TestNotNull(TEXT("wall"), Wall))
	{
		return false;
	}

	// Move a pillar.
	Transact([&]() { B->Modify(); B->SetActorLocation(FVector(600.0, 0.0, 0.0)); B->PostEditMove(true); });
	TestEqual(TEXT("move: wall recentred"), Wall->GetActorLocation(), FVector(300.0, 0.0, 0.0), 1e-4f);
	TestEqual(TEXT("move: wall box max X"), LocalBox(Wall).Max.X, 287.0, 1e-4);
	GEditor->UndoTransaction();
	TestEqual(TEXT("undo move: wall back"), Wall->GetActorLocation(), FVector(250.0, 0.0, 0.0), 1e-4f);
	TestEqual(TEXT("undo move: wall box max X"), LocalBox(Wall).Max.X, 237.0, 1e-4);

	// Thickness on the wall.
	EditProperty(Wall, GET_MEMBER_NAME_CHECKED(ADABWall, Thickness), [&]() { Wall->Thickness = 30.f; });
	TestEqual(TEXT("thickness 30: box min Y"), LocalBox(Wall).Min.Y, -15.0, 1e-4);
	GEditor->UndoTransaction();
	TestEqual(TEXT("undo thickness: box min Y"), LocalBox(Wall).Min.Y, -10.0, 1e-4);

	// A wider pillar pushes the wall's end out: face at 20, cap at 18 -> local X -250 + 18.
	EditProperty(A, GET_MEMBER_NAME_CHECKED(ADABColumn, Width), [&]() { A->Width = 40.f; });
	TestEqual(TEXT("pillar width 40: box min X"), LocalBox(Wall).Min.X, -232.0, 1e-4);
	GEditor->UndoTransaction();
	TestEqual(TEXT("undo width: box min X"), LocalBox(Wall).Min.X, -237.0, 1e-4);

	// A pillar made taller by its buffer (A 20 + 300 + 10 = 330): the wall's top slopes from A's top to B's 320
	// (owner, 2026-10-22), so at A's end cap, 13 cm from A's centre, it is 330 - 10 * 13 / 500.
	EditProperty(A, GET_MEMBER_NAME_CHECKED(ADABColumn, FloorBuffer), [&]() { A->FloorBuffer = 20.f; });
	TestEqual(TEXT("floor buffer 20 on A: no warning"), Wall->Warnings.Num(), 0);
	TestEqual(TEXT("floor buffer 20 on A: the top slopes from 330"), LocalBox(Wall).Max.Z, 329.74, 1e-4);
	GEditor->UndoTransaction();
	TestEqual(TEXT("undo buffer: level at 320 again"), LocalBox(Wall).Max.Z, 320.0, 1e-4);

	// Flip, one undo step of its own.
	Wall->FlipSides();
	TestTrue(TEXT("flip: flag set"), Wall->bFlipSides);
	TestEqual(TEXT("flip: Outer normal"), ReadSlots(Wall->Mesh->GetDynamicMesh()).Normal[0], FVector(0.0, 1.0, 0.0), 1e-4f);
	GEditor->UndoTransaction();
	TestFalse(TEXT("undo flip: flag clear"), Wall->bFlipSides);
	TestEqual(TEXT("undo flip: Outer normal"), ReadSlots(Wall->Mesh->GetDynamicMesh()).Normal[0], FVector(0.0, -1.0, 0.0), 1e-4f);

	// Alignment.
	EditProperty(Wall, GET_MEMBER_NAME_CHECKED(ADABWall, Alignment), [&]() { Wall->Alignment = EDABWallAlignment::Outer; });
	TestEqual(TEXT("Outer alignment: box min Y"), LocalBox(Wall).Min.Y, -15.0, 1e-4);
	TestEqual(TEXT("Outer alignment: box max Y"), LocalBox(Wall).Max.Y, 5.0, 1e-4);
	TestEqual(TEXT("Outer alignment: stops at the faces"), LocalBox(Wall).Max.X, 235.0, 1e-4);
	GEditor->UndoTransaction();
	TestEqual(TEXT("undo alignment: box max Y"), LocalBox(Wall).Max.Y, 10.0, 1e-4);

	// Dragging the wall itself snaps it back to its pillars.
	Transact([&]() { Wall->Modify(); Wall->SetActorLocation(FVector(1000.0, 1000.0, 0.0)); Wall->PostEditMove(true); });
	TestEqual(TEXT("dragged wall snaps back"), Wall->GetActorLocation(), FVector(250.0, 0.0, 0.0), 1e-4f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABTallerPillar, "DABTool.Walls.ATallerPillarRaisesItsWallsTop", Flags)
bool FDABTallerPillar::RunTest(const FString& Parameters)
{
	UWorld* World = NewMap();
	ADABColumn* A = SpawnColumn(World, 0, 0);
	ADABColumn* B = SpawnColumn(World, 500, 0);
	UDABBuilderSubsystem::Get(World)->Link(A, B);
	ADABWall* Wall = UDABBuilderSubsystem::Get(World)->FindWall(A, B);
	if (!TestNotNull(TEXT("wall"), Wall))
	{
		return false;
	}
	EditProperty(B, GET_MEMBER_NAME_CHECKED(ADABColumn, Height), [&]() { B->Height = 500.f; });
	// B is 520 tall now: at B's end cap, 2 cm inside its face, the top is 320 + 200 * 487 / 500.
	TestEqual(TEXT("the wall climbs towards B's top"), LocalBox(Wall).Max.Z, 514.8, 1e-3);
	TestEqual(TEXT("and no warning about it"), Wall->Warnings.Num(), 0);
	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo: level again"), LocalBox(Wall).Max.Z, 320.0, 1e-3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABDetailsRegistered, "DABTool.Editor.WallDetailsCustomizationIsRegistered", Flags)
bool FDABDetailsRegistered::RunTest(const FString& Parameters)
{
	FPropertyEditorModule& PropertyEditor = FModuleManager::GetModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
	TestTrue(TEXT("DABWall has a custom details layout"), PropertyEditor.GetClassNameToDetailLayoutNameMap().Contains(ADABWall::StaticClass()->GetFName()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABDefaultMaterial, "DABTool.Content.DefaultMaterialLoadsAndIsTheFallback", Flags)
bool FDABDefaultMaterial::RunTest(const FString& Parameters)
{
	UMaterialInterface* Material = Neutral();
	if (!TestNotNull(TEXT("M_DAB_Default loads"), Material))
	{
		return false;
	}
	TestTrue(TEXT("it is a UMaterial"), Material->IsA<UMaterial>());
	TestTrue(TEXT("an empty slot resolves to it"), UDABToolSettings::ResolveMaterial(TSoftObjectPtr<UMaterialInterface>()) == Material);
	return true;
}

// Builds a small room with the real actors and writes their generated meshes to Saved/DABPreview/room.obj,
// so the geometry can be looked at outside a headless editor (Tools/render_preview.py renders it in
// Blender). The .mtl colours each material SLOT differently for that preview only; the plugin's own
// materials are all the neutral grey. UE cm, X forward, Y right (left-handed) -> OBJ in metres with Y
// negated, triangle winding reversed so normals stay outward.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABPreviewRoom, "DABTool.Preview.WritesARoomForRendering", Flags)
bool FDABPreviewRoom::RunTest(const FString& Parameters)
{
	UWorld* World = NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	ADABColumn* P0 = SpawnColumn(World, 0, 0);
	ADABColumn* P1 = SpawnColumn(World, 500, 0);
	ADABColumn* P2 = SpawnColumn(World, 500, 400);
	ADABColumn* P3 = SpawnColumn(World, 0, 400);
	ADABColumn* P4 = World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FRotator(0.0, 30.0, 0.0), FVector(800.0, 700.0, 0.0)));
	Builder->Link(P0, P1);
	Builder->Link(P1, P2);
	Builder->Link(P2, P3);
	Builder->Link(P3, P0);
	Builder->Link(P2, P4);
	if (ADABWall* Back = Builder->FindWall(P2, P3))
	{
		Back->Alignment = EDABWallAlignment::Outer;
		Back->Rebuild();
	}

	// M2: one opening per wall, each a different built-in preset.
	struct FOpeningPlan
	{
		ADABColumn* A;
		ADABColumn* B;
		const TCHAR* Preset;
		float Offset;
	};
	const FOpeningPlan Plans[] = {
		{ P0, P1, TEXT("Door (example actor)"), -120.f },
		{ P1, P2, TEXT("Window (example actor)"), 0.f },
		{ P2, P3, TEXT("Window"), 60.f },
		{ P3, P0, TEXT("Double door"), 0.f },
		{ P2, P4, TEXT("Garage door"), 0.f },
	};
	for (const FOpeningPlan& Plan : Plans)
	{
		if (ADABWall* Wall = Builder->FindWall(Plan.A, Plan.B))
		{
			Wall->SetInsertionPreset(Plan.Preset);
			Wall->InsertionHorizontalOffset = Plan.Offset;
			Wall->Rebuild();
		}
	}
	if (ADABExampleDoor* Door = Cast<ADABExampleDoor>(Builder->FindWall(P0, P1)->InsertionActor.Get()))
	{
		Door->SetDoorOpen(true);
		Door->Tick(0.3f); // half of the 0.6 s swing: 45 degrees
	}

	const TArray<ADABWall*> Walls = Builder->GetAllWalls();
	TestEqual(TEXT("five walls"), Walls.Num(), 5);
	for (const ADABWall* Wall : Walls)
	{
		TestEqual(FString::Printf(TEXT("%s: no warnings"), *Wall->GetActorLabel()), Wall->Warnings.Num(), 0);
		TestTrue(FString::Printf(TEXT("%s: has its opening"), *Wall->GetActorLabel()), Wall->GetOpening().bValid);
	}

	FString Obj = TEXT("# DABTool preview: generated by DABTool.Preview.WritesARoomForRendering\nmtllib room.mtl\n");
	int32 NextVertex = 1;
	auto AppendAt = [&](const FString& Label, const FTransform& Transform, const UDynamicMesh* Mesh, TFunctionRef<const TCHAR*(int32)> SlotName)
	{
		Obj += FString::Printf(TEXT("o %s\n"), *Label);
		Mesh->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& M)
		{
			TMap<int32, int32> ObjIndex;
			for (const int32 Vid : M.VertexIndicesItr())
			{
				const FVector P = Transform.TransformPosition(FVector(M.GetVertex(Vid))) / 100.0;
				Obj += FString::Printf(TEXT("v %.5f %.5f %.5f\n"), P.X, -P.Y, P.Z);
				ObjIndex.Add(Vid, NextVertex++);
			}
			const UE::Geometry::FDynamicMeshMaterialAttribute* Ids = M.Attributes()->GetMaterialID();
			const TCHAR* Current = nullptr;
			for (const int32 Tid : M.TriangleIndicesItr())
			{
				const TCHAR* Name = SlotName(Ids ? Ids->GetValue(Tid) : 0);
				if (Name != Current)
				{
					Obj += FString::Printf(TEXT("usemtl %s\n"), Name);
					Current = Name;
				}
				const UE::Geometry::FIndex3i Tri = M.GetTriangle(Tid);
				Obj += FString::Printf(TEXT("f %d %d %d\n"), ObjIndex[Tri.A], ObjIndex[Tri.C], ObjIndex[Tri.B]);
			}
		});
	};
	for (ADABColumn* Column : { P0, P1, P2, P3, P4 })
	{
		AppendAt(Column->GetActorLabel(), Column->GetActorTransform(), Column->Mesh->GetDynamicMesh(), [](int32) { return TEXT("Column"); });
	}
	static const TCHAR* WallSlots[] = { TEXT("Outer"), TEXT("Inner"), TEXT("Edge"), TEXT("Reveal"), TEXT("Frame") };
	int32 ActorMeshes = 0;
	for (const ADABWall* Wall : Walls)
	{
		AppendAt(Wall->GetActorLabel(), Wall->GetActorTransform(), Wall->Mesh->GetDynamicMesh(), [](int32 Slot) { return WallSlots[FMath::Clamp(Slot, 0, 4)]; });
		if (!IsValid(Wall->InsertionActor))
		{
			continue;
		}
		// The insertion actors' own meshes (door leaf, glass pane), copied out of their static meshes.
		TInlineComponentArray<UStaticMeshComponent*> Parts(Wall->InsertionActor);
		for (UStaticMeshComponent* Part : Parts)
		{
			if (!Part->GetStaticMesh())
			{
				continue;
			}
			UDynamicMesh* Copy = NewObject<UDynamicMesh>();
			EGeometryScriptOutcomePins Outcome = EGeometryScriptOutcomePins::Failure;
			UGeometryScriptLibrary_StaticMeshFunctions::CopyMeshFromStaticMesh(
				Part->GetStaticMesh(), Copy, FGeometryScriptCopyMeshFromAssetOptions(), FGeometryScriptMeshReadLOD(), Outcome);
			const TCHAR* Name = Wall->InsertionActor->IsA<ADABExampleDoor>() ? TEXT("Leaf") : TEXT("Glass");
			AppendAt(Wall->InsertionActor->GetActorLabel() + TEXT("_") + Part->GetName(), Part->GetComponentTransform(), Copy, [Name](int32) { return Name; });
			++ActorMeshes;
		}
	}
	TestEqual(TEXT("door leaf + glass pane exported"), ActorMeshes, 2);

	// The room is found (the angled wall is a dead end and makes none) and makes no geometry of its own.
	TestEqual(TEXT("one room"), Builder->GetRoomCount(), 1);

	const FString Mtl = TEXT(
		"newmtl Column\nKd 0.55 0.55 0.55\n"
		"newmtl Outer\nKd 0.85 0.62 0.42\n"
		"newmtl Inner\nKd 0.50 0.68 0.86\n"
		"newmtl Edge\nKd 0.32 0.32 0.35\n"
		"newmtl Reveal\nKd 0.70 0.70 0.66\n"
		"newmtl Frame\nKd 0.95 0.95 0.92\n"
		"newmtl Leaf\nKd 0.45 0.30 0.18\n"
		"newmtl Glass\nKd 0.62 0.84 0.95\n");
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("DABPreview"));
	TestTrue(TEXT("room.obj written"), FFileHelper::SaveStringToFile(Obj, *(Dir / TEXT("room.obj"))));
	TestTrue(TEXT("room.mtl written"), FFileHelper::SaveStringToFile(Mtl, *(Dir / TEXT("room.mtl"))));
	AddInfo(FString::Printf(TEXT("DAB preview written to %s"), *Dir));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
