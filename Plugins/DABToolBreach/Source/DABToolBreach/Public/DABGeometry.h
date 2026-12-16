#pragma once

#include "CoreMinimal.h"
#include "DABTypes.h"

class UDynamicMesh;

/** A pillar as the wall maths sees it: an upright box. Lengths in cm, angles in degrees. */
struct DABTOOLBREACH_API FDABPillarFootprint
{
	FVector2D Center = FVector2D::ZeroVector;
	double YawDegrees = 0.0;
	/** Half the pillar's Width (its local X). */
	double HalfX = 15.0;
	/** Half the pillar's Length (its local Y). */
	double HalfY = 15.0;
	/** Bottom of the floor buffer. */
	double BaseZ = 0.0;
	/** Top of the ceiling buffer. */
	double TopZ = 320.0;
	/** Interior floor (top of the floor buffer). */
	double FloorZ = 10.0;
	/** Interior ceiling (bottom of the ceiling buffer). */
	double CeilingZ = 310.0;
};

struct DABTOOLBREACH_API FDABWallInput
{
	FDABPillarFootprint A;
	FDABPillarFootprint B;
	double Thickness = 20.0;
	EDABWallAlignment Alignment = EDABWallAlignment::Centre;
	bool bFlipSides = false;
};

/**
 * Where a wall goes. Its local frame: origin on the A -> B centreline midpoint at the lower of the two pillar
 * bases, X along A -> B, Y to the right of that (UE is left-handed), Z up. The Outer face is the LEFT side
 * walking from A to B, which is local -Y, unless the wall is flipped. Each end of the wall goes from its own
 * pillar's base to its top, straight between them: between pillars of different heights the wall slopes
 * (owner, 2026-10-22).
 */
struct DABTOOLBREACH_API FDABWallLayout
{
	bool bValid = false;
	/** The wall actor's world transform. */
	FTransform Transform = FTransform::Identity;
	/** Local X of the end caps at A and at B. */
	double XStart = 0.0;
	double XEnd = 0.0;
	/** Local Y of the wall's two faces. */
	double YMin = 0.0;
	double YMax = 0.0;
	/** Local Z extent from 0: the higher of the two pillar tops. */
	double Height = 0.0;
	/** Local Z of the bottom and top edges at the pillar centres (local X -HalfSpan at A, +HalfSpan at B). */
	double BottomA = 0.0;
	double BottomB = 0.0;
	double TopA = 0.0;
	double TopB = 0.0;
	double HalfSpan = 0.0;
	/** Local Y direction of the Outer face: -1 or +1. */
	double OuterSign = -1.0;
	/** Local Z of the interior floor and ceiling where both pillars share them. Openings live between them, which keeps them
	 *  inside a sloped wall too (its edges never come inside that span). */
	double FloorZ = 0.0;
	double CeilingZ = 0.0;
	/** Local X where the wall comes out of each pillar's face (the later of its two sides): the visible span. */
	double VisibleStart = 0.0;
	double VisibleEnd = 0.0;
	/** World XY corners of the end caps: [0],[1] at A, [2],[3] at B. */
	FVector2D EndCapCorners[4];
	/** Human-readable problems; a valid layout can still carry warnings. */
	TArray<FString> Warnings;

	double GetLength() const { return XEnd - XStart; }
	double GetVisibleMid() const { return 0.5 * (VisibleStart + VisibleEnd); }

	/** Local Z of the bottom and top edges at local X (straight from pillar A's centre to pillar B's). */
	double BottomAt(double X) const { return FMath::Lerp(BottomA, BottomB, SpanFraction(X)); }
	double TopAt(double X) const { return FMath::Lerp(TopA, TopB, SpanFraction(X)); }

	/** The two pillars differ in base or top: the wall's edges are not level. */
	bool IsSloped() const { return !FMath::IsNearlyEqual(BottomA, BottomB, 1e-6) || !FMath::IsNearlyEqual(TopA, TopB, 1e-6); }

private:
	double SpanFraction(double X) const { return HalfSpan > 0.0 ? (X + HalfSpan) / (2.0 * HalfSpan) : 0.5; }
};

/** One door or window opening as the maths sees it. Lengths in cm. */
struct DABTOOLBREACH_API FDABOpeningInput
{
	bool bEnabled = false;
	double Width = 90.0;
	double Height = 210.0;
	/** Opening centre from the middle of the wall's visible span, + towards pillar B. */
	double HorizontalOffset = 0.0;
	/** Opening bottom above the interior floor. */
	double Sill = 0.0;
	/** Doors get a three-sided frame; windows and others four sides. */
	EDABInsertionKind Kind = EDABInsertionKind::Door;
	EDABFrameMode FrameMode = EDABFrameMode::None;
	double FrameWidth = 5.0;
	double FrameExtraDepth = 2.0;
};

/** Where an opening ends up after clamping, in the wall's local frame. */
struct DABTOOLBREACH_API FDABOpeningLayout
{
	bool bValid = false;
	/** Clamped values: these are what the geometry uses. */
	double Width = 0.0;
	double Height = 0.0;
	double HorizontalOffset = 0.0;
	double Sill = 0.0;
	/** Local X of the opening centre and local Z of its bottom. */
	double CentreX = 0.0;
	double BottomZ = 0.0;
	/** Centre of the wall's thickness (local Y). */
	double CentreY = 0.0;
	/** The box subtracted from the wall (the frame's outer outline when there is a procedural frame). */
	FBox Cutter = FBox(ForceInit);
	/** Procedural frame pieces, appended to the wall mesh on the Frame slot. */
	TArray<FBox> FramePieces;
	TArray<FString> Warnings;

	/** Local position of the opening's bottom centre (where insertion actors and frame meshes go). */
	FVector GetBottomCentre() const { return FVector(CentreX, CentreY, BottomZ); }
	/** Local position of the opening's centre (where the drag handle sits). */
	FVector GetCentre() const { return FVector(CentreX, CentreY, BottomZ + 0.5 * Height); }
};

/**
 * Pure mesh generation for DAB elements: numbers in, a UDynamicMesh out, no actors and no world, so the
 * automation tests can check every shape exactly. Lengths in centimetres.
 */
namespace DABGeometry
{
	/** How far a wall's end cap sits inside its pillar, past the face. Not a setting: it only hides the seam. */
	inline constexpr double PillarOverlap = 2.0;

	/**
	 * Replaces the mesh with a pillar: a box Width (X) by Length (Y) by Height (Z), origin at the centre
	 * of its base, one polygroup per face, every triangle on material slot 0, UVs box-projected so one UV
	 * unit covers UVTileSize cm.
	 */
	DABTOOLBREACH_API void BuildColumn(UDynamicMesh& Mesh, float Width, float Length, float Height, float UVTileSize = 100.f);

	/** Places a wall between two pillars (PLAN.md 3.2). Never fails silently: problems go in Warnings. */
	DABTOOLBREACH_API FDABWallLayout ComputeWallLayout(const FDABWallInput& Input);

	/**
	 * Replaces the mesh with the wall box in its local frame. Material slots: 0 Outer face, 1 Inner face,
	 * 2 Edge (ends, top, bottom). UVs box-projected at UVTileSize. An invalid layout gives an empty mesh.
	 */
	DABTOOLBREACH_API void BuildWall(UDynamicMesh& Mesh, const FDABWallLayout& Layout, float UVTileSize = 100.f);

	/** Gap kept between an opening (with its frame) and the visible pillar faces, cm. */
	inline constexpr double OpeningMargin = 1.0;

	/**
	 * Clamps an opening into the wall (PLAN.md 3.2): inside the visible span with OpeningMargin to each pillar,
	 * between the interior floor and ceiling, frame included. Every clamp adds a warning; nothing is rejected
	 * silently. A disabled opening, or one that cannot fit at all, is invalid.
	 */
	DABTOOLBREACH_API FDABOpeningLayout ComputeOpening(const FDABWallLayout& Wall, const FDABOpeningInput& Input);

	/**
	 * BuildWall plus an opening: the cutter (slot 3 faces become the reveal) is subtracted with a mesh boolean
	 * and the procedural frame pieces are appended on slot 4. Opening may be null or invalid: plain wall.
	 */
	DABTOOLBREACH_API void BuildWall(UDynamicMesh& Mesh, const FDABWallLayout& Layout, const FDABOpeningLayout* Opening, float UVTileSize = 100.f);

	/**
	 * A room's floor outline: the loop of pillar centres (counter-clockwise) with each edge moved inwards by
	 * InsetPerEdge[i] (edge i runs from Loop[i] to Loop[i+1]), so it follows the walls' room-facing faces.
	 * Corners are where neighbouring inset edges meet; a straight run whose two walls differ in thickness gets
	 * a small step. Invalid (with a warning) when the walls leave no room. Kept for room volumes inside the
	 * walls (PLAN.md I-15); nothing uses it yet.
	 */
	struct DABTOOLBREACH_API FRoomPolygon
	{
		bool bValid = false;
		TArray<FVector2D> Points;
		/** cm^2 */
		double Area = 0.0;
		TArray<FString> Warnings;
	};
	DABTOOLBREACH_API FRoomPolygon ComputeRoomPolygon(const TArray<FVector2D>& Loop, const TArray<double>& InsetPerEdge);

	/** Whether a world XY point lies inside the pillar's footprint (with a tolerance in cm). */
	DABTOOLBREACH_API bool IsInsideFootprint(const FDABPillarFootprint& Pillar, const FVector2D& WorldXY, double Tolerance = 1e-3);
}
