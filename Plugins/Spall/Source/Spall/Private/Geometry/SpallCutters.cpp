// The four cutter shapes (SPEC-spall-geometry "Cutters"). Integers only: angles from the Q15 table, one rounding rule.

#include "SpallGeometry.h"

namespace Spall::Geo
{
	namespace
	{
		/** A point on an ellipse with radii (Rx, Ry) at table angle A, rotated by Dir, moved to Pos. */
		FPoint EllipsePoint(int64 Rx, int64 Ry, uint8 A, uint8 Dir, FPoint Pos)
		{
			const int64 Ex = RoundDiv(Rx * Trig::Cos256(A), 32767);
			const int64 Ey = RoundDiv(Ry * Trig::Sin256(A), 32767);
			const int64 C = Trig::Cos256(Dir), S = Trig::Sin256(Dir);
			const int64 X = RoundDiv(Ex * C - Ey * S, 32767);
			const int64 Y = RoundDiv(Ex * S + Ey * C, 32767);
			return FPoint{FCoord(Pos.X + X), FCoord(Pos.Y + Y)};
		}

		/** Table angle of vertex K of N, spread evenly around the circle. */
		uint8 VertexAngle(int32 K, int32 N)
		{
			return uint8((K * 256 + N / 2) / N);
		}

		/** Ragged radius scale (per mille) for vertex K of N: three broad lobes of random phase plus per-vertex tearing, all
		 *  integer and from the seed. Stays within [1000 - Jag, 1000 + Jag / 2]: torn edges mostly bite inwards. Radii stay
		 *  positive and angles keep their order, so the ring never crosses itself. */
		struct FRagged
		{
			int64 Amp[3];
			uint8 Phase[3];
			int32 Freq[3] = {2, 3, 5};
			TArray<int32> Tear;
			int32 Jag = 0;

			FRagged(int32 InJag, uint32 Seed, int32 N) : Jag(InJag)
			{
				FXorShift Rng(Seed ^ 0xA511E9B3u);
				for (int32 i = 0; i < 3; ++i)
				{
					Amp[i] = int64(Rng.Next() % uint32(Jag / 3 + 1));
					Phase[i] = uint8(Rng.Next() & 255u);
				}
				Tear.SetNum(N);
				for (int32 k = 0; k < N; ++k) { Tear[k] = int32(Rng.Next() % uint32(Jag / 2 + 1)) - Jag / 3; }  // -Jag/3 .. +Jag/6: bites inwards
			}

			int64 Scale(int32 K, uint8 Angle) const
			{
				int64 S = 1000;
				for (int32 i = 0; i < 3; ++i) { S += RoundDiv(Amp[i] * Trig::Sin256(uint8(Angle * Freq[i] + Phase[i])), 32767); }
				S += Tear[K];
				return FMath::Clamp<int64>(S, 1000 - Jag, 1000 + Jag / 2);
			}
		};
	}

	FPolygon MakeUnalignedCutter(const FCutRequest& Q)
	{
		FPolygon P;
		TArray<FPoint>& V = P.Outer.Pts;
		const int64 Size = FMath::Max<int64>(Q.Size, 1);
		const ECutterShape Shape = Q.Shape == ECutterShape::Custom && !(Q.Custom.IsValid() && Q.Custom->Num() >= 3) ? ECutterShape::Ellipse : Q.Shape;
		switch (Shape)
		{
		case ECutterShape::Custom:
		{
			// The outline's per mille scaled like the Rect's corners (X by Size along Dir, Y by Size / aspect across it),
			// each point optionally pulled in or out from the origin like a ragged ellipse's radius, then turned by Dir: a
			// square outline is exactly the Rect at the same request.
			const TArray<FPoint>& U = *Q.Custom;
			const int32 N = U.Num();
			const int64 HalfW = FMath::Max<int64>(RoundDiv(Size * 16, FMath::Max<int32>(Q.Aspect16, 16)), 1);
			const int64 C = Trig::Cos256(Q.Dir), S = Trig::Sin256(Q.Dir);
			const int32 Jag = FMath::Clamp<int32>(Q.Jag, 0, 600);
			const FRagged Ragged(Jag, Q.Seed, N);
			for (int32 k = 0; k < N; ++k)
			{
				int64 Lx = RoundDiv(int64(U[k].X) * Size, CustomUnit);
				int64 Ly = RoundDiv(int64(U[k].Y) * HalfW, CustomUnit);
				if (Jag > 0)
				{
					const int64 Sc = Ragged.Scale(k, VertexAngle(k, N));
					Lx = RoundDiv(Lx * Sc, 1000);
					Ly = RoundDiv(Ly * Sc, 1000);
				}
				const int64 X = RoundDiv(Lx * C - Ly * S, 32767);
				const int64 Y = RoundDiv(Lx * S + Ly * C, 32767);
				V.Add(FPoint{FCoord(Q.Pos.X + X), FCoord(Q.Pos.Y + Y)});
			}
			break;
		}
		case ECutterShape::Rect:
		{
			const int64 HalfW = FMath::Max<int64>(RoundDiv(Size * 16, FMath::Max<int32>(Q.Aspect16, 16)), 1);
			const int64 C = Trig::Cos256(Q.Dir), S = Trig::Sin256(Q.Dir);
			const int64 Corners[4][2] = {{Size, -HalfW}, {Size, HalfW}, {-Size, HalfW}, {-Size, -HalfW}};
			for (const auto& K : Corners)
			{
				const int64 X = RoundDiv(K[0] * C - K[1] * S, 32767);
				const int64 Y = RoundDiv(K[0] * S + K[1] * C, 32767);
				V.Add(FPoint{FCoord(Q.Pos.X + X), FCoord(Q.Pos.Y + Y)});
			}
			break;
		}
		case ECutterShape::Splinter:
		{
			// Ten points along the shot, each radius scaled by 0.6..1.4 from the seed: a long jagged sliver.
			const int32 N = 10;
			const int32 Aspect16 = FMath::Max<int32>(Q.Aspect16, 48);
			const int64 Ry = FMath::Max<int64>(RoundDiv(Size * 16, Aspect16), 1);
			FXorShift Rng(Q.Seed);
			for (int32 k = 0; k < N; ++k)
			{
				const int64 Scale = 600 + int64(Rng.Next() % 801u);  // per mille
				V.Add(EllipsePoint(RoundDiv(Size * Scale, 1000), RoundDiv(Ry * Scale, 1000), VertexAngle(k, N), Q.Dir, Q.Pos));
			}
			break;
		}
		case ECutterShape::Radial:
		case ECutterShape::Ellipse:
		default:
		{
			// A blast's stretch comes from the material too (wood tears along its boards): Aspect16 for Radial as for Ellipse.
			const int32 Jag = FMath::Clamp<int32>(Q.Jag, 0, 600);
			const int32 N = Jag > 0
				? (Q.Shape == ECutterShape::Radial ? 48 : FMath::Clamp<int32>(12 + int32(Size / 120), 12, 40))
				: (Q.Shape == ECutterShape::Radial ? 32 : FMath::Clamp<int32>(8 + int32(Size / 200), 8, 32));
			const int32 Aspect16 = FMath::Max<int32>(Q.Aspect16, 16);
			const int64 Ry = FMath::Max<int64>(RoundDiv(Size * 16, Aspect16), 1);
			const FRagged Ragged(Jag, Q.Seed, N);
			for (int32 k = 0; k < N; ++k)
			{
				const uint8 A = VertexAngle(k, N);
				const int64 S = Jag > 0 ? Ragged.Scale(k, A) : 1000;
				V.Add(EllipsePoint(FMath::Max<int64>(RoundDiv(Size * S, 1000), 1), FMath::Max<int64>(RoundDiv(Ry * S, 1000), 1), A, Q.Dir, Q.Pos));
			}
			break;
		}
		}
		// Rounding can merge neighbouring points of a tiny cutter; drop repeats so the ring stays valid.
		for (int32 i = V.Num() - 1; i > 0; --i) { if (V[i] == V[i - 1]) { V.RemoveAt(i); } }
		while (V.Num() > 1 && V.Last() == V[0]) { V.Pop(); }
		if (Area2(P.Outer) < 0) { Algo::Reverse(V); }
		return P;
	}

	namespace
	{
		int64 CutterCross(FPoint O, FPoint A, FPoint B) { return int64(A.X - O.X) * (B.Y - O.Y) - int64(A.Y - O.Y) * (B.X - O.X); }
		int32 Sign(int64 V) { return V > 0 ? 1 : (V < 0 ? -1 : 0); }

		/** P on the segment AB, given that the three are collinear. */
		bool Within(FPoint A, FPoint B, FPoint P)
		{
			return FMath::Min(A.X, B.X) <= P.X && P.X <= FMath::Max(A.X, B.X) && FMath::Min(A.Y, B.Y) <= P.Y && P.Y <= FMath::Max(A.Y, B.Y);
		}

		/** The closed segments AB and CD share at least one point. */
		bool Meet(FPoint A, FPoint B, FPoint C, FPoint D)
		{
			const int32 D1 = Sign(CutterCross(C, D, A)), D2 = Sign(CutterCross(C, D, B)), D3 = Sign(CutterCross(A, B, C)), D4 = Sign(CutterCross(A, B, D));
			if (D1 * D2 < 0 && D3 * D4 < 0) { return true; }
			return (D1 == 0 && Within(C, D, A)) || (D2 == 0 && Within(C, D, B)) || (D3 == 0 && Within(A, B, C)) || (D4 == 0 && Within(A, B, D));
		}
	}

	TArray<FString> CustomProblems(TArrayView<const FPoint> Pts, bool bJagged)
	{
		TArray<FString> Out;
		const int32 N = Pts.Num();
		if (N < 3) { Out.Add(FString::Printf(TEXT("%d points: a cutter needs at least 3."), N)); return Out; }
		if (N > MaxCustomPoints) { Out.Add(FString::Printf(TEXT("%d points: at most %d."), N, MaxCustomPoints)); }
		for (int32 k = 0; k < N; ++k)
		{
			if (FMath::Abs(Pts[k].X) > CustomUnit || FMath::Abs(Pts[k].Y) > CustomUnit)
			{
				Out.Add(FString::Printf(TEXT("Point %d (%d, %d) is outside +-%d."), k, Pts[k].X, Pts[k].Y, CustomUnit));
			}
			const FPoint A = Pts[k], B = Pts[(k + 1) % N];
			const int64 Dx = B.X - A.X, Dy = B.Y - A.Y;
			if (Dx * Dx + Dy * Dy < int64(MinCustomEdge) * MinCustomEdge)
			{
				Out.Add(FString::Printf(TEXT("The edge from point %d to %d is shorter than %d (1%% of the size)."), k, (k + 1) % N, MinCustomEdge));
			}
		}
		FRing Ring;
		Ring.Pts.Append(Pts.GetData(), N);
		if (Area2(Ring) == 0) { Out.Add(TEXT("The outline has no area.")); }
		// Edges: no two that are not neighbours may meet; neighbours may not fold back over each other.
		bool bCrossing = false;
		for (int32 i = 0; i < N && !bCrossing; ++i)
		{
			const FPoint A = Pts[i], B = Pts[(i + 1) % N], C = Pts[(i + 2) % N];
			if (CutterCross(A, B, C) == 0 && (int64(B.X - A.X) * (C.X - B.X) + int64(B.Y - A.Y) * (C.Y - B.Y)) < 0) { bCrossing = true; }
			for (int32 j = i + 2; j < N && !bCrossing; ++j)
			{
				if (i == 0 && j == N - 1) { continue; }  // the last edge and the first are neighbours
				bCrossing = Meet(A, B, Pts[j], Pts[(j + 1) % N]);
			}
		}
		if (bCrossing) { Out.Add(TEXT("The outline crosses or touches itself.")); }
		if (bJagged)
		{
			// Every edge turns the same way around the origin: the outline is star-shaped around it, so pulling points in or
			// out from the origin (the ragged edge) keeps their order and the ring simple.
			const FPoint O{0, 0};
			int32 Turn = 0;
			bool bStar = true;
			for (int32 k = 0; k < N && bStar; ++k)
			{
				const int32 Sk = Sign(CutterCross(O, Pts[k], Pts[(k + 1) % N]));
				if (Sk == 0 || (Turn != 0 && Sk != Turn)) { bStar = false; }
				Turn = Sk;
			}
			if (!bStar) { Out.Add(TEXT("A jagged cutter must go once round its origin with every edge turning the same way (the origin sees every edge).")); }
		}
		return Out;
	}
}
