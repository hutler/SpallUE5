// Spall.Debris.*: the debris and sound feedback (SPEC-spall-debris). The request builder and the sound choice are pure and
// pinned with exact values; one test reads a burst's particles back (SpallCapture.DebrisParticlesTakeTheBurst, GPU
// only). B9's Spall.Sound.* pin which sound plays and how it is heard; SpallSound.AttenuationReachesTheSound plays one
// (an audio device: test.ps1 -Sound).

#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "NiagaraComponent.h"
#include "NiagaraDataSet.h"
#include "NiagaraDataSetAccessor.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraSystemInstanceController.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "Components/AudioComponent.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundConcurrency.h"
#include "Sound/SoundWave.h"
#include "SpallStimuli.h"
#include "SpallDebris.h"
#include "SpallMaterial.h"
#include "SpallPanel.h"
#include "SpallPanelPreset.h"
#include "SpallSettings.h"
#include "SpallSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace SpallTests::Debris
{
namespace SpallDebrisTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	struct FTestWorld
	{
		UWorld* World = nullptr;
		FTestWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Game, false, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("SpallDebrisWorld")));
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
		}
		~FTestWorld()
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}
		USpallDebrisSubsystem* Debris() const { return World->GetSubsystem<USpallDebrisSubsystem>(); }
	};

	USoundWave* Sound(const TCHAR* Name)
	{
		return NewObject<USoundWave>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), USoundWave::StaticClass(), Name), RF_Transient);
	}

	USpallMaterial* Material(ESpallResponseKind Kind = ESpallResponseKind::Cut)
	{
		USpallMaterial* M = NewObject<USpallMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
		if (Kind != ESpallResponseKind::Cut)
		{
			FSpallResponse R;
			R.Kind = Kind;
			R.bPenetrates = Kind != ESpallResponseKind::None;
			M->SetAll(R);
		}
		return M;
	}

	USpallPanelPreset* Preset(TArray<USpallMaterial*> Sheets)
	{
		USpallPanelPreset* P = NewObject<USpallPanelPreset>(GetTransientPackage(), NAME_None, RF_Transient);
		for (USpallMaterial* M : Sheets)
		{
			FSpallLayerDef L;
			L.Material = M;
			L.ThicknessCm = 1.25f;
			P->Layers.Add(L);
		}
		return P;
	}

	ASpallPanel* Spawn(FTestWorld& W, USpallPanelPreset* P, const FTransform& At = FTransform::Identity)
	{
		ASpallPanel* Panel = W.World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), At);
		Panel->Preset = P;
		Panel->bAsyncWork = false;
		Panel->bAsyncCollision = false;
		Panel->FinishSpawning(At);
		return Panel;
	}

	FSpallChange CutChange(uint8 EventFlags = 0, ESpallEventType Type = ESpallEventType::Point)
	{
		FSpallChange C;
		C.bChanged = true;
		C.Event.Flags = EventFlags;
		C.Event.Type = Type;
		return C;
	}

	FSpallPiece Piece(float AreaCm2, bool bDropped = false, const FVector& Centre = FVector(150, 0, 150))
	{
		FSpallPiece P;
		P.LayerIndex = 0;
		P.AreaCm2 = AreaCm2;
		P.Centre = Centre;
		P.bDropped = bDropped;
		return P;
	}

	/** A piece as a panel publishes it: its polygon in panel space and its centre on its layer in the world. */
	FSpallPiece ShapedPiece(const ASpallPanel& Panel, const Spall::Geo::FPolygon& Shape, double LayerDepthCm = 0.0)
	{
		FSpallPiece P;
		P.LayerIndex = 0;
		P.AreaCm2 = float(double(Spall::Geo::Area(Shape)) / 1e4);
		P.Shape = Shape;
		FVector2D Sum = FVector2D::ZeroVector;
		for (const Spall::Geo::FPoint& Pt : Shape.Outer.Pts) { Sum += FVector2D(Pt.X, Pt.Y); }
		const FVector2D C = Sum / double(Shape.Outer.Pts.Num()) / 100.0;
		P.Centre = Panel.GetActorTransform().TransformPosition(FVector(C.X, -LayerDepthCm, C.Y));
		return P;
	}

	Spall::Geo::FRing Ring(std::initializer_list<Spall::Geo::FPoint> Pts) { Spall::Geo::FRing R; R.Pts = Pts; return R; }
}

using namespace SpallDebrisTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallDebrisCountFollowsAreaAndCap, "Spall.Debris.CountFollowsAreaAndCap", Flags)
bool FSpallDebrisCountFollowsAreaAndCap::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, Preset({Material()}));  // 40 chunks a square metre by default
	const USpallSettings& S = *GetDefault<USpallSettings>();
	const FSpallChange C = CutChange();
	TestEqual(TEXT("0.5 m2 -> 20 chunks"), USpallDebrisSubsystem::BuildRequest(*Panel, C, Piece(5000.f), S).ChunkCount, 20);
	TestEqual(TEXT("3 m2 -> the 64 cap"), USpallDebrisSubsystem::BuildRequest(*Panel, C, Piece(30000.f), S).ChunkCount, 64);
	const FSpallDebrisRequest Tiny = USpallDebrisSubsystem::BuildRequest(*Panel, C, Piece(10.f), S);
	TestEqual(TEXT("10 cm2 -> dust only"), Tiny.ChunkCount, 0);
	TestEqual(TEXT("... its dust radius sqrt(10 / pi)"), Tiny.DustRadius, FMath::Sqrt(10.f / UE_PI), 0.01f);
	TestEqual(TEXT("... and 2 puffs"), Tiny.DustCount, 2);
	TestEqual(TEXT("1 m2 of dust is capped at 16 puffs"), USpallDebrisSubsystem::BuildRequest(*Panel, C, Piece(10000.f), S).DustCount, 16);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallDebrisDirectionAndSpeedByKind, "Spall.Debris.DirectionAndSpeedByKind", Flags)
bool FSpallDebrisDirectionAndSpeedByKind::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, Preset({Material()}), FTransform(FRotator(0, 40, 0), FVector(100, 200, 0)));
	const USpallSettings& S = *GetDefault<USpallSettings>();
	const FVector N = Panel->PanelNormal();
	const FSpallDebrisRequest Front = USpallDebrisSubsystem::BuildRequest(*Panel, CutChange(0), Piece(50.f), S);
	TestTrue(TEXT("a front hit throws chunks through the panel (-normal)"), Front.Direction.Equals(-N, 1e-6));
	TestEqual(TEXT("... at the set speed"), Front.Speed, S.ChunkSpeedCmPerSec);
	const FSpallDebrisRequest Back = USpallDebrisSubsystem::BuildRequest(*Panel, CutChange(1), Piece(50.f), S);
	TestTrue(TEXT("a hit from behind throws them out of the front (+normal)"), Back.Direction.Equals(N, 1e-6));
	const FSpallDebrisRequest Dropped = USpallDebrisSubsystem::BuildRequest(*Panel, CutChange(0), Piece(5000.f, true), S);
	TestTrue(TEXT("a piece that fell out falls apart downwards"), Dropped.Direction.Equals(FVector(0, 0, -1), 1e-6));
	TestEqual(TEXT("... slowly"), Dropped.Speed, 50.f);
	const FSpallDebrisRequest Blast = USpallDebrisSubsystem::BuildRequest(*Panel, CutChange(0, ESpallEventType::Radial), Piece(400.f), S);
	TestTrue(TEXT("a blast in front throws chunks through"), Blast.Direction.Equals(-N, 1e-6));
	TestEqual(TEXT("... faster (1.8x)"), Blast.Speed, S.ChunkSpeedCmPerSec * 1.8f, 1e-3f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallDebrisPositionsInsideTheOutline, "Spall.Debris.PositionsLieInsideTheOutline", Flags)
bool FSpallDebrisPositionsInsideTheOutline::RunTest(const FString&)
{
	// B8 (T22's open test): an L-shaped piece with a square hole, on a turned and moved panel, behind its front face.
	// Every chunk starts inside the L and outside the hole, half a centimetre off the face that was hit.
	FTestWorld W;
	USpallMaterial* M = Material();
	M->ChunksPerSquareMetre = 300.f;  // 0.19 m2 -> 57 chunks
	ASpallPanel* Panel = Spawn(W, Preset({M}), FTransform(FRotator(0, 30, 0), FVector(-50, 80, 10)));
	Spall::Geo::FPolygon L;
	L.Outer = Ring({{0, 0}, {6000, 0}, {6000, 2000}, {2000, 2000}, {2000, 6000}, {0, 6000}});
	L.Holes.Add(Ring({{500, 500}, {500, 1500}, {1500, 1500}, {1500, 500}}));
	const FSpallPiece P = ShapedPiece(*Panel, L, 1.25);
	const USpallSettings& S = *GetDefault<USpallSettings>();
	const FTransform& T = Panel->GetActorTransform();
	const FVector N = Panel->PanelNormal();
	for (const uint8 EventFlags : {uint8(0), uint8(1)})
	{
		const TCHAR* Side = EventFlags ? TEXT("from behind") : TEXT("from the front");
		const FSpallDebrisRequest R = USpallDebrisSubsystem::BuildRequest(*Panel, CutChange(EventFlags), P, S);
		TestEqual(*FString::Printf(TEXT("%s: 57 chunks, one position each"), Side), R.Positions.Num(), 57);
		TestEqual(*FString::Printf(TEXT("%s: as many as ChunkCount"), Side), R.Positions.Num(), R.ChunkCount);
		int32 Outside = 0, InHole = 0, OffFace = 0;
		const double Want = EventFlags ? -0.5 : 0.5;
		for (const FVector& Pos : R.Positions)
		{
			const FVector Local = T.InverseTransformPosition(Pos - N * Want);
			const Spall::Geo::FPoint U{Spall::Geo::FCoord(FMath::RoundToInt(Local.X * 100.0)), Spall::Geo::FCoord(FMath::RoundToInt(Local.Z * 100.0))};
			// Inside the L, grown by 1 mm: test the point and its four neighbours 10 units away.
			bool bIn = false;
			for (const Spall::Geo::FPoint D : {Spall::Geo::FPoint{0, 0}, Spall::Geo::FPoint{10, 0}, Spall::Geo::FPoint{-10, 0}, Spall::Geo::FPoint{0, 10}, Spall::Geo::FPoint{0, -10}})
			{
				Spall::Geo::FPolygon Outer;
				Outer.Outer = L.Outer;
				bIn |= Spall::Geo::Contains(Outer, Spall::Geo::FPoint{U.X + D.X, U.Y + D.Y});
			}
			Outside += bIn ? 0 : 1;
			InHole += (U.X > 510 && U.X < 1490 && U.Y > 510 && U.Y < 1490) ? 1 : 0;
			OffFace += FMath::Abs(Local.Y + 1.25) < 1e-3 ? 0 : 1;
		}
		TestEqual(*FString::Printf(TEXT("%s: every chunk inside the L"), Side), Outside, 0);
		TestEqual(*FString::Printf(TEXT("%s: none in the hole"), Side), InHole, 0);
		TestEqual(*FString::Printf(TEXT("%s: every chunk half a centimetre off the face that was hit"), Side), OffFace, 0);
	}
	const FSpallDebrisRequest A = USpallDebrisSubsystem::BuildRequest(*Panel, CutChange(0), P, S);
	TestTrue(TEXT("the same piece and event: the same positions"), A.Positions == USpallDebrisSubsystem::BuildRequest(*Panel, CutChange(0), P, S).Positions);
	FSpallChange Other = CutChange(0);
	Other.Event.Pos = FIntPoint(11, 7);  // another seed
	TestFalse(TEXT("another event: other positions"), A.Positions == USpallDebrisSubsystem::BuildRequest(*Panel, Other, P, S).Positions);
	TestTrue(TEXT("the burst turns with the panel"), A.Orientation.Equals(Panel->GetActorQuat(), 1e-6));
	TestTrue(TEXT("the dust starts half a centimetre off the face that was hit"), A.Centre.Equals(P.Centre + N * 0.5, 1e-6));
	TestEqual(TEXT("its colour is the material's"), A.ChunkColor, M->DebrisColor);
	TestEqual(TEXT("chunks of a 44 cm piece hit the 6 cm cap (before the effect varies them)"), A.ChunkScale, 0.06f, 1e-6f);
	// A piece without a shape (a test's or a caller's) still gets one position per chunk: its centre.
	const FSpallDebrisRequest Bare = USpallDebrisSubsystem::BuildRequest(*Panel, CutChange(0), Piece(5000.f), S);
	TestTrue(TEXT("no shape: every chunk at the centre"), Bare.Positions.Num() == Bare.ChunkCount && !Bare.Positions.ContainsByPredicate([&Bare](const FVector& V) { return !V.Equals(Bare.Centre); }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallDebrisMeshIndicesRoundRobin, "Spall.Debris.MeshIndicesRoundRobin", Flags)
bool FSpallDebrisMeshIndicesRoundRobin::RunTest(const FString&)
{
	// B8 (T22's open test): a material's chunk meshes are used in turn; none means the engine cube for all; past four,
	// the first four. A material's own debris system rides along.
	FTestWorld W;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UStaticMesh* Cone = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone.Cone"));
	USpallMaterial* M = Material();
	M->ChunksPerSquareMetre = 100.f;  // 0.07 m2 -> 7 chunks
	M->ChunkMeshes = {Cube, Sphere, Cone};
	ASpallPanel* Panel = Spawn(W, Preset({M}));
	const USpallSettings& S = *GetDefault<USpallSettings>();
	FSpallDebrisRequest R = USpallDebrisSubsystem::BuildRequest(*Panel, CutChange(), Piece(700.f), S);
	TestTrue(TEXT("three meshes, seven chunks: 0 1 2 0 1 2 0"), R.MeshIndices == TArray<int32>({0, 1, 2, 0, 1, 2, 0}));
	TestTrue(TEXT("... and the material's three meshes"), R.Meshes.Num() == 3 && R.Meshes[0] == Cube && R.Meshes[1] == Sphere && R.Meshes[2] == Cone);
	TestNull(TEXT("no system of its own"), R.System.Get());
	M->ChunkMeshes.Reset();
	R = USpallDebrisSubsystem::BuildRequest(*Panel, CutChange(), Piece(700.f), S);
	TestTrue(TEXT("no meshes: every chunk index 0 (the engine cube), no meshes sent"), R.MeshIndices == TArray<int32>({0, 0, 0, 0, 0, 0, 0}) && R.Meshes.Num() == 0);
	M->ChunkMeshes = {Cube, Sphere, Cone, Cube, Sphere, Cone};
	R = USpallDebrisSubsystem::BuildRequest(*Panel, CutChange(), Piece(700.f), S);
	TestTrue(TEXT("six meshes: the first four, 0 1 2 3 0 1 2"), R.Meshes.Num() == 4 && R.MeshIndices == TArray<int32>({0, 1, 2, 3, 0, 1, 2}));
	UNiagaraSystem* Own = NewObject<UNiagaraSystem>(GetTransientPackage(), NAME_None, RF_Transient);
	M->DebrisSystem = Own;
	TestTrue(TEXT("a material's own system rides along"), USpallDebrisSubsystem::BuildRequest(*Panel, CutChange(), Piece(700.f), S).System == Own);
	return true;
}

// Named SpallCapture.* so that test.ps1 -Render runs it: Niagara activates no component without a renderer (-nullrhi).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallDebrisParticlesTakeTheBurst, "SpallCapture.DebrisParticlesTakeTheBurst", Flags)
bool FSpallDebrisParticlesTakeTheBurst::RunTest(const FString&)
{
	// B8: the shipped effect puts chunk i where the request says and draws it with the mesh its index names. Read back from
	// the Chunks emitter's particles (CPU simulation) after the world's first frames; SpallCapture.DebrisPerMaterial
	// sees them drawn.
	if (!FApp::CanEverRender()) { AddError(TEXT("needs a renderer: run it with test.ps1 -Render")); return false; }
	FTestWorld W;
	USpallDebrisSubsystem* Debris = W.Debris();
	if (!TestNotNull(TEXT("the debris subsystem"), Debris)) { return false; }
	FSpallDebrisRequest R;
	R.Centre = FVector(100, 200, 50);
	R.Orientation = FQuat::Identity;
	R.ChunkCount = 6;
	for (int32 i = 0; i < R.ChunkCount; ++i)
	{
		R.Positions.Add(FVector(100 + 20 * i, 200, 50 + 10 * i));
		R.MeshIndices.Add((i * 3) % 4);  // 0 3 2 1 0 3: not the spawn order
	}
	for (const TCHAR* Path : {TEXT("/Engine/BasicShapes/Cube.Cube"), TEXT("/Engine/BasicShapes/Sphere.Sphere"), TEXT("/Engine/BasicShapes/Cone.Cone"), TEXT("/Engine/BasicShapes/Cylinder.Cylinder")})
	{
		R.Meshes.Add(LoadObject<UStaticMesh>(nullptr, Path));
	}
	R.Direction = FVector(0, 1, 0);
	R.Speed = 0.f;
	R.ChunkScale = 1.f;
	R.ChunkColor = FLinearColor::White;
	R.DustCount = 0;
	Debris->Spawn(R);
	UNiagaraComponent* C = nullptr;
	for (TObjectIterator<UNiagaraComponent> It; It; ++It) { if (It->GetWorld() == W.World && It->IsActive()) { C = *It; } }
	if (!TestNotNull(TEXT("the burst's component"), C)) { return false; }
	for (int32 Frame = 0; Frame < 2; ++Frame) { W.World->Tick(LEVELTICK_All, 1.f / 60.f); }
	FNiagaraSystemInstanceControllerPtr Controller = C->GetSystemInstanceController();
	FNiagaraSystemInstance* Instance = Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr;
	if (!TestNotNull(TEXT("the burst's system instance"), Instance)) { return false; }
	Controller->WaitForConcurrentTickAndFinalize();
	const FNiagaraEmitterInstance* Chunks = nullptr;
	for (const FNiagaraEmitterInstanceRef& E : Instance->GetEmitters()) { if (E->GetEmitterHandle().GetName() == FName(TEXT("Chunks"))) { Chunks = &E.Get(); } }
	if (!TestNotNull(TEXT("the Chunks emitter"), Chunks)) { return false; }
	const FNiagaraDataSet& Data = Chunks->GetParticleData();
	const int32 Num = Data.GetCurrentData() ? int32(Data.GetCurrentData()->GetNumInstances()) : 0;
	TestEqual(TEXT("one particle per chunk"), Num, R.ChunkCount);
	const auto Position = FNiagaraDataSetAccessor<FNiagaraPosition>::CreateReader(Data, TEXT("Position"));
	const auto MeshIndex = FNiagaraDataSetAccessor<int32>::CreateReader(Data, TEXT("MeshIndex"));
	const auto Scale = FNiagaraDataSetAccessor<FVector3f>::CreateReader(Data, TEXT("Scale"));
	if (!TestTrue(TEXT("the particles carry Position, MeshIndex and Scale"), Position.IsValid() && MeshIndex.IsValid() && Scale.IsValid())) { return false; }
	TArray<int32> Matched;
	for (int32 p = 0; p < Num; ++p)
	{
		const FVector At(Position.Get(p));
		int32 Best = INDEX_NONE;
		for (int32 i = 0; i < R.Positions.Num(); ++i) { if (Best == INDEX_NONE || FVector::Dist(At, R.Positions[i]) < FVector::Dist(At, R.Positions[Best])) { Best = i; } }
		// Two frames at speed 0: gravity moves a chunk well under a centimetre; the request's points are 22 cm apart.
		TestTrue(*FString::Printf(TEXT("particle %d at %s sits on request point %d (%.2f cm off)"), p, *At.ToString(), Best, FVector::Dist(At, R.Positions[Best])), FVector::Dist(At, R.Positions[Best]) < 1.0);
		TestEqual(*FString::Printf(TEXT("particle %d draws request point %d's mesh"), p, Best), MeshIndex.Get(p), R.MeshIndices[Best]);
		// Full size from the first frame: ChunkScale x 0.5-1.5 (the size curve holds 1 until 80% of the life; until B8 it
		// grew from 0, so a fresh chunk was invisible for half a second).
		const FVector3f Size = Scale.Get(p);
		TestTrue(*FString::Printf(TEXT("particle %d is full size at once (scale %s, ChunkScale %.2f)"), p, *Size.ToString(), R.ChunkScale),
			Size.X >= 0.5f * R.ChunkScale - 0.01f && Size.X <= 1.5f * R.ChunkScale + 0.01f && FMath::IsNearlyEqual(Size.X, Size.Y) && FMath::IsNearlyEqual(Size.X, Size.Z));
		Matched.Add(Best);
	}
	Matched.Sort();
	TestTrue(TEXT("every request point has its own particle"), Matched == TArray<int32>({0, 1, 2, 3, 4, 5}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallDebrisPredictedEchoOnce, "Spall.Debris.PredictedEchoSpawnsOnce", Flags)
bool FSpallDebrisPredictedEchoOnce::RunTest(const FString&)
{
	// B8 (T22's open test): the shooter sees one burst for a predicted hit: its confirmation is not applied again, so it
	// asks for no second burst; a confirmed event that was never predicted asks for its own.
	FTestWorld W;
	USpallDebrisSubsystem* Debris = W.Debris();
	if (!TestNotNull(TEXT("the debris subsystem"), Debris)) { return false; }
	Debris->bSpawnEffects = false;
	ASpallPanel* Panel = Spawn(W, Preset({Material()}));
	FSpallEvent E;
	E.PanelId = Panel->PanelId;
	E.Type = ESpallEventType::Point;
	E.Stimulus = ESpallStimulus::Full;
	E.Pos = FIntPoint(300, 300);
	E.Size = 255;
	Panel->ApplyPredicted(E, 7);
	Panel->WaitForWork();
	const int32 AfterPredicted = Debris->NumBurstsRequested;
	TestTrue(*FString::Printf(TEXT("the prediction asks for bursts (%d)"), AfterPredicted), AfterPredicted > 0);
	Panel->ConfirmPredicted(7);
	Panel->WaitForWork();
	TestEqual(TEXT("its confirmation asks for none more"), Debris->NumBurstsRequested, AfterPredicted);
	FSpallEvent Other = E;
	Other.Pos = FIntPoint(100, 100);
	Panel->ApplyConfirmed(Other);
	Panel->WaitForWork();
	TestTrue(TEXT("a confirmed event never predicted here asks for its own"), Debris->NumBurstsRequested > AfterPredicted);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallDebrisContract, "Spall.Debris.ContractFindsWhatASystemLacks", Flags)
bool FSpallDebrisContract::RunTest(const FString&)
{
	// A system with none of the user parameters: every one of the 14 named (a material's own system is checked this way).
	UNiagaraSystem* Empty = NewObject<UNiagaraSystem>(GetTransientPackage(), NAME_None, RF_Transient);
	const TArray<FString> Missing = USpallDebrisSubsystem::ContractProblems(*Empty);
	TestEqual(TEXT("14 missing"), Missing.Num(), 14);
	TestTrue(TEXT("among them the positions array"), Missing.ContainsByPredicate([](const FString& S) { return S.Contains(TEXT("ChunkPositions")); }));
	TestTrue(TEXT("and the fourth mesh"), Missing.ContainsByPredicate([](const FString& S) { return S.Contains(TEXT("ChunkMesh3")); }));
	// The material reports it, and its own chunk mesh limits.
	USpallMaterial* M = Material();
	M->DebrisSystem = Empty;
	TestTrue(TEXT("a material with that system: an error naming the debris system"), M->Problems().ContainsByPredicate([](const FText& T) { return T.ToString().StartsWith(TEXT("Debris system:")); }));
	M->DebrisSystem = nullptr;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	M->ChunkMeshes = {Cube, Cube, Cube, Cube, Cube};
	TestTrue(TEXT("five chunk meshes: an error"), M->Problems().Num() == 1 && M->Problems()[0].ToString().Contains(TEXT("at most 4")));
	M->ChunkMeshes = {Cube, nullptr};
	TestTrue(TEXT("an empty slot: an error"), M->Problems().Num() == 1 && M->Problems()[0].ToString().Contains(TEXT("slot is empty")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallDebrisClearMaterialsMakeNoDust, "Spall.Debris.ClearMaterialsMakeNoDust", Flags)
bool FSpallDebrisClearMaterialsMakeNoDust::RunTest(const FString&)
{
	FTestWorld W;
	USpallMaterial* Glass = Material();
	Glass->DustColor = FLinearColor(1.f, 1.f, 1.f, 0.f);
	ASpallPanel* Panel = Spawn(W, Preset({Glass}));
	const FSpallDebrisRequest R = USpallDebrisSubsystem::BuildRequest(*Panel, CutChange(0), Piece(5000.f, true), *GetDefault<USpallSettings>());
	TestTrue(TEXT("glass breaks into chunks"), R.ChunkCount > 0);
	TestEqual(TEXT("but makes no dust"), R.DustCount, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallDebrisChangesBecomeBurstsAndSounds, "Spall.Debris.ChangesBecomeBurstsAndSounds", Flags)
bool FSpallDebrisChangesBecomeBurstsAndSounds::RunTest(const FString&)
{
	FTestWorld W;
	USpallDebrisSubsystem* Debris = W.Debris();
	if (!TestNotNull(TEXT("a debris subsystem in a game world"), Debris)) { return false; }
	Debris->bSpawnEffects = false;  // no rendering or audio here: count what would be spawned and played

	USpallMaterial* Drywall = Material();
	Drywall->HitSounds = {Sound(TEXT("Hit_A")), Sound(TEXT("Hit_B"))};
	Drywall->BreakSounds = {Sound(TEXT("Break_A"))};
	ASpallPanel* Wall = Spawn(W, Preset({Drywall, Drywall}));
	FSpallEvent E;
	E.PanelId = Wall->PanelId;
	E.Stimulus = ESpallStimulus::Medium;
	E.Size = 128;
	E.Pos = FIntPoint(300, 300);
	W.World->GetSubsystem<USpallSubsystem>()->SubmitEvent(E, nullptr, false);
	TestEqual(TEXT("a hole through two sheets: two bursts (front and back)"), Debris->NumBurstsRequested, 2);
	TestEqual(TEXT("and one sound"), Debris->NumSoundsPlayed, 1);
	TestEqual(TEXT("the hit sound the event's seed picks"), Debris->LastSound, Drywall->HitSounds[USpallDebrisSubsystem::PickSound(2, E)]->GetFName());

	USpallMaterial* Glass = Material(ESpallResponseKind::Shatter);
	Glass->HitSounds = {Sound(TEXT("Glass_Hit"))};
	Glass->BreakSounds = {Sound(TEXT("Glass_Shatter"))};
	ASpallPanel* Pane = Spawn(W, Preset({Glass}), FTransform(FVector(0, 500, 0)));
	E.PanelId = Pane->PanelId;
	W.World->GetSubsystem<USpallSubsystem>()->SubmitEvent(E, nullptr, false);
	TestEqual(TEXT("a shattered pane plays its break sound"), Debris->LastSound, Glass->BreakSounds[0]->GetFName());
	TestEqual(TEXT("... and makes one burst (the pane that fell)"), Debris->NumBurstsRequested, 3);

	USpallMaterial* Metal = Material(ESpallResponseKind::None);
	Metal->HitSounds = {Sound(TEXT("Metal_Hit"))};
	ASpallPanel* Plate = Spawn(W, Preset({Metal}), FTransform(FVector(0, 1000, 0)));
	E.PanelId = Plate->PanelId;
	W.World->GetSubsystem<USpallSubsystem>()->SubmitEvent(E, nullptr, false);
	TestEqual(TEXT("metal: nothing changes, but it still sounds"), Debris->LastSound, Metal->HitSounds[0]->GetFName());
	TestEqual(TEXT("... with no burst"), Debris->NumBurstsRequested, 3);
	TestEqual(TEXT("three sounds in all"), Debris->NumSoundsPlayed, 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallDebrisPickSoundIsDeterministic, "Spall.Debris.PickSoundIsDeterministic", Flags)
bool FSpallDebrisPickSoundIsDeterministic::RunTest(const FString&)
{
	FSpallEvent E;
	E.PanelId = 4242;
	E.Pos = FIntPoint(120, 340);
	const int32 First = USpallDebrisSubsystem::PickSound(3, E);
	TestTrue(TEXT("in range"), First >= 0 && First < 3);
	TestEqual(TEXT("same event, same pick"), USpallDebrisSubsystem::PickSound(3, E), First);
	TestEqual(TEXT("no sounds: -1"), USpallDebrisSubsystem::PickSound(0, E), -1);
	int32 Seen[3] = {0, 0, 0};
	for (int32 i = 0; i < 300; ++i)
	{
		E.Pos = FIntPoint(i * 7, i * 13);
		++Seen[USpallDebrisSubsystem::PickSound(3, E)];
	}
	TestTrue(TEXT("every sound gets picked over 300 events"), Seen[0] > 0 && Seen[1] > 0 && Seen[2] > 0);
	return true;
}

// ---- B9: sounds per material ----------------------------------------------------------------------------------------

namespace SpallDebrisTest
{
	/** Sets Project Settings' sound fields and stimulus list for one test and puts the old ones back. */
	struct FSoundSettings
	{
		TArray<FSpallStimulusDef> OldStimuli;
		TSoftObjectPtr<USoundAttenuation> OldAttenuation;
		TSoftObjectPtr<USoundConcurrency> OldConcurrency;
		FSoundSettings()
		{
			const USpallSettings* S = GetDefault<USpallSettings>();
			OldStimuli = S->ProjectStimuli;
			OldAttenuation = S->SoundAttenuation;
			OldConcurrency = S->SoundConcurrency;
		}
		~FSoundSettings()
		{
			USpallSettings* S = GetMutableDefault<USpallSettings>();
			S->ProjectStimuli = OldStimuli;
			S->SoundAttenuation = OldAttenuation;
			S->SoundConcurrency = OldConcurrency;
		}
	};

	USoundAttenuation* Attenuation(float FalloffCm)
	{
		USoundAttenuation* A = NewObject<USoundAttenuation>(GetTransientPackage(), NAME_None, RF_Transient);
		A->Attenuation.bAttenuate = true;
		A->Attenuation.bSpatialize = true;
		A->Attenuation.AttenuationShape = EAttenuationShape::Sphere;
		A->Attenuation.AttenuationShapeExtents = FVector(100.f, 0.f, 0.f);
		A->Attenuation.FalloffDistance = FalloffCm;
		return A;
	}

	USoundConcurrency* Concurrency(int32 MaxCount)
	{
		USoundConcurrency* C = NewObject<USoundConcurrency>(GetTransientPackage(), NAME_None, RF_Transient);
		C->Concurrency.MaxCount = MaxCount;
		return C;
	}

	/** A change of Panel for one event of Stimulus; with a dropped piece of layer 0 when bDropped. */
	FSpallChange SoundChange(const ASpallPanel& Panel, ESpallStimulus Stimulus, bool bDropped)
	{
		FSpallChange C;
		C.Event.PanelId = Panel.PanelId;
		C.Event.Type = ESpallEventType::Point;
		C.Event.Stimulus = Stimulus;
		C.Event.Pos = FIntPoint(300, 300);
		C.Event.Size = 128;
		if (bDropped)
		{
			C.bChanged = true;
			C.Pieces.Add(Piece(400.f, true));
		}
		return C;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallSoundMaterialAttenuation, "Spall.Sound.MaterialAttenuationAndConcurrency", Flags)
bool FSpallSoundMaterialAttenuation::RunTest(const FString&)
{
	// B9: a material's own attenuation and concurrency go with its sounds; without them, Project Settings' assets; without
	// those, the built-in pair (a sphere fading by SoundFalloffCm; at most MaxConcurrentSounds, the farthest stopped first).
	FSoundSettings Keep;
	FTestWorld W;
	USpallDebrisSubsystem* Debris = W.Debris();
	if (!TestNotNull(TEXT("the debris subsystem"), Debris)) { return false; }
	const USpallSettings* S = GetDefault<USpallSettings>();
	USpallMaterial* Own = Material();
	Own->HitSounds = {Sound(TEXT("Own_Hit"))};
	Own->BreakSounds = {Sound(TEXT("Own_Break"))};
	Own->SoundAttenuation = Attenuation(1234.f);
	Own->SoundConcurrency = Concurrency(3);
	USpallMaterial* Plain = Material();
	Plain->HitSounds = {Sound(TEXT("Plain_Hit"))};
	ASpallPanel* OwnWall = Spawn(W, Preset({Own}));
	ASpallPanel* PlainWall = Spawn(W, Preset({Plain}), FTransform(FVector(0, 500, 0)));

	FSpallSoundPlay P = Debris->BuildSound(*OwnWall, SoundChange(*OwnWall, ESpallStimulus::Medium, false));
	TestTrue(TEXT("own: its hit sound, as a hit"), P.Sound == Own->HitSounds[0] && P.Material == Own && !P.bBreak && !P.bFromStimulus);
	TestTrue(TEXT("own: its attenuation"), P.Attenuation == Own->SoundAttenuation);
	TestTrue(TEXT("own: its concurrency"), P.Concurrency == Own->SoundConcurrency);
	P = Debris->BuildSound(*OwnWall, SoundChange(*OwnWall, ESpallStimulus::Medium, true));
	TestTrue(TEXT("own, a piece fell: its break sound with its attenuation"), P.Sound == Own->BreakSounds[0] && P.bBreak && P.Attenuation == Own->SoundAttenuation);

	P = Debris->BuildSound(*PlainWall, SoundChange(*PlainWall, ESpallStimulus::Medium, false));
	TestTrue(TEXT("plain: its hit sound"), P.Sound == Plain->HitSounds[0] && P.Material == Plain);
	TestTrue(TEXT("plain: the default attenuation"), P.Attenuation != nullptr && P.Attenuation == Debris->GetDefaultAttenuation());
	TestTrue(TEXT("plain: the default concurrency"), P.Concurrency != nullptr && P.Concurrency == Debris->GetDefaultConcurrency());
	if (P.Attenuation && P.Concurrency)
	{
		TestEqual(TEXT("built-in attenuation: fades out by SoundFalloffCm"), P.Attenuation->Attenuation.FalloffDistance, S->SoundFalloffCm);
		TestTrue(TEXT("built-in attenuation: attenuates and spatialises"), P.Attenuation->Attenuation.bAttenuate && P.Attenuation->Attenuation.bSpatialize);
		TestEqual(TEXT("built-in concurrency: MaxConcurrentSounds at once"), P.Concurrency->Concurrency.MaxCount, S->MaxConcurrentSounds);
		TestTrue(TEXT("built-in concurrency: the farthest stopped first"), P.Concurrency->Concurrency.ResolutionRule == EMaxConcurrentResolutionRule::StopFarthestThenOldest);
	}

	USoundAttenuation* ProjectAttenuation = Attenuation(777.f);
	USoundConcurrency* ProjectConcurrency = Concurrency(5);
	GetMutableDefault<USpallSettings>()->SoundAttenuation = ProjectAttenuation;
	GetMutableDefault<USpallSettings>()->SoundConcurrency = ProjectConcurrency;
	P = Debris->BuildSound(*PlainWall, SoundChange(*PlainWall, ESpallStimulus::Medium, false));
	TestTrue(TEXT("Project Settings name assets: plain gets them"), P.Attenuation == ProjectAttenuation && P.Concurrency == ProjectConcurrency);
	P = Debris->BuildSound(*OwnWall, SoundChange(*OwnWall, ESpallStimulus::Medium, false));
	TestTrue(TEXT("... own keeps its own"), P.Attenuation == Own->SoundAttenuation && P.Concurrency == Own->SoundConcurrency);

	USpallMaterial* Silent = Material();
	ASpallPanel* SilentWall = Spawn(W, Preset({Silent}), FTransform(FVector(0, 1000, 0)));
	P = Debris->BuildSound(*SilentWall, SoundChange(*SilentWall, ESpallStimulus::Medium, true));
	TestTrue(TEXT("a material without sounds: silence, and nothing to hear it with"), P.Sound == nullptr && P.Attenuation == nullptr && P.Concurrency == nullptr);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallSoundStimulusSounds, "Spall.Sound.StimulusSoundsWhereMaterialHasNone", Flags)
bool FSpallSoundStimulusSounds::RunTest(const FString&)
{
	// B9: a project stimulus's own hit and break sounds play where the material has none for that; the material's win.
	FSoundSettings Keep;
	USoundWave* ThermiteHit = Sound(TEXT("Thermite_Hit"));
	USoundWave* ThermiteBreak = Sound(TEXT("Thermite_Break"));
	FSpallStimulusDef Thermite;
	Thermite.Name = TEXT("Thermite");
	Thermite.LikeBuiltIn = ESpallStimulus::Full;
	Thermite.bClientMayReport = false;
	Thermite.HitSounds = {TSoftObjectPtr<USoundBase>(ThermiteHit)};
	Thermite.BreakSounds = {TSoftObjectPtr<USoundBase>(ThermiteBreak)};
	GetMutableDefault<USpallSettings>()->ProjectStimuli = {Thermite};
	const ESpallStimulus ThermiteValue = ESpallStimulus(SpallStimuli::NumBuiltIn);
	TestEqual(TEXT("the list is clean"), SpallStimuli::Problems().Num(), 0);

	FTestWorld W;
	USpallDebrisSubsystem* Debris = W.Debris();
	if (!TestNotNull(TEXT("the debris subsystem"), Debris)) { return false; }
	USpallMaterial* Silent = Material();
	USpallMaterial* Loud = Material();
	Loud->HitSounds = {Sound(TEXT("Loud_Hit"))};
	Loud->BreakSounds = {Sound(TEXT("Loud_Break"))};
	ASpallPanel* SilentWall = Spawn(W, Preset({Silent}));
	ASpallPanel* LoudWall = Spawn(W, Preset({Loud}), FTransform(FVector(0, 500, 0)));

	FSpallSoundPlay P = Debris->BuildSound(*SilentWall, SoundChange(*SilentWall, ThermiteValue, false));
	TestTrue(TEXT("silent material, thermite lands: thermite's hit sound"), P.Sound == ThermiteHit && P.bFromStimulus && !P.bBreak && P.Material == Silent);
	TestTrue(TEXT("... heard with the material's (default) attenuation"), P.Attenuation == Debris->GetDefaultAttenuation());
	P = Debris->BuildSound(*SilentWall, SoundChange(*SilentWall, ThermiteValue, true));
	TestTrue(TEXT("silent material, thermite breaks it: thermite's break sound"), P.Sound == ThermiteBreak && P.bFromStimulus && P.bBreak);
	P = Debris->BuildSound(*LoudWall, SoundChange(*LoudWall, ThermiteValue, false));
	TestTrue(TEXT("a material with a hit sound: its own wins"), P.Sound == Loud->HitSounds[0] && !P.bFromStimulus);
	P = Debris->BuildSound(*LoudWall, SoundChange(*LoudWall, ThermiteValue, true));
	TestTrue(TEXT("a material with a break sound: its own wins"), P.Sound == Loud->BreakSounds[0] && !P.bFromStimulus && P.bBreak);
	P = Debris->BuildSound(*SilentWall, SoundChange(*SilentWall, ESpallStimulus::Medium, false));
	TestNull(TEXT("a built-in stimulus on the silent material: silence"), P.Sound);

	// Break first, then hit: a material with a hit sound but no break sound, broken by thermite, plays thermite's break.
	USpallMaterial* HitOnly = Material();
	HitOnly->HitSounds = {Sound(TEXT("HitOnly_Hit"))};
	ASpallPanel* HitOnlyWall = Spawn(W, Preset({HitOnly}), FTransform(FVector(0, 1000, 0)));
	P = Debris->BuildSound(*HitOnlyWall, SoundChange(*HitOnlyWall, ThermiteValue, true));
	TestTrue(TEXT("hit sound only, broken by thermite: thermite's break sound"), P.Sound == ThermiteBreak && P.bBreak);
	P = Debris->BuildSound(*HitOnlyWall, SoundChange(*HitOnlyWall, ESpallStimulus::Medium, true));
	TestTrue(TEXT("hit sound only, broken by a built-in: its hit sound, as before"), P.Sound == HitOnly->HitSounds[0] && !P.bBreak);

	// The list's check names an empty slot; the sounds stay out of the list's network hash.
	const uint32 Hash = SpallStimuli::ListHash();
	GetMutableDefault<USpallSettings>()->ProjectStimuli[0].HitSounds.Add(TSoftObjectPtr<USoundBase>());
	TestTrue(TEXT("an empty sound slot is a problem"), SpallStimuli::Problems().ContainsByPredicate([](const FText& T) { return T.ToString().Contains(TEXT("sound slot is empty")); }));
	TestEqual(TEXT("sounds are not in the network hash"), SpallStimuli::ListHash(), Hash);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallSoundBridgeRoute, "Spall.Sound.BridgeSeesSoundTags", Flags)
bool FSpallSoundBridgeRoute::RunTest(const FString&)
{
	// B9: the route SPEC-spall-debris documents for FMOD, minus FMOD: a bridge binds OnPanelChanged, OnPieceDropped and
	// OnEventApplied and maps each material's SoundTag to its own events. Its materials carry no Unreal sounds (they live
	// in FMOD), so Spall plays nothing, yet BuildSound still says what happened (bBroke, BrokenMaterial, HitMaterial).
	FTestWorld W;
	USpallDebrisSubsystem* Debris = W.Debris();
	USpallSubsystem* Spall = W.World->GetSubsystem<USpallSubsystem>();
	if (!TestNotNull(TEXT("the subsystems"), Debris) || !TestNotNull(TEXT("..."), Spall)) { return false; }
	Debris->bSpawnEffects = false;
	USpallMaterial* Glass = Material(ESpallResponseKind::Shatter);
	Glass->SoundTag = TEXT("Glass");
	USpallMaterial* Metal = Material(ESpallResponseKind::None);
	Metal->SoundTag = TEXT("Metal");
	ASpallPanel* Pane = Spawn(W, Preset({Glass}));
	ASpallPanel* Plate = Spawn(W, Preset({Metal}), FTransform(FVector(0, 500, 0)));

	TArray<FString> Heard;
	const FDelegateHandle Changed = Spall->OnPanelChanged.AddLambda([&Heard, Debris](ASpallPanel* Panel, const FSpallChange& Change)
	{
		const FSpallSoundPlay Play = Debris->BuildSound(*Panel, Change);
		const USpallMaterial* M = Play.bBroke ? Play.BrokenMaterial : Play.HitMaterial;
		Heard.Add(FString::Printf(TEXT("changed %s %s%s"), M ? *M->SoundTag.ToString() : TEXT("-"), Play.bBroke ? TEXT("break") : TEXT("hit"), Play.Sound ? TEXT(" +unreal sound") : TEXT("")));
	});
	const FDelegateHandle Dropped = Spall->OnPieceDropped.AddLambda([&Heard](ASpallPanel* Panel, const FSpallPiece& Piece)
	{
		const USpallMaterial* M = Panel->GetLayerMaterial(Piece.LayerIndex);
		Heard.Add(FString::Printf(TEXT("dropped %s %s"), M ? *M->SoundTag.ToString() : TEXT("-"), Piece.AreaCm2 > 0.f ? TEXT("sized") : TEXT("empty")));
	});
	const FDelegateHandle Applied = Spall->OnEventApplied.AddLambda([&Heard, Debris](ASpallPanel* Panel, const FSpallChange& Change)
	{
		const FSpallSoundPlay Play = Debris->BuildSound(*Panel, Change);
		if (!Change.bChanged) { Heard.Add(FString::Printf(TEXT("unchanged %s hit"), Play.HitMaterial ? *Play.HitMaterial->SoundTag.ToString() : TEXT("-"))); }
	});
	FSpallEvent E;
	E.Stimulus = ESpallStimulus::Medium;
	E.Size = 128;
	E.Pos = FIntPoint(300, 300);
	E.PanelId = Pane->PanelId;
	Spall->SubmitEvent(E, nullptr, false);
	E.PanelId = Plate->PanelId;
	Spall->SubmitEvent(E, nullptr, false);
	Spall->OnPanelChanged.Remove(Changed);
	Spall->OnPieceDropped.Remove(Dropped);
	Spall->OnEventApplied.Remove(Applied);
	TestTrue(*FString::Printf(TEXT("the pane: changed (a glass break), its pane dropped with an area; the plate: unchanged metal (%s)"), *FString::Join(Heard, TEXT(", "))),
		Heard == TArray<FString>({TEXT("changed Glass break"), TEXT("dropped Glass sized"), TEXT("unchanged Metal hit")}));
	TestEqual(TEXT("Spall itself chose no sound (the materials have none)"), Debris->NumSoundsPlayed, 0);
	return true;
}

// Named SpallSound.* so that only test.ps1 -Sound runs it: the other runs start the editor with -NoSound (no audio device).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallSoundAttenuationReachesTheSound, "SpallSound.AttenuationReachesTheSound", Flags)
bool FSpallSoundAttenuationReachesTheSound::RunTest(const FString&)
{
	// B9's acceptance: a shot plays a real sound whose audio component carries the material's attenuation (the settings
	// it applies, too) and concurrency; a material without its own gets the defaults.
	if (!GEngine || !GEngine->UseSound() || !GEngine->GetMainAudioDevice()) { AddError(TEXT("needs an audio device: run it with test.ps1 -Sound")); return false; }
	FSoundSettings Keep;
	const USpallMaterial* Shipped = LoadObject<USpallMaterial>(nullptr, TEXT("/Spall/Materials/PM_Spall_Drywall.PM_Spall_Drywall"));
	if (!TestTrue(TEXT("a shipped drywall hit sound to play"), Shipped && Shipped->HitSounds.Num() > 0 && Shipped->HitSounds[0])) { return false; }
	FTestWorld W;
	USpallDebrisSubsystem* Debris = W.Debris();
	USpallSubsystem* Spall = W.World->GetSubsystem<USpallSubsystem>();
	if (!TestNotNull(TEXT("the subsystems"), Debris) || !TestNotNull(TEXT("..."), Spall)) { return false; }
	USpallMaterial* Own = Material(ESpallResponseKind::None);  // nothing breaks: the hit sound plays
	Own->HitSounds = {Shipped->HitSounds[0]};
	Own->SoundAttenuation = Attenuation(1234.f);
	Own->SoundConcurrency = Concurrency(3);
	USpallMaterial* Plain = Material(ESpallResponseKind::None);
	Plain->HitSounds = {Shipped->HitSounds[0]};
	ASpallPanel* OwnWall = Spawn(W, Preset({Own}));
	ASpallPanel* PlainWall = Spawn(W, Preset({Plain}), FTransform(FVector(0, 300, 0)));
	FSpallEvent E;
	E.Stimulus = ESpallStimulus::Medium;
	E.Size = 128;
	E.Pos = FIntPoint(300, 300);

	E.PanelId = OwnWall->PanelId;
	Spall->SubmitEvent(E, nullptr, false);
	UAudioComponent* C = Debris->LastSoundComponent.Get();
	if (TestNotNull(TEXT("the shot spawned an audio component"), C))
	{
		TestTrue(TEXT("playing the material's sound"), C->Sound == Shipped->HitSounds[0] && C->IsPlaying());
		TestTrue(TEXT("with the material's attenuation"), C->AttenuationSettings == Own->SoundAttenuation);
		const FSoundAttenuationSettings* Applied = C->GetAttenuationSettingsToApply();
		TestTrue(TEXT("... which is what it applies (falloff 1234 cm)"), Applied && FMath::IsNearlyEqual(Applied->FalloffDistance, 1234.f));
		TestTrue(TEXT("and the material's concurrency"), C->ConcurrencySet.Num() == 1 && C->ConcurrencySet.Contains(Own->SoundConcurrency));
	}
	E.PanelId = PlainWall->PanelId;
	Spall->SubmitEvent(E, nullptr, false);
	UAudioComponent* D = Debris->LastSoundComponent.Get();
	if (TestNotNull(TEXT("the second shot spawned another"), D) && TestTrue(TEXT("... a new component"), D != C))
	{
		TestTrue(TEXT("a material without its own: the default attenuation"), D->AttenuationSettings == Debris->GetDefaultAttenuation());
		const FSoundAttenuationSettings* Applied = D->GetAttenuationSettingsToApply();
		TestTrue(TEXT("... fading by SoundFalloffCm"), Applied && FMath::IsNearlyEqual(Applied->FalloffDistance, GetDefault<USpallSettings>()->SoundFalloffCm));
		TestTrue(TEXT("... and the default concurrency"), D->ConcurrencySet.Contains(Debris->GetDefaultConcurrency()));
	}
	for (UAudioComponent* A : {C, D}) { if (A) { A->Stop(); } }
	// What playing one costs the game thread (an audio component a sound; no budget yet, recorded in SPEC-spall-debris).
	TArray<double> Ms;
	const FSpallSoundPlay Play = Debris->BuildSound(*PlainWall, SoundChange(*PlainWall, ESpallStimulus::Medium, false));
	for (int32 i = 0; i < 40; ++i)
	{
		const double T0 = FPlatformTime::Seconds();
		UAudioComponent* A = Debris->PlaySound(Play);
		Ms.Add((FPlatformTime::Seconds() - T0) * 1000.0);
		if (A) { A->Stop(); }
	}
	Ms.Sort();
	AddInfo(FString::Printf(TEXT("SPALL_PERF sound PlaySound (40 plays): p50 %.4f p95 %.4f max %.4f ms"), Ms[19], Ms[37], Ms.Last()));
	return true;
}
} // namespace SpallTests::Debris

#endif
