#pragma once

#include "CoreMinimal.h"

/** One room: a bounded face of the pillar graph, nodes in counter-clockwise order (positive area in X/Y). */
struct DABTOOLBREACH_API FDABGraphFace
{
	TArray<int32> Nodes;
	/** Shoelace area of the pillar-centre polygon, cm^2 (always > 0 for a face). */
	double Area = 0.0;
};

struct DABTOOLBREACH_API FDABGraphResult
{
	TArray<FDABGraphFace> Faces;
	/** Pairs of edge indices (into the input) whose links cross or overlap; their components get no rooms. */
	TArray<FIntPoint> Crossings;
	/** Nodes that a room walk passes twice (a wall bridging into a room): those faces are skipped. */
	TArray<int32> SkippedFaceNodes;
};

/**
 * Rooms from the pillar link graph (PLAN.md 3.3): pure maths, no actors. Pillars are points, links are
 * straight segments. A connected group of links that crosses itself is not planar and gets no rooms; dead-end
 * links (a wall sticking out of a room, or into it) are pruned first so they never make a room. A link between
 * two pillars on the same spot (one stacked on the other) has no wall and is left out.
 */
namespace DABGraph
{
	/** All links at one height (a single floor). */
	DABTOOLBREACH_API FDABGraphResult FindRooms(const TArray<FVector2D>& Points, const TArray<FIntPoint>& Edges);

	/**
	 * Links with the height span of the wall between their pillars (X = bottom, Y = top, cm), one per edge. Links
	 * conflict only where their spans overlap by 1 cm or more, so a floor standing on the one below crosses nothing
	 * there; a link whose span is under 1 cm has no wall and is left out.
	 */
	DABTOOLBREACH_API FDABGraphResult FindRooms(const TArray<FVector2D>& Points, const TArray<FIntPoint>& Edges, const TArray<FVector2D>& EdgeSpans);

	/** Shoelace signed area: > 0 for counter-clockwise in X/Y. */
	DABTOOLBREACH_API double SignedArea(const TArray<FVector2D>& Polygon);

	/** How many of the faces walk the undirected edge (A, B): 2 means the wall between them is a partition. */
	DABTOOLBREACH_API int32 CountFacesWithEdge(const TArray<FDABGraphFace>& Faces, int32 A, int32 B);
}
