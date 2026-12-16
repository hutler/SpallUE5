#pragma once

// The cut a point hit makes with a material's response: the one place that turns a response row and a hit into a
// geometry request. A panel's job calls it for every layer a hit cuts; the MCP toolset's GetCutOutline calls it to show
// what a row cuts (tasks/optimization_plan.md B6).

#include "CoreMinimal.h"
#include "SpallGeometry.h"
#include "SpallTypes.h"

namespace SpallCuts
{
	/** The geometry core's shape for a response's shape. */
	SPALL_API Spall::Geo::ECutterShape ToGeo(ESpallCutterShape Shape);

	/** A response's custom outline (its cutter's, when the shape is Custom and the cutter usable; else null) and whether it
	 *  takes the response's jaggedness. Game thread (the cutter builds its outline once). */
	SPALL_API TSharedPtr<const TArray<Spall::Geo::FPoint>> Outline(const FSpallResponse& Response, bool& bOutJagged);

	/** The request for a point hit at Pos (panel space) with response R: size from the hit's Size (0 = the row's minimum,
	 *  255 its maximum), aspect, direction, seed, merge radius and tearing. A Custom row cuts Outline (an ellipse when it
	 *  is null) and is torn only when bOutlineJagged. */
	SPALL_API Spall::Geo::FCutRequest PointRequest(const FSpallResponse& R, const TSharedPtr<const TArray<Spall::Geo::FPoint>>& Outline,
		bool bOutlineJagged, Spall::Geo::FPoint Pos, uint8 Size, uint8 Dir, uint32 Seed);
}
