// Spall.Panel.*, Spall.Collision.*, Spall.Gameplay.*, Spall.Material.*, Spall.Net.*: the panel pipeline with exact values
// (SPEC-spall-panel and SPEC-spall-gameplay "Tests"; the proof of concept's subset, tasks/poc.md P7-P9).
//
// Every test builds its own world and transient materials, so none depends on shipped content. The standard panel is
// 300 x 300 cm: drywall 1.25 cm, studs 9 cm (7 members, 4 cm wide, every 40 cm from 30 cm), drywall 1.25 cm.

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "Containers/Ticker.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/IConsoleManager.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "Misc/DataValidation.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Materials/Material.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Serialization/BitReader.h"
#include "Serialization/BitWriter.h"
#include "SpallCutter.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "../Panel/SpallDecoration.h"
#include "SpallGameplayLibrary.h"
#include "SpallGeometry.h"
#include "SpallMaterial.h"
#include "SpallNet.h"
#include "SpallPanel.h"
#include "SpallPanelPreset.h"
#include "SpallSettings.h"
#include "SpallStimuli.h"
#include "SpallSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace SpallTests::Panel
{
namespace SpallPanelTest
{
	using namespace Spall::Geo;
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** A throwaway game world that never begins play (panels register on construction). */
	struct FTestWorld
	{
		UWorld* World = nullptr;

		FTestWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Game, false, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("SpallTestWorld")));
			FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
			Context.SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
		}

		~FTestWorld()
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}

		USpallSubsystem* Spall() const { return World->GetSubsystem<USpallSubsystem>(); }
	};

	USpallMaterial* Drywall()
	{
		return NewObject<USpallMaterial>(GetTransientPackage(), NAME_None, RF_Transient);  // the class defaults are drywall-like
	}

	USpallMaterial* Wood()
	{
		return NewObject<USpallMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	}

	USpallMaterial* Glass()
	{
		USpallMaterial* M = NewObject<USpallMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
		FSpallResponse R;
		R.Kind = ESpallResponseKind::Shatter;
		M->SetAll(R);
		return M;
	}

	USpallMaterial* Metal()
	{
		USpallMaterial* M = NewObject<USpallMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
		FSpallResponse R;
		R.Kind = ESpallResponseKind::None;
		R.bPenetrates = false;
		M->SetAll(R);
		return M;
	}

	FSpallLayerDef Sheet(USpallMaterial* M, float T)
	{
		FSpallLayerDef L;
		L.Kind = ESpallLayerKind::Sheet;
		L.Material = M;
		L.ThicknessCm = T;
		return L;
	}

	USpallPanelPreset* StudWall(USpallMaterial* SupportMaterial = nullptr)
	{
		USpallPanelPreset* P = NewObject<USpallPanelPreset>(GetTransientPackage(), NAME_None, RF_Transient);
		P->Layers.Add(Sheet(Drywall(), 1.25f));
		FSpallLayerDef Studs;
		Studs.Kind = ESpallLayerKind::Support;
		Studs.Material = SupportMaterial ? SupportMaterial : Wood();
		Studs.ThicknessCm = 9.f;
		Studs.Layout.SpacingCm = 40.f;
		Studs.Layout.WidthCm = 4.f;
		Studs.Layout.FirstCenterCm = 30.f;
		Studs.Layout.bAlongV = true;
		P->Layers.Add(Studs);
		P->Layers.Add(Sheet(Drywall(), 1.25f));
		return P;
	}

	USpallPanelPreset* OneSheet(USpallMaterial* M)
	{
		USpallPanelPreset* P = NewObject<USpallPanelPreset>(GetTransientPackage(), NAME_None, RF_Transient);
		P->Layers.Add(Sheet(M, 1.f));
		return P;
	}

	ASpallPanel* Spawn(FTestWorld& W, USpallPanelPreset* Preset, bool bAsync = false, const FTransform& At = FTransform::Identity)
	{
		ASpallPanel* Panel = W.World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), At);
		Panel->WidthCm = 300.f;
		Panel->HeightCm = 300.f;
		Panel->Preset = Preset;
		Panel->bAsyncWork = bAsync;
		Panel->bAsyncCollision = false;
		Panel->bDrawUntouchedAsBoxes = false;  // these tests read every tile's mesh; the boxes have their own (O2)
		Panel->FinishSpawning(At);
		return Panel;
	}

	FSpallEvent Point(const ASpallPanel* Panel, int32 U2, int32 V2, ESpallStimulus S, uint8 Size = 128)
	{
		FSpallEvent E;
		E.PanelId = Panel->PanelId;
		E.Type = ESpallEventType::Point;
		E.Stimulus = S;
		E.Pos = FIntPoint(U2, V2);
		E.Size = Size;
		return E;
	}

	int32 Triangles(const ASpallPanel* Panel, int32 Sheet, int32 Section)
	{
		return Panel->GetSheetTriangles(Sheet, Section);
	}

	/** Summed triangle area (cm2) of one section over a sheet's tiles. */
	double SectionArea(const ASpallPanel* Panel, int32 Sheet, int32 Section)
	{
		double Sum = 0.0;
		for (USpallLayerComponent* C : Panel->GetSheetComponents(Sheet))
		{
			const FSpallMeshData M = C->GetTileSection(Section);
			for (int32 t = 0; t + 2 < M.T.Num(); t += 3)
			{
				const FVector A = M.V[M.T[t]], B = M.V[M.T[t + 1]], D = M.V[M.T[t + 2]];
				Sum += 0.5 * FVector::CrossProduct(B - A, D - A).Size();
			}
		}
		return Sum;
	}

	/** Length (cm) of every ring of a state. */
	double Perimeter(const FLayerState& S)
	{
		double L = 0.0;
		auto Ring = [&L](const FRing& R)
		{
			for (int32 i = 0; i < R.Pts.Num(); ++i)
			{
				const FPoint& A = R.Pts[i];
				const FPoint& B = R.Pts[(i + 1) % R.Pts.Num()];
				L += FMath::Sqrt(FMath::Square(double(B.X - A.X)) + FMath::Square(double(B.Y - A.Y))) * 0.01;
			}
		};
		for (const FPolygon& P : S.Components) { Ring(P.Outer); for (const FRing& H : P.Holes) { Ring(H); } }
		return L;
	}

	int32 HoleCount(const FLayerState& S)
	{
		int32 N = 0;
		for (const FPolygon& P : S.Components) { N += P.Holes.Num(); }
		return N;
	}

	/** Records what a panel broadcasts. */
	struct FChanges
	{
		TArray<FSpallChange> Seen;
		FDelegateHandle Handle;
		ASpallPanel* Panel = nullptr;
		explicit FChanges(ASpallPanel* InPanel) : Panel(InPanel)
		{
			Handle = Panel->OnChanged.AddLambda([this](ASpallPanel*, const FSpallChange& C) { Seen.Add(C); });
		}
		~FChanges() { Panel->OnChanged.Remove(Handle); }
	};

	/** The cutter a Point event makes on a layer of this material (the panel's own conversion, restated). */
	FCutRequest PointCutter(const USpallMaterial* M, const FSpallEvent& E)
	{
		const FSpallResponse& R = M->Response(E.Stimulus);
		FCutRequest Q;
		Q.Shape = ECutterShape::Ellipse;
		Q.Pos = {E.Pos.X * 50, E.Pos.Y * 50};
		Q.Size = FCoord(FMath::Lerp(R.MinSizeCm, R.MaxSizeCm, float(E.Size) / 255.f) * 100.f);
		Q.Seed = E.Seed();
		Q.Jag = uint16(FMath::Clamp(FMath::RoundToInt(R.Jaggedness * 1000.f), 0, 600));
		return Q;
	}
}

using namespace SpallPanelTest;

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelPristineMeshCounts, "Spall.Panel.PristineMeshCounts", Flags)
bool FSpallPanelPristineMeshCounts::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, StudWall());
	TestEqual(TEXT("two sheets"), Panel->NumSheetLayers(), 2);
	TestEqual(TEXT("seven studs (30..270 every 40 cm)"), Panel->NumMembers(), 7);
	// 100 cm tiles: a 3 x 3 grid per sheet. Each tile's square is 2 triangles a face (front and back); each outer edge is
	// cut into 3 rim pieces of 2 triangles.
	TestEqual(TEXT("nine tiles per sheet"), Panel->NumTiles(), 9);
	TestEqual(TEXT("sheet 0 faces: 9 tiles x (2 + 2)"), Triangles(Panel, 0, 0), 36);
	TestEqual(TEXT("sheet 0 rims: 4 edges x 3 pieces x 2"), Triangles(Panel, 0, 1), 24);
	TestEqual(TEXT("sheet 1 faces"), Triangles(Panel, 1, 0), 36);
	TestTrue(TEXT("support instances exist"), Panel->GetSupportComponent() != nullptr);
	if (Panel->GetSupportComponent()) { TestEqual(TEXT("seven instances"), Panel->GetSupportComponent()->GetInstanceCount(), 7); }
	TestEqual(TEXT("sheet 0 is the pristine sheet"), Hash(Panel->GetSheetState(0)), Hash(Panel->GetSheetPristine(0)));
	TestEqual(TEXT("pristine area 300 x 300 cm"), Area(Panel->GetSheetState(0)), int64(30000) * 30000);
	TestEqual(TEXT("sheet 1 sits behind the studs (preset layer 2)"), Panel->GetSheetLayerIndex(1), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelPointMediumCutsFrontAndBack, "Spall.Panel.PointMediumCutsFrontAndBack", Flags)
bool FSpallPanelPointMediumCutsFrontAndBack::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, StudWall());
	FChanges Changes(Panel);
	// U = 130 cm lies between studs 2 (110) and 3 (150); a Medium hole there touches neither.
	const FSpallEvent E = Point(Panel, 260, 300, ESpallStimulus::Medium);
	Panel->ApplyConfirmed(E);
	const FLayerState& Front = Panel->GetSheetState(0);
	const FLayerState& Back = Panel->GetSheetState(1);
	TestEqual(TEXT("front: one hole"), HoleCount(Front), 1);
	TestEqual(TEXT("back: one hole"), HoleCount(Back), 1);
	if (HoleCount(Front) == 1 && HoleCount(Back) == 1)
	{
		TestEqual(TEXT("same hole on both sheets"), Front.Components[0].Holes[0].Pts.Num(), Back.Components[0].Holes[0].Pts.Num());
	}
	const int64 CutterArea = Area(MakeCutter(PointCutter(Panel->GetLayerMaterial(0), E)));
	TestTrue(TEXT("the cutter has an area"), CutterArea > 0);
	TestEqual(TEXT("front lost exactly the cutter's area"), Area(Panel->GetSheetPristine(0)) - Area(Front), CutterArea);
	for (int32 m = 0; m < Panel->NumMembers(); ++m) { TestFalse(*FString::Printf(TEXT("stud %d intact"), m), Panel->IsMemberBroken(m)); }
	TestEqual(TEXT("one change broadcast"), Changes.Seen.Num(), 1);
	if (Changes.Seen.Num() == 1)
	{
		TestTrue(TEXT("opened through"), Changes.Seen[0].bOpenedThrough);
		TestEqual(TEXT("two cut-away pieces (front and back)"), Changes.Seen[0].Pieces.Num(), 2);
	}
	TestTrue(TEXT("open at the hit point"), Panel->IsOpenAt(FIntPoint(260, 300)));
	TestFalse(TEXT("solid 20 cm away"), Panel->IsOpenAt(FIntPoint(300, 300)));
	TestEqual(TEXT("front faces re-triangulated around the hole"), Triangles(Panel, 0, 0) > 36, true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelHitUploadsOnlyItsTiles, "Spall.Panel.HitUploadsOnlyItsTiles", Flags)
bool FSpallPanelHitUploadsOnlyItsTiles::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, StudWall());
	TestEqual(TEXT("a rebuild uploads every tile of both sheets"), Panel->GetLastStats().UploadedTiles, 18);
	// U 130, V 150: inside the middle tile (100..200 x 100..200) on both sheets.
	Panel->ApplyConfirmed(Point(Panel, 260, 300, ESpallStimulus::Medium));
	TestEqual(TEXT("a hole inside one tile uploads that tile on each sheet"), Panel->GetLastStats().UploadedTiles, 2);
	// U 100, V 100 is a corner four tiles share; the cutter (3..5 cm) reaches all four, on both sheets. Stud 2 (108..112)
	// is clear of it, so the back sheet is cut too.
	const int32 TrianglesFarTile = Panel->GetTileComponent(0, 8)->NumTileTriangles(0);
	Panel->ApplyConfirmed(Point(Panel, 200, 200, ESpallStimulus::Medium));
	TestEqual(TEXT("a hole on a corner uploads the four tiles round it, on each sheet"), Panel->GetLastStats().UploadedTiles, 8);
	TestEqual(TEXT("the far corner tile kept its mesh"), Panel->GetTileComponent(0, 8)->NumTileTriangles(0), TrianglesFarTile);
	TestTrue(TEXT("open on the corner"), Panel->IsOpenAt(FIntPoint(200, 200)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelTileSeamsAreExact, "Spall.Panel.TileSeamsAreExact", Flags)
bool FSpallPanelTileSeamsAreExact::RunTest(const FString&)
{
	// An opening whose left, bottom and top edges lie exactly on borders two tiles share (u 100, v 100 and v 200 cm):
	// those rims must be drawn once, by one tile. Random holes almost never put an edge on a border, so this is the test
	// that sees a doubled seam (a planted "both tiles draw it" passed NoZeroAreaTriangles, 2026-10-23).
	FTestWorld W;
	ASpallPanel* Panel = W.World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), FTransform::Identity);
	Panel->WidthCm = 300.f;
	Panel->HeightCm = 300.f;
	Panel->Preset = StudWall();
	Panel->bAsyncWork = false;
	Panel->bAsyncCollision = false;
	Panel->OpeningsCm = {FBox2D(FVector2D(100.0, 100.0), FVector2D(150.0, 200.0))};
	Panel->bDrawUntouchedAsBoxes = false;  // the seams between procedural tiles are what is checked
	Panel->FinishSpawning(FTransform::Identity);
	auto Check = [this, Panel](const TCHAR* When)
	{
		for (int32 s = 0; s < Panel->NumSheetLayers(); ++s)
		{
			const double Material = double(Area(Panel->GetSheetState(s))) * 1e-4;
			const double Rim = Perimeter(Panel->GetSheetState(s)) * 1.25;
			TestEqual(*FString::Printf(TEXT("%s, sheet %d: faces = 2 x area"), When, s), SectionArea(Panel, s, 0), 2.0 * Material, 2.0 * Material * 1e-6);
			TestEqual(*FString::Printf(TEXT("%s, sheet %d: rims = perimeter x thickness"), When, s), SectionArea(Panel, s, 1), Rim, Rim * 1e-6);
		}
	};
	TestEqual(TEXT("the opening is cut: 300 x 300 - 50 x 100 cm"), Area(Panel->GetSheetState(0)), int64(30000) * 30000 - int64(5000) * 10000);
	Check(TEXT("pristine"));
	// A hole crossing a seam, and one on a corner four tiles share.
	Panel->ApplyConfirmed(Point(Panel, 400, 300, ESpallStimulus::Medium));
	Panel->ApplyConfirmed(Point(Panel, 400, 400, ESpallStimulus::Medium));
	Check(TEXT("after two holes on seams"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelHeldEdgesDecideWhatFalls, "Spall.Panel.HeldEdgesDecideWhatFalls", Flags)
bool FSpallPanelHeldEdgesDecideWhatFalls::RunTest(const FString&)
{
	// A slot 2 cm wide across the whole width, 19 cm under the top, cuts a 300 x 19 cm strip free of the rest. Whether it
	// falls depends only on which edges hold (owner, 2026-10-23: walls by pillars and floor, the top only under a ceiling;
	// free-standing panels by the floor).
	USpallMaterial* Slotted = NewObject<USpallMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	FSpallResponse Bar;
	Bar.Kind = ESpallResponseKind::Cut;
	Bar.Shape = ESpallCutterShape::Rect;
	Bar.MinSizeCm = Bar.MaxSizeCm = 160.f;  // half-length: past both sides of a 300 cm panel
	Bar.Aspect = 160.f;                      // half-width 1 cm
	Bar.MergeRadiusCm = 0.f;
	Slotted->SetAll(Bar);
	auto Run = [&](const FSpallAnchors& Held, const TCHAR* What, float WantDropped, int32 WantLeft)
	{
		FTestWorld W;
		ASpallPanel* Panel = W.World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), FTransform::Identity);
		Panel->Preset = OneSheet(Slotted);
		Panel->Anchors = Held;
		Panel->bAsyncWork = false;
		Panel->bAsyncCollision = false;
		Panel->FinishSpawning(FTransform::Identity);
		FChanges Changes(Panel);
		Panel->ApplyConfirmed(Point(Panel, 300, 562, ESpallStimulus::Medium));  // centre at v 281 cm: the slot is 280..282
		float Dropped = 0.f;
		for (const FSpallChange& C : Changes.Seen) { for (const FSpallPiece& P : C.Pieces) { Dropped += P.bDropped ? P.AreaCm2 : 0.f; } }
		TestEqual(*FString::Printf(TEXT("%s: area that fell"), What), Dropped, WantDropped, 2.f);
		TestEqual(*FString::Printf(TEXT("%s: pieces left"), What), Panel->GetSheetState(0).Components.Num(), WantLeft);
	};
	FSpallAnchors Floor;
	Floor.bMinU = Floor.bMaxU = Floor.bMaxV = false;
	Run(Floor, TEXT("free-standing (floor only): the 300 x 18 cm strip above the slot falls"), 5400.f, 1);
	FSpallAnchors Walls;
	Walls.bMaxV = false;
	Run(Walls, TEXT("a wall without a ceiling (pillars and floor): the strip hangs between the pillars"), 0.f, 2);
	FSpallAnchors Top;
	Top.bMinU = Top.bMaxU = Top.bMinV = false;
	Run(Top, TEXT("hung from a ceiling only: the strip stays, the 300 x 280 cm below falls"), 84000.f, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelMediumStopsAtIntactStud, "Spall.Panel.MediumStopsAtIntactStud", Flags)
bool FSpallPanelMediumStopsAtIntactStud::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, StudWall());
	Panel->ApplyConfirmed(Point(Panel, 220, 300, ESpallStimulus::Medium));  // U = 110: stud 2 (108..112)
	TestNotEqual(TEXT("front cut"), Hash(Panel->GetSheetState(0)), Hash(Panel->GetSheetPristine(0)));
	TestEqual(TEXT("back untouched"), Hash(Panel->GetSheetState(1)), Hash(Panel->GetSheetPristine(1)));
	TestFalse(TEXT("stud 2 intact"), Panel->IsMemberBroken(2));
	TestFalse(TEXT("not open through"), Panel->IsOpenAt(FIntPoint(220, 300)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelFullBreaksStudAndPenetrates, "Spall.Panel.FullBreaksStudAndPenetrates", Flags)
bool FSpallPanelFullBreaksStudAndPenetrates::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, StudWall());
	Panel->ApplyConfirmed(Point(Panel, 220, 300, ESpallStimulus::Full));
	TestTrue(TEXT("stud 2 broken"), Panel->IsMemberBroken(2));
	for (const int32 m : {0, 1, 3, 4, 5, 6}) { TestFalse(*FString::Printf(TEXT("stud %d intact"), m), Panel->IsMemberBroken(m)); }
	TestNotEqual(TEXT("front cut"), Hash(Panel->GetSheetState(0)), Hash(Panel->GetSheetPristine(0)));
	TestNotEqual(TEXT("back cut"), Hash(Panel->GetSheetState(1)), Hash(Panel->GetSheetPristine(1)));
	FTransform T;
	if (Panel->GetSupportComponent() && Panel->GetSupportComponent()->GetInstanceTransform(2, T))
	{
		TestTrue(TEXT("stud 2's instance is scaled to nothing"), T.GetScale3D().GetMax() < 0.001);
	}
	else
	{
		AddError(TEXT("no instance 2"));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelGlassShattersWhole, "Spall.Panel.GlassShattersWhole", Flags)
bool FSpallPanelGlassShattersWhole::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, OneSheet(Glass()));
	FChanges Changes(Panel);
	Panel->ApplyConfirmed(Point(Panel, 300, 300, ESpallStimulus::Low));
	TestEqual(TEXT("nothing left"), Panel->GetSheetState(0).Components.Num(), 0);
	TestEqual(TEXT("one change"), Changes.Seen.Num(), 1);
	if (Changes.Seen.Num() == 1)
	{
		TestEqual(TEXT("one piece"), Changes.Seen[0].Pieces.Num(), 1);
		if (Changes.Seen[0].Pieces.Num() == 1)
		{
			TestTrue(TEXT("it fell out whole"), Changes.Seen[0].Pieces[0].bDropped);
			TestEqual(TEXT("area 90,000 cm2"), Changes.Seen[0].Pieces[0].AreaCm2, 90000.f);
		}
	}
	TestEqual(TEXT("no faces left"), Triangles(Panel, 0, 0), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelMetalIsUntouched, "Spall.Panel.MetalIsUntouched", Flags)
bool FSpallPanelMetalIsUntouched::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, OneSheet(Metal()));
	FChanges Changes(Panel);
	const uint64 Before = Panel->GetStateHash();
	for (int32 s = 0; s < int32(ESpallStimulus::Count); ++s) { Panel->ApplyConfirmed(Point(Panel, 300, 300, ESpallStimulus(s), 255)); }
	TestEqual(TEXT("hash unchanged"), Panel->GetStateHash(), Before);
	TestEqual(TEXT("nothing broadcast"), Changes.Seen.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelRadialBreaksExactlyTheMask, "Spall.Panel.RadialBreaksExactlyTheMask", Flags)
bool FSpallPanelRadialBreaksExactlyTheMask::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, StudWall());
	FSpallEvent E;
	E.PanelId = Panel->PanelId;
	E.Type = ESpallEventType::Radial;
	E.Stimulus = ESpallStimulus::ExplosionLarge;
	E.Pos = FIntPoint(300, 300);
	E.Size = 30;  // 60 cm
	E.SupportBreakMask = 0b0001100;
	Panel->ApplyConfirmed(E);
	for (int32 m = 0; m < Panel->NumMembers(); ++m)
	{
		TestEqual(*FString::Printf(TEXT("stud %d"), m), Panel->IsMemberBroken(m), m == 2 || m == 3);
	}
	TestTrue(TEXT("open at the centre"), Panel->IsOpenAt(FIntPoint(300, 300)));
	// A 60 cm radial hole has lost about pi * 60^2 cm2 (the 32-gon is a little less).
	const double Lost = double(Area(Panel->GetSheetPristine(0)) - Area(Panel->GetSheetState(0))) / 1e4;
	TestTrue(*FString::Printf(TEXT("front lost %.0f cm2, between 10,500 and 11,310"), Lost), Lost > 10500.0 && Lost <= 11310.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelBlastTakesTheMaterialShape, "Spall.Panel.BlastTakesTheMaterialShape", Flags)
bool FSpallPanelBlastTakesTheMaterialShape::RunTest(const FString&)
{
	// Owner (2026-10-23): "explosion ignores material pattern and cuts perfect circle all the time". A blast's hole is
	// stretched along the panel's width by the material's Aspect and torn by its Jaggedness.
	auto Blasted = [](float Aspect, float Jag, FRect& Box, double& MinR, double& MaxR)
	{
		USpallMaterial* M = NewObject<USpallMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
		FSpallResponse R;
		R.Kind = ESpallResponseKind::Cut;
		R.Shape = ESpallCutterShape::Radial;
		R.Aspect = Aspect;
		R.Jaggedness = Jag;
		M->SetAll(R);
		FTestWorld W;
		ASpallPanel* Panel = Spawn(W, OneSheet(M));
		FSpallEvent E;
		E.PanelId = Panel->PanelId;
		E.Type = ESpallEventType::Radial;
		E.Stimulus = ESpallStimulus::ExplosionSmall;
		E.Pos = FIntPoint(300, 300);  // the middle: 150, 150 cm
		E.Size = 20;                  // 40 cm
		Panel->ApplyConfirmed(E);
		const FLayerState& S = Panel->GetSheetState(0);
		if (S.Components.Num() != 1 || S.Components[0].Holes.Num() != 1) { return false; }
		const FRing& Hole = S.Components[0].Holes[0];
		Box = Bounds(Hole);
		MinR = TNumericLimits<double>::Max();
		MaxR = 0.0;
		for (const FPoint& P : Hole.Pts)
		{
			const double D = FMath::Sqrt(FMath::Square(double(P.X - 15000)) + FMath::Square(double(P.Y - 15000))) * 0.01;
			MinR = FMath::Min(MinR, D);
			MaxR = FMath::Max(MaxR, D);
		}
		return true;
	};
	FRect Box;
	double MinR = 0.0, MaxR = 0.0;
	if (TestTrue(TEXT("boards: one hole"), Blasted(2.f, 0.f, Box, MinR, MaxR)))
	{
		TestEqual(TEXT("boards: 80 cm along the boards"), (Box.X1 - Box.X0) * 0.01, 80.0, 0.5);
		TestEqual(TEXT("boards: 40 cm across them"), (Box.Y1 - Box.Y0) * 0.01, 40.0, 0.5);
	}
	if (TestTrue(TEXT("clean: one hole"), Blasted(1.f, 0.f, Box, MinR, MaxR)))
	{
		TestTrue(*FString::Printf(TEXT("clean: a circle of 40 cm (%.2f..%.2f)"), MinR, MaxR), MinR >= 39.5 && MaxR <= 40.05);
	}
	if (TestTrue(TEXT("torn: one hole"), Blasted(1.f, 0.5f, Box, MinR, MaxR)))
	{
		TestTrue(*FString::Printf(TEXT("torn: radii within 20..50 cm (%.1f..%.1f)"), MinR, MaxR), MinR >= 19.9 && MaxR <= 50.1);
		TestTrue(*FString::Printf(TEXT("torn: not a circle, radii spread over 8 cm (%.1f..%.1f)"), MinR, MaxR), MaxR - MinR > 8.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelEdgePiecesFollowCuts, "Spall.Panel.EdgePiecesFollowCuts", Flags)
bool FSpallPanelEdgePiecesFollowCuts::RunTest(const FString&)
{
	// Siege-style broken-edge pieces (owner, 2026-10-23): one every EdgeSpacingCm along each edge a cut makes, wherever the
	// tiles split it; none on the panel's outline or its openings; each sticking out of a face; the same ones for the same hit.
	USpallMaterial* M = Drywall();
	M->EdgeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	M->EdgeSpacingCm = 5.f;
	if (!TestNotNull(TEXT("engine cube"), M->EdgeMesh.Get())) { return false; }
	FTestWorld W;
	ASpallPanel* Panel = W.World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), FTransform::Identity);
	Panel->WidthCm = 300.f;
	Panel->HeightCm = 300.f;
	Panel->Preset = OneSheet(M);
	Panel->bAsyncWork = false;
	Panel->bAsyncCollision = false;
	Panel->OpeningsCm = {FBox2D(FVector2D(20.0, 20.0), FVector2D(60.0, 120.0))};
	Panel->FinishSpawning(FTransform::Identity);
	TestEqual(TEXT("pristine: no pieces on the outline or the window"), Panel->NumEdgeDecor(), 0);

	// A hole on the corner four tiles share (200, 200 cm).
	Panel->ApplyConfirmed(Point(Panel, 400, 400, ESpallStimulus::Medium));
	const FLayerState& S = Panel->GetSheetState(0);
	const double CutLength = Perimeter(S) - Perimeter(Panel->GetSheetPristine(0));
	const int32 Want = FMath::FloorToInt(CutLength / 5.0 + 0.5);
	TestTrue(*FString::Printf(TEXT("the cut made %.1f cm of edge"), CutLength), CutLength > 10.0);
	TestEqual(*FString::Printf(TEXT("one piece every 5 cm along %.1f cm of cut edge, across four tiles"), CutLength), Panel->NumEdgeDecor(), Want);

	double MinR = TNumericLimits<double>::Max(), MaxR = 0.0;
	for (const FPolygon& P : S.Components)
	{
		for (const FRing& H : P.Holes)
		{
			for (const FPoint& Pt : H.Pts)
			{
				const double D = FMath::Sqrt(FMath::Square(Pt.X * 0.01 - 200.0) + FMath::Square(Pt.Y * 0.01 - 200.0));
				if (D < 50.0) { MinR = FMath::Min(MinR, D); MaxR = FMath::Max(MaxR, D); }
			}
		}
	}
	TArray<FVector> Before;
	Panel->GetEdgeDecorLocations(Before);
	int32 OffEdge = 0, InsideSheet = 0;
	for (const FVector& L : Before)
	{
		// The panel sits at the origin: x = u, z = v, the sheet's faces at y = 0 (front) and y = -1 (back).
		const double D = FMath::Sqrt(FMath::Square(L.X - 200.0) + FMath::Square(L.Z - 200.0));
		OffEdge += D >= MinR - 1.5 && D <= MaxR + 1.5 ? 0 : 1;
		InsideSheet += L.Y > 0.0 - 1e-3 || L.Y < -1.0 + 1e-3 ? 0 : 1;
	}
	TestEqual(*FString::Printf(TEXT("every piece within 1.5 cm of the hole's edge (radius %.1f..%.1f)"), MinR, MaxR), OffEdge, 0);
	TestEqual(TEXT("every piece sticks out of a face"), InsideSheet, 0);

	Panel->Rebuild();
	TestEqual(TEXT("a rebuild (back to pristine) clears the pieces"), Panel->NumEdgeDecor(), 0);
	Panel->ApplyConfirmed(Point(Panel, 400, 400, ESpallStimulus::Medium));
	TArray<FVector> After;
	Panel->GetEdgeDecorLocations(After);
	auto ByPosition = [](const FVector& A, const FVector& B) { return A.X != B.X ? A.X < B.X : (A.Z != B.Z ? A.Z < B.Z : A.Y < B.Y); };
	Before.Sort(ByPosition);
	After.Sort(ByPosition);
	int32 Moved = 0;
	for (int32 i = 0; i < FMath::Min(Before.Num(), After.Num()); ++i) { Moved += Before[i].Equals(After[i], 1e-4) ? 0 : 1; }
	TestEqual(TEXT("the same hit again: as many pieces"), After.Num(), Before.Num());
	TestEqual(TEXT("the same hit again: the same pieces"), Moved, 0);

	// No edge mesh, no pieces.
	ASpallPanel* Plain = Spawn(W, OneSheet(Drywall()), false, FTransform(FVector(0, 500, 0)));
	Plain->ApplyConfirmed(Point(Plain, 400, 400, ESpallStimulus::Medium));
	TestEqual(TEXT("a material without an edge mesh gets none"), Plain->NumEdgeDecor(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelIsPassableNeedsAThroughOpening, "Spall.Panel.IsPassableNeedsAThroughOpening", Flags)
bool FSpallPanelIsPassableNeedsAThroughOpening::RunTest(const FString&)
{
	// A person passes where some opening is clear through every sheet and every intact member (SPEC.md 3: a semi-
	// breachable floor is shot through, never walked through). Studs at 30, 70 ... 270 cm, 4 cm wide: 36 cm gaps.
	auto Breach = [](ASpallPanel* P)
	{
		FSpallEvent E;
		E.PanelId = P->PanelId;
		E.Type = ESpallEventType::Radial;
		E.Stimulus = ESpallStimulus::HardBreach;
		E.Pos = FIntPoint(300, 300);
		E.Size = 50;                 // 100 cm
		E.SupportBreakMask = 0xFFFF; // every member the material lets break
		P->ApplyConfirmed(E);
	};
	FTestWorld W;
	ASpallPanel* Wooden = Spawn(W, StudWall());
	TestFalse(TEXT("pristine: no way through"), Wooden->IsPassable());
	Wooden->ApplyConfirmed(Point(Wooden, 300, 300, ESpallStimulus::Full));
	TestTrue(TEXT("a bullet goes through"), Wooden->IsOpenAt(FIntPoint(300, 300)));
	TestFalse(TEXT("a person does not"), Wooden->IsPassable());
	Breach(Wooden);
	TestTrue(TEXT("a hard breach 200 cm across with its studs broken: a person passes"), Wooden->IsPassable());

	ASpallPanel* Metal = Spawn(W, StudWall(SpallPanelTest::Metal()), false, FTransform(FVector(0.0, 1000.0, 0.0)));
	Breach(Metal);
	TestEqual(TEXT("metal studs stand"), Metal->IsMemberBroken(3), false);
	TestTrue(TEXT("both sheets open between them"), Metal->IsOpenAt(FIntPoint(340, 300)));
	TestFalse(TEXT("a person does not fit through 36 cm gaps"), Metal->IsPassable());
	TestFalse(TEXT("nor does a 70 x 70 cm body (a floor)"), Metal->IsPassable(70.f, 70.f));
	TestTrue(TEXT("a 30 x 150 cm body would"), Metal->IsPassable(30.f, 150.f));

	ASpallPanel* Door = W.World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), FTransform(FVector(0.0, 2000.0, 0.0)));
	Door->WidthCm = 300.f;
	Door->HeightCm = 300.f;
	Door->Preset = StudWall();
	Door->bAsyncWork = false;
	Door->OpeningsCm = {FBox2D(FVector2D(100.0, 0.0), FVector2D(190.0, 210.0))};
	Door->FinishSpawning(FTransform(FVector(0.0, 2000.0, 0.0)));
	TestTrue(TEXT("a door (a notch in the outline) is a way through"), Door->IsPassable());
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Prediction (SPEC-spall-panel "Worker lane"; the client half of SPEC-spall-net): the displayed state is the confirmed
// state plus this machine's pending predictions, replayed in order.
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelPredictionShowsAtOnceConfirmsQuietly, "Spall.Panel.PredictionShowsAtOnceConfirmsQuietly", Flags)
bool FSpallPanelPredictionShowsAtOnceConfirmsQuietly::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, StudWall());
	ASpallPanel* Reference = Spawn(W, StudWall(), false, FTransform(FVector(0.0, 1000.0, 0.0)));
	FChanges Changes(Panel);
	const uint64 Pristine = Panel->GetStateHash();
	const FSpallEvent A = Point(Panel, 260, 300, ESpallStimulus::Medium);
	Panel->ApplyPredicted(A, 7);
	TestEqual(TEXT("one prediction pending"), Panel->PendingCount(), 1);
	TestNotEqual(TEXT("the hole shows at once"), Panel->GetStateHash(), Pristine);
	TestEqual(TEXT("the confirmed state has not moved"), Panel->GetConfirmedHash(), Pristine);
	TestTrue(TEXT("open where it was shot"), Panel->IsOpenAt(FIntPoint(260, 300)));
	TestEqual(TEXT("one broadcast, marked predicted"), Changes.Seen.Num(), 1);
	if (Changes.Seen.Num() == 1) { TestTrue(TEXT("bPredicted"), Changes.Seen[0].bPredicted); }
	const uint64 Shown = Panel->GetStateHash();
	Panel->ApplyConfirmed(A, 7);  // the server's copy, with this machine's nonce
	TestEqual(TEXT("confirmed: nothing pending"), Panel->PendingCount(), 0);
	TestEqual(TEXT("the display did not change"), Panel->GetStateHash(), Shown);
	TestEqual(TEXT("confirmed == display"), Panel->GetConfirmedHash(), Panel->GetStateHash());
	TestEqual(TEXT("no second broadcast (no second burst of debris)"), Changes.Seen.Num(), 1);
	FSpallEvent AR = A;
	AR.PanelId = Reference->PanelId;
	Reference->ApplyConfirmed(AR);
	TestEqual(TEXT("the same as a panel that only ever saw the confirmed event"), Panel->GetConfirmedHash(), Reference->GetConfirmedHash());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelPredictionReplaysOnConfirm, "Spall.Panel.PredictionReplaysOnConfirm", Flags)
bool FSpallPanelPredictionReplaysOnConfirm::RunTest(const FString&)
{
	// The shooter predicts A; the server orders another player's B first, then A. After both confirmed events the panel
	// equals a fresh panel given B, A, and while B alone was confirmed the display was B with A replayed on top.
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, StudWall());
	ASpallPanel* Reference = Spawn(W, StudWall(), false, FTransform(FVector(0.0, 1000.0, 0.0)));
	const FSpallEvent A = Point(Panel, 270, 300, ESpallStimulus::Medium);
	const FSpallEvent B = Point(Panel, 290, 305, ESpallStimulus::Full);  // close enough to merge with A: order matters
	Panel->ApplyPredicted(A, 1);
	Panel->ApplyConfirmed(B);
	FSpallEvent RB = B, RA = A;
	RB.PanelId = RA.PanelId = Reference->PanelId;
	Reference->ApplyConfirmed(RB);
	TestEqual(TEXT("B confirmed alone"), Panel->GetConfirmedHash(), Reference->GetConfirmedHash());
	Reference->ApplyConfirmed(RA);
	TestEqual(TEXT("display = B then A replayed"), Panel->GetStateHash(), Reference->GetStateHash());
	Panel->ApplyConfirmed(A, 1);
	TestEqual(TEXT("nothing pending"), Panel->PendingCount(), 0);
	TestEqual(TEXT("confirmed = a fresh panel given B, A"), Panel->GetConfirmedHash(), Reference->GetConfirmedHash());
	TestEqual(TEXT("display = confirmed"), Panel->GetStateHash(), Panel->GetConfirmedHash());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelRejectUndoes, "Spall.Panel.RejectUndoes", Flags)
bool FSpallPanelRejectUndoes::RunTest(const FString&)
{
	// A rejected prediction leaves no hole, and a stud its Full hit broke comes back (collision included).
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, StudWall());
	const uint64 Pristine = Panel->GetStateHash();
	const FSpallEvent A = Point(Panel, 220, 300, ESpallStimulus::Full);  // U 110 cm: stud 2
	Panel->ApplyPredicted(A, 9);
	TestTrue(TEXT("the prediction broke stud 2"), Panel->IsMemberBroken(2));
	TestFalse(TEXT("the confirmed stud stands"), Panel->GetConfirmedBroken()[2]);
	FTransform Hidden;
	const int32 Instance = Panel->GetMemberInstances(2).Num() > 0 ? Panel->GetMemberInstances(2)[0] : INDEX_NONE;
	if (Instance != INDEX_NONE) { Panel->GetSupportComponent()->GetInstanceTransform(Instance, Hidden); }
	TestTrue(TEXT("its instance hidden"), Hidden.GetScale3D().Z < 0.01);
	Panel->RejectPredicted(9);
	TestEqual(TEXT("nothing pending"), Panel->PendingCount(), 0);
	TestEqual(TEXT("back to pristine"), Panel->GetStateHash(), Pristine);
	TestFalse(TEXT("stud 2 back"), Panel->IsMemberBroken(2));
	FTransform Shown;
	if (Instance != INDEX_NONE) { Panel->GetSupportComponent()->GetInstanceTransform(Instance, Shown); }
	TestTrue(TEXT("its instance shown again, full height"), Shown.GetScale3D().Z > 1.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelSnapshotKeepsPending, "Spall.Panel.SnapshotReplacesConfirmedKeepsPending", Flags)
bool FSpallPanelSnapshotKeepsPending::RunTest(const FString&)
{
	// Predict A; a snapshot S arrives (the server's state after B) -> confirmed = S, display = S with A on top.
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, StudWall());
	ASpallPanel* Server = Spawn(W, StudWall(), false, FTransform(FVector(0.0, 1000.0, 0.0)));
	ASpallPanel* Reference = Spawn(W, StudWall(), false, FTransform(FVector(0.0, 2000.0, 0.0)));
	const FSpallEvent A = Point(Panel, 400, 400, ESpallStimulus::Medium);
	FSpallEvent B = Point(Server, 150, 200, ESpallStimulus::Full);
	Server->ApplyConfirmed(B);
	Panel->ApplyPredicted(A, 3);
	TArray<FLayerState> Snapshot;
	for (int32 s = 0; s < Server->NumSheetLayers(); ++s) { Snapshot.Add(Server->GetConfirmedSheetState(s)); }
	Panel->SetConfirmedState(Snapshot, Server->GetConfirmedBroken());
	TestEqual(TEXT("confirmed = the snapshot"), Panel->GetConfirmedHash(), Server->GetConfirmedHash());
	TestEqual(TEXT("A still pending"), Panel->PendingCount(), 1);
	FSpallEvent RB = B, RA = A;
	RB.PanelId = RA.PanelId = Reference->PanelId;
	Reference->ApplyConfirmed(RB);
	Reference->ApplyConfirmed(RA);
	TestEqual(TEXT("display = snapshot + A"), Panel->GetStateHash(), Reference->GetStateHash());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallGameplayPenetrationThroughLayers, "Spall.Gameplay.PenetrationThroughLayers", Flags)
bool FSpallGameplayPenetrationThroughLayers::RunTest(const FString&)
{
	// Wallbangs: the standard stud wall (drywall, studs every 40 cm from 30 cm, drywall), shot straight through.
	FTestWorld W;
	ASpallPanel* Wall = Spawn(W, StudWall());
	for (int32 i = 0; i < 3; ++i) { Wall->GetLayerMaterial(i)->PenetrationKeep = i == 1 ? 0.5f : 0.85f; }
	auto Shot = [&](double U, double V, double Y0 = 100.0)
	{
		return USpallGameplayLibrary::TracePenetration(W.World, FVector(U, Y0, V), FVector(U, Y0 - 200.0, V), ESpallStimulus::High);
	};
	const FSpallPenetration Between = Shot(50.0, 150.0);
	TestFalse(TEXT("between studs: not stopped"), Between.bStopped);
	TestEqual(TEXT("two sheets crossed"), Between.Layers.Num(), 2);
	TestEqual(TEXT("keeps 0.85 x 0.85"), Between.DamageKept, 0.85f * 0.85f, 1e-5f);
	const FSpallPenetration Stud = Shot(110.0, 150.0);
	if (TestEqual(TEXT("through a stud: three crossings"), Stud.Layers.Num(), 3))
	{
		TestTrue(TEXT("the middle one is the stud"), Stud.Layers[1].bSupport && !Stud.Layers[0].bSupport && !Stud.Layers[2].bSupport);
		TestEqual(TEXT("nearest first: the front sheet at 100 cm"), Stud.Layers[0].DistanceCm, 100.f, 0.01f);
	}
	TestEqual(TEXT("keeps 0.85 x 0.5 x 0.85"), Stud.DamageKept, 0.85f * 0.5f * 0.85f, 1e-5f);
	// A Full hit opens both sheets there: the next bullet through the hole loses nothing.
	Wall->ApplyConfirmed(Point(Wall, 100, 300, ESpallStimulus::Full));
	const FSpallPenetration Hole = Shot(50.0, 150.0);
	TestEqual(TEXT("through the hole: both sheets crossed"), Hole.Layers.Num(), 2);
	TestTrue(TEXT("... both open"), Hole.Layers.Num() == 2 && !Hole.Layers[0].bIntact && !Hole.Layers[1].bIntact);
	TestEqual(TEXT("keeps everything"), Hole.DamageKept, 1.f, 1e-6f);
	TestEqual(TEXT("past the panel: nothing crossed"), Shot(400.0, 150.0).Layers.Num(), 0);
	TestEqual(TEXT("... nothing lost"), Shot(400.0, 150.0).DamageKept, 1.f, 1e-6f);
	// Metal does not let a bullet through.
	ASpallPanel* Plate = Spawn(W, OneSheet(Metal()), false, FTransform(FVector(0.0, 1000.0, 0.0)));
	const FSpallPenetration Metal = Shot(50.0, 150.0, 1100.0);
	TestTrue(TEXT("metal stops it"), Metal.bStopped);
	TestEqual(TEXT("nothing left"), Metal.DamageKept, 0.f, 1e-6f);
	TestEqual(TEXT("stopped at the plate's face, 100 cm on"), Metal.StoppedAtCm, 100.f, 0.01f);
	TestTrue(TEXT("the plate is there"), Plate != nullptr);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelParallelTilesMatchSerial, "Spall.Panel.ParallelTilesMatchSerial", Flags)
bool FSpallPanelParallelTilesMatchSerial::RunTest(const FString&)
{
	// A job's changed tiles build on several threads (spall.ParallelTiles 1). Each writes only its own slot, so the meshes
	// must equal a serial build's to the last vertex: a blast across the middle (every tile of both sheets) and hits.
	IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("spall.ParallelTiles"));
	if (!TestNotNull(TEXT("the switch exists"), Var)) { return false; }
	const int32 Was = Var->GetInt();
	ON_SCOPE_EXIT { Var->Set(Was, ECVF_SetByCode); };
	FTestWorld W;
	auto Shoot = [this](ASpallPanel* Panel)
	{
		FSpallEvent E;
		E.PanelId = Panel->PanelId;
		E.Type = ESpallEventType::Radial;
		E.Stimulus = ESpallStimulus::ExplosionLarge;
		E.Pos = FIntPoint(300, 300);
		E.Size = 45;  // 90 cm: reaches tiles all round the middle
		E.SupportBreakMask = 0b0011100;
		Panel->ApplyConfirmed(E);
		for (int32 i = 0; i < 12; ++i) { Panel->ApplyConfirmed(Point(Panel, 60 + i * 45, 80 + (i % 4) * 130, ESpallStimulus::High, uint8(i * 19))); }
		Panel->WaitForWork();
	};
	Var->Set(0, ECVF_SetByCode);
	ASpallPanel* Serial = Spawn(W, StudWall());
	Shoot(Serial);
	Var->Set(1, ECVF_SetByCode);
	ASpallPanel* Parallel = Spawn(W, StudWall(), false, FTransform(FVector(0.0, 1000.0, 0.0)));
	Shoot(Parallel);
	TestEqual(TEXT("the same state"), Parallel->GetStateHash(), Serial->GetStateHash());
	int32 Differing = 0, Vertices = 0;
	for (int32 Sheet = 0; Sheet < Serial->NumSheetLayers(); ++Sheet)
	{
		for (int32 Tile = 0; Tile < Serial->NumTiles(); ++Tile)
		{
			for (int32 Section = 0; Section < 2; ++Section)
			{
				const FSpallMeshData A = Serial->GetTileComponent(Sheet, Tile)->GetTileSection(Section);
				const FSpallMeshData B = Parallel->GetTileComponent(Sheet, Tile)->GetTileSection(Section);
				const int32 NA = A.V.Num(), NB = B.V.Num();
				bool bSame = NA == NB && A.T == B.T;
				for (int32 v = 0; bSame && v < NA; ++v) { bSame = A.V[v] == B.V[v] && A.UV[v] == B.UV[v]; }
				Differing += bSame ? 0 : 1;
				Vertices += NA;
			}
		}
	}
	AddInfo(FString::Printf(TEXT("%d vertices compared over %d sheets x %d tiles"), Vertices, Serial->NumSheetLayers(), Serial->NumTiles()));
	TestTrue(TEXT("a real mesh was compared"), Vertices > 1000);
	TestEqual(TEXT("no tile differs"), Differing, 0);
	TArray<FVector> DecorA, DecorB;
	Serial->GetEdgeDecorLocations(DecorA);
	Parallel->GetEdgeDecorLocations(DecorB);
	TestEqual(TEXT("the same edge pieces"), DecorB.Num(), DecorA.Num());
	TestEqual(TEXT("the same triangles"), Parallel->GetSheetTriangles(0, 0), Serial->GetSheetTriangles(0, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelRebuildIsIdempotent, "Spall.Panel.RebuildIsIdempotent", Flags)
bool FSpallPanelRebuildIsIdempotent::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, StudWall());
	const uint64 Pristine = Panel->GetStateHash();
	const int32 Id = Panel->PanelId;
	Panel->Rebuild();
	const uint64 H1 = Panel->GetStateHash();
	const int32 T1 = Triangles(Panel, 0, 0) + Triangles(Panel, 0, 1);
	Panel->Rebuild();
	TestEqual(TEXT("hash after two rebuilds"), Panel->GetStateHash(), H1);
	TestEqual(TEXT("triangles after two rebuilds"), Triangles(Panel, 0, 0) + Triangles(Panel, 0, 1), T1);
	TestEqual(TEXT("rebuild keeps the pristine hash"), H1, Pristine);
	Panel->ApplyConfirmed(Point(Panel, 260, 300, ESpallStimulus::Full));
	TestNotEqual(TEXT("cut changes the hash"), Panel->GetStateHash(), Pristine);
	Panel->Rebuild();
	TestEqual(TEXT("rebuild returns to pristine"), Panel->GetStateHash(), Pristine);
	TestEqual(TEXT("rebuild keeps the id"), Panel->PanelId, Id);
	TestEqual(TEXT("instances after rebuild"), Panel->GetSupportComponent() ? Panel->GetSupportComponent()->GetInstanceCount() : -1, 7);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelNoZeroAreaTriangles, "Spall.Panel.NoZeroAreaTriangles", Flags)
bool FSpallPanelNoZeroAreaTriangles::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, StudWall());
	FRandomStream Rng(20261023);
	for (int32 i = 0; i < 50; ++i)
	{
		const ESpallStimulus S = ESpallStimulus(Rng.RandRange(0, int32(ESpallStimulus::Full)));
		FSpallEvent E = Point(Panel, Rng.RandRange(0, 600), Rng.RandRange(0, 600), S, uint8(Rng.RandRange(0, 255)));
		E.Flags = uint8(Rng.RandRange(0, 1));
		E.Dir = uint8(Rng.RandRange(0, 255));
		Panel->ApplyConfirmed(E);
	}
	int32 Total = 0, Degenerate = 0;
	for (int32 s = 0; s < Panel->NumSheetLayers(); ++s)
	{
		for (int32 Section = 0; Section < 2; ++Section)
		{
			for (USpallLayerComponent* Tile : Panel->GetSheetComponents(s))
			{
				const FSpallMeshData M = Tile->GetTileSection(Section);
				for (int32 t = 0; t + 2 < M.T.Num(); t += 3)
				{
					const FVector A = M.V[M.T[t]], B = M.V[M.T[t + 1]], C = M.V[M.T[t + 2]];
					const double TwiceArea = FVector::CrossProduct(B - A, C - A).Size();
					++Total;
					Degenerate += TwiceArea <= 2e-6 ? 1 : 0;  // 1e-6 cm2
				}
			}
		}
	}
	TestTrue(TEXT("triangles exist"), Total > 0);
	TestEqual(*FString::Printf(TEXT("zero-area triangles out of %d"), Total), Degenerate, 0);
	// The tiles tile exactly: faces cover the sheet twice (front and back) and rims run once round every ring, nothing
	// missing at a seam and nothing drawn twice on a border two tiles share.
	for (int32 s = 0; s < Panel->NumSheetLayers(); ++s)
	{
		const double Material = double(Area(Panel->GetSheetState(s))) * 1e-4;
		const double Thickness = 1.25;
		TestEqual(*FString::Printf(TEXT("sheet %d faces = 2 x its area"), s), SectionArea(Panel, s, 0), 2.0 * Material, 2.0 * Material * 1e-6);
		const double Rim = Perimeter(Panel->GetSheetState(s)) * Thickness;
		TestEqual(*FString::Printf(TEXT("sheet %d rims = perimeter x thickness"), s), SectionArea(Panel, s, 1), Rim, Rim * 1e-6);
	}
	for (int32 s = 0; s < Panel->NumSheetLayers(); ++s)
	{
		FString Why;
		TestTrue(*FString::Printf(TEXT("sheet %d valid: %s"), s, *Why), Validate(Panel->GetSheetState(s), &Why));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelOneJobInFlight, "Spall.Panel.OneJobInFlight", Flags)
bool FSpallPanelOneJobInFlight::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Async = Spawn(W, StudWall(), true);
	ASpallPanel* Sync = Spawn(W, StudWall(), false);
	FRandomStream Rng(7);
	TArray<FIntPoint> Spots;
	for (int32 i = 0; i < 20; ++i) { Spots.Add(FIntPoint(Rng.RandRange(40, 560), Rng.RandRange(40, 560))); }
	for (const FIntPoint& P : Spots) { Async->ApplyConfirmed(Point(Async, P.X, P.Y, ESpallStimulus::High)); }
	TestTrue(TEXT("work is pending on the async panel"), Async->HasPendingWork());
	Async->WaitForWork();
	TestFalse(TEXT("no work left"), Async->HasPendingWork());
	for (const FIntPoint& P : Spots) { Sync->ApplyConfirmed(Point(Sync, P.X, P.Y, ESpallStimulus::High)); }
	// Different panel ids give different seeds, which only splinters use; High cuts ellipses, so the states must agree.
	TestEqual(TEXT("async result equals the sequential one"), Async->GetStateHash(), Sync->GetStateHash());
	TestNotEqual(TEXT("and it is not pristine"), Async->GetStateHash(), Spawn(W, StudWall())->GetStateHash());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPanelIdIsSavedAndUnique, "Spall.Panel.PanelIdIsSavedAndUnique", Flags)
bool FSpallPanelIdIsSavedAndUnique::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* A = Spawn(W, StudWall());
	ASpallPanel* B = Spawn(W, StudWall());
	TestTrue(TEXT("ids are non-zero"), A->PanelId != 0 && B->PanelId != 0);
	TestNotEqual(TEXT("ids differ"), A->PanelId, B->PanelId);
	TestTrue(TEXT("registry finds A"), W.Spall()->FindPanel(A->PanelId) == A);
	TestTrue(TEXT("registry finds B"), W.Spall()->FindPanel(B->PanelId) == B);
	// A clash: the first panel keeps the id.
	ASpallPanel* C = W.World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), FTransform::Identity);
	C->Preset = StudWall();
	C->PanelId = A->PanelId;
	AddExpectedError(TEXT("is used by"), EAutomationExpectedErrorFlags::Contains, 1);
	C->FinishSpawning(FTransform::Identity);
	TestTrue(TEXT("A keeps its id"), W.Spall()->FindPanel(A->PanelId) == A);
	B->Destroy();
	TestTrue(TEXT("a destroyed panel leaves the registry"), W.Spall()->FindPanel(B->PanelId) == nullptr);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCollisionTraceThroughHolePasses, "Spall.Collision.TraceThroughHolePasses", Flags)
bool FSpallCollisionTraceThroughHolePasses::RunTest(const FString&)
{
	// The proof of concept checks each layer's collision body directly (LineTraceComponent); the spec's headless-PIE
	// version, which goes through the physics scene, is still to come.
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, StudWall());
	auto Hits = [Panel](double U, double V)
	{
		int32 N = 0;
		for (int32 s = 0; s < Panel->NumSheetLayers(); ++s)
		{
			FHitResult Hit;
			const FVector From = Panel->GetActorTransform().TransformPosition(FVector(U, 50.0, V));
			const FVector To = Panel->GetActorTransform().TransformPosition(FVector(U, -50.0, V));
			bool bHit = false;
			for (USpallLayerComponent* Tile : Panel->GetSheetComponents(s))
			{
				bHit |= Tile->LineTraceComponent(Hit, From, To, FCollisionQueryParams(SCENE_QUERY_STAT(SpallTest), true));
			}
			N += bHit ? 1 : 0;
		}
		return N;
	};
	TestEqual(TEXT("before: both sheets block at the centre"), Hits(130.0, 150.0), 2);
	Panel->ApplyConfirmed(Point(Panel, 260, 300, ESpallStimulus::Full));  // an 8 cm hole at U 130, V 150
	TestEqual(TEXT("after: nothing blocks in the hole"), Hits(130.0, 150.0), 0);
	TestEqual(TEXT("15 cm beside the hole both sheets still block"), Hits(145.0, 150.0), 2);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallGameplayResolveHitBuildsExactEvent, "Spall.Gameplay.ResolveHitBuildsExactEvent", Flags)
bool FSpallGameplayResolveHitBuildsExactEvent::RunTest(const FString&)
{
	FTestWorld W;
	// Turned and moved, so the conversion is not the identity by accident.
	const FTransform At(FRotator(0.0, 30.0, 0.0), FVector(100.0, -200.0, 50.0));
	ASpallPanel* Panel = Spawn(W, StudWall(), false, At);
	FHitResult Hit;
	Hit.Component = Panel->GetSheetComponentAt(0, FIntPoint(300, 200));
	Hit.ImpactPoint = Panel->PanelUVToWorld(FIntPoint(300, 200), 0.f);
	const FVector N = Panel->PanelNormal();
	FSpallEvent E;
	TestTrue(TEXT("resolves to the panel"), USpallGameplayLibrary::ResolveHit(Hit, ESpallStimulus::High, 77, -N, E) == Panel);
	TestEqual(TEXT("id"), E.PanelId, Panel->PanelId);
	TestEqual(TEXT("pos"), E.Pos, FIntPoint(300, 200));
	TestEqual(TEXT("front"), int32(E.Flags), 0);
	TestEqual(TEXT("no in-plane direction"), int32(E.Dir), 0);
	TestEqual(TEXT("size"), int32(E.Size), 77);
	USpallGameplayLibrary::ResolveHit(Hit, ESpallStimulus::High, 77, -N + 0.3 * Panel->GetActorForwardVector(), E);
	TestEqual(TEXT("tilted toward +U"), int32(E.Dir), 0);
	USpallGameplayLibrary::ResolveHit(Hit, ESpallStimulus::High, 77, -N + 0.3 * Panel->GetActorUpVector(), E);
	TestEqual(TEXT("tilted toward +V: a quarter turn"), int32(E.Dir), 64);
	USpallGameplayLibrary::ResolveHit(Hit, ESpallStimulus::High, 77, N, E);
	TestEqual(TEXT("from behind"), int32(E.Flags), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallGameplayResolveHitRejectsNonPanel, "Spall.Gameplay.ResolveHitRejectsNonPanel", Flags)
bool FSpallGameplayResolveHitRejectsNonPanel::RunTest(const FString&)
{
	FTestWorld W;
	AActor* Box = W.World->SpawnActor<AActor>();
	UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Box);
	Mesh->RegisterComponent();
	FHitResult Hit;
	Hit.Component = Mesh;
	FSpallEvent E;
	E.PanelId = 12345;
	TestTrue(TEXT("no panel"), USpallGameplayLibrary::ResolveHit(Hit, ESpallStimulus::High, 1, FVector(1, 0, 0), E) == nullptr);
	TestEqual(TEXT("event untouched"), E.PanelId, 12345);
	TestFalse(TEXT("ApplyHit refuses"), USpallGameplayLibrary::ApplyHit(Hit, ESpallStimulus::High, 1, FVector(1, 0, 0), nullptr));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallGameplayExplosionProjectsAndClips, "Spall.Gameplay.ExplosionProjectsAndClips", Flags)
bool FSpallGameplayExplosionProjectsAndClips::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, StudWall());
	// The panel's front faces +Y; 100 cm in front of its centre.
	FSpallEvent E;
	TestTrue(TEXT("in reach"), USpallGameplayLibrary::ResolveExplosion(*Panel, FVector(150, 100, 150), 150.f, ESpallStimulus::ExplosionLarge, E));
	TestEqual(TEXT("radial"), int32(E.Type), int32(ESpallEventType::Radial));
	TestEqual(TEXT("size = round(sqrt(150^2 - 100^2) / 2)"), int32(E.Size), 56);
	TestEqual(TEXT("pos = the centre"), E.Pos, FIntPoint(300, 300));
	TestEqual(TEXT("front"), int32(E.Flags), 0);
	// r = 111.8 cm around U = 150: studs at 70, 110, 150, 190, 230 are within reach, 30 and 270 are not.
	TestEqual(TEXT("support mask"), E.SupportBreakMask, 0b0111110);
	TestFalse(TEXT("160 cm away: out of reach"), USpallGameplayLibrary::ResolveExplosion(*Panel, FVector(150, 160, 150), 150.f, ESpallStimulus::ExplosionLarge, E));
	// Behind the panel: measured from the back face (thickness 11.5 cm).
	TestTrue(TEXT("behind, in reach"), USpallGameplayLibrary::ResolveExplosion(*Panel, FVector(150, -111.5, 150), 150.f, ESpallStimulus::ExplosionLarge, E));
	TestEqual(TEXT("behind: back flag"), int32(E.Flags), 1);
	TestEqual(TEXT("behind: same size"), int32(E.Size), 56);
	TestEqual(TEXT("ApplyExplosion hits one panel"), USpallGameplayLibrary::ApplyExplosion(W.World, FVector(150, 100, 150), 150.f, ESpallStimulus::ExplosionLarge, nullptr), 1);
	TestTrue(TEXT("and opened it"), Panel->IsOpenAt(FIntPoint(300, 300)));
	TestTrue(TEXT("stud 3 broke"), Panel->IsMemberBroken(3));
	TestFalse(TEXT("stud 0 stands"), Panel->IsMemberBroken(0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallGameplaySupportMaskRespectsMaterial, "Spall.Gameplay.SupportMaskRespectsMaterial", Flags)
bool FSpallGameplaySupportMaskRespectsMaterial::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, StudWall(Metal()));
	FSpallEvent E;
	TestTrue(TEXT("in reach"), USpallGameplayLibrary::ResolveExplosion(*Panel, FVector(120, 50, 150), 78.f, ESpallStimulus::ExplosionLarge, E));
	TestEqual(TEXT("metal studs never break"), E.SupportBreakMask, 0);
	ASpallPanel* Wooden = Spawn(W, StudWall(), false, FTransform(FVector(0, 1000, 0)));
	// r = sqrt(78^2 - 50^2) = 59.9 cm around U = 120: studs at 70, 110, 150 (centre within 59.9 cm).
	TestTrue(TEXT("in reach"), USpallGameplayLibrary::ResolveExplosion(*Wooden, FVector(120, 1050, 150), 78.f, ESpallStimulus::ExplosionLarge, E));
	TestEqual(TEXT("wooden studs 1, 2, 3"), E.SupportBreakMask, 0b0001110);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallGameplayOnPanelChangedFiresWithOpenedThrough, "Spall.Gameplay.OnPanelChangedFiresWithOpenedThrough", Flags)
bool FSpallGameplayOnPanelChangedFiresWithOpenedThrough::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, StudWall());
	TArray<FSpallChange> Seen;
	W.Spall()->OnPanelChanged.AddLambda([&Seen](ASpallPanel*, const FSpallChange& C) { Seen.Add(C); });
	FHitResult Hit;
	Hit.Component = Panel->GetSheetComponentAt(0, FIntPoint(260, 300));
	Hit.ImpactPoint = Panel->PanelUVToWorld(FIntPoint(260, 300), 0.f);
	TestTrue(TEXT("full hit applied"), USpallGameplayLibrary::ApplyHit(Hit, ESpallStimulus::Full, 128, -Panel->PanelNormal(), nullptr));
	TestEqual(TEXT("one broadcast"), Seen.Num(), 1);
	if (Seen.Num() == 1)
	{
		TestTrue(TEXT("opened through"), Seen[0].bOpenedThrough);
		TestEqual(TEXT("front and back cut away"), Seen[0].Pieces.Num(), 2);
	}
	USpallGameplayLibrary::ApplyHit(Hit, ESpallStimulus::Low, 128, -Panel->PanelNormal(), nullptr);
	TestEqual(TEXT("a low hit inside the hole changes nothing"), Seen.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallGameplayGetMaterialAtUsesLinks, "Spall.Gameplay.GetMaterialAtUsesLinks", Flags)
bool FSpallGameplayGetMaterialAtUsesLinks::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, StudWall());
	FHitResult OnPanel;
	OnPanel.Component = Panel->GetSheetComponentAt(1, FIntPoint(300, 300));
	TestTrue(TEXT("a layer hit gives the layer's material"), USpallGameplayLibrary::GetMaterialAt(OnPanel) == Panel->GetLayerMaterial(2));

	UPhysicalMaterial* Plain = NewObject<UPhysicalMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	USpallMaterial* Linked = Drywall();
	FHitResult Hit;
	Hit.PhysMaterial = Plain;
	TestTrue(TEXT("unmapped: nothing"), USpallGameplayLibrary::GetMaterialAt(Hit) == nullptr);
	USpallSettings* Settings = GetMutableDefault<USpallSettings>();
	Settings->MaterialLinks.Add(TSoftObjectPtr<UPhysicalMaterial>(Plain), TSoftObjectPtr<USpallMaterial>(Linked));
	USpallMaterial* Found = USpallGameplayLibrary::GetMaterialAt(Hit);
	Settings->MaterialLinks.Remove(TSoftObjectPtr<UPhysicalMaterial>(Plain));
	TestTrue(TEXT("mapped: the linked Spall material"), Found == Linked);
	FHitResult Direct;
	Direct.PhysMaterial = Linked;
	TestTrue(TEXT("a Spall physical material is itself"), USpallGameplayLibrary::GetMaterialAt(Direct) == Linked);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallGameplayBlockerTagStopsDestruction, "Spall.Gameplay.BlockerTagStopsDestruction", Flags)
bool FSpallGameplayBlockerTagStopsDestruction::RunTest(const FString&)
{
	// Siege Y5S1: an indestructible beam can block destruction damage on nearby soft walls. Here a 40 cm block halfway
	// between the charge (100 cm in front of the panel's centre) and the panel.
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, StudWall());
	AActor* Beam = W.World->SpawnActor<AActor>();
	UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Beam);
	Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Mesh->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	Beam->SetRootComponent(Mesh);
	Mesh->SetWorldTransform(FTransform(FRotator::ZeroRotator, FVector(150.0, 50.0, 150.0), FVector(0.4)));
	Mesh->RegisterComponent();
	const FVector Charge(150.0, 100.0, 150.0);
	TestTrue(TEXT("the block is in the physics scene"),
		W.World->LineTraceTestByChannel(Charge, FVector(150.0, 0.0, 150.0), ECC_Visibility, FCollisionQueryParams(SCENE_QUERY_STAT(SpallTest), false, Panel)));

	USpallSettings* Settings = GetMutableDefault<USpallSettings>();
	const bool bWorldBefore = Settings->bExplosionsRespectWorld;
	const uint64 Pristine = Panel->GetStateHash();
	Beam->Tags.Add(Settings->BlockerTag);
	TestEqual(TEXT("tagged: the panel is spared"), USpallGameplayLibrary::ApplyExplosion(W.World, Charge, 150.f, ESpallStimulus::ExplosionLarge, nullptr), 0);
	TestEqual(TEXT("tagged: nothing changed"), Panel->GetStateHash(), Pristine);
	Beam->Tags.Reset();
	Settings->bExplosionsRespectWorld = true;
	const int32 Respected = USpallGameplayLibrary::ApplyExplosion(W.World, Charge, 150.f, ESpallStimulus::ExplosionLarge, nullptr);
	Settings->bExplosionsRespectWorld = false;
	const int32 Ignored = USpallGameplayLibrary::ApplyExplosion(W.World, Charge, 150.f, ESpallStimulus::ExplosionLarge, nullptr);
	Settings->bExplosionsRespectWorld = bWorldBefore;
	TestEqual(TEXT("untagged, the world counts: spared"), Respected, 0);
	TestEqual(TEXT("untagged, the world does not count: hit"), Ignored, 1);
	TestTrue(TEXT("and opened"), Panel->IsOpenAt(FIntPoint(300, 300)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallGameplayQueryBlastListsLayersNearestFirst, "Spall.Gameplay.QueryBlastListsLayersNearestFirst", Flags)
bool FSpallGameplayQueryBlastListsLayersNearestFirst::RunTest(const FString&)
{
	// Two stud walls in a row, 100 cm apart, and a line straight through both centres. Sheets of the 11.5 cm wall sit at
	// depths 0 and 10.25 cm (1.25 drywall + 9 studs), so the line meets them 100, 110.25, 200 and 210.25 cm from its start.
	FTestWorld W;
	ASpallPanel* Near = Spawn(W, StudWall());
	ASpallPanel* Far = Spawn(W, StudWall(), false, FTransform(FVector(0.0, -100.0, 0.0)));
	ASpallPanel* Windowed = W.World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), FTransform(FVector(1000.0, 0.0, 0.0)));
	Windowed->WidthCm = 300.f;
	Windowed->HeightCm = 300.f;
	Windowed->Preset = StudWall();
	Windowed->bAsyncWork = false;
	Windowed->OpeningsCm = {FBox2D(FVector2D(100.0, 100.0), FVector2D(200.0, 200.0))};
	Windowed->FinishSpawning(FTransform(FVector(1000.0, 0.0, 0.0)));

	const FVector Origin(150.0, 100.0, 150.0), Target(150.0, -300.0, 150.0);
	TArray<FSpallBlastLayer> L = USpallGameplayLibrary::QueryBlast(W.World, Origin, Target);
	if (!TestEqual(TEXT("four sheet layers (studs left out)"), L.Num(), 4)) { return false; }
	const double Want[4] = {100.0, 110.25, 200.0, 210.25};
	for (int32 i = 0; i < 4; ++i)
	{
		TestEqual(*FString::Printf(TEXT("layer %d distance"), i), double(L[i].DistanceCm), Want[i], 0.01);
		TestTrue(*FString::Printf(TEXT("layer %d intact"), i), L[i].bIntact);
		TestTrue(*FString::Printf(TEXT("layer %d panel"), i), L[i].Panel == (i < 2 ? Near : Far));
		TestEqual(*FString::Printf(TEXT("layer %d is preset layer 0 or 2"), i), L[i].LayerIndex, i % 2 == 0 ? 0 : 2);
		TestTrue(*FString::Printf(TEXT("layer %d material"), i), L[i].Material && L[i].Material == (i < 2 ? Near : Far)->GetLayerMaterial(L[i].LayerIndex));
	}
	Near->ApplyConfirmed(Point(Near, 300, 300, ESpallStimulus::Full));
	L = USpallGameplayLibrary::QueryBlast(W.World, Origin, Target);
	if (TestEqual(TEXT("after the cut: still four layers"), L.Num(), 4))
	{
		TestTrue(TEXT("the near wall's sheets are holed on the line"), !L[0].bIntact && !L[1].bIntact);
		TestTrue(TEXT("the far wall's sheets are intact"), L[2].bIntact && L[3].bIntact);
	}
	TestEqual(TEXT("a line ending in front of the near wall meets nothing"),
		USpallGameplayLibrary::QueryBlast(W.World, Origin, FVector(150.0, 10.0, 150.0)).Num(), 0);
	TestEqual(TEXT("a line through a window meets no layer of that panel"),
		USpallGameplayLibrary::QueryBlast(W.World, FVector(1150.0, 100.0, 150.0), FVector(1150.0, -50.0, 150.0)).Num(), 0);
	TestEqual(TEXT("beside the window it meets both sheets"),
		USpallGameplayLibrary::QueryBlast(W.World, FVector(1250.0, 100.0, 150.0), FVector(1250.0, -50.0, 150.0)).Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallGameplayClientCannotExplode, "Spall.Gameplay.RouterRefusesAuthorityItLacks", Flags)
bool FSpallGameplayClientCannotExplode::RunTest(const FString&)
{
	// A router that says "client" stands in for a PIE client until the network exists.
	struct FClientRouter : public FSpallLocalRouter
	{
		virtual bool HasAuthority(const UWorld&) const override { return false; }
		virtual FName GetName() const override { return TEXT("FakeClient"); }
	};
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, StudWall());
	W.Spall()->SetRouter(MakeShared<FClientRouter>());
	AddExpectedError(TEXT("explosions are the server's"), EAutomationExpectedErrorFlags::Contains, 1);
	TestEqual(TEXT("no explosion on a client"), USpallGameplayLibrary::ApplyExplosion(W.World, FVector(150, 100, 150), 150.f, ESpallStimulus::ExplosionLarge, nullptr), 0);
	FHitResult Hit;
	Hit.Component = Panel->GetSheetComponentAt(0, FIntPoint(260, 300));
	Hit.ImpactPoint = Panel->PanelUVToWorld(FIntPoint(260, 300), 0.f);
	AddExpectedError(TEXT("authoritative event"), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("no melee on a client"), USpallGameplayLibrary::ApplyMelee(Hit, nullptr));
	TestTrue(TEXT("a player's hit still goes through"), USpallGameplayLibrary::ApplyHit(Hit, ESpallStimulus::Medium, 128, -Panel->PanelNormal(), nullptr));
	W.Spall()->SetRouter(nullptr);
	TestEqual(TEXT("null restores the local router"), W.Spall()->GetRouter().GetName(), FName(TEXT("Local")));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallMaterialResponsesHaveOneRowPerStimulus, "Spall.Material.ResponsesHaveOneRowPerStimulus", Flags)
bool FSpallMaterialResponsesHaveOneRowPerStimulus::RunTest(const FString&)
{
	TestEqual(TEXT("class defaults: one row per stimulus"), GetDefault<USpallMaterial>()->Responses.Num(), 8);
	TestEqual(TEXT("defaults are valid"), GetDefault<USpallMaterial>()->Problems().Num(), 0);
	USpallMaterial* Seven = Drywall();
	Seven->Responses.SetNum(7);
	TestEqual(TEXT("7 rows: one problem"), Seven->Problems().Num(), 1);
	USpallMaterial* MinMax = Drywall();
	MinMax->Responses[1].MinSizeCm = 9.f;
	MinMax->Responses[1].MaxSizeCm = 3.f;
	TestEqual(TEXT("min above max: one problem"), MinMax->Problems().Num(), 1);
	USpallMaterial* Aspect = Drywall();
	Aspect->Responses[2].Aspect = 0.5f;
	TestEqual(TEXT("aspect 0.5: one problem"), Aspect->Problems().Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetEventIsEightySixBits, "Spall.Net.EventIsEightySixBits", Flags)
bool FSpallNetEventIsEightySixBits::RunTest(const FString&)
{
	auto RoundTrip = [this](const FSpallEvent& In, int64 ExpectedBits)
	{
		FBitWriter Writer(256, true);
		bool bOk = false;
		FSpallEvent Copy = In;
		Copy.NetSerialize(Writer, nullptr, bOk);
		TestTrue(TEXT("writes"), bOk);
		TestEqual(TEXT("bits on the wire"), Writer.GetNumBits(), ExpectedBits);
		FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
		FSpallEvent Out;
		Out.NetSerialize(Reader, nullptr, bOk);
		TestTrue(TEXT("reads"), bOk);
		TestTrue(TEXT("round trip is exact"), Out == In);
	};
	FSpallEvent Hit;
	Hit.PanelId = 0x7ffffff1;
	Hit.Stimulus = ESpallStimulus::Full;
	Hit.Flags = 1;
	Hit.Pos = FIntPoint(-32768, 32767);
	Hit.Size = 200;
	Hit.Dir = 64;
	RoundTrip(Hit, 86);
	FSpallEvent Blast = Hit;
	Blast.Type = ESpallEventType::Radial;
	Blast.Stimulus = ESpallStimulus::ExplosionLarge;
	Blast.SupportBreakMask = 0xA5A5;
	RoundTrip(Blast, 102);
	// B2's escape layout: values 0-6 keep 3 bits, HardBreach (7) and project stimuli (8+) take 6 more.
	for (int32 s = 0; s < int32(ESpallStimulus::HardBreach); ++s)
	{
		FSpallEvent Built = Hit;
		Built.Stimulus = ESpallStimulus(s);
		RoundTrip(Built, 86);
	}
	FSpallEvent Breach = Blast;
	Breach.Stimulus = ESpallStimulus::HardBreach;
	RoundTrip(Breach, 108);
	FSpallEvent BreachHit = Hit;
	BreachHit.Stimulus = ESpallStimulus::HardBreach;
	RoundTrip(BreachHit, 92);
	{
		// A full list: the last project stimulus (70) still round-trips in 92 bits; one past the list is refused.
		TArray<FSpallStimulusDef> Full;
		for (int32 i = 0; i < SpallStimuli::MaxProject; ++i) { FSpallStimulusDef D; D.Name = FName(*FString::Printf(TEXT("P%d"), i)); Full.Add(D); }
		const TArray<FSpallStimulusDef> Old = GetDefault<USpallSettings>()->ProjectStimuli;
		GetMutableDefault<USpallSettings>()->ProjectStimuli = Full;
		FSpallEvent First = Hit, Last = Hit;
		First.Stimulus = ESpallStimulus::Count;
		Last.Stimulus = ESpallStimulus::LastProject;
		RoundTrip(First, 92);
		RoundTrip(Last, 92);
		GetMutableDefault<USpallSettings>()->ProjectStimuli.SetNum(2);
		FSpallEvent Beyond = Hit;
		Beyond.Stimulus = ESpallStimulus(int32(ESpallStimulus::Count) + 2);  // the third project stimulus; the list has two
		FBitWriter Writer(256, true);
		bool bWrote = true;
		Beyond.NetSerialize(Writer, nullptr, bWrote);
		TestFalse(TEXT("a stimulus beyond the list does not write"), bWrote);
		FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
		FSpallEvent Read;
		bool bRead = true;
		Read.NetSerialize(Reader, nullptr, bRead);
		TestFalse(TEXT("... nor read"), bRead);
		GetMutableDefault<USpallSettings>()->ProjectStimuli = Old;
	}
	// Only the back-face bit travels: any other bit is dropped on the wire, and the next field still reads true.
	FSpallEvent Dirty = Hit;
	Dirty.Flags = 0xFE;
	FBitWriter Writer(256, true);
	bool bOk = false;
	Dirty.NetSerialize(Writer, nullptr, bOk);
	TestEqual(TEXT("still 86 bits with stray flag bits"), Writer.GetNumBits(), int64(86));
	FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
	FSpallEvent Out;
	Out.Flags = 0xFF;  // what the reader held before: overwritten, not merged
	Out.NetSerialize(Reader, nullptr, bOk);
	TestEqual(TEXT("0xFE arrives as 0 (bit 0 clear)"), int32(Out.Flags), 0);
	TestEqual(TEXT("and the position after it is intact"), Out.Pos, Hit.Pos);
	TestEqual(TEXT("and the size"), int32(Out.Size), int32(Hit.Size));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Project stimuli (tasks/optimization_plan.md B2): the list in Project Settings, its hash, a material's project rows and
// the LikeBuiltIn fallback, on real panels.
// ---------------------------------------------------------------------------------------------------------------------

namespace SpallPanelTest
{
	/** Sets the project's stimulus list for one test and puts the old one back (every world shares the settings). */
	struct FStimulusList
	{
		TArray<FSpallStimulusDef> Old;
		explicit FStimulusList(const TArray<FSpallStimulusDef>& New)
		{
			Old = GetDefault<USpallSettings>()->ProjectStimuli;
			GetMutableDefault<USpallSettings>()->ProjectStimuli = New;
		}
		~FStimulusList() { GetMutableDefault<USpallSettings>()->ProjectStimuli = Old; }
	};

	FSpallStimulusDef Stim(const TCHAR* Name, ESpallStimulus Like, bool bClient = true)
	{
		FSpallStimulusDef D;
		D.Name = Name;
		D.LikeBuiltIn = Like;
		D.bClientMayReport = bClient;
		return D;
	}

	bool SameRow(const FSpallResponse& A, const FSpallResponse& B)
	{
		return FSpallResponse::StaticStruct()->CompareScriptStruct(&A, &B, PPF_None);
	}

	double RemovedCm2(const ASpallPanel* Panel) { return double(Area(Panel->GetSheetPristine(0)) - Area(Panel->GetSheetState(0))) / 1e4; }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallStimuliListRules, "Spall.Stimuli.ListRules", Flags)
bool FSpallStimuliListRules::RunTest(const FString&)
{
	const ESpallStimulus Slug = ESpallStimulus(8), Torch = ESpallStimulus(9);
	uint32 Base = 0;
	{
		FStimulusList L({Stim(TEXT("Slug"), ESpallStimulus::Full), Stim(TEXT("Torch"), ESpallStimulus::ExplosionSmall, false)});
		TestEqual(TEXT("eight built-ins and two of the project's"), SpallStimuli::Num(), 10);
		ESpallStimulus Found = ESpallStimulus::Low;
		TestTrue(TEXT("Slug is found"), SpallStimuli::Find(TEXT("Slug"), Found) && Found == Slug);
		TestTrue(TEXT("Torch is found, after it"), SpallStimuli::Find(TEXT("Torch"), Found) && Found == Torch);
		TestTrue(TEXT("a built-in by name"), SpallStimuli::Find(TEXT("Medium"), Found) && Found == ESpallStimulus::Medium);
		TestFalse(TEXT("an unknown name"), SpallStimuli::Find(TEXT("Nope"), Found));
		TestEqual(TEXT("Slug's name"), SpallStimuli::Name(Slug), FName(TEXT("Slug")));
		TestEqual(TEXT("a built-in's name"), SpallStimuli::Name(ESpallStimulus::HardBreach), FName(TEXT("HardBreach")));
		TestEqual(TEXT("beyond the list: no name"), SpallStimuli::Name(ESpallStimulus(10)), FName(NAME_None));
		TestTrue(TEXT("Slug is like Full"), SpallStimuli::BuiltInFor(Slug) == ESpallStimulus::Full);
		TestTrue(TEXT("a built-in is itself"), SpallStimuli::BuiltInFor(ESpallStimulus::High) == ESpallStimulus::High);
		TestFalse(TEXT("Low may be reported"), SpallStimuli::IsServerOnly(ESpallStimulus::Low));
		TestTrue(TEXT("Melee is the server's"), SpallStimuli::IsServerOnly(ESpallStimulus::Melee));
		TestTrue(TEXT("HardBreach is the server's"), SpallStimuli::IsServerOnly(ESpallStimulus::HardBreach));
		TestFalse(TEXT("Slug may be reported"), SpallStimuli::IsServerOnly(Slug));
		TestTrue(TEXT("Torch is the server's"), SpallStimuli::IsServerOnly(Torch));
		TestTrue(TEXT("beyond the list is never a client's"), SpallStimuli::IsServerOnly(ESpallStimulus(10)));
		TestTrue(TEXT("Torch is known"), SpallStimuli::IsKnown(Torch));
		TestFalse(TEXT("10 is not"), SpallStimuli::IsKnown(ESpallStimulus(10)));
		TestEqual(TEXT("a good list has no problems"), SpallStimuli::Problems().Num(), 0);
		const TArray<FName> Options = USpallSettings::GetProjectStimulusNames();
		TestTrue(TEXT("the material rows' options: Slug, Torch"), Options.Num() == 2 && Options[0] == TEXT("Slug") && Options[1] == TEXT("Torch"));
		TestTrue(TEXT("the library finds it too"), USpallGameplayLibrary::FindStimulus(TEXT("Torch"), Found) && Found == Torch);
		TestEqual(TEXT("and names it"), USpallGameplayLibrary::GetStimulusName(Slug), FName(TEXT("Slug")));
		Base = SpallStimuli::ListHash();
		TestNotEqual(TEXT("the hash is never 0"), Base, 0u);
	}
	// The hash follows what decides the holes and who may report, and nothing else.
	auto HashOf = [](const TArray<FSpallStimulusDef>& List) { FStimulusList L(List); return SpallStimuli::ListHash(); };
	const FSpallStimulusDef A = Stim(TEXT("Slug"), ESpallStimulus::Full), B = Stim(TEXT("Torch"), ESpallStimulus::ExplosionSmall, false);
	TestEqual(TEXT("the same list, the same hash"), HashOf({A, B}), Base);
	FSpallStimulusDef Renamed = A; Renamed.Name = TEXT("Shell");
	FSpallStimulusDef Liked = A; Liked.LikeBuiltIn = ESpallStimulus::High;
	FSpallStimulusDef Server = A; Server.bClientMayReport = false;
	FSpallStimulusDef Recoloured = A; Recoloured.Color = FLinearColor::Blue;
	TestNotEqual(TEXT("a rename changes it"), HashOf({Renamed, B}), Base);
	TestNotEqual(TEXT("the order changes it"), HashOf({B, A}), Base);
	TestNotEqual(TEXT("LikeBuiltIn changes it"), HashOf({Liked, B}), Base);
	TestNotEqual(TEXT("who may report changes it"), HashOf({Server, B}), Base);
	TestEqual(TEXT("the editor colour does not"), HashOf({Recoloured, B}), Base);
	TestNotEqual(TEXT("an empty list hashes too, never to 0"), HashOf({}), 0u);
	TestNotEqual(TEXT("... and not like a full one"), HashOf({}), Base);
	{
		FStimulusList L({A, Stim(TEXT("Slug"), ESpallStimulus::Low), Stim(TEXT("Medium"), ESpallStimulus::Low), Stim(TEXT(""), ESpallStimulus::Low),
			Stim(TEXT("Bad"), ESpallStimulus(8))});
		const TArray<FText> Problems = SpallStimuli::Problems();
		FString All;
		for (const FText& P : Problems) { All += P.ToString() + TEXT(" | "); }
		TestEqual(*FString::Printf(TEXT("four problems (%s)"), *All), Problems.Num(), 4);
		TestTrue(TEXT("a repeated name"), All.Contains(TEXT("used twice")));
		TestTrue(TEXT("a built-in's name"), All.Contains(TEXT("a built-in's name")));
		TestTrue(TEXT("no name"), All.Contains(TEXT("no name")));
		TestTrue(TEXT("like a project stimulus"), All.Contains(TEXT("must be like a built-in")));
	}
	{
		TArray<FSpallStimulusDef> Many;
		for (int32 i = 0; i < SpallStimuli::MaxProject + 1; ++i) { Many.Add(Stim(*FString::Printf(TEXT("S%d"), i), ESpallStimulus::Low)); }
		FStimulusList L(Many);
		TestEqual(TEXT("64 in the list, 63 count"), SpallStimuli::Num(), SpallStimuli::NumBuiltIn + SpallStimuli::MaxProject);
		TestTrue(TEXT("the last that fits is known"), SpallStimuli::IsKnown(ESpallStimulus::LastProject));
		TestTrue(TEXT("too many is a problem"), SpallStimuli::Problems().Num() == 1 && SpallStimuli::Problems()[0].ToString().Contains(TEXT("at most 63")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallStimuliProjectRowAndFallback, "Spall.Stimuli.ProjectRowAndFallback", Flags)
bool FSpallStimuliProjectRowAndFallback::RunTest(const FString&)
{
	// Slug is like High (not Low: row 0 would hide a fallback that ignores LikeBuiltIn). A material with a Slug row answers
	// with it; one without answers as it does to High. On panels: the hole is exactly the cutter of the row each answers with.
	FStimulusList L({Stim(TEXT("Slug"), ESpallStimulus::High)});
	const ESpallStimulus Slug = ESpallStimulus(8);
	USpallMaterial* Plain = Drywall();
	USpallMaterial* Rowed = Drywall();
	FSpallProjectResponse Row;
	Row.Stimulus = TEXT("Slug");
	Row.Response.Kind = ESpallResponseKind::Cut;
	Row.Response.Shape = ESpallCutterShape::Ellipse;
	Row.Response.MinSizeCm = 20.f;
	Row.Response.MaxSizeCm = 20.f;
	Rowed->ProjectResponses.Add(Row);
	TestTrue(TEXT("no row: Slug answers as High"), SameRow(Plain->Response(Slug), Plain->Response(ESpallStimulus::High)));
	TestFalse(TEXT("... which is not Low's row"), SameRow(Plain->Response(Slug), Plain->Response(ESpallStimulus::Low)));
	TestTrue(TEXT("a row: Slug answers with it"), SameRow(Rowed->Response(Slug), Row.Response));
	TestTrue(TEXT("the row changes nothing for the built-ins"), SameRow(Rowed->Response(ESpallStimulus::Low), Plain->Response(ESpallStimulus::Low)));
	TestEqual(TEXT("beyond the list: nothing happens"), int32(Plain->Response(ESpallStimulus(9)).Kind), int32(ESpallResponseKind::None));
	TestEqual(TEXT("both materials are valid"), Plain->Problems().Num() + Rowed->Problems().Num(), 0);

	FTestWorld W;
	ASpallPanel* OnPlain = Spawn(W, OneSheet(Plain));
	ASpallPanel* OnRowed = Spawn(W, OneSheet(Rowed), false, FTransform(FVector(0.0, 500.0, 0.0)));
	const FSpallEvent ShotPlain = Point(OnPlain, 300, 300, Slug, 200);
	const FSpallEvent ShotRowed = Point(OnRowed, 300, 300, Slug, 200);
	OnPlain->ApplyConfirmed(ShotPlain);
	OnRowed->ApplyConfirmed(ShotRowed);
	OnPlain->WaitForWork();
	OnRowed->WaitForWork();
	const double FromPlain = RemovedCm2(OnPlain), FromRowed = RemovedCm2(OnRowed);
	TestEqual(TEXT("without a row: exactly the cutter of High's row"), Area(OnPlain->GetSheetPristine(0)) - Area(OnPlain->GetSheetState(0)),
		Area(MakeCutter(PointCutter(Plain, ShotPlain))));
	TestEqual(TEXT("with a row: exactly the cutter of the Slug row"), Area(OnRowed->GetSheetPristine(0)) - Area(OnRowed->GetSheetState(0)),
		Area(MakeCutter(PointCutter(Rowed, ShotRowed))));
	TestTrue(*FString::Printf(TEXT("the row's 20 cm hole is far bigger than High's (%.1f vs %.1f cm2)"), FromRowed, FromPlain),
		FromRowed > 1000.0 && FromPlain > 20.0 && FromPlain < 400.0);

	// A value beyond the list cuts nothing.
	ASpallPanel* Untouched = Spawn(W, OneSheet(Plain), false, FTransform(FVector(0.0, 1000.0, 0.0)));
	const uint64 Before = Untouched->GetStateHash();
	Untouched->ApplyConfirmed(Point(Untouched, 300, 300, ESpallStimulus(20)));
	Untouched->WaitForWork();
	TestEqual(TEXT("an unknown stimulus changes nothing"), Untouched->GetStateHash(), Before);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallStimuliMaterialRows, "Spall.Stimuli.MaterialRowsAreChecked", Flags)
bool FSpallStimuliMaterialRows::RunTest(const FString&)
{
	FStimulusList L({Stim(TEXT("Slug"), ESpallStimulus::Low)});
	USpallMaterial* M = Drywall();
	FSpallProjectResponse Good, Unknown, Bad;
	Good.Stimulus = TEXT("Slug");
	Unknown.Stimulus = TEXT("Shell");
	Bad.Stimulus = TEXT("Slug");
	Bad.Response.MinSizeCm = 9.f;
	Bad.Response.MaxSizeCm = 3.f;
	M->ProjectResponses = {Good};
	TestEqual(TEXT("one good row: no problems"), M->Problems().Num(), 0);
	M->ProjectResponses = {Good, Unknown};
	TestTrue(TEXT("a row for a stimulus not in the list"), M->Problems().Num() == 1 && M->Problems()[0].ToString().Contains(TEXT("Shell")));
	M->ProjectResponses = {Good, Bad};
	FString All;
	for (const FText& P : M->Problems()) { All += P.ToString() + TEXT(" | "); }
	TestTrue(*FString::Printf(TEXT("two rows for Slug, one of them bad (%s)"), *All),
		M->Problems().Num() == 2 && All.Contains(TEXT("Two project rows answer Slug")) && All.Contains(TEXT("Response Slug: the minimum size is above the maximum")));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Untouched surface as boxes (tasks/optimization_plan.md O2): an untouched sheet is one box, a changed sheet's untouched
// tiles are instances, only cut tiles are meshes. What is drawn must cover each sheet exactly once, hits on boxes and
// instances must resolve like hits on meshes, and both must block like the meshes did.
// ---------------------------------------------------------------------------------------------------------------------

namespace SpallPanelTest
{
	/** A 3 x 3 m panel at the origin with untouched boxes on (Spawn turns them off for the mesh tests). */
	ASpallPanel* SpawnBoxed(FTestWorld& W, USpallPanelPreset* Preset, const TArray<FBox2D>& Openings = {})
	{
		ASpallPanel* Panel = W.World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), FTransform::Identity);
		Panel->WidthCm = 300.f;
		Panel->HeightCm = 300.f;
		Panel->Preset = Preset;
		Panel->bAsyncWork = false;
		Panel->bAsyncCollision = false;
		Panel->OpeningsCm = Openings;
		Panel->FinishSpawning(FTransform::Identity);
		return Panel;
	}

	/** Each sheet drawn exactly once: boxes, visible instances and mesh faces add up to twice the sheet's area (cm2). */
	void CheckCoverage(FAutomationTestBase& Test, const ASpallPanel* Panel, const TCHAR* When)
	{
		for (int32 s = 0; s < Panel->NumSheetLayers(); ++s)
		{
			const double Want = 2.0 * double(Area(Panel->GetSheetState(s))) * 1e-4;
			Test.TestEqual(*FString::Printf(TEXT("%s, sheet %d: drawn face area = 2 x the sheet (cm2)"), When, s), Panel->GetDrawnFaceAreaCm2(s), Want, 1e-3 * Want + 0.01);
		}
	}

	/** A shot straight at the panel's front at (U, V) cm, as the showcase pawn traces (complex, visibility). */
	bool Shoot(const FTestWorld& W, double U, double V, FHitResult& Hit)
	{
		FCollisionQueryParams Params(SCENE_QUERY_STAT(SpallBoxTest), /*bTraceComplex*/ true);
		return W.World->LineTraceSingleByChannel(Hit, FVector(U, 200.0, V), FVector(U, -200.0, V), ECC_Visibility, Params);
	}

	int32 CountDraw(const ASpallPanel* Panel, int32 Sheet, ASpallPanel::ETileDraw Draw)
	{
		int32 N = 0;
		for (int32 t = 0; t < Panel->NumTiles(); ++t) { N += Panel->GetTileDraw(Sheet, t) == Draw ? 1 : 0; }
		return N;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallBoxesUntouchedSheetIsOneBox, "Spall.Boxes.UntouchedSheetIsOneBox", Flags)
bool FSpallBoxesUntouchedSheetIsOneBox::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = SpawnBoxed(W, StudWall());
	if (!TestEqual(TEXT("two sheets"), Panel->NumSheetLayers(), 2)) { return false; }
	for (int32 s = 0; s < 2; ++s)
	{
		const USpallSheetBox* Box = Panel->GetSheetBox(s);
		TestTrue(*FString::Printf(TEXT("sheet %d is one box"), s), Panel->IsSheetWhole(s) && Box && Box->IsVisible());
		TestTrue(*FString::Printf(TEXT("... sheet %d's box collides"), s), Box && Box->GetCollisionEnabled() == ECollisionEnabled::QueryAndPhysics);
		TestEqual(*FString::Printf(TEXT("sheet %d: every tile under the box"), s), CountDraw(Panel, s, ASpallPanel::ETileDraw::SheetBox), 9);
		TestEqual(*FString::Printf(TEXT("sheet %d: no tile mesh made"), s), Panel->GetSheetComponents(s).Num(), 0);
	}
	TestEqual(TEXT("no instance sets made while every sheet is a box"), Panel->NumTileInstanceComponents(), 0);
	TestEqual(TEXT("components: the two boxes, nothing else"), Panel->NumSheetComponents(), 2);
	CheckCoverage(*this, Panel, TEXT("untouched"));

	FHitResult Hit;
	TestTrue(TEXT("a shot hits the front box"), Shoot(W, 130.0, 150.0, Hit) && Hit.GetComponent() == Panel->GetSheetBox(0));
	int32 Layer = INDEX_NONE;
	TestTrue(TEXT("the box is the panel's front sheet"), ASpallPanel::FromSheetComponent(Hit.GetComponent(), &Layer) == Panel && Layer == Panel->GetSheetLayerIndex(0));
	TestTrue(TEXT("its material is the layer's"), USpallGameplayLibrary::GetMaterialAt(Hit) == Panel->GetLayerMaterial(Panel->GetSheetLayerIndex(0)));
	FSpallEvent E;
	TestTrue(TEXT("ResolveHit takes a hit on the box"), USpallGameplayLibrary::ResolveHit(Hit, ESpallStimulus::Full, 128, FVector(0, -1, 0), E) == Panel);
	TestEqual(TEXT("... at the point hit"), E.Pos, FIntPoint(260, 300));
	FHitResult Sweep;
	TestTrue(TEXT("a character-sized capsule stops at the box"), W.World->SweepSingleByChannel(Sweep, FVector(130.0, 200.0, 150.0), FVector(130.0, -200.0, 150.0),
		FQuat::Identity, ECC_Pawn, FCollisionShape::MakeCapsule(34.f, 88.f)) && FMath::IsNearlyEqual(Sweep.Location.Y, 34.0, 0.5));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallBoxesCutTileGetsAMesh, "Spall.Boxes.CutTileGetsAMeshTheRestInstances", Flags)
bool FSpallBoxesCutTileGetsAMesh::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = SpawnBoxed(W, StudWall());
	// A Full hit in the middle tile between two studs (u = 130 cm: studs at 110 and 150) opens both sheets there.
	Panel->ApplyConfirmed(Point(Panel, 260, 300, ESpallStimulus::Full));
	Panel->WaitForWork();
	TestTrue(TEXT("the wall is open there"), Panel->IsOpenAt(FIntPoint(260, 300)));
	for (int32 s = 0; s < 2; ++s)
	{
		TestFalse(*FString::Printf(TEXT("sheet %d left its box"), s), Panel->IsSheetWhole(s));
		const USpallSheetBox* Box = Panel->GetSheetBox(s);
		TestTrue(*FString::Printf(TEXT("sheet %d: the box hidden, no collision"), s), Box && !Box->IsVisible() && Box->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
		TestEqual(*FString::Printf(TEXT("sheet %d: the cut tile is a mesh"), s), Panel->GetTileDraw(s, 4), ASpallPanel::ETileDraw::Mesh);
		TestEqual(*FString::Printf(TEXT("sheet %d: the other eight are instances"), s), CountDraw(Panel, s, ASpallPanel::ETileDraw::Instance), 8);
		TestEqual(*FString::Printf(TEXT("sheet %d: one tile mesh made"), s), Panel->GetSheetComponents(s).Num(), 1);
		// O3: a cut tile is a dynamic mesh on the static draw path (cached draw commands, not rebuilt every frame).
		const USpallLayerComponent* Mesh = Panel->GetTileComponent(s, 4);
		TestTrue(*FString::Printf(TEXT("sheet %d: the cut tile's mesh is on the static draw path"), s), Mesh && Mesh->GetMeshDrawPath() == EDynamicMeshDrawPath::StaticDraw);
	}
	// Texture every 100 cm, reduced by periods of 2: tile corners at 0, 100, 200 give phases 0, 1, 0 on each axis.
	TestEqual(TEXT("each sheet made its four instance variants when it left its box"), Panel->NumTileInstanceComponents(), 8);
	CheckCoverage(*this, Panel, TEXT("after one hit"));

	FHitResult Hit;
	TestFalse(TEXT("a shot through the hole passes"), Shoot(W, 130.0, 150.0, Hit) && ASpallPanel::FromSheetComponent(Hit.GetComponent()) == Panel);
	const bool bOnInstance = Shoot(W, 50.0, 50.0, Hit);
	TestTrue(*FString::Printf(TEXT("a shot at an untouched tile hits its instances (%s)"), bOnInstance && Hit.GetComponent() ? *Hit.GetComponent()->GetName() : TEXT("nothing")),
		bOnInstance && Cast<USpallTileInstances>(Hit.GetComponent()) != nullptr);
	FSpallEvent E;
	TestTrue(TEXT("ResolveHit takes a hit on an instance"), USpallGameplayLibrary::ResolveHit(Hit, ESpallStimulus::Low, 128, FVector(0, -1, 0), E) == Panel);
	TestEqual(TEXT("... at the point hit"), E.Pos, FIntPoint(100, 100));
	const bool bOnMesh = Shoot(W, 180.0, 150.0, Hit);  // the cut tile, beside its hole
	TestTrue(TEXT("a shot at the cut tile beside the hole hits its mesh"), bOnMesh && Cast<USpallLayerComponent>(Hit.GetComponent()) != nullptr);
	FHitResult Sweep;
	TestTrue(TEXT("instances stop a character-sized capsule"), W.World->SweepSingleByChannel(Sweep, FVector(50.0, 200.0, 150.0), FVector(50.0, -200.0, 150.0),
		FQuat::Identity, ECC_Pawn, FCollisionShape::MakeCapsule(34.f, 88.f)) && FMath::IsNearlyEqual(Sweep.Location.Y, 34.0, 0.5));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallBoxesRejectedHitRestoresTheBox, "Spall.Boxes.RejectedHitRestoresTheBox", Flags)
bool FSpallBoxesRejectedHitRestoresTheBox::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = SpawnBoxed(W, StudWall());
	Panel->ApplyPredicted(Point(Panel, 260, 300, ESpallStimulus::Full), 7);
	Panel->WaitForWork();
	TestFalse(TEXT("the predicted hit shows: the front sheet left its box"), Panel->IsSheetWhole(0));
	Panel->RejectPredicted(7);
	Panel->WaitForWork();
	for (int32 s = 0; s < 2; ++s)
	{
		TestTrue(*FString::Printf(TEXT("rejected: sheet %d is one box again"), s), Panel->IsSheetWhole(s) && Panel->GetSheetBox(s)->IsVisible());
		TestEqual(*FString::Printf(TEXT("... every tile of sheet %d under it"), s), CountDraw(Panel, s, ASpallPanel::ETileDraw::SheetBox), 9);
		for (USpallLayerComponent* C : Panel->GetSheetComponents(s)) { TestEqual(TEXT("... the cut tile's mesh emptied"), C->NumTileTriangles(0) + C->NumTileTriangles(1), 0); }
	}
	CheckCoverage(*this, Panel, TEXT("after the rejection"));
	FHitResult Hit;
	TestTrue(TEXT("the box blocks the shot again"), Shoot(W, 130.0, 150.0, Hit) && Hit.GetComponent() == Panel->GetSheetBox(0));
	// The next change starts from full instances (the rejected hit's instance must be back).
	Panel->ApplyConfirmed(Point(Panel, 60, 500, ESpallStimulus::Full));
	Panel->WaitForWork();
	TestEqual(TEXT("a later hit elsewhere: the middle tile is an instance again"), Panel->GetTileDraw(0, 4), ASpallPanel::ETileDraw::Instance);
	CheckCoverage(*this, Panel, TEXT("after a later hit"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallBoxesOpeningsStartOnTiles, "Spall.Boxes.OpeningsStartOnTiles", Flags)
bool FSpallBoxesOpeningsStartOnTiles::RunTest(const FString&)
{
	FTestWorld W;
	// A door 90 cm wide from u = 105 to 195, 210 cm tall: it crosses the middle column's three tiles.
	ASpallPanel* Panel = SpawnBoxed(W, StudWall(), {FBox2D(FVector2D(105.0, 0.0), FVector2D(195.0, 210.0))});
	for (int32 s = 0; s < 2; ++s)
	{
		TestTrue(*FString::Printf(TEXT("sheet %d: no whole-sheet box with a door in it"), s), !Panel->GetSheetBox(s) && !Panel->IsSheetWhole(s));
		TestEqual(*FString::Printf(TEXT("sheet %d: the door's three tiles are meshes"), s), CountDraw(Panel, s, ASpallPanel::ETileDraw::Mesh), 3);
		TestEqual(*FString::Printf(TEXT("sheet %d: the six beside it instances"), s), CountDraw(Panel, s, ASpallPanel::ETileDraw::Instance), 6);
	}
	CheckCoverage(*this, Panel, TEXT("with a door"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallBoxesCoverageUnderManyHits, "Spall.Boxes.CoverageHoldsUnderManyHits", Flags)
bool FSpallBoxesCoverageUnderManyHits::RunTest(const FString&)
{
	// Fifty hits at fixed random spots, Medium and High, and a reset: the drawing covers every sheet exactly once at
	// every step, and agrees with a panel drawn all in meshes about what is solid.
	FTestWorld W;
	ASpallPanel* Panel = SpawnBoxed(W, StudWall());
	FRandomStream R(2026);
	for (int32 i = 0; i < 50; ++i)
	{
		Panel->ApplyConfirmed(Point(Panel, R.RandRange(10, 590), R.RandRange(10, 590), i % 2 ? ESpallStimulus::High : ESpallStimulus::Medium, uint8(R.RandRange(0, 255))));
		if (i % 10 == 9)
		{
			Panel->WaitForWork();
			CheckCoverage(*this, Panel, *FString::Printf(TEXT("after %d hits"), i + 1));
			int32 Shown = 0;
			for (int32 s = 0; s < 2; ++s) { Shown += CountDraw(Panel, s, ASpallPanel::ETileDraw::Instance) + CountDraw(Panel, s, ASpallPanel::ETileDraw::Mesh); }
			TestEqual(*FString::Printf(TEXT("after %d hits: every tile drawn one way"), i + 1), Shown, 18);
		}
	}
	Panel->Rebuild();
	TestTrue(TEXT("rebuilt: one box a sheet again"), Panel->IsSheetWhole(0) && Panel->IsSheetWhole(1));
	CheckCoverage(*this, Panel, TEXT("rebuilt"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallBoxesHoleOpensLateNeverEarly, "Spall.Boxes.HoleOpensLateNeverEarly", Flags)
bool FSpallBoxesHoleOpensLateNeverEarly::RunTest(const FString&)
{
	// With collision cooked asynchronously (as in play), the first cut of an untouched sheet must not leave a frame with
	// nothing colliding: the box keeps drawing and blocking until the new meshes' collision exists, then the sheet hands
	// over in one step (the PIE glass shot fell through such a gap, 2026-10-24). SPEC-spall-panel: a hole opens a frame
	// late, never early.
	FTestWorld W;
	ASpallPanel* Panel = W.World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), FTransform::Identity);
	Panel->WidthCm = 300.f;
	Panel->HeightCm = 300.f;
	Panel->Preset = StudWall();
	Panel->bAsyncWork = false;
	Panel->bAsyncCollision = true;
	Panel->FinishSpawning(FTransform::Identity);
	Panel->ApplyConfirmed(Point(Panel, 260, 300, ESpallStimulus::Full));
	Panel->WaitForWork();
	TestTrue(TEXT("the state is open at once"), Panel->IsOpenAt(FIntPoint(260, 300)));
	TestTrue(TEXT("before the cook lands: the box still draws the front sheet"), Panel->IsSheetWhole(0));
	FHitResult Hit;
	TestTrue(TEXT("before the cook lands: a shot at the hole is still stopped by the box"), Shoot(W, 130.0, 150.0, Hit) && Hit.GetComponent() == Panel->GetSheetBox(0));
	// The box draws the sheet as it was (the hole shows when it collides): twice the untouched area, no mesh on top.
	TestEqual(TEXT("while cooking: the box draws the untouched sheet, nothing else"), Panel->GetDrawnFaceAreaCm2(0), 2.0 * double(Area(Panel->GetSheetPristine(0))) * 1e-4, 0.01);
	// Let the async cooks land: their completions run on the game thread.
	TestTrue(TEXT("while cooking: the panel says it is waiting"), Panel->IsAwaitingCollision());
	for (int32 i = 0; i < 2000 && Panel->IsAwaitingCollision(); ++i)
	{
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		FTSTicker::GetCoreTicker().Tick(0.001f);
		FPlatformProcess::Sleep(0.001f);
	}
	TestFalse(TEXT("after the cooks: the front sheet left its box"), Panel->IsSheetWhole(0));
	TestEqual(TEXT("... its cut tile a mesh"), Panel->GetTileDraw(0, 4), ASpallPanel::ETileDraw::Mesh);
	TestEqual(TEXT("... the rest instances"), CountDraw(Panel, 0, ASpallPanel::ETileDraw::Instance), 8);
	TestFalse(TEXT("after the cooks: the shot passes through the hole"), Shoot(W, 130.0, 150.0, Hit) && ASpallPanel::FromSheetComponent(Hit.GetComponent()) == Panel);
	CheckCoverage(*this, Panel, TEXT("after the cooks"));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Custom cutters (tasks/optimization_plan.md B3): a material row with the Custom shape cuts its cutter's outline on a real
// panel; an unusable or missing cutter cuts an ellipse; the cutters a level can cut with go into the join-time hash.
// ---------------------------------------------------------------------------------------------------------------------

namespace SpallPanelTest
{
	USpallCutter* Cutter(const TArray<FIntPoint>& Points, bool bJagged = false)
	{
		USpallCutter* C = NewObject<USpallCutter>(GetTransientPackage(), NAME_None, RF_Transient);
		C->Points = Points;
		C->bJagged = bJagged;
		return C;
	}

	/** Drywall whose Low row cuts Cut: 10 cm, aspect 2, torn 0.3 (which only a jagged cutter takes). */
	USpallMaterial* CustomDrywall(USpallCutter* Cut)
	{
		USpallMaterial* M = Drywall();
		FSpallResponse& R = M->Responses[int32(ESpallStimulus::Low)];
		R.Kind = ESpallResponseKind::Cut;
		R.Shape = ESpallCutterShape::Custom;
		R.Cutter = Cut;
		R.MinSizeCm = R.MaxSizeCm = 10.f;
		R.Aspect = 2.f;
		R.Jaggedness = 0.3f;
		return M;
	}

	/** What a one-sheet panel of M should cut for a point event E: Outline's shape, or an ellipse when it is null. */
	FCutRequest RowCutter(const USpallMaterial* M, const FSpallEvent& E, const TSharedPtr<const TArray<FPoint>>& Outline, bool bTorn)
	{
		const FSpallResponse& R = M->Response(E.Stimulus);
		FCutRequest Q;
		Q.Shape = Outline.IsValid() ? ECutterShape::Custom : ECutterShape::Ellipse;
		Q.Custom = Outline;
		Q.Pos = {E.Pos.X * 50, E.Pos.Y * 50};
		Q.Size = FCoord(R.MaxSizeCm * 100.f);
		Q.Aspect16 = uint16(FMath::RoundToInt(R.Aspect * 16.f));
		Q.Dir = E.Dir;
		Q.Seed = E.Seed();
		Q.Jag = bTorn ? uint16(FMath::RoundToInt(R.Jaggedness * 1000.f)) : 0;
		Q.MergeRadius = FCoord(R.MergeRadiusCm * 100.f);
		return Q;
	}

	/** The area Q takes out of an untouched 3 x 3 m sheet of M, cut by the geometry core alone (simplified as the panel does). */
	int64 CutArea(const USpallMaterial* M, const FCutRequest& Q)
	{
		const FRect Rect = PanelRect(30000, 30000);
		const FLayerState Untouched = Pristine(Rect);
		FLayerState S = Untouched;
		ApplyCut(S, Untouched, Q, RectAnchors(Rect, true, true, true, true), {}, FCoord(M->SimplifyToleranceMm * 10.f), M->MaxVerticesPerLayer);
		return Area(Untouched) - Area(S);
	}

	const TArray<FIntPoint> TriPoints = {{1000, 0}, {-1000, 1000}, {-1000, -1000}};
	const TArray<FIntPoint> BowTiePoints = {{-1000, -1000}, {1000, 1000}, {1000, -500}, {-1000, 1000}};  // crosses, with an area
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCutterCustomHole, "Spall.Cutter.CustomHoleOnAPanel", Flags)
bool FSpallCutterCustomHole::RunTest(const FString&)
{
	USpallCutter* Plain = Cutter(TriPoints);
	USpallCutter* Jagged = Cutter(TriPoints, true);
	USpallCutter* BowTie = Cutter(BowTiePoints);
	USpallMaterial* OnPlain = CustomDrywall(Plain);
	USpallMaterial* OnJagged = CustomDrywall(Jagged);
	USpallMaterial* OnBowTie = CustomDrywall(BowTie);
	USpallMaterial* OnNone = CustomDrywall(nullptr);
	TestEqual(TEXT("a usable cutter: the material has no problems"), OnPlain->Problems().Num() + OnJagged->Problems().Num(), 0);
	TestTrue(TEXT("a bow-tie cutter: the material says so"), OnBowTie->Problems().Num() == 1 && OnBowTie->Problems()[0].ToString().Contains(TEXT("crosses")));
	TestTrue(TEXT("no cutter: the material says so"), OnNone->Problems().Num() == 1 && OnNone->Problems()[0].ToString().Contains(TEXT("no cutter")));
	AddExpectedMessagePlain(TEXT("is not usable"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);  // once, however often it is asked
	TestNull(TEXT("the bow tie has no outline to cut"), BowTie->GetOutline().Get());

	// Each on its own panel, the same shot (Low, size 200, Dir 37 at 150, 150 cm): exactly what the geometry core cuts for
	// the expected request comes out (a torn ellipse is simplified, so not exactly its cutter; a triangle is).
	struct FCase { const TCHAR* Name; USpallMaterial* M; TSharedPtr<const TArray<FPoint>> Outline; bool bTorn; };
	const FCase Cases[] = {
		{TEXT("plain cutter: its own triangle, the row's tearing ignored"), OnPlain, Plain->GetOutline(), false},
		{TEXT("jagged cutter: the triangle torn by the row"), OnJagged, Jagged->GetOutline(), true},
		{TEXT("unusable cutter: the row's torn ellipse"), OnBowTie, nullptr, true},
		{TEXT("no cutter: the row's torn ellipse"), OnNone, nullptr, true}};
	FTestWorld W;
	for (int32 i = 0; i < int32(UE_ARRAY_COUNT(Cases)); ++i)
	{
		const FCase& C = Cases[i];
		ASpallPanel* Panel = Spawn(W, OneSheet(C.M), false, FTransform(FVector(0.0, 500.0 * i, 0.0)));
		FSpallEvent E = Point(Panel, 300, 300, ESpallStimulus::Low, 200);
		E.Dir = 37;
		Panel->ApplyConfirmed(E);
		Panel->WaitForWork();
		const int64 Removed = Area(Panel->GetSheetPristine(0)) - Area(Panel->GetSheetState(0));
		const FCutRequest Want = RowCutter(C.M, E, C.Outline, C.bTorn);
		TestEqual(*FString::Printf(TEXT("%s: exactly the core's cut"), C.Name), Removed, CutArea(C.M, Want));
		const FLayerState& State = Panel->GetSheetState(0);
		const int32 HoleVertices = State.Components.Num() == 1 && State.Components[0].Holes.Num() == 1 ? State.Components[0].Holes[0].Pts.Num() : -1;
		if (C.Outline.IsValid())
		{
			// The hole is the cutter, give or take the engine's snapping (a vertex may land one unit off; the seed, and so the
			// torn shape, follows the panel's id, which changes from run to run).
			TestTrue(*FString::Printf(TEXT("%s: the cutter's area, within 2 units2 (%lld vs %lld)"), C.Name, Removed, Area(MakeCutter(Want))),
				FMath::Abs(Removed - Area(MakeCutter(Want))) <= 2);
			TestEqual(*FString::Printf(TEXT("%s: a three-point hole"), C.Name), HoleVertices, 3);
			TestNotEqual(*FString::Printf(TEXT("%s: not what the other tearing would cut"), C.Name), Removed, Area(MakeCutter(RowCutter(C.M, E, C.Outline, !C.bTorn))));
		}
		else
		{
			TestTrue(*FString::Printf(TEXT("%s: a many-sided hole (%d)"), C.Name, HoleVertices), HoleVertices > 8);
		}
	}

	// A blast stays a blast on a Custom row, and keeps the row's tearing (only a point hit takes the cutter).
	USpallMaterial* Blasted = Drywall();
	FSpallResponse& B = Blasted->Responses[int32(ESpallStimulus::ExplosionSmall)];
	B.Kind = ESpallResponseKind::Cut;
	B.Shape = ESpallCutterShape::Custom;
	B.Cutter = Plain;
	B.Jaggedness = 0.4f;
	B.Aspect = 1.f;
	ASpallPanel* Wall = Spawn(W, OneSheet(Blasted), false, FTransform(FVector(0.0, 3500.0, 0.0)));
	FSpallEvent Blast;
	Blast.PanelId = Wall->PanelId;
	Blast.Type = ESpallEventType::Radial;
	Blast.Stimulus = ESpallStimulus::ExplosionSmall;
	Blast.Pos = FIntPoint(300, 300);
	Blast.Size = 10;  // 20 cm
	Wall->ApplyConfirmed(Blast);
	Wall->WaitForWork();
	FCutRequest Q;
	Q.Shape = ECutterShape::Radial;
	Q.Pos = {15000, 15000};
	Q.Size = 2000;
	Q.Seed = Blast.Seed();
	Q.Jag = 400;
	Q.Aspect16 = 16;
	Q.MergeRadius = FCoord(B.MergeRadiusCm * 100.f);
	TestEqual(TEXT("a blast on a Custom row: the row's torn blast, exactly"), Area(Wall->GetSheetPristine(0)) - Area(Wall->GetSheetState(0)), CutArea(Blasted, Q));
	Q.Jag = 0;
	TestNotEqual(TEXT("... not a clean one (the row's tearing was kept)"), Area(Wall->GetSheetPristine(0)) - Area(Wall->GetSheetState(0)), CutArea(Blasted, Q));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCutterInPlayHash, "Spall.Cutter.InPlayHashFollowsContent", Flags)
bool FSpallCutterInPlayHash::RunTest(const FString&)
{
	USpallCutter* Tri = Cutter(TriPoints);
	USpallCutter* Twin = Cutter(TriPoints);
	TestEqual(TEXT("the same points: the same content hash"), Tri->ContentHash(), Twin->ContentHash());
	Twin->Points[0].X = 999;
	TestNotEqual(TEXT("one coordinate moved: another hash"), Tri->ContentHash(), Twin->ContentHash());
	Twin->Points[0].X = 1000;
	Twin->bJagged = true;
	TestNotEqual(TEXT("jagged: another hash"), Tri->ContentHash(), Twin->ContentHash());

	FTestWorld W;
	const uint32 Empty = SpallCutters::InPlayHash(W.World);
	TestEqual(TEXT("no world: the empty world's value"), SpallCutters::InPlayHash(nullptr), Empty);
	Spawn(W, OneSheet(Drywall()));
	TestEqual(TEXT("panels without Custom rows add nothing"), SpallCutters::InPlayHash(W.World), Empty);
	USpallMaterial* Stale = Drywall();
	Stale->Responses[int32(ESpallStimulus::Low)].Cutter = Tri;  // the shape is still Ellipse
	Spawn(W, OneSheet(Stale), false, FTransform(FVector(0.0, 500.0, 0.0)));
	TestEqual(TEXT("a cutter on a row that is not Custom adds nothing"), SpallCutters::InPlayHash(W.World), Empty);
	USpallMaterial* OnTri = CustomDrywall(Tri);
	Spawn(W, OneSheet(OnTri), false, FTransform(FVector(0.0, 1000.0, 0.0)));
	const uint32 One = SpallCutters::InPlayHash(W.World);
	TestNotEqual(TEXT("a Custom row's cutter changes it"), One, Empty);
	Spawn(W, OneSheet(CustomDrywall(Tri)), false, FTransform(FVector(0.0, 1500.0, 0.0)));
	TestEqual(TEXT("the same cutter on a second material counts once"), SpallCutters::InPlayHash(W.World), One);
	Tri->Points[1].Y = 900;
	TestNotEqual(TEXT("a point moved: another hash"), SpallCutters::InPlayHash(W.World), One);
	Tri->Points[1].Y = 1000;
	TestEqual(TEXT("... and moved back: the same again"), SpallCutters::InPlayHash(W.World), One);
	USpallMaterial* Projected = Drywall();
	FSpallProjectResponse Row;
	Row.Stimulus = TEXT("Slug");
	Row.Response.Shape = ESpallCutterShape::Custom;
	Row.Response.Cutter = Cutter({{1000, -1000}, {1000, 1000}, {-1000, 1000}, {-1000, -1000}});
	Projected->ProjectResponses.Add(Row);
	Spawn(W, OneSheet(Projected), false, FTransform(FVector(0.0, 2000.0, 0.0)));
	const uint32 Two = SpallCutters::InPlayHash(W.World);
	TestNotEqual(TEXT("a project row's cutter counts too"), Two, One);

	// Path order, not spawn order: the same panels the other way round give the same value.
	FTestWorld Reversed;
	Spawn(Reversed, OneSheet(Projected));
	Spawn(Reversed, OneSheet(OnTri), false, FTransform(FVector(0.0, 500.0, 0.0)));
	TestEqual(TEXT("spawned the other way round: the same"), SpallCutters::InPlayHash(Reversed.World), Two);

	// No test can steer the actor iterator's order, so the order rule is pinned on HashOf itself: any order, duplicates
	// and nulls ignored.
	using FCutters = TArray<const USpallCutter*>;
	const USpallCutter* CutA = Cutter(TriPoints);
	const USpallCutter* CutB = Cutter(BowTiePoints);
	const USpallCutter* CutC = Cutter({{1000, -1000}, {1000, 1000}, {-1000, 1000}, {-1000, -1000}});
	const uint32 Abc = SpallCutters::HashOf(FCutters{CutA, CutB, CutC});
	TestEqual(TEXT("three cutters in another order: the same"), SpallCutters::HashOf(FCutters{CutC, CutA, CutB}), Abc);
	TestEqual(TEXT("... and in a third"), SpallCutters::HashOf(FCutters{CutB, CutC, CutA}), Abc);
	TestEqual(TEXT("a duplicate and a null change nothing"), SpallCutters::HashOf(FCutters{CutA, nullptr, CutB, CutA, CutC}), Abc);
	TestNotEqual(TEXT("two of the three: another value"), SpallCutters::HashOf(FCutters{CutA, CutB}), Abc);
	TestEqual(TEXT("none: the empty world's value"), SpallCutters::HashOf(FCutters()), Empty);

	// The net state sends the stimulus list and these cutters together (ASpallNetState::ContentHash).
	ASpallNetState* Net = W.World->SpawnActor<ASpallNetState>();
	if (TestNotNull(TEXT("a net state"), Net))
	{
		TestEqual(TEXT("the net state's content: list and cutters"), Net->ContentHash, HashCombineFast(SpallStimuli::ListHash(), Two));
		TestEqual(TEXT("... as this machine computes it"), Net->LocalContentHash(), Net->ContentHash);
		Tri->Points[2].X = -900;
		TestNotEqual(TEXT("another cutter on this machine: another content"), Net->LocalContentHash(), Net->ContentHash);
		Tri->Points[2].X = -1000;
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Material validation (tasks/optimization_plan.md B4): the details panel's limits as errors, contradictions as warnings,
// and the shipped library clean.
// ---------------------------------------------------------------------------------------------------------------------

namespace SpallPanelTest
{
	/** Every message joined, for the test's own description. */
	FString Joined(const TArray<FText>& Messages)
	{
		FString Out;
		for (const FText& M : Messages) { Out += (Out.IsEmpty() ? TEXT("") : TEXT(" | ")) + M.ToString(); }
		return Out;
	}

	int32 Low() { return int32(ESpallStimulus::Low); }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallMaterialPlantedErrors, "Spall.Material.ValidationFindsPlantedErrors", Flags)
bool FSpallMaterialPlantedErrors::RunTest(const FString&)
{
	const USpallMaterial* Clean = Drywall();
	TestEqual(*FString::Printf(TEXT("the class defaults: no problems (%s)"), *Joined(Clean->Problems())), Clean->Problems().Num(), 0);
	TestEqual(*FString::Printf(TEXT("... and no warnings (%s)"), *Joined(Clean->Warnings())), Clean->Warnings().Num(), 0);

	// Each value past a limit the details panel enforces, on its own copy: exactly that one problem.
	struct FCase { const TCHAR* Name; TFunction<void(USpallMaterial&)> Plant; const TCHAR* Want; };
	const FCase Cases[] = {
		{TEXT("a 0.05 cm minimum size"), [](USpallMaterial& M) { M.Responses[Low()].MinSizeCm = 0.05f; }, TEXT("Response Low: the minimum size is under 0.1 cm.")},
		{TEXT("a negative merge radius"), [](USpallMaterial& M) { M.Responses[int32(ESpallStimulus::Medium)].MergeRadiusCm = -1.f; }, TEXT("Response Medium: the merge radius is negative.")},
		{TEXT("jaggedness 0.7"), [](USpallMaterial& M) { M.Responses[int32(ESpallStimulus::High)].Jaggedness = 0.7f; }, TEXT("Response High: the jaggedness")},
		{TEXT("jaggedness -0.1"), [](USpallMaterial& M) { M.Responses[int32(ESpallStimulus::Full)].Jaggedness = -0.1f; }, TEXT("Response Full: the jaggedness")},
		{TEXT("PenetrationKeep 1.5"), [](USpallMaterial& M) { M.PenetrationKeep = 1.5f; }, TEXT("is outside 0 to 1.")},
		{TEXT("PenetrationKeep -0.2"), [](USpallMaterial& M) { M.PenetrationKeep = -0.2f; }, TEXT("is outside 0 to 1.")},
		{TEXT("a negative simplify tolerance"), [](USpallMaterial& M) { M.SimplifyToleranceMm = -1.f; }, TEXT("SimplifyToleranceMm is negative.")},
		{TEXT("8 vertices a layer"), [](USpallMaterial& M) { M.MaxVerticesPerLayer = 8; }, TEXT("MaxVerticesPerLayer 8 is under 16.")},
		{TEXT("a UV scale of 0"), [](USpallMaterial& M) { M.UVScaleCm = 0.f; }, TEXT("(0 would divide by zero)")},
		{TEXT("edge pieces every 0.5 cm"), [](USpallMaterial& M) { M.EdgeSpacingCm = 0.5f; }, TEXT("is under 1 cm.")},
		{TEXT("negative chunks"), [](USpallMaterial& M) { M.ChunksPerSquareMetre = -3.f; }, TEXT("ChunksPerSquareMetre is negative.")},
	};
	for (const FCase& C : Cases)
	{
		USpallMaterial* M = Drywall();
		C.Plant(*M);
		const TArray<FText> P = M->Problems();
		TestTrue(*FString::Printf(TEXT("%s: one problem, \"%s\" (%s)"), C.Name, C.Want, *Joined(P)), P.Num() == 1 && P[0].ToString().Contains(C.Want));
#if WITH_EDITOR  // IsDataValid is editor-only (the Game target compiles these tests too)
		FDataValidationContext Context;
		TestEqual(*FString::Printf(TEXT("%s: the asset is invalid"), C.Name), int32(M->IsDataValid(Context)), int32(EDataValidationResult::Invalid));
#endif
	}
	// A size or jaggedness on a row that does not cut is not checked (it is never used).
	USpallMaterial* Shattering = Drywall();
	Shattering->Responses[Low()].Kind = ESpallResponseKind::Shatter;
	Shattering->Responses[Low()].MinSizeCm = 0.f;
	Shattering->Responses[Low()].Jaggedness = 2.f;
	TestEqual(*FString::Printf(TEXT("a shatter row's size and tearing: ignored (%s)"), *Joined(Shattering->Problems())), Shattering->Problems().Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallMaterialWarnings, "Spall.Material.WarningsFindContradictions", Flags)
bool FSpallMaterialWarnings::RunTest(const FString&)
{
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	USpallCutter* Plain = Cutter(TriPoints);
	struct FCase { const TCHAR* Name; TFunction<void(USpallMaterial&)> Plant; const TCHAR* Want; };
	const FCase Cases[] = {
		{TEXT("a None row that penetrates"), [](USpallMaterial& M) { M.Responses[int32(ESpallStimulus::Melee)].Kind = ESpallResponseKind::None; },
			TEXT("Response Melee: nothing happens to this material, but Penetrates is on")},
		{TEXT("a Shatter row that breaks supports"), [](USpallMaterial& M) { M.Responses[int32(ESpallStimulus::Full)].Kind = ESpallResponseKind::Shatter; },
			TEXT("Response Full: Breaks supports works only on a Cut row")},
		{TEXT("a torn Rect"), [](USpallMaterial& M) { M.Responses[int32(ESpallStimulus::High)].Shape = ESpallCutterShape::Rect; M.Responses[int32(ESpallStimulus::High)].Jaggedness = 0.3f; },
			TEXT("Response High: Jaggedness tears only ellipses")},
		{TEXT("a torn Splinter"), [](USpallMaterial& M) { M.Responses[Low()].Shape = ESpallCutterShape::Splinter; M.Responses[Low()].Jaggedness = 0.2f; },
			TEXT("Response Low: Jaggedness tears only ellipses")},
		{TEXT("a torn plain cutter"), [Plain](USpallMaterial& M) { FSpallResponse& R = M.Responses[Low()]; R.Shape = ESpallCutterShape::Custom; R.Cutter = Plain; R.Jaggedness = 0.2f; },
			TEXT("is not jagged, so its hits ignore Jaggedness")},
		{TEXT("an explosion row cut as an ellipse"), [](USpallMaterial& M) { M.Responses[int32(ESpallStimulus::ExplosionSmall)].Shape = ESpallCutterShape::Ellipse; },
			TEXT("Response ExplosionSmall: a blast always cuts a round hole")},
		{TEXT("PenetrationKeep 0 with penetrating rows"), [](USpallMaterial& M) { M.PenetrationKeep = 0.f; },
			TEXT("PenetrationKeep is 0, so wallbangs stop here, but these responses let holes go on to the next layer: Low, Medium, High, Full, Melee, ExplosionSmall, ExplosionLarge, HardBreach.")},
		{TEXT("a 3 mm simplify tolerance against a 1 cm hole"), [](USpallMaterial& M) { M.SimplifyToleranceMm = 3.f; },
			TEXT("is a quarter or more of the smallest hole's radius")},
		{TEXT("edge pieces scaled from 0"), [Cube](USpallMaterial& M) { M.EdgeMesh = Cube; M.EdgeScaleRange = FVector2D(0.0, 1.0); },
			TEXT("reaches 0 or below")},
	};
	for (const FCase& C : Cases)
	{
		USpallMaterial* M = Drywall();
		C.Plant(*M);
		const TArray<FText> W = M->Warnings();
		TestTrue(*FString::Printf(TEXT("%s: one warning, \"%s\" (%s)"), C.Name, C.Want, *Joined(W)), W.Num() == 1 && W[0].ToString().Contains(C.Want));
		TestEqual(*FString::Printf(TEXT("%s: and no problem (%s)"), C.Name, *Joined(M->Problems())), M->Problems().Num(), 0);
#if WITH_EDITOR
		FDataValidationContext Context;
		const EDataValidationResult Result = M->IsDataValid(Context);
		TestTrue(*FString::Printf(TEXT("%s: a warning in validation, the asset still valid"), C.Name), Result != EDataValidationResult::Invalid && Context.GetNumWarnings() == 1);
#endif
	}
	// The boundaries: 2 mm against a 1 cm hole is under a quarter; a scale range above 0, or one with no edge mesh, is fine.
	USpallMaterial* Fine = Drywall();
	Fine->SimplifyToleranceMm = 2.f;
	Fine->EdgeScaleRange = FVector2D(0.0, 1.0);
	TestEqual(*FString::Printf(TEXT("2 mm, and a 0 scale with no edge mesh: no warnings (%s)"), *Joined(Fine->Warnings())), Fine->Warnings().Num(), 0);
	// A jagged cutter takes the row's tearing: nothing to warn about.
	USpallMaterial* Torn = Drywall();
	Torn->Responses[Low()].Shape = ESpallCutterShape::Custom;
	Torn->Responses[Low()].Cutter = Cutter(TriPoints, true);
	Torn->Responses[Low()].Jaggedness = 0.2f;
	TestEqual(*FString::Printf(TEXT("a torn jagged cutter: no warnings (%s)"), *Joined(Torn->Warnings())), Torn->Warnings().Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallMaterialShippedClean, "Spall.Material.ShippedMaterialsAreClean", Flags)
bool FSpallMaterialShippedClean::RunTest(const FString&)
{
	// The library the factories copy from (SpallAuthoring's templates): no problems and no warnings.
	for (const TCHAR* Name : {TEXT("Drywall"), TEXT("Plank"), TEXT("Plywood"), TEXT("Glass"), TEXT("Metal")})
	{
		const FString Path = FString::Printf(TEXT("/Spall/Materials/PM_Spall_%s.PM_Spall_%s"), Name, Name);
		const USpallMaterial* M = LoadObject<USpallMaterial>(nullptr, *Path);
		if (!TestNotNull(*FString::Printf(TEXT("PM_Spall_%s"), Name), M)) { continue; }
		TestEqual(*FString::Printf(TEXT("PM_Spall_%s: no problems (%s)"), Name, *Joined(M->Problems())), M->Problems().Num(), 0);
		TestEqual(*FString::Printf(TEXT("PM_Spall_%s: no warnings (%s)"), Name, *Joined(M->Warnings())), M->Warnings().Num(), 0);
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Preset validation (tasks/optimization_plan.md B7): what makes a layer stack unusable, what is likely a mistake, and the
// shipped presets clean.
// ---------------------------------------------------------------------------------------------------------------------

namespace SpallPanelTest
{
	/** A transient copy of the shipped stud wall (drywall, studs, drywall, every look set): clean. */
	USpallPanelPreset* ShippedStudWallCopy()
	{
		const USpallPanelPreset* Shipped = LoadObject<USpallPanelPreset>(nullptr, TEXT("/Spall/Presets/DA_Spall_StudWall.DA_Spall_StudWall"));
		return Shipped ? DuplicateObject<USpallPanelPreset>(Shipped, GetTransientPackage()) : nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPresetPlantedErrors, "Spall.Preset.ValidationFindsPlantedErrors", Flags)
bool FSpallPresetPlantedErrors::RunTest(const FString&)
{
	USpallPanelPreset* Clean = ShippedStudWallCopy();
	if (!TestNotNull(TEXT("the shipped stud wall"), Clean)) { return false; }
	TestEqual(*FString::Printf(TEXT("its copy: no problems (%s)"), *Joined(Clean->Problems())), Clean->Problems().Num(), 0);
	TestEqual(*FString::Printf(TEXT("... and no warnings (%s)"), *Joined(Clean->Warnings())), Clean->Warnings().Num(), 0);

	// Each fault on its own copy: exactly that one problem.
	struct FCase { const TCHAR* Name; TFunction<void(USpallPanelPreset&)> Plant; const TCHAR* Want; };
	const FCase Cases[] = {
		{TEXT("a sheet without a Spall material"), [](USpallPanelPreset& P) { P.Layers[0].Material = nullptr; }, TEXT("Layer 0 (sheet) has no Spall material")},
		{TEXT("a support without a Spall material"), [](USpallPanelPreset& P) { P.Layers[1].Material = nullptr; }, TEXT("Layer 1 (support) has no Spall material")},
		{TEXT("a 0.05 cm sheet"), [](USpallPanelPreset& P) { P.Layers[2].ThicknessCm = 0.05f; }, TEXT("cm thick; at least 0.1 cm")},
		{TEXT("a sheet without a render material"), [](USpallPanelPreset& P) { P.Layers[2].RenderMaterial = nullptr; }, TEXT("Layer 2 (sheet) has no render material")},
		{TEXT("studs with neither a mesh nor a render material"), [](USpallPanelPreset& P) { P.Layers[1].RenderMaterial = nullptr; P.Layers[1].MemberMesh = nullptr; }, TEXT("neither a member mesh nor a render material")},
		{TEXT("studs 0.5 cm apart"), [](USpallPanelPreset& P) { P.Layers[1].Layout.SpacingCm = 0.5f; }, TEXT("cm apart; at least 1 cm")},
		{TEXT("studs 0.2 cm wide"), [](USpallPanelPreset& P) { P.Layers[1].Layout.WidthCm = 0.2f; }, TEXT("cm wide; at least 0.5 cm")},
		{TEXT("studs as wide as their spacing"), [](USpallPanelPreset& P) { P.Layers[1].Layout.WidthCm = P.Layers[1].Layout.SpacingCm; }, TEXT("touch or overlap")},
		{TEXT("two support layers"), [](USpallPanelPreset& P) { const FSpallLayerDef Second = P.Layers[1]; P.Layers.Add(Second); }, TEXT("Layers 1, 3 are all support layers")},
	};
	for (const FCase& C : Cases)
	{
		USpallPanelPreset* P = ShippedStudWallCopy();
		C.Plant(*P);
		const TArray<FText> Found = P->Problems();
		TestTrue(*FString::Printf(TEXT("%s: one problem, \"%s\" (%s)"), C.Name, C.Want, *Joined(Found)), Found.Num() == 1 && Found[0].ToString().Contains(C.Want));
#if WITH_EDITOR
		FDataValidationContext Context;
		TestEqual(*FString::Printf(TEXT("%s: the asset is invalid"), C.Name), int32(P->IsDataValid(Context)), int32(EDataValidationResult::Invalid));
#endif
	}
	// Studs with a member mesh need no render material.
	USpallPanelPreset* Meshed = ShippedStudWallCopy();
	Meshed->Layers[1].RenderMaterial = nullptr;
	Meshed->Layers[1].MemberMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	TestEqual(*FString::Printf(TEXT("studs with a mesh and no render material: fine (%s)"), *Joined(Meshed->Problems())), Meshed->Problems().Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPresetWarnings, "Spall.Preset.WarningsFindLikelyMistakes", Flags)
bool FSpallPresetWarnings::RunTest(const FString&)
{
	// No sheet: an empty preset (what "Empty" in the create menu makes) stays valid, with a warning.
	USpallPanelPreset* Empty = NewObject<USpallPanelPreset>(GetTransientPackage(), NAME_None, RF_Transient);
	TestTrue(*FString::Printf(TEXT("empty: one warning, nothing to cut (%s)"), *Joined(Empty->Warnings())), Empty->Warnings().Num() == 1 && Empty->Warnings()[0].ToString().Contains(TEXT("nothing to cut")));
	TestEqual(TEXT("empty: no problems"), Empty->Problems().Num(), 0);
#if WITH_EDITOR
	FDataValidationContext EmptyContext;
	TestTrue(TEXT("empty: valid, one validation warning"), Empty->IsDataValid(EmptyContext) != EDataValidationResult::Invalid && EmptyContext.GetNumWarnings() == 1);
#endif
	USpallPanelPreset* StudsOnly = ShippedStudWallCopy();
	StudsOnly->Layers = {StudsOnly->Layers[1]};
	TestTrue(*FString::Printf(TEXT("studs alone: nothing to cut (%s)"), *Joined(StudsOnly->Warnings())), StudsOnly->Warnings().Num() == 1 && StudsOnly->Warnings()[0].ToString().Contains(TEXT("nothing to cut")));

	// A render material whose physical material is not the layer's.
	USpallPanelPreset* Mismatched = ShippedStudWallCopy();
	UMaterial* Look = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	Look->PhysMaterial = Drywall();  // some other Spall material
	Mismatched->Layers[0].RenderMaterial = Look;
	const TArray<FText> W = Mismatched->Warnings();
	TestTrue(*FString::Printf(TEXT("a look asking another material: one warning (%s)"), *Joined(W)), W.Num() == 1 && W[0].ToString().Contains(TEXT("Layer 0 (sheet): render material")) && W[0].ToString().Contains(TEXT("hits on it would ask the wrong material")));
	TestEqual(TEXT("... and no problem"), Mismatched->Problems().Num(), 0);

	// The 16-member limit, measured on a default 300 cm panel: 17 cm spacing asks for 17 members, 18 cm for 16.
	USpallPanelPreset* Dense = ShippedStudWallCopy();
	FSpallSupportLayoutDef& Lay = Dense->Layers[1].Layout;
	Lay.FirstCenterCm = 20.f;
	Lay.WidthCm = 4.f;
	Lay.SpacingCm = 17.f;
	TestEqual(TEXT("17 cm: 17 members on 300 cm"), Lay.MembersFor(300.f), 17);
	const TArray<FText> D = Dense->Warnings();
	TestTrue(*FString::Printf(TEXT("17 cm: one warning naming 17 and 294 cm (%s)"), *Joined(D)), D.Num() == 1 && D[0].ToString().Contains(TEXT("asks for 17 members")) && D[0].ToString().Contains(TEXT("wider than 294 cm")));
	Lay.SpacingCm = 18.f;
	TestEqual(TEXT("18 cm: 16 members on 300 cm"), Lay.MembersFor(300.f), 16);
	TestEqual(*FString::Printf(TEXT("18 cm: no warning (%s)"), *Joined(Dense->Warnings())), Dense->Warnings().Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPresetShippedClean, "Spall.Preset.ShippedPresetsAreClean", Flags)
bool FSpallPresetShippedClean::RunTest(const FString&)
{
	// Every preset under /Spall (the templates the create menu copies): no problems and no warnings.
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	TArray<FAssetData> Found;
	Registry.GetAssetsByPath(TEXT("/Spall"), Found, /*bRecursive*/ true);
	int32 Presets = 0;
	for (const FAssetData& Data : Found)
	{
		const USpallPanelPreset* P = Cast<USpallPanelPreset>(Data.GetAsset());
		if (!P) { continue; }
		++Presets;
		TestEqual(*FString::Printf(TEXT("%s: no problems (%s)"), *P->GetName(), *Joined(P->Problems())), P->Problems().Num(), 0);
		TestEqual(*FString::Printf(TEXT("%s: no warnings (%s)"), *P->GetName(), *Joined(P->Warnings())), P->Warnings().Num(), 0);
	}
	TestEqual(TEXT("the eight shipped presets"), Presets, 8);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallSurfaceGrid, "Spall.Surface.Grid", Flags)
bool FSpallSurfaceGrid::RunTest(const FString&)
{
	FCutRequest Q;
	Q.Shape = ECutterShape::Rect;
	Q.Size = 50;
	Q.Pattern = {10000, {0, 0}, 4, 8, true};
	auto Check = [&](int32 X, int32 Y, int32 X0, int32 Y0)
	{
		Q.Pos = {X, Y};
		const FPolygon P = MakeCutter(Q);
		const FRect B = Bounds(P.Outer);
		TestTrue(TEXT("aligned cell in panel space"), B.X0 == X0 && B.Y0 == Y0 && B.X1 == X0 + 2500 && B.Y1 == Y0 + 1250);
		TestEqual(TEXT("one complete cell"), Area(P), int64(2500 * 1250));
	};
	Check(100, 100, 0, 0);
	Check(100, 1300, -1250, 1250);
	Check(-100, -100, -1250, -1250);
	Check(2450, 1200, 0, 0); // merely touching a seam must not remove the next row or column
	Q.Pattern.Origin = {111, -123};
	Check(300, -20, 111, -123);
	Q.Pattern = {10000, {0, 0}, 4, 8, true};
	Q.Pos = {2500, 1250};
	const FPolygon Three = MakeCutter(Q);
	TestEqual(TEXT("two cells below and one above the staggered joint"), Area(Three), int64(3 * 2500 * 1250));
	Q.Pattern = {10000, {0, 0}, 3, 5, false};
	Q.Pos = {1000050, 100};
	TestEqual(TEXT("no drift after 100 repeats"), Bounds(MakeCutter(Q).Outer).X0, 1000000);
	Q.Pattern.Repeat = 0;
	TestEqual(TEXT("disabled uses original outline"), Area(MakeCutter(Q)), int64(10000));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallSurfaceLayers, "Spall.Surface.PatternLayers", Flags)
bool FSpallSurfaceLayers::RunTest(const FString&)
{
	FTestWorld W;
	USpallMaterial* M = Drywall();
	M->bCutAlongPattern = true;
	M->PatternCells = FIntPoint(4, 7);
	TestFalse(TEXT("stagger needs even rows"), M->Problems().IsEmpty());
	M->PatternCells.Y = 8;
	M->UVScaleCm = 100.f;
	M->PatternOffsetUV = FVector2D(0.1, 0.1);
	FSpallResponse R;
	R.MinSizeCm = R.MaxSizeCm = 1.f;
	R.Jaggedness = 0.f;
	R.MergeRadiusCm = 50.f;
	M->SetAll(R);
	USpallPanelPreset* P = OneSheet(M);
	P->Layers.Add(Sheet(Drywall(), 1.f));
	ASpallPanel* A = Spawn(W, P);
	ASpallPanel* B = Spawn(W, P, true);
	FSpallEvent E = Point(A, 244, 194, ESpallStimulus::Medium);
	for (ASpallPanel* Panel : {A, B})
	{
		Panel->ApplyConfirmed(E);
		Panel->WaitForWork();
		const auto& Front = Panel->GetSheetState(0);
		TestEqual(TEXT("pattern affects the first sheet"), Area(Panel->GetSheetPristine(0)) - Area(Front), int64(2500 * 1250));
		TestFalse(TEXT("UV offset places the right edge at 135 cm"), Contains(Front, {13400, 10000}));
		TestTrue(TEXT("next cell remains"), Contains(Front, {13600, 10000}));
		TestTrue(TEXT("second layer keeps its own response"), Contains(Panel->GetSheetState(1), {13400, 10000}));
		E.Type = ESpallEventType::Radial;
		E.Size = 1;
		E.Pos = FIntPoint(344, 194);
		Panel->ApplyConfirmed(E);
		Panel->WaitForWork();
		TestEqual(TEXT("a radial cut leaves the intermediate brick intact"), Area(Panel->GetSheetPristine(0)) - Area(Panel->GetSheetState(0)), int64(2 * 2500 * 1250));
		E = Point(A, 244, 194, ESpallStimulus::Medium);
	}
	TestEqual(TEXT("worker and serial hashes match"), A->GetConfirmedHash(), B->GetConfirmedHash());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallSurfaceDecor, "Spall.Surface.Decoration", Flags)
bool FSpallSurfaceDecor::RunTest(const FString&)
{
	FTestWorld W;
	USpallMaterial* M = Drywall();
	M->bCutAlongPattern = true;
	M->PatternCells = FIntPoint(4, 4);
	M->bStaggerRows = false;
	M->UVScaleCm = 100.f;
	ASpallPanel* A = Spawn(W, OneSheet(M), true);
	A->bDrawUntouchedAsBoxes = true;
	FSpallDecoration& Sign = A->Decorations.AddDefaulted_GetRef();
	Sign.Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	if (!TestNotNull(TEXT("plane"), Sign.Mesh.Get())) { return false; }
	Sign.LocalTransform = FTransform(FRotator(0, 0, 90), FVector(150, 1, 150));
	A->Rebuild();
	auto SignArea = [&]()
	{
		double Sum = 0;
		if (UDynamicMeshComponent* D = A->GetDecorationComponent(0))
		{
			D->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& Mesh)
			{
				for (int32 Id : Mesh.TriangleIndicesItr())
				{
					FVector3d X, Y, Z;
					Mesh.GetTriVertices(Id, X, Y, Z);
					Sum += ((Y-X) ^ (Z-X)).Length() * 0.5;
				}
			});
		}
		return Sum;
	};
	if (!TestNotNull(TEXT("sign attached"), A->GetDecorationComponent(0))) { return false; }
	TestFalse(TEXT("cosmetic geometry does not block"), A->GetDecorationComponent(0)->IsCollisionEnabled());
	TestEqual(TEXT("whole mesh"), SignArea(), 10000.0, 0.01);
	const FSpallEvent E = Point(A, 275, 275, ESpallStimulus::Medium);
	const uint64 PristineHash = A->GetConfirmedHash();
	A->ApplyPredicted(E, 42);
	A->WaitForWork();
	TestEqual(TEXT("predicted hole clips the sign"), SignArea(), 9375.0, 0.01);
	TestEqual(TEXT("decoration never changes confirmed state"), A->GetConfirmedHash(), PristineHash);
	A->RejectPredicted(42);
	A->WaitForWork();
	TestEqual(TEXT("rollback restores sign"), SignArea(), 10000.0, 0.01);
	A->ApplyConfirmed(E);
	A->WaitForWork();
	A->RefreshDecorations();
	TestEqual(TEXT("refresh preserves damage"), SignArea(), 9375.0, 0.01);
	A->SetConfirmedState({FLayerState{}}, TBitArray<>());
	A->WaitForWork();
	TestEqual(TEXT("no sheet leaves no floating geometry"), SignArea(), 0.0, 0.01);
	A->OpeningsCm.Add(FBox2D(FVector2D(130, 130), FVector2D(170, 170)));
	A->Rebuild();
	TestEqual(TEXT("authored opening clips the sign"), SignArea(), 8400.0, 0.01);
	A->Decorations.Reset();
	A->RefreshDecorations();
	TestNull(TEXT("removing a decoration retires its component"), A->GetDecorationComponent(0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallSurfaceAttributes, "Spall.Surface.DecorationAttributes", Flags)
bool FSpallSurfaceAttributes::RunTest(const FString&)
{
	FSpallDecorationSource D;
	D.Window = {-1, -1, 10001, 10001};
	for (const FVector& P : {FVector(0, 3, 0), FVector(100, 3, 0), FVector(0, 3, 100), FVector(0, 7, 0)})
	{
		auto& V = D.Vertices.AddDefaulted_GetRef();
		V.P = P;
		V.Normal = FVector3f(0, 1, 0);
		V.Tangent = FVector3f(1, 0, 0);
		V.Bitangent = FVector3f(0, 0, -1);
		V.UV = FVector2f(float(P.X / 100), float(P.Z / 100));
		V.Color = FVector4f(V.UV.X, V.UV.Y, 0, 1);
	}
	D.Triangles.Add({0, 1, 2, 2});
	D.Triangles.Add({0, 1, 3, 3}); // a vertical side projects to a line
	auto Mesh = D.Clip(Pristine(RectRing({2500, 0, 10000, 10000})));
	const auto* Attributes = Mesh.Attributes();
	double Side = 0, Face = 0;
	for (const int32 Id : Mesh.TriangleIndicesItr())
	{
		const auto Verts = Mesh.GetTriangle(Id);
		const auto UVs = Attributes->PrimaryUV()->GetTriangle(Id);
		const auto Colors = Attributes->PrimaryColors()->GetTriangle(Id);
		const int32 Slot = Attributes->GetMaterialID()->GetValue(Id);
		TestTrue(TEXT("material ID survives clipping"), Slot == 2 || Slot == 3);
		for (int32 i = 0; i < 3; ++i)
		{
			const FVector P = Mesh.GetVertex(Verts[i]);
			const FVector2f UV = Attributes->PrimaryUV()->GetElement(UVs[i]);
			const FVector4f Color = Attributes->PrimaryColors()->GetElement(Colors[i]);
			TestTrue(TEXT("no vertices beyond the wall"), P.X >= 25 - 1.e-6);
			TestTrue(TEXT("UV0 is affine across the new edge"), FMath::Abs(UV.X - P.X / 100) < 1.e-5 && FMath::Abs(UV.Y - P.Z / 100) < 1.e-5);
			TestTrue(TEXT("colors interpolate with UV0"), FMath::Abs(Color.X - UV.X) < 1.e-5 && FMath::Abs(Color.Y - UV.Y) < 1.e-5);
		}
		FVector3d A, B, C;
		Mesh.GetTriVertices(Id, A, B, C);
		(Slot == 2 ? Face : Side) += ((B-A) ^ (C-A)).Length() * 0.5;
	}
	TestEqual(TEXT("triangle area after clipping"), Face, 2812.5, 0.001);
	TestEqual(TEXT("side area after clipping"), Side, 112.5, 0.001);
	return true;
}

} // namespace SpallTests::Panel

#endif
