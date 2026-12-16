#include "SpallTileBox.h"

#include "Engine/StaticMesh.h"
#include "MeshDescription.h"
#include "NavCollision.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshAttributes.h"

double Spall::TileUVPhase(double OriginCm, double UVScaleCm, double UVPeriod)
{
	if (UVScaleCm <= 0.0) { return 0.0; }
	const double UV = OriginCm / UVScaleCm;
	if (UVPeriod <= 0.0) { return UV; }
	const double P = FMath::Fmod(UV, UVPeriod);
	return P < 0.0 ? P + UVPeriod : P;
}

UStaticMesh* Spall::BuildTileBox(UObject* Outer, double WidthCm, double HeightCm, double ThicknessCm, double UVScaleCm, double U0Cm, double V0Cm, double UVPeriod)
{
	const double S = FMath::Max(UVScaleCm, 1.0);
	const float PU = float(TileUVPhase(U0Cm, S, UVPeriod)), PV = float(TileUVPhase(V0Cm, S, UVPeriod));
	const float W = float(WidthCm), H = float(HeightCm), Th = float(ThicknessCm), K = float(1.0 / S);

	FMeshDescription Desc;
	FStaticMeshAttributes Attributes(Desc);
	Attributes.Register();
	TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
	TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
	TVertexInstanceAttributesRef<FVector3f> Tangents = Attributes.GetVertexInstanceTangents();
	TVertexInstanceAttributesRef<float> Signs = Attributes.GetVertexInstanceBinormalSigns();
	TVertexInstanceAttributesRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
	UVs.SetNumChannels(1);
	TPolygonGroupAttributesRef<FName> SlotNames = Attributes.GetPolygonGroupMaterialSlotNames();
	const FPolygonGroupID Faces = Desc.CreatePolygonGroup();
	SlotNames[Faces] = TEXT("Faces");
	const FPolygonGroupID Sides = Desc.CreatePolygonGroup();
	SlotNames[Sides] = TEXT("Sides");

	// A quad with its own corners (hard edges); wound so UE draws it facing N: corners clockwise seen from N, that is
	// CrossProduct(B - A, C - A) pointing away from N (the rule AddTri follows for the procedural tiles).
	auto Quad = [&](FPolygonGroupID Group, const FVector3f (&P)[4], const FVector2f (&UV)[4], const FVector3f& N)
	{
		const FVector3f Cross = FVector3f::CrossProduct(P[1] - P[0], P[2] - P[0]);
		const int32 Order[2][4] = {{0, 1, 2, 3}, {0, 3, 2, 1}};
		const int32* O = FVector3f::DotProduct(Cross, N) > 0.f ? Order[1] : Order[0];
		TArray<FVertexInstanceID> Corners;
		for (int32 k = 0; k < 4; ++k)
		{
			const FVertexID V = Desc.CreateVertex();
			Positions[V] = P[O[k]];
			const FVertexInstanceID I = Desc.CreateVertexInstance(V);
			Normals[I] = N;
			Tangents[I] = FVector3f(1.f, 0.f, 0.f);
			Signs[I] = 1.f;
			UVs.Set(I, 0, UV[O[k]]);
			Corners.Add(I);
		}
		Desc.CreatePolygon(Group, Corners);
	};
	// Face UV of the point (x, z) of this tile: ((U0 + x) / S, 1 - (V0 + z) / S), reduced by whole periods.
	auto FaceUV = [&](float X, float Z) { return FVector2f(PU + X * K, 1.f - PV - Z * K); };
	for (const float Y : {0.f, -Th})
	{
		const FVector3f P[4] = {{0.f, Y, 0.f}, {W, Y, 0.f}, {W, Y, H}, {0.f, Y, H}};
		const FVector2f UV[4] = {FaceUV(0.f, 0.f), FaceUV(W, 0.f), FaceUV(W, H), FaceUV(0.f, H)};
		Quad(Faces, P, UV, FVector3f(0.f, Y == 0.f ? 1.f : -1.f, 0.f));
	}
	// The sides: along u at z = 0 and z = H, along v at x = 0 and x = W; U runs along the edge, V across the thickness.
	const float TV = Th * K;
	for (const float Z : {0.f, H})
	{
		const FVector3f P[4] = {{0.f, 0.f, Z}, {W, 0.f, Z}, {W, -Th, Z}, {0.f, -Th, Z}};
		const FVector2f UV[4] = {{PU, 0.f}, {PU + W * K, 0.f}, {PU + W * K, TV}, {PU, TV}};
		Quad(Sides, P, UV, FVector3f(0.f, 0.f, Z == 0.f ? -1.f : 1.f));
	}
	for (const float X : {0.f, W})
	{
		const FVector3f P[4] = {{X, 0.f, 0.f}, {X, 0.f, H}, {X, -Th, H}, {X, -Th, 0.f}};
		const FVector2f UV[4] = {{PV, 0.f}, {PV + H * K, 0.f}, {PV + H * K, TV}, {PV, TV}};
		Quad(Sides, P, UV, FVector3f(X == 0.f ? -1.f : 1.f, 0.f, 0.f));
	}

	UStaticMesh* Mesh = NewObject<UStaticMesh>(Outer, NAME_None, RF_Transient);
	// The slot names only (the imported-name argument exists in editor builds alone: the Game target refused it).
	Mesh->GetStaticMaterials().Add(FStaticMaterial(nullptr, TEXT("Faces")));
	Mesh->GetStaticMaterials().Add(FStaticMaterial(nullptr, TEXT("Sides")));
	// Runtime meshes skip the editor's texture streaming build. Both slots use S cm per repeat on UV0.
	for (FStaticMaterial& Slot : Mesh->GetStaticMaterials())
	{
		Slot.UVChannelData = FMeshUVChannelInfo(0.f);
		Slot.UVChannelData.LocalUVDensities[0] = float(S);
	}
	UStaticMesh::FBuildMeshDescriptionsParams Params;
	Params.bFastBuild = true;               // the only path in a cooked game
	Params.bBuildSimpleCollision = true;    // one box from the bounds: exactly the tile or sheet
	// UE 5.8 prepares physics data during the build, before the box-only trace flag is applied.
	Params.bAllowCpuAccess = true;
	Params.bCommitMeshDescription = false;
	Params.bMarkPackageDirty = false;
	if (!Mesh->BuildFromMeshDescriptions({&Desc}, Params)) { return nullptr; }
	if (UBodySetup* Body = Mesh->GetBodySetup())
	{
		Body->CollisionTraceFlag = CTF_UseSimpleAsComplex;  // no triangle data to cook; a box answers every query
		Body->InvalidatePhysicsData();
		Body->CreatePhysicsMeshes();
	}
	// Instanced tiles need explicit nav geometry. CreateNavCollision expects cooked data which cannot
	// exist for a transient mesh, so gather the box directly from the runtime body.
	UNavCollision* Nav = NewObject<UNavCollision>(Mesh, NAME_None, RF_Transient);
	Nav->bGatherConvexGeometry = true;
	Nav->GatherCollision();
	Mesh->SetNavCollision(Nav);
	return Mesh;
}
