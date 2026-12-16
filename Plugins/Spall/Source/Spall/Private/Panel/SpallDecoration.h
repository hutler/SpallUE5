#pragma once

#include "CoreMinimal.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "SpallGeometry.h"

struct FSpallDecoration;
struct FSpallDecorationSource
{
	struct FVertex
	{
		FVector P;
		FVector3f Normal, Tangent, Bitangent;
		FVector2f UV;
		FVector4f Color;
	};
	struct FTriangle
	{
		int32 A, B, C, Slot;
	};
	int32 Sheet = 0;
	TArray<FVertex> Vertices;
	TArray<FTriangle> Triangles;
	Spall::Geo::FRect Window;

	/** Copy render buffers once on the game thread. Clip only reads this immutable snapshot. */
	bool Read(const FSpallDecoration& Definition);
	UE::Geometry::FDynamicMesh3 Clip(const Spall::Geo::FLayerState& State) const;
};
