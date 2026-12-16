// Spall.TileBox.*: the box an untouched tile or sheet is drawn with (tasks/optimization_plan.md O2; born as the O2a spike):
// the mesh itself (geometry, UVs, facing, collision) and an instanced wall of them (traces, a character-sized sweep, a
// zero-scaled instance leaving collision). SpallCapture.RenderCost and SpallCapture.BoxesLookLikeTiles do the GPU half.

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "NavCollision.h"
#include "PhysicsEngine/BodySetup.h"
#include "Rendering/StaticMeshVertexBuffer.h"
#include "Rendering/PositionVertexBuffer.h"
#include "StaticMeshResources.h"
#include "SpallTileBox.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace SpallTests::TileBox
{
namespace SpallTileBoxTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	struct FTestWorld
	{
		UWorld* World = nullptr;
		FTestWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Game, false, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("SpallTileBoxWorld")));
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
		}
		~FTestWorld()
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}
	};
}

using namespace SpallTileBoxTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallTileBoxBuildsAtRunTime, "Spall.TileBox.BuildsAtRunTime", Flags)
bool FSpallTileBoxBuildsAtRunTime::RunTest(const FString&)
{
	// A drywall tile: 100 cm, 1.25 cm thick, texture every 200 cm, its corner at u = 100, v = 0 (UV phase 0.5, 0).
	const double T0 = FPlatformTime::Seconds();
	UStaticMesh* Mesh = Spall::BuildTileBox(GetTransientPackage(), 100.0, 100.0, 1.25, 200.0, 100.0, 0.0);
	const double BuildMs = (FPlatformTime::Seconds() - T0) * 1000.0;
	if (!TestNotNull(TEXT("the box builds"), Mesh) || !TestNotNull(TEXT("... with render data"), Mesh->GetRenderData())) { return false; }
	if (!TestEqual(TEXT("one LOD"), Mesh->GetRenderData()->LODResources.Num(), 1)) { return false; }
	const FStaticMeshLODResources& LOD = Mesh->GetRenderData()->LODResources[0];
	TestTrue(TEXT("physics can read the LOD index buffer during mesh creation"), LOD.IndexBuffer.GetAllowCPUAccess());
	TestEqual(TEXT("24 vertices (6 quads, hard edges)"), int32(LOD.GetNumVertices()), 24);
	TestEqual(TEXT("12 triangles"), int32(LOD.GetNumTriangles()), 12);
	if (TestEqual(TEXT("two sections"), LOD.Sections.Num(), 2))
	{
		TestEqual(TEXT("faces: 4 triangles in slot 0"), int32(LOD.Sections[0].NumTriangles), 4);
		TestEqual(TEXT("... slot 0"), LOD.Sections[0].MaterialIndex, 0);
		TestEqual(TEXT("sides: 8 triangles in slot 1"), int32(LOD.Sections[1].NumTriangles), 8);
		TestEqual(TEXT("... slot 1"), LOD.Sections[1].MaterialIndex, 1);
	}
	const FBox Box = Mesh->GetBoundingBox();
	TestTrue(*FString::Printf(TEXT("bounds exactly the tile (%s)"), *Box.ToString()), Box.Min.Equals(FVector(0.0, -1.25, 0.0), 1e-3) && Box.Max.Equals(FVector(100.0, 0.0, 100.0), 1e-3));

	// UVs and facing, read back from the built buffers.
	const FPositionVertexBuffer& Pos = LOD.VertexBuffers.PositionVertexBuffer;
	const FStaticMeshVertexBuffer& Vtx = LOD.VertexBuffers.StaticMeshVertexBuffer;
	bool bFoundCorner = false;
	for (uint32 i = 0; i < Pos.GetNumVertices(); ++i)
	{
		const FVector3f P = Pos.VertexPosition(i);
		const FVector3f N = Vtx.VertexTangentZ(i);
		if (P.Equals(FVector3f(100.f, 0.f, 100.f), 1e-3f) && N.Equals(FVector3f(0.f, 1.f, 0.f), 1e-3f))
		{
			bFoundCorner = true;
			// BuildTile: u = 200 -> 200 / 200 = 1.0; v = 100 -> 1 - 100 / 200 = 0.5 (here reduced: 0.5 + 0.5, 1 - 0 - 0.5).
			const FVector2f UV = Vtx.GetVertexUV(i, 0);
			TestTrue(*FString::Printf(TEXT("the front face's far corner has BuildTile's UV (1.0, 0.5): %s"), *UV.ToString()), UV.Equals(FVector2f(1.f, 0.5f), 1e-4f));
		}
	}
	TestTrue(TEXT("the front face's far corner exists"), bFoundCorner);
	// The reduction is by whole periods of 2 (textures that wrap or mirror look the same): a tile at u = 400 starts at
	// UV 2.0 -> 0.0, at u = 300 at 1.5 (kept), at v = 100 at 1 - 0.5; never by 1 (the spike's first picture: a mirrored
	// texture on every other repeat).
	TestEqual(TEXT("phase at u = 400, texture every 200: 0"), Spall::TileUVPhase(400.0, 200.0), 0.0, 1e-9);
	TestEqual(TEXT("phase at u = 300: 1.5, not 0.5"), Spall::TileUVPhase(300.0, 200.0), 1.5, 1e-9);
	TestEqual(TEXT("phase at u = 250 with period 0: exact 1.25"), Spall::TileUVPhase(250.0, 200.0, 0.0), 1.25, 1e-9);
	TArray<uint32> Indices;
	LOD.IndexBuffer.GetCopy(Indices);
	int32 Facing = 0;
	for (int32 t = 0; t + 2 < Indices.Num(); t += 3)
	{
		const FVector3f A = Pos.VertexPosition(Indices[t]), B = Pos.VertexPosition(Indices[t + 1]), C = Pos.VertexPosition(Indices[t + 2]);
		// UE draws a triangle's front where its corners run clockwise: CrossProduct(B - A, C - A) points away from it.
		Facing += FVector3f::DotProduct(FVector3f::CrossProduct(B - A, C - A), Vtx.VertexTangentZ(Indices[t])) < 0.f ? 1 : 0;
	}
	TestEqual(TEXT("every triangle faces out along its normal"), Facing, Indices.Num() / 3);

	for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
	{
		TestTrue(TEXT("streaming data initialized"), Slot.UVChannelData.IsInitialized());
		TestEqual(TEXT("UV0 density in cm per repeat"), Slot.UVChannelData.LocalUVDensities[0], 200.f);
	}
	if (const UNavCollisionBase* Nav = Mesh->GetNavCollision())
	{
		TestTrue(TEXT("navigation covers the tile"), Nav->GetBounds().GetSize().Equals(FVector(100, 1.25, 100), 0.01));
	}
	else { AddError(TEXT("Missing navigation geometry for instanced tiles")); }
	const UBodySetup* Body = Mesh->GetBodySetup();
	if (TestNotNull(TEXT("a body setup"), Body) && TestEqual(TEXT("one box"), Body->AggGeom.BoxElems.Num(), 1))
	{
		TestTrue(TEXT("complex queries use the tile box"), Body->GetCollisionTraceFlag() == CTF_UseSimpleAsComplex);
		const FKBoxElem& B = Body->AggGeom.BoxElems[0];
		TestTrue(*FString::Printf(TEXT("the collision box is the tile (%g x %g x %g at %s)"), B.X, B.Y, B.Z, *B.Center.ToString()),
			FMath::IsNearlyEqual(B.X, 100.f, 1e-3f) && FMath::IsNearlyEqual(B.Y, 1.25f, 1e-3f) && FMath::IsNearlyEqual(B.Z, 100.f, 1e-3f)
			&& B.Center.Equals(FVector(50.0, -0.625, 50.0), 1e-3));
	}

	// An instanced 3 x 3 m wall of nine such boxes (one variant; the phase does not matter to collision).
	FTestWorld W;
	AActor* Wall = W.World->SpawnActor<AActor>();
	UInstancedStaticMeshComponent* Tiles = NewObject<UInstancedStaticMeshComponent>(Wall, TEXT("SpallPristine_0_0"));
	Tiles->SetStaticMesh(Mesh);
	Tiles->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	Wall->SetRootComponent(Tiles);
	Tiles->RegisterComponent();
	for (int32 t = 0; t < 9; ++t) { Tiles->AddInstance(FTransform(FVector(100.0 * (t % 3), 0.0, 100.0 * (t / 3)))); }
	auto Trace = [&](double U, double V, bool bComplex, FHitResult& Hit)
	{
		FCollisionQueryParams Params(SCENE_QUERY_STAT(SpallSpike), bComplex);
		return W.World->LineTraceSingleByChannel(Hit, FVector(U, 200.0, V), FVector(U, -200.0, V), ECC_Visibility, Params);
	};
	FHitResult Hit;
	TestTrue(TEXT("a simple trace through the middle tile hits the wall"), Trace(150.0, 150.0, false, Hit) && Hit.GetComponent() == Tiles);
	TestEqual(TEXT("... instance 4"), Hit.Item, 4);
	TestTrue(*FString::Printf(TEXT("... on the front face (y = 0): %s"), *Hit.ImpactPoint.ToString()), FMath::IsNearlyEqual(Hit.ImpactPoint.Y, 0.0, 0.05));
	TestTrue(TEXT("a complex trace hits it too (the box answers complex queries)"), Trace(150.0, 150.0, true, Hit) && Hit.GetComponent() == Tiles);
	FHitResult Sweep;
	const bool bBlocked = W.World->SweepSingleByChannel(Sweep, FVector(150.0, 200.0, 150.0), FVector(150.0, -200.0, 150.0), FQuat::Identity, ECC_Pawn,
		FCollisionShape::MakeCapsule(34.f, 88.f));
	TestTrue(*FString::Printf(TEXT("a character-sized capsule is stopped at the face (y %.2f)"), Sweep.Location.Y), bBlocked && FMath::IsNearlyEqual(Sweep.Location.Y, 34.0, 0.5));

	// O2's switch: a hit tile's instance goes to zero scale and must leave collision; back to full, it blocks again.
	Tiles->UpdateInstanceTransform(4, FTransform(FQuat::Identity, FVector(100.0, 0.0, 100.0), FVector(0.0001)), false, true, true);
	TestFalse(TEXT("a zero-scaled instance lets the trace through"), Trace(150.0, 150.0, false, Hit) && Hit.GetComponent() == Tiles);
	TestTrue(TEXT("... while its neighbour still blocks"), Trace(50.0, 150.0, false, Hit) && Hit.GetComponent() == Tiles && Hit.Item == 3);
	Tiles->UpdateInstanceTransform(4, FTransform(FVector(100.0, 0.0, 100.0)), false, true, true);
	TestTrue(TEXT("restored, it blocks again"), Trace(150.0, 150.0, false, Hit) && Hit.GetComponent() == Tiles && Hit.Item == 4);

	// What a box costs to build, over the variants a level might need.
	const double T1 = FPlatformTime::Seconds();
	for (int32 k = 0; k < 20; ++k) { Spall::BuildTileBox(GetTransientPackage(), 100.0, 100.0, 1.25 + 0.25 * k, 200.0, 100.0 * (k % 2), 100.0 * (k / 2 % 2)); }
	AddInfo(FString::Printf(TEXT("SPALL_PERF spike tile box build: first %.3f ms, then %.3f ms each (20 variants)"), BuildMs, (FPlatformTime::Seconds() - T1) * 1000.0 / 20.0));
	return true;
}
} // namespace SpallTests::TileBox

#endif
