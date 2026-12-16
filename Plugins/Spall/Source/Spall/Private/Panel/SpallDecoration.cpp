#include "SpallDecoration.h"

#include "CompGeom/Delaunay2.h"
#include "Curve/GeneralPolygon2.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/StaticMesh.h"
#include "SpallLog.h"
#include "SpallPanel.h"
#include "StaticMeshResources.h"

bool FSpallDecorationSource::Read(const FSpallDecoration& Definition)
{
	check(IsInGameThread());
	const UStaticMesh* Asset = Definition.Mesh;
	const FTransform& Local = Definition.LocalTransform;
	if (!Asset || Local.ContainsNaN() || Local.GetScale3D().GetAbsMin() < UE_SMALL_NUMBER) { return false; }
	if (FPlatformProperties::RequiresCookedData() && !Asset->bAllowCPUAccess) { return false; }
	const FStaticMeshRenderData* Data = Asset->GetRenderData();
	if (!Data || Data->LODResources.IsEmpty() || Data->CurrentFirstLODIdx > 0) { return false; }
	const FStaticMeshLODResources& LOD = Data->LODResources[0];
	const auto& Buffers = LOD.VertexBuffers;
	const uint32 Count = Buffers.PositionVertexBuffer.GetNumVertices();
	const auto& V = Buffers.StaticMeshVertexBuffer;
	if (!Count || V.GetNumVertices() != Count || !V.GetNumTexCoords() || !LOD.IndexBuffer.GetNumIndices()) { return false; }
	const FIndexArrayView Indices = LOD.IndexBuffer.GetArrayView();
	if (Indices.Num() == 0) { return false; }

	Sheet = Definition.SheetIndex;
	FBox2D Bounds(ForceInit);
	Vertices.Reserve(Count);
	for (uint32 i = 0; i < Count; ++i)
	{
		FVertex& Out = Vertices.AddDefaulted_GetRef();
		Out.P = Local.TransformPosition(FVector(Buffers.PositionVertexBuffer.VertexPosition(i)));
		if (Out.P.ContainsNaN() || Out.P.GetAbsMax() > 1000000.0) { return false; }
		Bounds += FVector2D(Out.P.X, Out.P.Z);
		Out.Normal = FVector3f(Local.TransformVectorNoScale(FVector(V.VertexTangentZ(i)) / Local.GetScale3D()).GetSafeNormal());
		Out.Tangent = FVector3f(Local.TransformVector(FVector(V.VertexTangentX(i))).GetSafeNormal());
		Out.Bitangent = FVector3f(Local.TransformVector(FVector(V.VertexTangentY(i))).GetSafeNormal());
		Out.UV = V.GetVertexUV(i, 0);
		Out.Color = FVector4f(1, 1, 1, 1);
		if (Buffers.ColorVertexBuffer.GetNumVertices() == Count)
		{
			const FColor C = Buffers.ColorVertexBuffer.VertexColor(i);
			Out.Color = FVector4f(C.R, C.G, C.B, C.A) / 255.f;
		}
	}
	// A one-unit margin keeps vertical faces on a bound in the clipping window.
	constexpr double Units = Spall::Geo::UnitsPerCm;
	Window = {int32(FMath::FloorToInt(Bounds.Min.X * Units)) - 1, int32(FMath::FloorToInt(Bounds.Min.Y * Units)) - 1,
		int32(FMath::CeilToInt(Bounds.Max.X * Units)) + 1, int32(FMath::CeilToInt(Bounds.Max.Y * Units)) + 1};
	for (const FStaticMeshSection& S : LOD.Sections)
	{
		if (int64(S.FirstIndex) + 3LL * S.NumTriangles > Indices.Num()) { return false; }
		for (uint32 t = 0; t < S.NumTriangles; ++t)
		{
			const int32 k = S.FirstIndex + 3 * t;
			FTriangle Tri{int32(Indices[k]), int32(Indices[k + 1]), int32(Indices[k + 2]), S.MaterialIndex};
			if (!Vertices.IsValidIndex(Tri.A) || !Vertices.IsValidIndex(Tri.B) || !Vertices.IsValidIndex(Tri.C)) { return false; }
			if (Local.GetDeterminant() < 0) { Swap(Tri.B, Tri.C); }
			Triangles.Add(Tri);
		}
	}
	return !Triangles.IsEmpty();
}

namespace SpallDecoration
{
	using FVertex = FSpallDecorationSource::FVertex;
	using FLoop = TArray<FVertex, TInlineAllocator<8>>;
	using namespace UE::Geometry;

	FVector2D Project(const FVertex& V) { return FVector2D(V.P.X, V.P.Z); }

	FVertex Interpolate(const FVertex& A, const FVertex& B, double T)
	{
		const float W = float(T);
		return {FMath::Lerp(A.P, B.P, T), FMath::Lerp(A.Normal, B.Normal, W),
			FMath::Lerp(A.Tangent, B.Tangent, W), FMath::Lerp(A.Bitangent, B.Bitangent, W),
			FMath::Lerp(A.UV, B.UV, W), FMath::Lerp(A.Color, B.Color, W)};
	}

	// Clip the original 3D triangle by a vertical plane through a mask edge. No inverse
	// projection: a perpendicular side of a raised sign can project to just a line.
	void ClipEdge(FLoop& Loop, FVector2D A, FVector2D B, bool bShared)
	{
		auto Side = [&](const FVertex& V)
		{
			const double D = FVector2D::CrossProduct(B - A, Project(V) - A);
			return FMath::Abs(D) < 1.e-9 ? 0.0 : D;
		};
		FLoop Next;
		double Prev = Side(Loop.Last());
		bool bCoplanar = true;
		for (int32 i = 0; i < Loop.Num(); ++i)
		{
			const double D = Side(Loop[i]);
			bCoplanar &= D == 0;
			if ((Prev < 0 && D > 0) || (Prev > 0 && D < 0))
			{
				Next.Add(Interpolate(Loop[i ? i - 1 : Loop.Num() - 1], Loop[i], Prev / (Prev - D)));
			}
			if (D >= 0) { Next.Add(Loop[i]); }
			Prev = D;
		}
		// A side on a triangulation diagonal belongs to just one of its two prisms.
		if (bShared && bCoplanar) { Next.Reset(); }
		Loop = MoveTemp(Next);
	}

	void Emit(FDynamicMesh3& Out, const FLoop& Loop, int32 Slot)
	{
		if (Loop.Num() < 3) { return; }
		auto* Attr = Out.Attributes();
		const int32 Base = Out.MaxVertexID();
		for (const FVertex& V : Loop)
		{
			const FVector3f N = V.Normal.GetSafeNormal();
			const FVector3f T = (V.Tangent - N * (V.Tangent | N)).GetSafeNormal();
			const FVector3f B = N ^ T;
			Out.AppendVertex(V.P);
			Attr->PrimaryNormals()->AppendElement(N);
			Attr->PrimaryTangents()->AppendElement(T);
			Attr->PrimaryBiTangents()->AppendElement((B | V.Bitangent) < 0 ? -B : B);
			Attr->PrimaryUV()->AppendElement(V.UV);
			Attr->PrimaryColors()->AppendElement(V.Color);
		}
		for (int32 j = 2; j < Loop.Num(); ++j)
		{
			if (((Loop[j-1].P - Loop[0].P) ^ (Loop[j].P - Loop[0].P)).SizeSquared() < 1.e-16) { continue; }
			const FIndex3i Ids(Base, Base + j - 1, Base + j);
			const int32 Id = Out.AppendTriangle(Ids);
			if (Id < 0) { continue; }
			Attr->PrimaryNormals()->SetTriangle(Id, Ids);
			Attr->PrimaryTangents()->SetTriangle(Id, Ids);
			Attr->PrimaryBiTangents()->SetTriangle(Id, Ids);
			Attr->PrimaryUV()->SetTriangle(Id, Ids);
			Attr->PrimaryColors()->SetTriangle(Id, Ids);
			Attr->GetMaterialID()->SetValue(Id, Slot);
		}
	}
}

UE::Geometry::FDynamicMesh3 FSpallDecorationSource::Clip(const Spall::Geo::FLayerState& State) const
{
	using namespace UE::Geometry;
	using namespace SpallDecoration;
	FDynamicMesh3 Out;
	Out.EnableAttributes();
	Out.Attributes()->EnableTangents();
	Out.Attributes()->EnablePrimaryColors();
	Out.Attributes()->EnableMaterialID();
	const auto Mask = Spall::Geo::ClipToRect(State, Window);
	if (Mask.IsEmpty()) { return Out; }
	if (Mask.Num() == 1 && Mask[0].Holes.IsEmpty() &&
		Spall::Geo::Area(Mask[0]) == int64(Window.X1 - Window.X0) * (Window.Y1 - Window.Y0))
	{
		for (const FTriangle& Tri : Triangles)
		{
			Emit(Out, {Vertices[Tri.A], Vertices[Tri.B], Vertices[Tri.C]}, Tri.Slot);
		}
		return Out;
	}

	auto Ring = [](const Spall::Geo::FRing& R)
	{
		FPolygon2d Poly;
		for (const auto& Pt : R.Pts) { Poly.AppendVertex(FVector2d(Pt.X * 0.01, Pt.Y * 0.01)); }
		return Poly;
	};
	for (const auto& Polygon : Mask)
	{
		FGeneralPolygon2d Shape(Ring(Polygon.Outer));
		for (const auto& Hole : Polygon.Holes) { Shape.AddHole(Ring(Hole), false, false); }
		FDelaunay2 Cutter;
		Cutter.bAutomaticallyFixEdgesToDuplicateVertices = true;
		TArray<FIndex3i> Faces;
		TArray<FVector2d> Pts;
		Cutter.Triangulate(Shape, &Faces, &Pts, true);
		TSet<FIntPoint> Seen;
		for (FIndex3i Face : Faces)
		{
			if (FVector2D::CrossProduct(Pts[Face.B] - Pts[Face.A], Pts[Face.C] - Pts[Face.A]) < 0) { Swap(Face.B, Face.C); }
			bool Shared[3];
			FBox2D Box(ForceInit);
			for (int32 e = 0; e < 3; ++e)
			{
				const int32 I = Face[e], J = Face[(e+1)%3];
				Shared[e] = Seen.Contains(FIntPoint(J, I));
				Seen.Add(FIntPoint(I, J));
				Box += Pts[I];
			}
			for (const FTriangle& Tri : Triangles)
			{
				FBox2D Bounds(ForceInit);
				Bounds += Project(Vertices[Tri.A]);
				Bounds += Project(Vertices[Tri.B]);
				Bounds += Project(Vertices[Tri.C]);
				if (!Box.Intersect(Bounds)) { continue; }
				FLoop Loop{Vertices[Tri.A], Vertices[Tri.B], Vertices[Tri.C]};
				for (int32 e = 0; e < 3 && Loop.Num() >= 3; ++e)
				{
					ClipEdge(Loop, Pts[Face[e]], Pts[Face[(e+1)%3]], Shared[e]);
				}
				Emit(Out, Loop, Tri.Slot);
			}
		}
	}
	return Out;
}

UDynamicMeshComponent* ASpallPanel::GetDecorationComponent(int32 Index) const
{
	return DecorationComponents.IsValidIndex(Index) && IsValid(DecorationComponents[Index]) ? DecorationComponents[Index].Get() : nullptr;
}

void ASpallPanel::CacheDecorations()
{
	for (UDynamicMeshComponent* D : DecorationComponents) { if (IsValid(D)) { D->DestroyComponent(); } }
	DecorationComponents.Reset();
	DecorationSources.Reset();
	if (GetNetMode() == NM_DedicatedServer) { return; }
	DecorationComponents.SetNum(Decorations.Num());
	DecorationSources.SetNum(Decorations.Num());
	for (int32 i = 0; i < Decorations.Num(); ++i)
	{
		const FSpallDecoration& Def = Decorations[i];
		if (!Def.Mesh || !Sheets.IsValidIndex(Def.SheetIndex)) { continue; }
		auto Source = MakeShared<FSpallDecorationSource>();
		if (!Source->Read(Def))
		{
			UE_LOG(LogSpall, Warning, TEXT("%s: decoration %d needs a valid transform and readable LOD 0 with UVs. Enable Allow CPU Access on %s before cooking."),
				*GetName(), i, *Def.Mesh->GetName());
			continue;
		}
		auto* D = NewObject<UDynamicMeshComponent>(this, NAME_None, RF_Transient);
		D->SetupAttachment(Root);
		D->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		D->SetGenerateOverlapEvents(false);
		D->SetCanEverAffectNavigation(false);
		D->SetTangentsType(EDynamicMeshComponentTangentsMode::ExternallyProvided);
		for (int32 Slot = 0; Slot < Def.Mesh->GetStaticMaterials().Num(); ++Slot)
		{
			D->SetMaterial(Slot, Def.MaterialOverrides.IsValidIndex(Slot) && Def.MaterialOverrides[Slot]
				? Def.MaterialOverrides[Slot].Get() : Def.Mesh->GetMaterial(Slot));
		}
		D->RegisterComponent();
		DecorationComponents[i] = D;
		DecorationSources[i] = Source;
	}
}

void ASpallPanel::RefreshDecorations()
{
	WaitForWork();
	CacheDecorations();
	for (int32 i = 0; i < DecorationSources.Num(); ++i)
	{
		if (UDynamicMeshComponent* D = GetDecorationComponent(i))
		{
			const auto& Source = DecorationSources[i];
			D->SetMesh(Source->Clip(Sheets[Source->Sheet].State));
		}
	}
}
