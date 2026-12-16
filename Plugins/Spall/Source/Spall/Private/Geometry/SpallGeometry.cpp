// The integer parts of the geometry core: construction, canonical form, hashing, queries, simplify, prune, supports.
// Predicates that need fractions (distances, clipped overlap areas) use doubles; they decide, they are never stored.

#include "SpallGeometry.h"

#include "Hash/CityHash.h"

namespace Spall::Geo
{
	namespace
	{
#include "SpallTrigTable.inl"

		int64 Cross(const FPoint& O, const FPoint& A, const FPoint& B)
		{
			return int64(A.X - O.X) * int64(B.Y - O.Y) - int64(A.Y - O.Y) * int64(B.X - O.X);
		}

		bool Less(const FPoint& A, const FPoint& B)
		{
			return A.X != B.X ? A.X < B.X : A.Y < B.Y;
		}

		void RemoveDuplicates(FRing& Ring)
		{
			TArray<FPoint>& P = Ring.Pts;
			for (int32 i = P.Num() - 1; i > 0; --i)
			{
				if (P[i] == P[i - 1]) { P.RemoveAt(i); }
			}
			while (P.Num() > 1 && P.Last() == P[0]) { P.Pop(); }
		}

		void Rotate(FRing& Ring)
		{
			TArray<FPoint>& P = Ring.Pts;
			if (P.Num() < 2) { return; }
			int32 Best = 0;
			for (int32 i = 1; i < P.Num(); ++i) { if (Less(P[i], P[Best])) { Best = i; } }
			if (Best == 0) { return; }
			TArray<FPoint> Out;
			Out.Reserve(P.Num());
			for (int32 i = 0; i < P.Num(); ++i) { Out.Add(P[(Best + i) % P.Num()]); }
			P = MoveTemp(Out);
		}

		void Orient(FRing& Ring, bool bCounterClockwise)
		{
			const int64 A = Area2(Ring);
			if ((bCounterClockwise && A < 0) || (!bCounterClockwise && A > 0))
			{
				Algo::Reverse(Ring.Pts);
			}
		}

		bool OnSegment(const FPoint& A, const FPoint& B, const FPoint& P)
		{
			if (Cross(A, B, P) != 0) { return false; }
			return FMath::Min(A.X, B.X) <= P.X && P.X <= FMath::Max(A.X, B.X) && FMath::Min(A.Y, B.Y) <= P.Y && P.Y <= FMath::Max(A.Y, B.Y);
		}

		/** -1 outside, 0 on the boundary, +1 inside. */
		int32 RingSide(const FRing& Ring, const FPoint& P)
		{
			const TArray<FPoint>& V = Ring.Pts;
			bool bInside = false;
			for (int32 i = 0, j = V.Num() - 1; i < V.Num(); j = i++)
			{
				if (OnSegment(V[j], V[i], P)) { return 0; }
				if ((V[i].Y > P.Y) != (V[j].Y > P.Y))
				{
					// The crossing's X compared without division: sign of (P.X - Xcross) * (Vi.Y - Vj.Y).
					const int64 Lhs = int64(P.X - V[i].X) * int64(V[j].Y - V[i].Y);
					const int64 Rhs = int64(V[j].X - V[i].X) * int64(P.Y - V[i].Y);
					const bool bLeft = (V[j].Y - V[i].Y) > 0 ? Lhs < Rhs : Lhs > Rhs;
					if (bLeft) { bInside = !bInside; }
				}
			}
			return bInside ? 1 : -1;
		}

		double PointSegmentDistanceSq(const FPoint& P, const FPoint& A, const FPoint& B)
		{
			const double Ax = A.X, Ay = A.Y, Bx = B.X, By = B.Y, Px = P.X, Py = P.Y;
			const double Dx = Bx - Ax, Dy = By - Ay;
			const double L2 = Dx * Dx + Dy * Dy;
			double T = L2 > 0.0 ? ((Px - Ax) * Dx + (Py - Ay) * Dy) / L2 : 0.0;
			T = FMath::Clamp(T, 0.0, 1.0);
			const double Cx = Ax + T * Dx - Px, Cy = Ay + T * Dy - Py;
			return Cx * Cx + Cy * Cy;
		}

		void DouglasPeucker(const TArray<FPoint>& P, int32 First, int32 Last, double TolSq, TArray<bool>& Keep)
		{
			if (Last <= First + 1) { return; }
			double BestD = -1.0;
			int32 Best = -1;
			for (int32 i = First + 1; i < Last; ++i)
			{
				const double D = PointSegmentDistanceSq(P[i], P[First], P[Last]);
				if (D > BestD) { BestD = D; Best = i; }
			}
			if (BestD > TolSq)
			{
				Keep[Best] = true;
				DouglasPeucker(P, First, Best, TolSq, Keep);
				DouglasPeucker(P, Best, Last, TolSq, Keep);
			}
		}

		void SimplifyRing(FRing& Ring, FCoord Tolerance)
		{
			const TArray<FPoint>& P = Ring.Pts;
			const int32 N = P.Num();
			if (N <= 3 || Tolerance <= 0) { return; }
			// A closed ring: split at point 0 and the point farthest from it, simplify each half.
			int32 Far = 0;
			int64 FarD = -1;
			for (int32 i = 1; i < N; ++i)
			{
				const int64 Dx = P[i].X - P[0].X, Dy = P[i].Y - P[0].Y;
				const int64 D = Dx * Dx + Dy * Dy;
				if (D > FarD) { FarD = D; Far = i; }
			}
			TArray<FPoint> Closed = P;
			Closed.Add(P[0]);
			TArray<bool> Keep;
			Keep.Init(false, N + 1);
			Keep[0] = Keep[Far] = Keep[N] = true;
			const double TolSq = double(Tolerance) * double(Tolerance);
			DouglasPeucker(Closed, 0, Far, TolSq, Keep);
			DouglasPeucker(Closed, Far, N, TolSq, Keep);
			TArray<FPoint> Out;
			for (int32 i = 0; i < N; ++i) { if (Keep[i]) { Out.Add(P[i]); } }
			if (Out.Num() >= 3) { Ring.Pts = MoveTemp(Out); }
		}

		/** Area of the ring clipped to an axis-aligned rectangle (Sutherland-Hodgman), in units^2, always >= 0. */
		double ClippedArea(const FRing& Ring, const FRect& R)
		{
			TArray<FVector2d> Poly;
			for (const FPoint& P : Ring.Pts) { Poly.Add(FVector2d(P.X, P.Y)); }
			auto ClipEdge = [](const TArray<FVector2d>& In, int32 Axis, double Value, bool bKeepGreater)
			{
				TArray<FVector2d> Out;
				const int32 N = In.Num();
				for (int32 i = 0; i < N; ++i)
				{
					const FVector2d& A = In[i];
					const FVector2d& B = In[(i + 1) % N];
					const double Av = Axis == 0 ? A.X : A.Y, Bv = Axis == 0 ? B.X : B.Y;
					const bool bAIn = bKeepGreater ? Av >= Value : Av <= Value;
					const bool bBIn = bKeepGreater ? Bv >= Value : Bv <= Value;
					if (bAIn) { Out.Add(A); }
					if (bAIn != bBIn)
					{
						const double T = (Value - Av) / (Bv - Av);
						Out.Add(A + (B - A) * T);
					}
				}
				return Out;
			};
			Poly = ClipEdge(Poly, 0, R.X0, true);
			if (Poly.Num() >= 3) { Poly = ClipEdge(Poly, 0, R.X1, false); }
			if (Poly.Num() >= 3) { Poly = ClipEdge(Poly, 1, R.Y0, true); }
			if (Poly.Num() >= 3) { Poly = ClipEdge(Poly, 1, R.Y1, false); }
			if (Poly.Num() < 3) { return 0.0; }
			double A2 = 0.0;
			for (int32 i = 0, j = Poly.Num() - 1; i < Poly.Num(); j = i++) { A2 += Poly[j].X * Poly[i].Y - Poly[i].X * Poly[j].Y; }
			return FMath::Abs(A2) * 0.5;
		}

		bool Overlaps(const FPolygon& Polygon, const FRect& R)
		{
			const FRect B = Bounds(Polygon.Outer);
			if (B.X1 <= R.X0 || B.X0 >= R.X1 || B.Y1 <= R.Y0 || B.Y0 >= R.Y1) { return false; }
			double A = ClippedArea(Polygon.Outer, R);
			for (const FRing& Hole : Polygon.Holes) { A -= ClippedArea(Hole, R); }
			return A > 0.5;  // half a square unit: snapping noise, never a real overlap
		}

		/** Area of the polygon lying over an axis-aligned rectangle (a support member), units^2. */
		double OverlapArea(const FPolygon& Polygon, const FRect& R)
		{
			const FRect B = Bounds(Polygon.Outer);
			if (B.X1 <= R.X0 || B.X0 >= R.X1 || B.Y1 <= R.Y0 || B.Y0 >= R.Y1) { return 0.0; }
			double A = ClippedArea(Polygon.Outer, R);
			for (const FRing& Hole : Polygon.Holes) { A -= ClippedArea(Hole, R); }
			return FMath::Max(A, 0.0);
		}
	}

	double AnchoredLength(const FPolygon& Polygon, TArrayView<const FSegment> Anchors)
	{
		// An outer edge counts where both its ends lie within TouchTolerance of an anchor's line; only the stretch over the
		// anchor itself counts. A vertex or an edge crossing the anchor touches it at a point: zero length.
		const double Tol = double(TouchTolerance);
		const TArray<FPoint>& Pts = Polygon.Outer.Pts;
		double Sum = 0.0;
		for (int32 i = 0, N = Pts.Num(); i < N; ++i)
		{
			const FPoint& A = Pts[i];
			const FPoint& B = Pts[(i + 1) % N];
			for (const FSegment& S : Anchors)
			{
				const double Dx = double(S.B.X) - S.A.X, Dy = double(S.B.Y) - S.A.Y;
				const double L = FMath::Sqrt(Dx * Dx + Dy * Dy);
				if (L <= 0.0) { continue; }
				const double Ax = double(A.X) - S.A.X, Ay = double(A.Y) - S.A.Y, Bx = double(B.X) - S.A.X, By = double(B.Y) - S.A.Y;
				if (FMath::Abs(Ax * Dy - Ay * Dx) / L > Tol || FMath::Abs(Bx * Dy - By * Dx) / L > Tol) { continue; }
				double T0 = (Ax * Dx + Ay * Dy) / L, T1 = (Bx * Dx + By * Dy) / L;
				if (T0 > T1) { Swap(T0, T1); }
				T0 = FMath::Max(T0, 0.0);
				T1 = FMath::Min(T1, L);
				if (T1 > T0) { Sum += T1 - T0; }
			}
		}
		return Sum;
	}

	double SupportedArea(const FPolygon& Polygon, TArrayView<const FRect> IntactSupports)
	{
		double Sum = 0.0;
		for (const FRect& R : IntactSupports) { Sum += OverlapArea(Polygon, R); }
		return Sum;
	}

	namespace
	{

		void AppendInt(TArray<uint8>& Bytes, int32 V)
		{
			const uint32 U = uint32(V);
			Bytes.Add(uint8(U)); Bytes.Add(uint8(U >> 8)); Bytes.Add(uint8(U >> 16)); Bytes.Add(uint8(U >> 24));
		}

		void AppendRing(TArray<uint8>& Bytes, const FRing& Ring)
		{
			AppendInt(Bytes, Ring.Pts.Num());
			for (const FPoint& P : Ring.Pts) { AppendInt(Bytes, P.X); AppendInt(Bytes, P.Y); }
		}
	}

	// ---- Trig ----------------------------------------------------------------------------------------------------

	int16 Trig::Sin256(uint8 Angle) { return SpallSin256[Angle]; }

	int64 Trig::TableChecksum()
	{
		int64 Sum = 0;
		for (int32 k = 0; k < 256; ++k) { Sum += int64(k) * SpallSin256[k]; }
		return Sum == SpallTrigChecksum ? Sum : Sum;  // returned as computed; the test compares with the generator's
	}

	// ---- Building states -----------------------------------------------------------------------------------------

	FRect PanelRect(FCoord Width, FCoord Height) { return FRect{0, 0, Width, Height}; }

	FRing RectRing(const FRect& R)
	{
		FRing Ring;
		Ring.Pts = {{R.X0, R.Y0}, {R.X1, R.Y0}, {R.X1, R.Y1}, {R.X0, R.Y1}};
		return Ring;
	}

	FLayerState Pristine(const FRect& Rect) { return Pristine(RectRing(Rect)); }

	TArray<FSegment> RectAnchors(const FRect& R, bool bMinU, bool bMaxU, bool bMinV, bool bMaxV)
	{
		TArray<FSegment> Out;
		if (bMinU) { Out.Add({{R.X0, R.Y0}, {R.X0, R.Y1}}); }
		if (bMaxU) { Out.Add({{R.X1, R.Y0}, {R.X1, R.Y1}}); }
		if (bMinV) { Out.Add({{R.X0, R.Y0}, {R.X1, R.Y0}}); }
		if (bMaxV) { Out.Add({{R.X0, R.Y1}, {R.X1, R.Y1}}); }
		return Out;
	}

	// ---- Queries -------------------------------------------------------------------------------------------------

	int64 Area2(const FRing& Ring)
	{
		const TArray<FPoint>& V = Ring.Pts;
		int64 A = 0;
		for (int32 i = 0, j = V.Num() - 1; i < V.Num(); j = i++)
		{
			A += int64(V[j].X) * int64(V[i].Y) - int64(V[i].X) * int64(V[j].Y);
		}
		return A;
	}

	int64 Area(const FPolygon& Polygon)
	{
		int64 A2 = FMath::Abs(Area2(Polygon.Outer));
		for (const FRing& Hole : Polygon.Holes) { A2 -= FMath::Abs(Area2(Hole)); }
		return FMath::Max<int64>(A2, 0) / 2;
	}

	int64 Area(const FLayerState& State)
	{
		int64 A = 0;
		for (const FPolygon& P : State.Components) { A += Area(P); }
		return A;
	}

	int32 VertexCount(const FLayerState& State)
	{
		int32 N = 0;
		for (const FPolygon& P : State.Components)
		{
			N += P.Outer.Pts.Num();
			for (const FRing& H : P.Holes) { N += H.Pts.Num(); }
		}
		return N;
	}

	bool Contains(const FPolygon& Polygon, FPoint P)
	{
		if (RingSide(Polygon.Outer, P) < 0) { return false; }
		for (const FRing& Hole : Polygon.Holes)
		{
			if (RingSide(Hole, P) > 0) { return false; }
		}
		return true;
	}

	bool Contains(const FLayerState& State, FPoint P, int32* OutComponent)
	{
		for (int32 i = 0; i < State.Components.Num(); ++i)
		{
			if (Contains(State.Components[i], P))
			{
				if (OutComponent) { *OutComponent = i; }
				return true;
			}
		}
		return false;
	}

	FRect Bounds(const FRing& Ring)
	{
		FRect R{MAX_int32, MAX_int32, MIN_int32, MIN_int32};
		for (const FPoint& P : Ring.Pts)
		{
			R.X0 = FMath::Min(R.X0, P.X); R.Y0 = FMath::Min(R.Y0, P.Y);
			R.X1 = FMath::Max(R.X1, P.X); R.Y1 = FMath::Max(R.Y1, P.Y);
		}
		return R;
	}

	bool Validate(const FPolygon& Polygon, FString* Why)
	{
		auto Fail = [Why](const TCHAR* Text) { if (Why) { *Why = Text; } return false; };
		auto RingOk = [](const FRing& Ring)
		{
			if (Ring.Pts.Num() < 3) { return false; }
			for (int32 i = 0; i < Ring.Pts.Num(); ++i)
			{
				if (Ring.Pts[i] == Ring.Pts[(i + 1) % Ring.Pts.Num()]) { return false; }
			}
			return true;
		};
		if (!RingOk(Polygon.Outer)) { return Fail(TEXT("outer ring has fewer than 3 points or a repeated point")); }
		if (Area2(Polygon.Outer) <= 0) { return Fail(TEXT("outer ring is not counter-clockwise")); }
		const FRect B = Bounds(Polygon.Outer);
		for (const FRing& Hole : Polygon.Holes)
		{
			if (!RingOk(Hole)) { return Fail(TEXT("hole has fewer than 3 points or a repeated point")); }
			if (Area2(Hole) >= 0) { return Fail(TEXT("hole is not clockwise")); }
			const FRect HB = Bounds(Hole);
			if (HB.X0 < B.X0 || HB.Y0 < B.Y0 || HB.X1 > B.X1 || HB.Y1 > B.Y1) { return Fail(TEXT("hole outside its outer ring")); }
		}
		return true;
	}

	bool Validate(const FLayerState& State, FString* Why)
	{
		for (const FPolygon& P : State.Components)
		{
			if (!Validate(P, Why)) { return false; }
		}
		return true;
	}

	void Canonicalize(FLayerState& State)
	{
		for (FPolygon& P : State.Components)
		{
			RemoveDuplicates(P.Outer);
			Orient(P.Outer, true);
			Rotate(P.Outer);
			for (FRing& H : P.Holes)
			{
				RemoveDuplicates(H);
				Orient(H, false);
				Rotate(H);
			}
			P.Holes.RemoveAll([](const FRing& H) { return H.Pts.Num() < 3 || Area2(H) == 0; });
			P.Holes.Sort([](const FRing& A, const FRing& B) { return Less(A.Pts[0], B.Pts[0]); });
		}
		State.Components.RemoveAll([](const FPolygon& P) { return P.Outer.Pts.Num() < 3 || Area2(P.Outer) == 0; });
		State.Components.Sort([](const FPolygon& A, const FPolygon& B) { return Less(A.Outer.Pts[0], B.Outer.Pts[0]); });
	}

	uint64 Hash(const FLayerState& State)
	{
		FLayerState Copy = State;
		Canonicalize(Copy);
		TArray<uint8> Bytes;
		AppendInt(Bytes, Copy.Components.Num());
		for (const FPolygon& P : Copy.Components)
		{
			AppendRing(Bytes, P.Outer);
			AppendInt(Bytes, P.Holes.Num());
			for (const FRing& H : P.Holes) { AppendRing(Bytes, H); }
		}
		return CityHash64(reinterpret_cast<const char*>(Bytes.GetData()), uint32(Bytes.Num()));
	}

	FRing ConvexHull(TArray<FPoint> P)
	{
		P.Sort([](const FPoint& A, const FPoint& B) { return Less(A, B); });
		for (int32 i = P.Num() - 1; i > 0; --i) { if (P[i] == P[i - 1]) { P.RemoveAt(i); } }
		FRing Hull;
		if (P.Num() < 3) { Hull.Pts = P; return Hull; }
		TArray<FPoint>& H = Hull.Pts;
		H.SetNum(2 * P.Num());
		int32 K = 0;
		for (int32 i = 0; i < P.Num(); ++i)  // lower chain
		{
			while (K >= 2 && Cross(H[K - 2], H[K - 1], P[i]) <= 0) { --K; }
			H[K++] = P[i];
		}
		for (int32 i = P.Num() - 2, Lower = K + 1; i >= 0; --i)  // upper chain
		{
			while (K >= Lower && Cross(H[K - 2], H[K - 1], P[i]) <= 0) { --K; }
			H[K++] = P[i];
		}
		H.SetNum(K - 1);  // the last point repeats the first
		return Hull;
	}

	double RingDistance(const FRing& A, const FRing& B)
	{
		double Best = TNumericLimits<double>::Max();
		auto Sweep = [&Best](const FRing& Pts, const FRing& Edges)
		{
			const int32 N = Edges.Pts.Num();
			for (const FPoint& P : Pts.Pts)
			{
				for (int32 i = 0, j = N - 1; i < N; j = i++)
				{
					Best = FMath::Min(Best, PointSegmentDistanceSq(P, Edges.Pts[j], Edges.Pts[i]));
				}
			}
		};
		Sweep(A, B);
		Sweep(B, A);
		return FMath::Sqrt(Best);
	}

	// ---- Simplify, prune, shatter ------------------------------------------------------------------------------

	void Simplify(FLayerState& State, FCoord Tolerance)
	{
		for (FPolygon& P : State.Components)
		{
			SimplifyRing(P.Outer, Tolerance);
			for (FRing& H : P.Holes) { SimplifyRing(H, Tolerance); }
		}
	}

	TArray<FPolygon> Prune(FLayerState& State, TArrayView<const FSegment> Anchors, TArrayView<const FRect> IntactSupports)
	{
		TArray<FPolygon> Dropped;
		for (int32 i = State.Components.Num() - 1; i >= 0; --i)
		{
			// The minimum hold (owner, 2026-10-23: "a minimum hold so pieces hanging by a thread drop"): a piece stays up only
			// along enough of a held edge, or resting on enough of an intact member; a corner or a sliver is not a hold.
			const FPolygon& P = State.Components[i];
			const bool bHeld = AnchoredLength(P, Anchors) >= double(MinHoldContact) ||
				SupportedArea(P, IntactSupports) >= double(MinHoldSupportArea);
			if (!bHeld)
			{
				Dropped.Add(P);
				State.Components.RemoveAt(i);
			}
		}
		Algo::Reverse(Dropped);
		return Dropped;
	}

	FCutOutcome Shatter(FLayerState& State, FPoint At)
	{
		FCutOutcome Out;
		int32 Index = INDEX_NONE;
		if (Contains(State, At, &Index))
		{
			Out.Dropped.Add(State.Components[Index]);
			State.Components.RemoveAt(Index);
			Out.bChanged = true;
		}
		return Out;
	}

	// ---- Supports ------------------------------------------------------------------------------------------------

	TArray<FRect> MemberRects(const FSupportLayout& L, const FRect& B)
	{
		TArray<FRect> Out;
		for (int32 i = 0; i < L.Count; ++i)
		{
			const FCoord C = L.FirstCenter + i * L.Spacing;
			const FCoord H = L.Width / 2;
			Out.Add(L.bAlongV ? FRect{C - H, B.Y0, C - H + L.Width, B.Y1} : FRect{B.X0, C - H, B.X1, C - H + L.Width});
		}
		return Out;
	}

	TArray<int32> MembersUnder(const FPolygon& Cutter, const FSupportLayout& L, const FRect& B)
	{
		TArray<int32> Out;
		const TArray<FRect> Rects = MemberRects(L, B);
		for (int32 i = 0; i < Rects.Num(); ++i)
		{
			if (Overlaps(Cutter, Rects[i])) { Out.Add(i); }
		}
		return Out;
	}
}
