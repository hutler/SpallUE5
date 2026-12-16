// The one place Spall hands polygons to the engine: Clipper2 through GeometryAlgorithms. Inputs go in as integer-valued
// doubles (no scaling of ours); the wrapper normalises to the inputs' bounds before converting to int64, so its doubles
// come back with tiny noise, and FromEngine snaps every coordinate back onto the 0.1 mm grid. Nothing outside this file
// sees an engine polygon.

#include "SpallGeometry.h"

#include "Curve/GeneralPolygon2.h"
#include "Curve/PolygonIntersectionUtils.h"
#include "Curve/PolygonOffsetUtils.h"
#include "Hash/CityHash.h"

namespace Spall::Geo
{
	bool GSetAsideFarHoles = true;

	namespace
	{
		using UE::Geometry::FGeneralPolygon2d;
		using UE::Geometry::FPolygon2d;

		FPolygon2d ToEngine(const FRing& Ring)
		{
			FPolygon2d Out;
			for (const FPoint& P : Ring.Pts) { Out.AppendVertex(FVector2d(P.X, P.Y)); }
			return Out;
		}

		FGeneralPolygon2d ToEngine(const FPolygon& Polygon)
		{
			FGeneralPolygon2d Out(ToEngine(Polygon.Outer));
			for (const FRing& Hole : Polygon.Holes) { Out.AddHole(ToEngine(Hole), false, false); }
			return Out;
		}

		TArray<FGeneralPolygon2d> ToEngine(const TArray<FPolygon>& Polygons)
		{
			TArray<FGeneralPolygon2d> Out;
			for (const FPolygon& P : Polygons) { Out.Add(ToEngine(P)); }
			return Out;
		}

		FRing FromEngine(const FPolygon2d& Polygon)
		{
			FRing Ring;
			for (const FVector2d& V : Polygon.GetVertices())
			{
				Ring.Pts.Add(FPoint{FCoord(FMath::RoundHalfFromZero(V.X)), FCoord(FMath::RoundHalfFromZero(V.Y))});
			}
			return Ring;
		}

		FRect Grown(const FRect& R, FCoord By) { return FRect{R.X0 - By, R.Y0 - By, R.X1 + By, R.Y1 + By}; }

		/** Takes out of each component the holes whose bounds miss Window: nothing done inside Window can change them, and
		 *  the engine's cost grows with every ring it is given (at 200 holes four whole-layer calls were 84% of a cut).
		 *  Its rescaling depends only on the outer rings' bounds, so the rings it does get come back the same. */
		TArray<FRing> SetAsideFarHoles(TArray<FPolygon>& Components, const FRect& Window)
		{
			TArray<FRing> Far;
			if (!GSetAsideFarHoles) { return Far; }
			for (FPolygon& P : Components)
			{
				for (int32 h = P.Holes.Num() - 1; h >= 0; --h)
				{
					const FRect B = Bounds(P.Holes[h]);
					if (B.X1 < Window.X0 || B.X0 > Window.X1 || B.Y1 < Window.Y0 || B.Y0 > Window.Y1)
					{
						Far.Add(MoveTemp(P.Holes[h]));
						P.Holes.RemoveAt(h);
					}
				}
			}
			return Far;
		}

		/** Puts set-aside holes back, each into the component whose material holds it (a cut far away cannot split a hole
		 *  from its component, only the component around it). Outer rings decide: of the components whose outer ring holds
		 *  the hole, the owner is the innermost (an island sits in a bigger piece's hole, never in its material). Testing
		 *  every hole of every component instead made this quadratic in the hole count. */
		void PutBackHoles(TArray<FPolygon>& Components, TArray<FRing>& Far)
		{
			if (Far.Num() == 0 || Components.Num() == 0) { return; }
			if (Components.Num() == 1)
			{
				for (FRing& H : Far) { Components[0].Holes.Add(MoveTemp(H)); }
				return;
			}
			TArray<int64> OuterArea;
			for (const FPolygon& P : Components) { OuterArea.Add(FMath::Abs(Area2(P.Outer))); }
			for (FRing& H : Far)
			{
				int32 Owner = INDEX_NONE;
				for (int32 c = 0; c < Components.Num(); ++c)
				{
					if (Contains(FPolygon{Components[c].Outer, {}}, H.Pts[0]) && (Owner == INDEX_NONE || OuterArea[c] < OuterArea[Owner])) { Owner = c; }
				}
				if (Owner != INDEX_NONE) { Components[Owner].Holes.Add(MoveTemp(H)); }
			}
		}

		TArray<FPolygon> FromEngine(const TArray<FGeneralPolygon2d>& Polygons)
		{
			FLayerState State;
			for (const FGeneralPolygon2d& G : Polygons)
			{
				FPolygon P;
				P.Outer = FromEngine(G.GetOuter());
				for (const FPolygon2d& H : G.GetHoles()) { P.Holes.Add(FromEngine(H)); }
				State.Components.Add(MoveTemp(P));
			}
			Canonicalize(State);  // drops rings that snapping left with fewer than 3 points or no area
			return MoveTemp(State.Components);
		}
	}

	FLayerState Pristine(const FRing& Outline, TArrayView<const FRing> Openings)
	{
		FLayerState State;
		FPolygon Whole;
		Whole.Outer = Outline;
		if (Openings.Num() == 0)
		{
			State.Components.Add(Whole);
			Canonicalize(State);
			return State;
		}
		// Orient the outline first: the engine's fill rule wants consistent windings.
		FLayerState Tmp;
		Tmp.Components.Add(Whole);
		Canonicalize(Tmp);
		TArray<FGeneralPolygon2d> Neg;
		for (const FRing& O : Openings)
		{
			FLayerState Hole;
			Hole.Components.Add(FPolygon{O, {}});
			Canonicalize(Hole);
			if (Hole.Components.Num() > 0) { Neg.Add(ToEngine(Hole.Components[0])); }
		}
		TArray<FGeneralPolygon2d> Result;
		UE::Geometry::PolygonsDifference(ToEngine(Tmp.Components), Neg, Result);
		State.Components = FromEngine(Result);
		return State;
	}

	TArray<FPolygon> ClipToRect(const FLayerState& State, const FRect& Rect)
	{
		if (State.Components.Num() == 0 || Rect.X1 <= Rect.X0 || Rect.Y1 <= Rect.Y0) { return {}; }
		// A hole wholly outside the rectangle cannot reach the result (a tile of a damaged sheet holds a few of its holes).
		TArray<FPolygon> Near = State.Components;
		SetAsideFarHoles(Near, Rect);
		TArray<FGeneralPolygon2d> Out;
		UE::Geometry::PolygonsIntersection(ToEngine(Near), {ToEngine(FPolygon{RectRing(Rect), {}})}, Out);
		return FromEngine(Out);
	}

	TArray<FPolygon> ThroughOpenings(const FLayerState& Outline, TArrayView<const FLayerState> Blocking)
	{
		// One polygon at a time. Seven member strips flush with the panel's top and bottom edges, subtracted in one call,
		// cut only the first: the opening ran straight through the other six (a metal-joisted floor came out passable;
		// Spall.Geometry.ThroughOpenings.MembersSplitTheOpening). Each strip on its own, or overhanging the edges, cuts
		// right. Many clip polygons sharing a collinear edge with the subject go wrong somewhere in the engine's Clipper2
		// path (the wrapper's rescaling or the library: not narrowed down). ApplyCut subtracts one cutter at a time.
		TArray<FGeneralPolygon2d> Open = ToEngine(Outline.Components);
		for (const FLayerState& S : Blocking)
		{
			for (const FPolygon& P : S.Components)
			{
				if (Open.Num() == 0) { break; }
				TArray<FGeneralPolygon2d> Next;
				UE::Geometry::PolygonsDifference(Open, {ToEngine(P)}, Next);
				Open = MoveTemp(Next);
			}
		}
		return FromEngine(Open);
	}

	TArray<FPolygon> SymmetricDifference(const FLayerState& A, const FLayerState& B)
	{
		if (A.Components.Num() == 0 && B.Components.Num() == 0) { return {}; }
		// A hole both states share is in neither; filled in, it is in both: either way not in the result. So leave the
		// shared holes out (one change touches a few of a damaged sheet's many holes). Rings are compared point for point.
		TArray<FPolygon> AA = A.Components, BB = B.Components;
		if (GSetAsideFarHoles)
		{
			auto Key = [](const FRing& R) { return CityHash64(reinterpret_cast<const char*>(R.Pts.GetData()), uint32(R.Pts.Num() * sizeof(FPoint))); };
			TMultiMap<uint64, const FRing*> InA;
			for (const FPolygon& P : A.Components) { for (const FRing& H : P.Holes) { InA.Add(Key(H), &H); } }
			TSet<const FRing*> Shared;
			TArray<const FRing*> Same;
			for (const FPolygon& P : B.Components)
			{
				for (const FRing& H : P.Holes)
				{
					Same.Reset();
					InA.MultiFind(Key(H), Same);
					for (const FRing* C : Same)
					{
						if (!Shared.Contains(C) && C->Pts == H.Pts) { Shared.Add(C); Shared.Add(&H); break; }
					}
				}
			}
			auto Strip = [&Shared](const TArray<FPolygon>& From)
			{
				TArray<FPolygon> Out;
				for (const FPolygon& P : From)
				{
					FPolygon& Q = Out.AddDefaulted_GetRef();
					Q.Outer = P.Outer;
					for (const FRing& H : P.Holes) { if (!Shared.Contains(&H)) { Q.Holes.Add(H); } }
				}
				return Out;
			};
			AA = Strip(A.Components);
			BB = Strip(B.Components);
		}
		TArray<FGeneralPolygon2d> Xor;
		UE::Geometry::PolygonsExclusiveOr(ToEngine(AA), ToEngine(BB), Xor);
		return FromEngine(Xor);
	}

	int64 SymmetricDifferenceArea(const FLayerState& A, const FLayerState& B)
	{
		int64 Total = 0;
		for (const FPolygon& P : SymmetricDifference(A, B)) { Total += Area(P); }
		return Total;
	}

	// The procedural silhouette is generated in SpallCutters.cpp. Project each connected
	// strip independently, so a concave outline cannot fill a gap between its arms.
	FPolygon MakeUnalignedCutter(const FCutRequest& Q);

	FPolygon MakeCutter(const FCutRequest& Request)
	{
		FPolygon Raw = MakeUnalignedCutter(Request);
		const FCutPattern& Grid = Request.Pattern;
		if (Grid.Repeat <= 0 || Grid.Columns < 1 || Grid.Rows < 1 || Grid.Columns > 128 || Grid.Rows > 128
			|| Grid.Repeat < FMath::Max(Grid.Columns, Grid.Rows) * UnitsPerCm || Raw.Outer.Pts.Num() < 3) { return Raw; }

		// Floor division also for negative coordinates. Compute edges from their absolute
		// index, never by adding a rounded cell width (which drifts over multiple repeats).
		auto FloorRatio = [](int64 N, int64 D) { return N / D - (N % D < 0 ? 1 : 0); };
		struct FAxis
		{
			int32 Origin, Count, HalfShift;
		};
		auto Edge = [&](FAxis Axis, int64 I)
		{
			return FCoord(Axis.Origin + FloorRatio((2 * I + Axis.HalfShift) * Grid.Repeat + Axis.Count, 2 * Axis.Count));
		};
		auto Cell = [&](FAxis Axis, int64 Coord)
		{
			return FloorRatio((Coord - Axis.Origin + 1) * (2 * Axis.Count) - Axis.Count - 1
				- int64(Axis.HalfShift) * Grid.Repeat, 2LL * Grid.Repeat);
		};
		const FRect B = Bounds(Raw.Outer);
		const FAxis Y{Grid.Origin.Y, Grid.Rows, 0};
		const int64 First = Cell(Y, B.Y0), Last = Cell(Y, int64(B.Y1) - 1);
		if (Last - First >= 512) { return Raw; } // bound work on unusually large or invalid events
		FLayerState Shape;
		Shape.Components.Add(Raw);
		TArray<FGeneralPolygon2d> Strips;
		for (int64 Row = First; Row <= Last; ++Row)
		{
			const FAxis X{Grid.Origin.X, Grid.Columns, Grid.bStagger && Row % 2 != 0 ? 1 : 0};
			const FCoord Bottom = Edge(Y, Row), Top = Edge(Y, Row + 1);
			for (const FPolygon& Strip : ClipToRect(Shape, {B.X0, Bottom, B.X1, Top}))
			{
				const FRect Span = Bounds(Strip.Outer);
				const FCoord Left = Edge(X, Cell(X, Span.X0));
				const FCoord Right = Edge(X, Cell(X, int64(Span.X1) - 1) + 1);
				Strips.Add(ToEngine(FPolygon{RectRing({Left, Bottom, Right, Top}), {}}));
			}
		}
		TArray<FGeneralPolygon2d> Joined;
		if (Strips.IsEmpty() || !UE::Geometry::PolygonsUnion(Strips, Joined, false)) { return Raw; }
		TArray<FPolygon> Result = FromEngine(Joined);
		if (Result.Num() != 1) { return Raw; }
		return MoveTemp(Result[0]);
	}

	FCutOutcome ApplyCut(FLayerState& State, const FLayerState& Pristine, const FCutRequest& Request,
		TArrayView<const FSegment> Anchors, TArrayView<const FRect> IntactSupports, FCoord SimplifyTolerance, int32 MaxVertices, FPolygon* OutCutter)
	{
		FCutOutcome Out;
		FPolygon LocalCutter;
		FPolygon& Cutter = OutCutter ? *OutCutter : LocalCutter;
		Cutter = MakeCutter(Request);
		if (State.Components.Num() == 0 || Cutter.Outer.Pts.Num() < 3) { return Out; }
		const FRect CB = Bounds(Cutter.Outer);
		TArray<FPolygon> Near = State.Components;
		TArray<FRing> Far = SetAsideFarHoles(Near, Grown(CB, 1));
		const TArray<FGeneralPolygon2d> Layer = ToEngine(Near);
		const TArray<FGeneralPolygon2d> Clip = {ToEngine(Cutter)};

		// 1. Early out: a cutter that meets no material changes nothing (a shot into an existing hole is free).
		TArray<FGeneralPolygon2d> Away;
		UE::Geometry::PolygonsIntersection(Layer, Clip, Away);
		Out.CutAway = FromEngine(Away);
		if (Out.CutAway.Num() == 0) { return Out; }

		// 2. The difference.
		TArray<FGeneralPolygon2d> Diff;
		UE::Geometry::PolygonsDifference(Layer, Clip, Diff);
		TArray<FPolygon> Next = FromEngine(Diff);
		PutBackHoles(Next, Far);

		// 3. The merge rule (Siege's "self-destruction"): a cut landing within 2r of an earlier hole joins it. The web
		// between them goes with the convex hull of the cutter and the nearby part of that hole, so clustered shots read
		// as one bigger hole. Two earlier forms failed Spall.Geometry.Merge.TwoHolesBecomeOne (2026-10-23): shrinking
		// the material by r and growing it back with miter joins re-closed the web (the miter reaches back across the
		// gap at the cusp), and a true morphological closing only opened a ~3 mm channel, because the gap between two
		// round holes widens at once off the centre line. The hull is exact on integer points and local: it never
		// touches the panel's corners or edges, a door's edges, or holes farther than 2r away.
		// A convex bridge between neighboring patterned cuts would cross the authored seams.
		if (Request.Pattern.Repeat == 0 && Request.MergeRadius > 0 && Next.Num() > 0 && Pristine.Components.Num() > 0)
		{
			const double Gap = 2.0 * double(Request.MergeRadius);
			const double Reach = Gap + double(FMath::Max(CB.X1 - CB.X0, CB.Y1 - CB.Y0));  // how far from the cut to look
			// Only earlier cuts within Gap of the cutter are candidates, and the ones kept stay whole (their points within
			// Reach all come along), so neither side needs a hole whose bounds miss the cutter's grown by Gap. Growing by
			// Reach instead kept nearly every hole for a blast.
			const FRect Look = Grown(CB, FCoord(FMath::CeilToDouble(Gap)) + 1);
			TArray<FPolygon> PristineNear = Pristine.Components, NextNear = Next;
			SetAsideFarHoles(PristineNear, Look);
			SetAsideFarHoles(NextNear, Look);
			TArray<FGeneralPolygon2d> CutSoFarEngine;
			UE::Geometry::PolygonsDifference(ToEngine(PristineNear), ToEngine(NextNear), CutSoFarEngine);
			const TArray<FPolygon> CutSoFar = FromEngine(CutSoFarEngine);
			TArray<FPolygon> Bridges;
			for (const FPolygon& Hole : CutSoFar)
			{
				if (Contains(Hole, Request.Pos)) { continue; }  // the new cut itself (and whatever it already overlaps)
				if (RingDistance(Cutter.Outer, Hole.Outer) > Gap) { continue; }
				TArray<FPoint> Pts = Cutter.Outer.Pts;
				for (const FPoint& P : Hole.Outer.Pts)
				{
					if (FMath::Sqrt(FMath::Square(double(P.X - Request.Pos.X)) + FMath::Square(double(P.Y - Request.Pos.Y))) <= Reach)
					{
						Pts.Add(P);
					}
				}
				FPolygon Bridge;
				Bridge.Outer = ConvexHull(MoveTemp(Pts));
				if (Bridge.Outer.Pts.Num() >= 3) { Bridges.Add(MoveTemp(Bridge)); }
			}
			if (Bridges.Num() > 0)
			{
				int64 Before = 0;
				for (const FPolygon& P : Next) { Before += Area(P); }
				FRect BB = Bounds(Bridges[0].Outer);
				for (const FPolygon& B : Bridges)
				{
					const FRect R = Bounds(B.Outer);
					BB = FRect{FMath::Min(BB.X0, R.X0), FMath::Min(BB.Y0, R.Y0), FMath::Max(BB.X1, R.X1), FMath::Max(BB.Y1, R.Y1)};
				}
				TArray<FRing> FarFromBridges = SetAsideFarHoles(Next, Grown(BB, 1));
				TArray<FGeneralPolygon2d> Merged;
				UE::Geometry::PolygonsDifference(ToEngine(Next), ToEngine(Bridges), Merged);
				Next = FromEngine(Merged);
				PutBackHoles(Next, FarFromBridges);
				int64 After = 0;
				for (const FPolygon& P : Next) { After += Area(P); }
				Out.WebArea = FMath::Max<int64>(Before - After, 0);
			}
		}

		// 4. Simplify, then harder while over the vertex cap (at most eight doublings, then the cap is accepted).
		FLayerState Result;
		Result.Components = MoveTemp(Next);
		Simplify(Result, Request.Pattern.Repeat > 0 ? 0 : SimplifyTolerance);
		FCoord Tol = FMath::Max<FCoord>(SimplifyTolerance, 1);
		for (int32 Round = 0; Round < 8 && VertexCount(Result) > MaxVertices; ++Round)
		{
			Tol *= 2;
			Simplify(Result, Tol);
		}

		// 5. Snapped already (FromEngine); canonical form, then the pieces that lost every anchor and support drop.
		Canonicalize(Result);
		Out.Dropped = Prune(Result, Anchors, IntactSupports);
		Canonicalize(Result);

		Out.bChanged = Hash(Result) != Hash(State);
		State = MoveTemp(Result);
		return Out;
	}
}
