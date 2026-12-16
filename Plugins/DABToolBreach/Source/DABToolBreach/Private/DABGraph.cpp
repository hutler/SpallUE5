#include "DABGraph.h"

namespace
{
	double Cross(const FVector2D& A, const FVector2D& B)
	{
		return A.X * B.Y - A.Y * B.X;
	}

	double Orient(const FVector2D& A, const FVector2D& B, const FVector2D& C)
	{
		return Cross(B - A, C - A);
	}

	/** C lies on segment AB (endpoints included), within Tolerance cm of the line. */
	bool OnSegment(const FVector2D& A, const FVector2D& B, const FVector2D& C, double Tolerance)
	{
		const FVector2D AB = B - A;
		const double Length = AB.Size();
		if (Length < 1e-9)
		{
			return FVector2D::Distance(A, C) <= Tolerance;
		}
		if (FMath::Abs(Orient(A, B, C)) / Length > Tolerance)
		{
			return false;
		}
		const double T = FVector2D::DotProduct(C - A, AB) / (Length * Length);
		return T >= -Tolerance / Length && T <= 1.0 + Tolerance / Length;
	}

	/** Two links conflict when they cross, overlap, or one runs through the other's pillar. */
	bool Conflict(const TArray<FVector2D>& P, const FIntPoint& E, const FIntPoint& F)
	{
		constexpr double Tolerance = 0.01; // cm
		const int32 Shared = (E.X == F.X || E.X == F.Y) ? E.X : ((E.Y == F.X || E.Y == F.Y) ? E.Y : INDEX_NONE);
		if (Shared != INDEX_NONE)
		{
			// Sharing a pillar is fine unless the two links leave it in the same direction (they overlap).
			const int32 OtherE = (E.X == Shared) ? E.Y : E.X;
			const int32 OtherF = (F.X == Shared) ? F.Y : F.X;
			const FVector2D DE = P[OtherE] - P[Shared];
			const FVector2D DF = P[OtherF] - P[Shared];
			const double Scale = DE.Size() * DF.Size();
			return Scale > 0.0 && FMath::Abs(Cross(DE, DF)) / Scale < 1e-6 && FVector2D::DotProduct(DE, DF) > 0.0;
		}
		const FVector2D& A = P[E.X];
		const FVector2D& B = P[E.Y];
		const FVector2D& C = P[F.X];
		const FVector2D& D = P[F.Y];
		if (OnSegment(A, B, C, Tolerance) || OnSegment(A, B, D, Tolerance) || OnSegment(C, D, A, Tolerance) || OnSegment(C, D, B, Tolerance))
		{
			return true;
		}
		const double O1 = Orient(A, B, C);
		const double O2 = Orient(A, B, D);
		const double O3 = Orient(C, D, A);
		const double O4 = Orient(C, D, B);
		return (O1 > 0.0) != (O2 > 0.0) && (O3 > 0.0) != (O4 > 0.0);
	}

	/** Walls shorter than this, or sharing less height than this, are not there (DABGeometry's own limit). */
	constexpr double MinWallSize = 1.0; // cm

	int32 FindRoot(TArray<int32>& Parent, int32 X)
	{
		while (Parent[X] != X)
		{
			Parent[X] = Parent[Parent[X]];
			X = Parent[X];
		}
		return X;
	}
}

namespace DABGraph
{
	double SignedArea(const TArray<FVector2D>& Polygon)
	{
		double Sum = 0.0;
		for (int32 I = 0; I < Polygon.Num(); ++I)
		{
			Sum += Cross(Polygon[I], Polygon[(I + 1) % Polygon.Num()]);
		}
		return 0.5 * Sum;
	}

	int32 CountFacesWithEdge(const TArray<FDABGraphFace>& Faces, int32 A, int32 B)
	{
		int32 Count = 0;
		for (const FDABGraphFace& Face : Faces)
		{
			for (int32 I = 0; I < Face.Nodes.Num(); ++I)
			{
				const int32 U = Face.Nodes[I];
				const int32 V = Face.Nodes[(I + 1) % Face.Nodes.Num()];
				if ((U == A && V == B) || (U == B && V == A))
				{
					++Count;
					break;
				}
			}
		}
		return Count;
	}

	FDABGraphResult FindRooms(const TArray<FVector2D>& Points, const TArray<FIntPoint>& InEdges)
	{
		return FindRooms(Points, InEdges, TArray<FVector2D>());
	}

	FDABGraphResult FindRooms(const TArray<FVector2D>& Points, const TArray<FIntPoint>& InEdges, const TArray<FVector2D>& EdgeSpans)
	{
		FDABGraphResult Result;
		const int32 N = Points.Num();
		const bool bSpans = EdgeSpans.Num() == InEdges.Num();

		// Unique, valid, undirected edges that make a wall, with their spans and where they came from.
		TArray<FIntPoint> Edges;
		TArray<FVector2D> Spans;
		TArray<int32> InputIndex;
		for (int32 I = 0; I < InEdges.Num(); ++I)
		{
			const FIntPoint& E = InEdges[I];
			if (E.X == E.Y || E.X < 0 || E.Y < 0 || E.X >= N || E.Y >= N)
			{
				continue;
			}
			const FVector2D Span = bSpans ? EdgeSpans[I] : FVector2D(0.0, 1.0);
			if (FVector2D::Distance(Points[E.X], Points[E.Y]) < MinWallSize || Span.Y - Span.X < MinWallSize)
			{
				continue; // one pillar on the other, or no shared height: no wall
			}
			const FIntPoint Key(FMath::Min(E.X, E.Y), FMath::Max(E.X, E.Y));
			if (!Edges.Contains(Key))
			{
				Edges.Add(Key);
				Spans.Add(Span);
				InputIndex.Add(I);
			}
		}

		// Connected groups of links; a group with any conflict gets no rooms at all.
		TArray<int32> Parent;
		Parent.SetNum(N);
		for (int32 I = 0; I < N; ++I)
		{
			Parent[I] = I;
		}
		for (const FIntPoint& E : Edges)
		{
			Parent[FindRoot(Parent, E.X)] = FindRoot(Parent, E.Y);
		}
		TSet<int32> BadGroups;
		for (int32 I = 0; I < Edges.Num(); ++I)
		{
			for (int32 J = I + 1; J < Edges.Num(); ++J)
			{
				// Walls on different floors (spans meeting at most at a floor line) never conflict.
				const double SharedHeight = FMath::Min(Spans[I].Y, Spans[J].Y) - FMath::Max(Spans[I].X, Spans[J].X);
				if (SharedHeight >= MinWallSize && Conflict(Points, Edges[I], Edges[J]))
				{
					// Report in the caller's edge indices.
					Result.Crossings.Add(FIntPoint(InputIndex[I], InputIndex[J]));
					BadGroups.Add(FindRoot(Parent, Edges[I].X));
					BadGroups.Add(FindRoot(Parent, Edges[J].X));
				}
			}
		}

		// Adjacency of the good groups, then prune dead ends until only cycles (and bridges between them) remain.
		TArray<TArray<int32>> Adjacent;
		Adjacent.SetNum(N);
		for (const FIntPoint& E : Edges)
		{
			if (!BadGroups.Contains(FindRoot(Parent, E.X)))
			{
				Adjacent[E.X].Add(E.Y);
				Adjacent[E.Y].Add(E.X);
			}
		}
		bool bPruned = true;
		while (bPruned)
		{
			bPruned = false;
			for (int32 V = 0; V < N; ++V)
			{
				if (Adjacent[V].Num() == 1)
				{
					const int32 Other = Adjacent[V][0];
					Adjacent[V].Reset();
					Adjacent[Other].Remove(V);
					bPruned = true;
				}
			}
		}

		// Neighbours counter-clockwise by angle.
		for (int32 V = 0; V < N; ++V)
		{
			const FVector2D Origin = Points[V];
			Adjacent[V].Sort([&Points, Origin](int32 L, int32 R)
			{
				const FVector2D DL = Points[L] - Origin;
				const FVector2D DR = Points[R] - Origin;
				return FMath::Atan2(DL.Y, DL.X) < FMath::Atan2(DR.Y, DR.X);
			});
		}

		// Walk every half-edge once, keeping the face on the left: at V, arriving from U, leave towards the
		// neighbour just clockwise of U. Bounded faces come out counter-clockwise (positive area).
		TSet<FIntPoint> Used;
		for (int32 Start = 0; Start < N; ++Start)
		{
			for (const int32 First : Adjacent[Start])
			{
				if (Used.Contains(FIntPoint(Start, First)))
				{
					continue;
				}
				TArray<int32> Walk;
				int32 U = Start;
				int32 V = First;
				bool bClosed = false;
				for (int32 Guard = 0; Guard <= 2 * Edges.Num() + 2; ++Guard)
				{
					Used.Add(FIntPoint(U, V));
					Walk.Add(U);
					const TArray<int32>& Around = Adjacent[V];
					const int32 Index = Around.IndexOfByKey(U);
					const int32 W = Around[(Index - 1 + Around.Num()) % Around.Num()];
					U = V;
					V = W;
					if (U == Start && V == First)
					{
						bClosed = true;
						break;
					}
				}
				if (!bClosed || Walk.Num() < 3)
				{
					continue;
				}
				TArray<FVector2D> Polygon;
				for (const int32 Node : Walk)
				{
					Polygon.Add(Points[Node]);
				}
				const double Area = SignedArea(Polygon);
				if (Area <= 0.0)
				{
					continue; // an outer boundary
				}
				TSet<int32> Seen;
				bool bRepeats = false;
				for (const int32 Node : Walk)
				{
					bool bAlready = false;
					Seen.Add(Node, &bAlready);
					bRepeats |= bAlready;
				}
				if (bRepeats)
				{
					Result.SkippedFaceNodes.Append(Walk);
					continue;
				}
				FDABGraphFace Face;
				Face.Nodes = MoveTemp(Walk);
				Face.Area = Area;
				Result.Faces.Add(MoveTemp(Face));
			}
		}
		return Result;
	}
}
