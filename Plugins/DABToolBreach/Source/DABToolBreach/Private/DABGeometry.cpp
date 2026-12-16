#include "DABGeometry.h"

#include "Algo/Reverse.h"
#include "DABGraph.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "GeometryScript/MeshBooleanFunctions.h"
#include "GeometryScript/MeshMaterialFunctions.h"
#include "GeometryScript/MeshNormalsFunctions.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "GeometryScript/MeshUVFunctions.h"
#include "UDynamicMesh.h"
#include "UObject/Package.h"

namespace
{
	/** Pillar-local X and Y axes in world XY. */
	void PillarAxes(const FDABPillarFootprint& Pillar, FVector2D& OutAxisX, FVector2D& OutAxisY)
	{
		const double Yaw = FMath::DegreesToRadians(Pillar.YawDegrees);
		OutAxisX = FVector2D(FMath::Cos(Yaw), FMath::Sin(Yaw));
		OutAxisY = FVector2D(-FMath::Sin(Yaw), FMath::Cos(Yaw));
	}

	FVector2D ToPillarLocal(const FDABPillarFootprint& Pillar, const FVector2D& World)
	{
		FVector2D AxisX, AxisY;
		PillarAxes(Pillar, AxisX, AxisY);
		const FVector2D Offset = World - Pillar.Center;
		return FVector2D(FVector2D::DotProduct(Offset, AxisX), FVector2D::DotProduct(Offset, AxisY));
	}

	FVector2D DirToPillarLocal(const FDABPillarFootprint& Pillar, const FVector2D& Dir)
	{
		FVector2D AxisX, AxisY;
		PillarAxes(Pillar, AxisX, AxisY);
		return FVector2D(FVector2D::DotProduct(Dir, AxisX), FVector2D::DotProduct(Dir, AxisY));
	}

	/** Half the pillar's extent measured along a world direction (the box's support distance). */
	double SupportAlong(const FDABPillarFootprint& Pillar, const FVector2D& Dir)
	{
		const FVector2D Local = DirToPillarLocal(Pillar, Dir);
		return FMath::Abs(Local.X) * Pillar.HalfX + FMath::Abs(Local.Y) * Pillar.HalfY;
	}

	struct FLineExit
	{
		/** The line passes through the pillar ahead of (or abreast of) its start point. */
		bool bHits = false;
		/** Distance along the line at which it leaves the pillar. */
		double Exit = 0.0;
		/** The line runs along one of the pillar's faces (parallel and on it): an overlap would z-fight. */
		bool bGrazes = false;
	};

	/** Where a line Start + t * Dir (t >= 0 side matters) leaves the pillar footprint. */
	FLineExit ExitFromPillar(const FDABPillarFootprint& Pillar, const FVector2D& Start, const FVector2D& Dir)
	{
		constexpr double ParallelEps = 1e-6;
		constexpr double GrazeTolerance = 0.5; // cm
		const FVector2D Q = ToPillarLocal(Pillar, Start);
		const FVector2D V = DirToPillarLocal(Pillar, Dir);
		const double Half[2] = { Pillar.HalfX, Pillar.HalfY };

		FLineExit Result;
		double TMin = -TNumericLimits<double>::Max();
		double TMax = TNumericLimits<double>::Max();
		for (int32 Axis = 0; Axis < 2; ++Axis)
		{
			const double QA = Q[Axis];
			const double VA = V[Axis];
			if (FMath::Abs(VA) < ParallelEps)
			{
				if (FMath::Abs(QA) > Half[Axis] + 1e-6)
				{
					return Result; // parallel and outside: misses
				}
				if (FMath::Abs(FMath::Abs(QA) - Half[Axis]) < GrazeTolerance)
				{
					Result.bGrazes = true;
				}
				continue;
			}
			double T0 = (-Half[Axis] - QA) / VA;
			double T1 = (Half[Axis] - QA) / VA;
			if (T0 > T1)
			{
				Swap(T0, T1);
			}
			TMin = FMath::Max(TMin, T0);
			TMax = FMath::Min(TMax, T1);
		}
		if (TMin > TMax + 1e-9 || TMax < 0.0)
		{
			return Result;
		}
		Result.bHits = true;
		Result.Exit = TMax;
		return Result;
	}

	struct FEndCap
	{
		/** Distance from the pillar centre (along the wall) of this end's cap. */
		double Cap = 0.0;
		/** Distance at which the wall has fully left the pillar (the later of its two sides): the visible start. */
		double Visible = 0.0;
	};

	/**
	 * This end's cap: each of the wall's two side lines must still be inside the pillar there, so the cap never
	 * pokes out, at any angle. PillarOverlap inside the earlier exit, or 0 when a side runs along a face.
	 */
	FEndCap ComputeEndCap(const FDABPillarFootprint& Pillar, const FVector2D& Dir, const FVector2D& Right,
		double SideA, double SideB, const TCHAR* EndName, TArray<FString>& Warnings)
	{
		FEndCap End;
		const FLineExit LineA = ExitFromPillar(Pillar, Pillar.Center + Right * SideA, Dir);
		const FLineExit LineB = ExitFromPillar(Pillar, Pillar.Center + Right * SideB, Dir);
		if (!LineA.bHits || !LineB.bHits)
		{
			Warnings.Add(FString::Printf(TEXT("The wall is wider than pillar %s across, so its end shows beside the pillar."), EndName));
			const FLineExit Centre = ExitFromPillar(Pillar, Pillar.Center + Right * (0.5 * (SideA + SideB)), Dir);
			End.Visible = Centre.bHits ? Centre.Exit : 0.0;
			End.Cap = FMath::Max(0.0, End.Visible - DABGeometry::PillarOverlap);
			return End;
		}
		const double Exit = FMath::Min(LineA.Exit, LineB.Exit);
		const double Overlap = (LineA.bGrazes || LineB.bGrazes) ? 0.0 : DABGeometry::PillarOverlap;
		End.Cap = (Exit - Overlap >= 0.0) ? Exit - Overlap : FMath::Max(0.0, Exit);
		End.Visible = FMath::Max(LineA.Exit, LineB.Exit);
		return End;
	}

	void AppendBoxOnSlot(UDynamicMesh& Mesh, const FBox& Box, int32 MaterialID)
	{
		FGeometryScriptPrimitiveOptions Options;
		Options.PolygroupMode = EGeometryScriptPrimitivePolygroupMode::PerFace;
		Options.MaterialID = MaterialID;
		const FVector Size = Box.GetSize();
		const FVector BaseCentre(Box.GetCenter().X, Box.GetCenter().Y, Box.Min.Z);
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(
			&Mesh, Options, FTransform(BaseCentre), Size.X, Size.Y, Size.Z, 0, 0, 0, EGeometryScriptPrimitiveOriginMode::Base);
	}

	void SetBoxUVs(UDynamicMesh& Mesh, float UVTileSize)
	{
		const double Tile = FMath::Max(1.0, double(UVTileSize));
		FTransform Box = FTransform::Identity;
		Box.SetScale3D(FVector(Tile));
		UGeometryScriptLibrary_MeshUVFunctions::SetMeshUVsFromBoxProjection(&Mesh, 0, Box, FGeometryScriptMeshSelection(), 2);
	}
}

namespace DABGeometry
{
	void BuildColumn(UDynamicMesh& Mesh, float Width, float Length, float Height, float UVTileSize)
	{
		Mesh.Reset();

		FGeometryScriptPrimitiveOptions Options;
		Options.PolygroupMode = EGeometryScriptPrimitivePolygroupMode::PerFace;
		Options.MaterialID = 0;

		UGeometryScriptLibrary_MeshMaterialFunctions::EnableMaterialIDs(&Mesh);
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(
			&Mesh, Options, FTransform::Identity, Width, Length, Height,
			0, 0, 0, EGeometryScriptPrimitiveOriginMode::Base);
		SetBoxUVs(Mesh, UVTileSize);
	}

	bool IsInsideFootprint(const FDABPillarFootprint& Pillar, const FVector2D& WorldXY, double Tolerance)
	{
		const FVector2D Local = ToPillarLocal(Pillar, WorldXY);
		return FMath::Abs(Local.X) <= Pillar.HalfX + Tolerance && FMath::Abs(Local.Y) <= Pillar.HalfY + Tolerance;
	}

	FDABWallLayout ComputeWallLayout(const FDABWallInput& Input)
	{
		FDABWallLayout Layout;
		const FDABPillarFootprint& A = Input.A;
		const FDABPillarFootprint& B = Input.B;

		const FVector2D AB = B.Center - A.Center;
		const double Distance = AB.Size();
		if (Distance < 1e-3)
		{
			Layout.Warnings.Add(TEXT("The two pillars stand on the same spot: no wall."));
			return Layout;
		}
		const FVector2D Dir = AB / Distance;
		// UE is left-handed (X forward, Y right, Z up): Up x Forward is the RIGHT side.
		const FVector2D Right(-Dir.Y, Dir.X);
		Layout.OuterSign = Input.bFlipSides ? 1.0 : -1.0; // unflipped Outer = left of A -> B = local -Y

		const double Thickness = FMath::Max(0.1, Input.Thickness);
		const double HalfT = 0.5 * Thickness;

		// Alignment: flush with the thinner pillar on the chosen side.
		const double HalfAcross = FMath::Min(SupportAlong(A, Right), SupportAlong(B, Right));
		double Offset = 0.0;
		if (Input.Alignment != EDABWallAlignment::Centre)
		{
			if (HalfT > HalfAcross + 1e-6)
			{
				Layout.Warnings.Add(TEXT("The wall is thicker than its pillars, so it cannot be flush with them: alignment ignored, wall centred."));
			}
			else
			{
				const double Side = (Input.Alignment == EDABWallAlignment::Outer) ? Layout.OuterSign : -Layout.OuterSign;
				Offset = Side * (HalfAcross - HalfT);
			}
		}
		Layout.YMin = Offset - HalfT;
		Layout.YMax = Offset + HalfT;

		// End caps: inside each pillar, PillarOverlap past the face, never past the pillar centre.
		const FEndCap EndA = ComputeEndCap(A, Dir, Right, Layout.YMin, Layout.YMax, TEXT("A"), Layout.Warnings);
		const FEndCap EndB = ComputeEndCap(B, -Dir, Right, Layout.YMin, Layout.YMax, TEXT("B"), Layout.Warnings);
		Layout.XStart = -0.5 * Distance + EndA.Cap;
		Layout.XEnd = 0.5 * Distance - EndB.Cap;
		Layout.VisibleStart = -0.5 * Distance + EndA.Visible;
		Layout.VisibleEnd = 0.5 * Distance - EndB.Visible;

		// Height: each end from its own pillar's base to its top, straight between them, so a wall between pillars of
		// different heights slopes (owner, 2026-10-22). The origin is at the lower base; openings stay in the span
		// both pillars share, which the sloped edges never come inside.
		const double OriginZ = FMath::Min(A.BaseZ, B.BaseZ);
		Layout.HalfSpan = 0.5 * Distance;
		Layout.BottomA = A.BaseZ - OriginZ;
		Layout.BottomB = B.BaseZ - OriginZ;
		Layout.TopA = A.TopZ - OriginZ;
		Layout.TopB = B.TopZ - OriginZ;
		Layout.Height = FMath::Max(A.TopZ, B.TopZ) - OriginZ;
		Layout.FloorZ = FMath::Max(A.FloorZ, B.FloorZ) - OriginZ;
		Layout.CeilingZ = FMath::Min(A.CeilingZ, B.CeilingZ) - OriginZ;

		const FVector2D Mid = 0.5 * (A.Center + B.Center);
		Layout.Transform = FTransform(FRotator(0.0, FMath::RadiansToDegrees(FMath::Atan2(Dir.Y, Dir.X)), 0.0), FVector(Mid.X, Mid.Y, OriginZ));

		auto ToWorld = [&](double X, double Y) { return Mid + Dir * X + Right * Y; };
		Layout.EndCapCorners[0] = ToWorld(Layout.XStart, Layout.YMin);
		Layout.EndCapCorners[1] = ToWorld(Layout.XStart, Layout.YMax);
		Layout.EndCapCorners[2] = ToWorld(Layout.XEnd, Layout.YMin);
		Layout.EndCapCorners[3] = ToWorld(Layout.XEnd, Layout.YMax);

		if (Layout.GetLength() < 1.0)
		{
			Layout.Warnings.Add(TEXT("The pillars are too close together (they touch or overlap): no wall."));
			return Layout;
		}
		if (FMath::Min(Layout.TopA - Layout.BottomA, Layout.TopB - Layout.BottomB) < 1.0)
		{
			Layout.Warnings.Add(TEXT("A pillar has no height: no wall."));
			return Layout;
		}
		Layout.bValid = true;
		return Layout;
	}

	void BuildWall(UDynamicMesh& Mesh, const FDABWallLayout& Layout, float UVTileSize)
	{
		BuildWall(Mesh, Layout, nullptr, UVTileSize);
	}

	FDABOpeningLayout ComputeOpening(const FDABWallLayout& Wall, const FDABOpeningInput& Input)
	{
		FDABOpeningLayout Out;
		if (!Wall.bValid || !Input.bEnabled)
		{
			return Out;
		}
		const double Margin = OpeningMargin;
		const double Frame = (Input.FrameMode == EDABFrameMode::Procedural) ? FMath::Max(0.0, Input.FrameWidth) : 0.0;
		const bool bBottomPiece = Frame > 0.0 && Input.Kind != EDABInsertionKind::Door;
		const double VisibleLength = Wall.VisibleEnd - Wall.VisibleStart;
		const double Interior = Wall.CeilingZ - Wall.FloorZ;

		const double MaxWidth = VisibleLength - 2.0 * (Margin + Frame);
		const double MinSill = bBottomPiece ? Frame : 0.0;
		const double MaxTop = Interior - Frame;
		const double MaxHeight = MaxTop - MinSill;
		if (MaxWidth < 1.0 || MaxHeight < 1.0)
		{
			Out.Warnings.Add(TEXT("The wall is too small for this opening: no opening cut."));
			return Out;
		}

		double Width = FMath::Max(1.0, Input.Width);
		double Height = FMath::Max(1.0, Input.Height);
		if (Width > MaxWidth)
		{
			Out.Warnings.Add(FString::Printf(TEXT("Opening narrowed from %.1f to %.1f cm to fit between the pillars."), Width, MaxWidth));
			Width = MaxWidth;
		}
		if (Height > MaxHeight)
		{
			Out.Warnings.Add(FString::Printf(TEXT("Opening lowered from %.1f to %.1f cm to fit under the ceiling."), Height, MaxHeight));
			Height = MaxHeight;
		}

		double Sill = Input.Sill;
		const double MaxSill = MaxTop - Height;
		if (Sill < MinSill || Sill > MaxSill)
		{
			const double Clamped = FMath::Clamp(Sill, MinSill, MaxSill);
			Out.Warnings.Add(FString::Printf(TEXT("Sill moved from %.1f to %.1f cm to stay between the floor and the ceiling."), Sill, Clamped));
			Sill = Clamped;
		}

		const double Mid = Wall.GetVisibleMid();
		const double Lo = Wall.VisibleStart + Margin + Frame + 0.5 * Width;
		const double Hi = Wall.VisibleEnd - Margin - Frame - 0.5 * Width;
		double Centre = Mid + Input.HorizontalOffset;
		if (Centre < Lo || Centre > Hi)
		{
			const double Clamped = FMath::Clamp(Centre, Lo, Hi);
			Out.Warnings.Add(FString::Printf(TEXT("Opening moved from offset %.1f to %.1f cm to stay clear of the pillars."), Centre - Mid, Clamped - Mid));
			Centre = Clamped;
		}

		Out.bValid = true;
		Out.Width = Width;
		Out.Height = Height;
		Out.Sill = Sill;
		Out.HorizontalOffset = Centre - Mid;
		Out.CentreX = Centre;
		Out.BottomZ = Wall.FloorZ + Sill;
		Out.CentreY = 0.5 * (Wall.YMin + Wall.YMax);

		// The cutter goes 1 cm past both faces; where it would end flush with the wall's bottom or top it goes
		// 1 cm past that too, so the boolean never meets coplanar faces.
		double ZMin = Out.BottomZ - (bBottomPiece ? Frame : 0.0);
		double ZMax = Out.BottomZ + Height + Frame;
		if (ZMin <= 0.01)
		{
			ZMin = -1.0;
		}
		if (ZMax >= Wall.Height - 0.01)
		{
			ZMax = Wall.Height + 1.0;
		}
		Out.Cutter = FBox(FVector(Centre - 0.5 * Width - Frame, Wall.YMin - 1.0, ZMin), FVector(Centre + 0.5 * Width + Frame, Wall.YMax + 1.0, ZMax));

		if (Frame > 0.0)
		{
			const double HalfDepth = 0.5 * ((Wall.YMax - Wall.YMin) + FMath::Max(0.0, Input.FrameExtraDepth));
			const double Y0 = Out.CentreY - HalfDepth;
			const double Y1 = Out.CentreY + HalfDepth;
			const double L = Centre - 0.5 * Width;
			const double R = Centre + 0.5 * Width;
			const double B = Out.BottomZ;
			const double T = Out.BottomZ + Height;
			Out.FramePieces.Add(FBox(FVector(L - Frame, Y0, B), FVector(L, Y1, T)));                 // left jamb
			Out.FramePieces.Add(FBox(FVector(R, Y0, B), FVector(R + Frame, Y1, T)));                 // right jamb
			Out.FramePieces.Add(FBox(FVector(L - Frame, Y0, T), FVector(R + Frame, Y1, T + Frame))); // head
			if (bBottomPiece)
			{
				Out.FramePieces.Add(FBox(FVector(L - Frame, Y0, B - Frame), FVector(R + Frame, Y1, B))); // sill
			}
		}
		return Out;
	}

	void BuildWall(UDynamicMesh& Mesh, const FDABWallLayout& Layout, const FDABOpeningLayout* Opening, float UVTileSize)
	{
		Mesh.Reset();
		if (!Layout.bValid)
		{
			return;
		}

		FGeometryScriptPrimitiveOptions Options;
		Options.PolygroupMode = EGeometryScriptPrimitivePolygroupMode::PerFace;
		Options.MaterialID = 2;

		const FVector Centre(0.5 * (Layout.XStart + Layout.XEnd), 0.5 * (Layout.YMin + Layout.YMax), 0.0);
		UGeometryScriptLibrary_MeshMaterialFunctions::EnableMaterialIDs(&Mesh);
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(
			&Mesh, Options, FTransform(Centre), Layout.GetLength(), Layout.YMax - Layout.YMin, Layout.Height,
			0, 0, 0, EGeometryScriptPrimitiveOriginMode::Base);
		if (Layout.IsSloped())
		{
			// Pillars of different heights or bases: the box's bottom and top corners move onto the straight edges
			// from one pillar to the other. A level wall is left exactly as the box, so its bakes stay up to date.
			Mesh.EditMesh([&Layout](UE::Geometry::FDynamicMesh3& Edit)
			{
				for (const int32 Vid : Edit.VertexIndicesItr())
				{
					FVector3d P = Edit.GetVertex(Vid);
					P.Z = P.Z < 0.5 * Layout.Height ? Layout.BottomAt(P.X) : Layout.TopAt(P.X);
					Edit.SetVertex(Vid, P);
				}
			});
			UGeometryScriptLibrary_MeshNormalsFunctions::SetPerFaceNormals(&Mesh);
		}

		// Slot by face direction: Outer face 0, Inner face 1, everything else stays Edge (2). This has to happen
		// before the cut, or the reveal faces would be sorted by direction too.
		const double OuterSign = Layout.OuterSign;
		Mesh.EditMesh([OuterSign](UE::Geometry::FDynamicMesh3& Edit)
		{
			UE::Geometry::FDynamicMeshMaterialAttribute* MaterialIDs = Edit.Attributes()->GetMaterialID();
			for (const int32 Tid : Edit.TriangleIndicesItr())
			{
				const double FacingOuter = Edit.GetTriNormal(Tid).Y * OuterSign;
				MaterialIDs->SetValue(Tid, FacingOuter > 0.9 ? 0 : (FacingOuter < -0.9 ? 1 : 2));
			}
		});

		if (Opening && Opening->bValid)
		{
			UDynamicMesh* Cutter = NewObject<UDynamicMesh>(GetTransientPackage());
			UGeometryScriptLibrary_MeshMaterialFunctions::EnableMaterialIDs(Cutter);
			AppendBoxOnSlot(*Cutter, Opening->Cutter, 3);

			FGeometryScriptMeshBooleanOptions BooleanOptions;
			BooleanOptions.bFillHoles = true;
			BooleanOptions.bSimplifyOutput = true;
			UGeometryScriptLibrary_MeshBooleanFunctions::ApplyMeshBoolean(
				&Mesh, FTransform::Identity, Cutter, FTransform::Identity, EGeometryScriptBooleanOperation::Subtract, BooleanOptions);
			Cutter->MarkAsGarbage();

			for (const FBox& Piece : Opening->FramePieces)
			{
				AppendBoxOnSlot(Mesh, Piece, 4);
			}
		}
		SetBoxUVs(Mesh, UVTileSize);
	}

	FRoomPolygon ComputeRoomPolygon(const TArray<FVector2D>& Loop, const TArray<double>& InsetPerEdge)
	{
		FRoomPolygon Out;
		const int32 N = Loop.Num();
		if (N < 3 || InsetPerEdge.Num() != N)
		{
			Out.Warnings.Add(TEXT("A room needs at least three pillars."));
			return Out;
		}
		auto Direction = [&Loop, N](int32 Edge)
		{
			return (Loop[(Edge + 1) % N] - Loop[Edge]).GetSafeNormal();
		};
		// Left of a counter-clockwise loop is inside: the left normal of (x, y) is (-y, x).
		auto Inward = [](const FVector2D& D) { return FVector2D(-D.Y, D.X); };

		// Where each inset edge starts and ends; corners are where neighbouring inset edges meet.
		TArray<FVector2D> EdgeStart;
		TArray<FVector2D> EdgeEnd;
		EdgeStart.SetNum(N);
		EdgeEnd.SetNum(N);
		for (int32 I = 0; I < N; ++I)
		{
			const int32 Prev = (I - 1 + N) % N;
			const FVector2D DA = Direction(Prev);
			const FVector2D DB = Direction(I);
			const FVector2D QA = Loop[Prev] + Inward(DA) * InsetPerEdge[Prev];
			const FVector2D QB = Loop[I] + Inward(DB) * InsetPerEdge[I];
			const double Denominator = DA.X * DB.Y - DA.Y * DB.X;
			if (FMath::Abs(Denominator) < 1e-9)
			{
				// A straight run through this pillar: the two inset lines are parallel (a step if the walls differ).
				EdgeEnd[Prev] = Loop[I] + Inward(DA) * InsetPerEdge[Prev];
				EdgeStart[I] = QB;
				continue;
			}
			const FVector2D Delta = QB - QA;
			const double S = (Delta.X * DB.Y - Delta.Y * DB.X) / Denominator;
			EdgeEnd[Prev] = QA + DA * S;
			EdgeStart[I] = EdgeEnd[Prev];
		}

		// Walls too thick for the room turn inset edges around (the outline can still have a positive area,
		// e.g. inverted on both axes), so check every edge still runs the way its wall does.
		bool bInverted = false;
		for (int32 I = 0; I < N; ++I)
		{
			bInverted |= FVector2D::DotProduct(EdgeEnd[I] - EdgeStart[I], Direction(I)) <= 0.01;
			Out.Points.Add(EdgeStart[I]);
			if (!EdgeEnd[I].Equals(EdgeStart[(I + 1) % N], 0.01))
			{
				Out.Points.Add(EdgeEnd[I]);
			}
		}
		Out.Area = DABGraph::SignedArea(Out.Points);
		if (bInverted || Out.Area < 1.0)
		{
			Out.Warnings.Add(TEXT("The walls are too thick for this room: no outline inside them."));
			return Out;
		}
		Out.bValid = true;
		return Out;
	}

}
