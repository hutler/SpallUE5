#pragma once

// The integer polygon core (SPEC-spall-geometry.md). No UObjects, no world, no floats in any state: every coordinate is
// a whole number of tenths of a millimetre, so the same events give the same bytes on every machine. The only engine
// call that does real geometry is Clipper2 through GeometryAlgorithms, wrapped in SpallEngineBridge.cpp, and every
// result is snapped back onto the grid before anything else sees it.

#include "CoreMinimal.h"

namespace Spall::Geo
{
	using FCoord = int32;                       // 0.1 mm. A 300 m panel is 3,000,000 units; areas are int64.
	constexpr FCoord UnitsPerCm = 100;
	constexpr FCoord TouchTolerance = 10;       // 1 mm: "touches an anchored edge"
	constexpr FCoord MinHoldContact = 300;      // 3 cm of a piece's outline on a held edge holds it up
	constexpr int64 MinHoldSupportArea = 40000; // 4 cm^2 of a piece resting on an intact member holds it up

	struct FPoint
	{
		FCoord X = 0;
		FCoord Y = 0;
		bool operator==(const FPoint& O) const { return X == O.X && Y == O.Y; }
		bool operator!=(const FPoint& O) const { return !(*this == O); }
	};

	/** A closed ring (the last point joins the first). Outer rings run counter-clockwise, holes clockwise. */
	struct FRing
	{
		TArray<FPoint> Pts;
	};

	struct FPolygon
	{
		FRing Outer;
		TArray<FRing> Holes;
	};

	struct FRect
	{
		FCoord X0 = 0, Y0 = 0, X1 = 0, Y1 = 0;
	};

	/** One sheet layer: pairwise disjoint components in canonical order (see Canonicalize). */
	struct FLayerState
	{
		TArray<FPolygon> Components;
	};

	/** A held stretch of the panel's boundary (a pillar, the floor, a ceiling): a component lying along it for MinHoldContact stays. */
	struct FSegment
	{
		FPoint A;
		FPoint B;
	};

	/** Support members: strips across the panel at FirstCenter + i * Spacing (vertical strips when bAlongV). */
	struct FSupportLayout
	{
		FCoord FirstCenter = 0;
		FCoord Spacing = 4000;
		FCoord Width = 400;
		int32 Count = 0;
		bool bAlongV = true;
	};

	enum class ECutterShape : uint8 { Ellipse, Rect, Splinter, Radial, Custom };

	/** A custom cutter's outline (tasks/optimization_plan.md B3): one simple ring in per mille of the hole's size - X along
	 *  the shot's direction (1000 = Size), Y across it (1000 = Size / aspect), as the Rect's corners are. */
	constexpr int32 CustomUnit = 1000;
	constexpr int32 MaxCustomPoints = 64;
	constexpr int32 MinCustomEdge = 10;            // per mille: no edge shorter than 1% of the size

	/** Integer panel-space grid. A zero repeat keeps the original cutter. */
	struct FCutPattern
	{
		FCoord Repeat = 0;
		FPoint Origin;
		int32 Columns = 1;
		int32 Rows = 1;
		bool bStagger = false;
	};

	struct FCutRequest
	{
		ECutterShape Shape = ECutterShape::Ellipse;
		TSharedPtr<const TArray<FPoint>> Custom;    // Custom: the cutter's points (CustomProblems() empty); null: an ellipse
		FPoint Pos;                     // centre, panel space
		FCoord Size = 0;                // Ellipse/Radial: radius; Rect/Splinter: half-length along Dir
		uint16 Aspect16 = 16;           // length/width x 16 for Rect and Splinter (16 = round)
		uint8 Dir = 0;                  // 0..255 turns
		uint32 Seed = 0;                // drives Splinter jitter and ragged edges
		uint16 Jag = 0;                 // Ellipse/Radial: per mille of raggedness (0 = a clean polygon, 600 = very torn)
		FCutPattern Pattern;
		FCoord MergeRadius = 0;         // 0 disables the merge rule
	};

	struct FCutOutcome
	{
		bool bChanged = false;
		TArray<FPolygon> CutAway;       // cutter intersected with the layer before the cut: material pulverised (debris)
		TArray<FPolygon> Dropped;       // components that lost every anchor and support after the cut (debris, bigger)
		int64 WebArea = 0;              // area removed by the merge rule (units^2)
	};

	// ---- Building states ----------------------------------------------------------------------------------------

	SPALL_API FRect PanelRect(FCoord Width, FCoord Height);
	SPALL_API FRing RectRing(const FRect& Rect);                           // counter-clockwise
	/** The untouched layer: the outline minus the authored openings (doors, windows), canonical. */
	SPALL_API FLayerState Pristine(const FRing& Outline, TArrayView<const FRing> Openings = {});
	SPALL_API FLayerState Pristine(const FRect& Rect);
	/** The four sides of a rectangular panel, those that are anchored. */
	SPALL_API TArray<FSegment> RectAnchors(const FRect& Rect, bool bMinU, bool bMaxU, bool bMinV, bool bMaxV);

	// ---- Cutting ------------------------------------------------------------------------------------------------

	SPALL_API FPolygon MakeCutter(const FCutRequest& Request);        // deterministic: the Q15 table, never <cmath>
	/** What is wrong with a custom outline (empty = usable): 3 to MaxCustomPoints points within +-CustomUnit, no edge under
	 *  MinCustomEdge, an area, no crossing or touching edges; jagged ones must also wind once around the origin with every
	 *  edge turning the same way (so scaling each point from the origin can never make them cross). Integers only. */
	SPALL_API TArray<FString> CustomProblems(TArrayView<const FPoint> Points, bool bJagged);
	/** Applies one cut. Pristine is the layer's untouched state (outline minus openings): the merge rule fills gaps
	 *  between what has been cut away from it, and never touches the outline itself. */
	/** ApplyCut hands the engine only the holes near the cut and puts the rest back (results are identical; Spall.Geometry.
	 *  Cut.FarHolesSetAsideChangeNothing compares). Off: every engine call sees the whole layer (that test only). */
	SPALL_API extern bool GSetAsideFarHoles;

	SPALL_API FCutOutcome ApplyCut(FLayerState& State, const FLayerState& Pristine, const FCutRequest& Request,
		TArrayView<const FSegment> Anchors, TArrayView<const FRect> IntactSupports, FCoord SimplifyTolerance = 5,
		int32 MaxVertices = 4000, FPolygon* OutCutter = nullptr);
	/** Removes the component containing At (glass). */
	SPALL_API FCutOutcome Shatter(FLayerState& State, FPoint At);
	/** Removes the components that touch no anchor and overlap no intact support; returns them. */
	SPALL_API TArray<FPolygon> Prune(FLayerState& State, TArrayView<const FSegment> Anchors, TArrayView<const FRect> IntactSupports);
	/** Length (units) of the outer ring lying on anchors: both ends of an edge within TouchTolerance of the anchor's line,
	 *  counted over the anchor only. A corner or a crossing edge is zero. Prune keeps a piece at MinHoldContact or more. */
	SPALL_API double AnchoredLength(const FPolygon& Polygon, TArrayView<const FSegment> Anchors);
	/** Area (units^2) of the polygon lying over intact members. Prune keeps a piece at MinHoldSupportArea or more. */
	SPALL_API double SupportedArea(const FPolygon& Polygon, TArrayView<const FRect> IntactSupports);
	/** Douglas-Peucker per ring; a ring that would fall under 3 points is kept as it was. */
	SPALL_API void Simplify(FLayerState& State, FCoord Tolerance);

	// ---- Supports -----------------------------------------------------------------------------------------------

	SPALL_API TArray<FRect> MemberRects(const FSupportLayout& Layout, const FRect& Bounds);
	/** Indices of the members whose strip the cutter overlaps with a positive area. */
	SPALL_API TArray<int32> MembersUnder(const FPolygon& Cutter, const FSupportLayout& Layout, const FRect& Bounds);

	// ---- Queries ------------------------------------------------------------------------------------------------

	SPALL_API int64 Area2(const FRing& Ring);                         // twice the signed area (shoelace, int64)
	SPALL_API int64 Area(const FPolygon& Polygon);                    // outer minus holes, >= 0
	SPALL_API int64 Area(const FLayerState& State);
	SPALL_API int32 VertexCount(const FLayerState& State);
	SPALL_API bool Contains(const FPolygon& Polygon, FPoint P);       // inside the outer and in no hole (boundary counts as inside)
	SPALL_API bool Contains(const FLayerState& State, FPoint P, int32* OutComponent = nullptr);
	SPALL_API FRect Bounds(const FRing& Ring);
	/** Orientation, at least 3 points per ring, no consecutive duplicates, holes inside their outer's bounds. */
	SPALL_API bool Validate(const FLayerState& State, FString* Why = nullptr);
	SPALL_API bool Validate(const FPolygon& Polygon, FString* Why = nullptr);

	/** Counter-clockwise convex hull (monotone chain, int64 cross products: exact). Collinear points are dropped. */
	SPALL_API FRing ConvexHull(TArray<FPoint> Points);
	/** Smallest distance between two rings' boundaries (0 when they cross), in units. A predicate: doubles. */
	SPALL_API double RingDistance(const FRing& A, const FRing& B);

	/** Area covered by exactly one of the two states (units^2): how far apart two layers really are. */
	SPALL_API int64 SymmetricDifferenceArea(const FLayerState& A, const FLayerState& B);

	/** The region covered by exactly one of the two states: where a change happened (the panel rebuilds tiles under it). */
	SPALL_API TArray<FPolygon> SymmetricDifference(const FLayerState& A, const FLayerState& B);

	/** Where a panel is open all the way through: its outline (openings included) minus everything that blocks (every
	 *  sheet, and the intact members' pieces). */
	SPALL_API TArray<FPolygon> ThroughOpenings(const FLayerState& Outline, TArrayView<const FLayerState> Blocking);

	/** The parts of a state inside a rectangle, canonical (where a support member really runs: not through a door). */
	SPALL_API TArray<FPolygon> ClipToRect(const FLayerState& State, const FRect& Rect);

	/** Rotates every ring to start at its smallest (X, Y), forces outer CCW and holes CW, sorts holes and components. */
	SPALL_API void Canonicalize(FLayerState& State);
	/** CityHash64 over the canonical bytes. Two states with the same hash are the same polygons. */
	SPALL_API uint64 Hash(const FLayerState& State);

	// ---- Determinism helpers ------------------------------------------------------------------------------------

	namespace Trig
	{
		SPALL_API int16 Sin256(uint8 Angle);                         // Q15
		inline int16 Cos256(uint8 Angle) { return Sin256(uint8(Angle + 64)); }
		SPALL_API int64 TableChecksum();                              // sum of k * Sin256(k), compared with the generator's
	}

	/** Integer division rounded half away from zero (the one rounding rule every machine applies). Written without
	 *  magnitudes on purpose: MSVC 14.44.35207 at /O2 dropped the sign of the old form (abs both, divide, negate back)
	 *  once it was inlined into a loop, returning +116 for -3804800 / 32767 (tasks/optimization_plan.md B3, found by
	 *  Spall.Geometry.RoundDivKeepsItsSignInLoops; a standalone repro failed the same way). This form compiles right. */
	inline int64 RoundDiv(int64 Num, int64 Den)
	{
		if (Den < 0) { Num = -Num; Den = -Den; }
		const int64 Half = Den / 2;
		return Num >= 0 ? (Num + Half) / Den : (Num - Half) / Den;  // C++ division truncates toward zero
	}

	/** xorshift32 with a fixed draw order: the Splinter jitter. */
	struct FXorShift
	{
		uint32 State;
		explicit FXorShift(uint32 Seed) : State(Seed ? Seed : 0x9E3779B9u) {}
		uint32 Next() { State ^= State << 13; State ^= State >> 17; State ^= State << 5; return State; }
	};
}
