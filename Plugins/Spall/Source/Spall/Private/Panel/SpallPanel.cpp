// The panel: event -> cuts on a worker -> publish on the game thread (SPEC-spall-panel "Behaviour").

#include "SpallPanel.h"

#include "AI/NavigationSystemBase.h"
#include "Algo/Reverse.h"
#include "Async/Async.h"
#include "Async/ParallelFor.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "HAL/IConsoleManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "CompGeom/Delaunay2.h"
#include "Curve/GeneralPolygon2.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "PhysicsEngine/BodySetup.h"
#include "SpallLog.h"
#include "SpallMaterial.h"
#include "SpallMaterialRules.h"
#include "SpallPanelPreset.h"
#include "SpallGameplayLibrary.h"
#include "SpallCuts.h"
#include "SpallDecoration.h"
#include "SpallCutter.h"
#include "SpallSettings.h"
#include "SpallStimuli.h"
#include "SpallSubsystem.h"
#include "SpallTileBox.h"
#if WITH_EDITOR
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "Logging/MessageLog.h"
#include "Misc/UObjectToken.h"
#endif
#include "Tasks/Task.h"

using namespace Spall::Geo;

// ---------------------------------------------------------------------------------------------------------------------
// Immutable data a job reads: everything about the panel except its current state, copied on the game thread.
// ---------------------------------------------------------------------------------------------------------------------

struct FSpallLayerConfig
{
	ESpallLayerKind Kind = ESpallLayerKind::Sheet;
	TArray<FSpallResponse> Responses;      // one per stimulus; empty = the layer has no material (nothing breaks)
	TArray<TSharedPtr<const TArray<FPoint>>> Custom;  // per stimulus: a Custom row's outline (B3), else null
	TArray<bool> CustomJagged;             // per stimulus: that outline takes the row's jaggedness (USpallCutter::bJagged)
	float DepthCm = 0.f;
	float ThicknessCm = 0.f;
	float UVScaleCm = 100.f;
	FCutPattern Pattern;
	FCoord SimplifyTolerance = 5;
	int32 MaxVertices = 4000;
	// Edge decoration (USpallMaterial::EdgeMesh): placed by the worker, drawn by per-tile instanced meshes.
	bool bEdgeDecor = false;
	double EdgeSpacingCm = 6.0;
	FVector EdgeScale = FVector(0.03, 0.02, 0.003);
	FVector2D EdgeScaleRange = FVector2D(0.6, 1.4);
	FVector2D EdgeTiltDegrees = FVector2D(10.0, 50.0);

	const FSpallResponse* Response(ESpallStimulus S) const
	{
		return Responses.IsValidIndex(int32(S)) ? &Responses[int32(S)] : nullptr;
	}
	bool Breakable(ESpallStimulus S) const
	{
		const FSpallResponse* R = Response(S);
		return R && R->Kind != ESpallResponseKind::None;
	}
};

struct FSpallPanelConfig
{
	TArray<FSpallLayerConfig> Layers;   // preset order, front to back
	TArray<int32> SheetLayers;          // layer index of each sheet
	int32 SupportLayer = INDEX_NONE;
	FSupportLayout Members;
	FRect Bounds;
	TArray<FSegment> Anchors;
	int32 PanelId = 0;
	// The mesh tile grid over Bounds, row-major from the lower left; the last row and column take what is left.
	FCoord TileSize = 10000;
	int32 TilesX = 1;
	int32 TilesY = 1;

	int32 NumTiles() const { return TilesX * TilesY; }
	FRect TileRect(int32 Tile) const
	{
		const int32 I = Tile % TilesX, J = Tile / TilesX;
		FRect R;
		R.X0 = Bounds.X0 + I * TileSize;
		R.X1 = I == TilesX - 1 ? Bounds.X1 : R.X0 + TileSize;
		R.Y0 = Bounds.Y0 + J * TileSize;
		R.Y1 = J == TilesY - 1 ? Bounds.Y1 : R.Y0 + TileSize;
		return R;
	}
};

struct FSpallTileMesh
{
	int32 Sheet = 0;
	int32 Tile = 0;
	bool bInstance = false;     // untouched: its tile-box instance draws it, no mesh (O2)
	FSpallMeshData Face, Rim;
	UE::Geometry::FDynamicMesh3 Mesh;   // Face and Rim as the tile component takes them, built on the worker (O3)
	int32 Triangles[2] = {0, 0};
	double ConvertMs = 0.0;             // what building Mesh cost
	TArray<FTransform> Decor;   // edge pieces, panel-local
};

struct FSpallPanelJob
{
	TSharedPtr<const FSpallPanelConfig> Config;
	TArray<FLayerState> Pristine;       // per sheet
	TArray<FLayerState> States;         // per sheet: the confirmed state in, the displayed state out
	TBitArray<> Broken;                 // likewise
	TArray<FSpallPanelOp> Ops;          // confirmed events and snapshots, in order
	TArray<FSpallEvent> Replay;         // the pending predictions, drawn on top of the confirmed state
	TArray<bool> ReplayIsNew;           // ...and which of them no job has drawn yet (their change is broadcast)
	TArray<FLayerState> DisplayBefore;  // what is drawn now (finds the tiles to rebuild)
	bool bRebuild = false;              // draw every tile
	// Untouched surface as boxes (O2), copied from the panel on the game thread
	bool bBoxes = false;
	TArray<bool> CanBeWhole;            // per sheet: it has a whole-sheet box
	TArray<bool> WasWhole;              // per sheet: drawn as that box now
	TArray<uint64> PristineHashes;      // per sheet
	TBitArray<> Instanceable;           // [s * NumTiles + t]: the tile has an instance to draw it while untouched
	// Output
	TArray<bool> Whole;                 // per sheet: draw it as one box
	TArray<FLayerState> Confirmed;
	TBitArray<> ConfirmedBroken;
	TArray<uint64> ConfirmedHashes;
	TArray<FSpallChange> Changes;       // the ones to broadcast
	TArray<TSharedPtr<const FSpallDecorationSource>> DecorationSources;
	TArray<TUniquePtr<UE::Geometry::FDynamicMesh3>> ClippedDecorations;
	TArray<FSpallTileMesh> Tiles;       // every tile whose geometry changed (all of them for a rebuild)
	TArray<TArray<FRect>> RingBounds;   // per sheet, every ring's bounds (outer, then holes, per component): BuildTile
	                                    // walks only the rings that reach its tile
	TArray<uint64> SheetHashes;         // of States after Run
	double CutMs = 0.0, MeshMs = 0.0, ConvertMs = 0.0;
	UE::Tasks::FTask Task;
	bool bDone = false;

	void Run();
	FSpallChange ApplyOne(const FSpallEvent& Event);
	void BuildTile(int32 Sheet, int32 Tile, FSpallTileMesh& Out) const;
	TArray<FRect> IntactMembers() const;
};

namespace
{
	constexpr double CmPerUnit = 0.01;           // geometry units are 0.1 mm
	constexpr int32 UnitsPerEventStep = 50;      // event positions are 0.5 cm
	constexpr double EdgeFullSizeHoleCm = 25.0;  // holes this wide and wider get full-size edge pieces
	constexpr double EdgeTwistDegrees = 25.0;    // edge pieces turn up to this far in the face's plane
	constexpr double EdgeRollDegrees = 40.0;     // and roll up to this far about their own length

	/** Builds a job's changed tiles on several threads; 0 builds them one after another (comparisons, tests). */
	TAutoConsoleVariable<int32> CVarSpallParallelTiles(TEXT("spall.ParallelTiles"), 1,
		TEXT("Build a panel job's changed tiles in parallel (1) or one after another (0)."));

	/** Untouched surface as boxes (ASpallPanel::bDrawUntouchedAsBoxes); 0 turns it off for every panel rebuilt after. */
	TAutoConsoleVariable<int32> CVarSpallUntouchedBoxes(TEXT("spall.UntouchedBoxes"), 1,
		TEXT("Draw untouched sheets and tiles as boxes (1) or every tile as its own mesh (0); panels rebuilt after it changes."));


	FVector Local(double U, double V, double DepthCm) { return FVector(U, -DepthCm, V); }

	uint64 Mix64(uint64 H, uint64 V) { return H ^ (V + 0x9E3779B97F4A7C15ull + (H << 6) + (H >> 2)); }

	/** UE draws a triangle's front where its corners run clockwise: CrossProduct(B - A, C - A) points away from it. */
	void AddTri(FSpallMeshData& M, int32 A, int32 B, int32 C, const FVector& Normal)
	{
		const FVector Cross = FVector::CrossProduct(M.V[B] - M.V[A], M.V[C] - M.V[A]);
		if (FVector::DotProduct(Cross, Normal) > 0.0) { M.T.Append({A, C, B}); }
		else { M.T.Append({A, B, C}); }
	}

	/** Liang-Barsky: the part [T0, T1] of A->B inside R (closed). False when nothing of positive length is inside. */
	bool ClipSegment(const FVector2d& A, const FVector2d& B, const FRect& R, double& T0, double& T1)
	{
		T0 = 0.0;
		T1 = 1.0;
		const FVector2d D = B - A;
		auto Clip = [&T0, &T1](double P, double Q)  // keep t with P * t <= Q
		{
			if (P == 0.0) { return Q >= 0.0; }
			const double T = Q / P;
			if (P < 0.0) { if (T > T1) { return false; } T0 = FMath::Max(T0, T); }
			else { if (T < T0) { return false; } T1 = FMath::Min(T1, T); }
			return true;
		};
		return Clip(-D.X, A.X - R.X0) && Clip(D.X, R.X1 - A.X) && Clip(-D.Y, A.Y - R.Y0) && Clip(D.Y, R.Y1 - A.Y) && T1 - T0 > 1e-12;
	}

	/** Is the state, inside R, exactly R (one piece, no hole, all of it)? */
	bool IsFullRect(const TArray<FPolygon>& Clip, const FRect& R)
	{
		return Clip.Num() == 1 && Clip[0].Holes.Num() == 0 && Area(Clip[0]) == int64(R.X1 - R.X0) * int64(R.Y1 - R.Y0);
	}

	bool Overlaps(const FRect& A, const FRect& B, FCoord Margin)
	{
		return A.X0 <= B.X1 + Margin && B.X0 <= A.X1 + Margin && A.Y0 <= B.Y1 + Margin && B.Y0 <= A.Y1 + Margin;
	}

	FVector2D Centroid(const FPolygon& P)
	{
		FVector2D Sum = FVector2D::ZeroVector;
		for (const FPoint& Pt : P.Outer.Pts) { Sum += FVector2D(Pt.X, Pt.Y); }
		return P.Outer.Pts.Num() ? Sum / P.Outer.Pts.Num() * CmPerUnit : Sum;
	}
}

TArray<FRect> FSpallPanelJob::IntactMembers() const
{
	TArray<FRect> Out;
	const TArray<FRect> All = MemberRects(Config->Members, Config->Bounds);
	for (int32 i = 0; i < All.Num(); ++i)
	{
		if (!(Broken.IsValidIndex(i) && Broken[i])) { Out.Add(All[i]); }
	}
	return Out;
}

FSpallChange FSpallPanelJob::ApplyOne(const FSpallEvent& E)
{
	const FSpallPanelConfig& C = *Config;
	FSpallChange Change;
	Change.Event = E;
	const FPoint Pos{E.Pos.X * UnitsPerEventStep, E.Pos.Y * UnitsPerEventStep};
	const uint64 Before = [this] { uint64 H = 0; for (const FLayerState& S : States) { H = Mix64(H, Hash(S)); } return H; }();
	bool bSolidBefore = false;
	for (const FLayerState& S : States) { bSolidBefore |= Contains(S, Pos); }

	auto AddPieces = [this, &Change](int32 Sheet, const FCutOutcome& O)
	{
		for (const FPolygon& P : O.CutAway) { Change.Pieces.Add({Config->SheetLayers[Sheet], float(double(Area(P)) * CmPerUnit * CmPerUnit), FVector(Centroid(P), 0.0), false, P}); }
		for (const FPolygon& P : O.Dropped) { Change.Pieces.Add({Config->SheetLayers[Sheet], float(double(Area(P)) * CmPerUnit * CmPerUnit), FVector(Centroid(P), 0.0), true, P}); }
	};
	auto BreakMember = [this, &Change](int32 M)
	{
		if (Broken.IsValidIndex(M) && !Broken[M]) { Broken[M] = true; Change.SupportsNowBroken.Add(M); }
	};
	auto SheetOf = [&C](int32 Layer) { return C.SheetLayers.IndexOfByKey(Layer); };

	if (E.Type == ESpallEventType::Radial)
	{
		const FCoord Radius = FCoord(E.Size) * 200;  // 2 cm steps
		for (int32 s = 0; s < States.Num(); ++s)
		{
			const FSpallResponse* R = C.Layers[C.SheetLayers[s]].Response(E.Stimulus);
			if (!R || R->Kind == ESpallResponseKind::None) { continue; }
			if (R->Kind == ESpallResponseKind::Shatter) { AddPieces(s, Shatter(States[s], Pos)); continue; }
			FCutRequest Q;
			Q.Pattern = C.Layers[C.SheetLayers[s]].Pattern;
			Q.Shape = ECutterShape::Radial;
			Q.Pos = Pos;
			Q.Size = Radius;
			Q.Seed = E.Seed();
			Q.MergeRadius = FCoord(R->MergeRadiusCm * 100.f);
			// The material shapes the blast: how torn its edge is, and its stretch along the panel (wood along its boards).
			Q.Jag = uint16(FMath::Clamp(FMath::RoundToInt(R->Jaggedness * 1000.f), 0, 600));
			Q.Aspect16 = uint16(FMath::Clamp(FMath::RoundToInt(R->Aspect * 16.f), 16, 4096));
			AddPieces(s, ApplyCut(States[s], Pristine[s], Q, C.Anchors, IntactMembers(), C.Layers[C.SheetLayers[s]].SimplifyTolerance,
				C.Layers[C.SheetLayers[s]].MaxVertices));
		}
		if (C.SupportLayer != INDEX_NONE && C.Layers[C.SupportLayer].Breakable(E.Stimulus))
		{
			for (int32 m = 0; m < C.Members.Count && m < 16; ++m) { if (E.SupportBreakMask & (1 << m)) { BreakMember(m); } }
		}
	}
	else if (E.Type == ESpallEventType::Point)
	{
		// Walk the layers from the face that was hit; None stops the walk, a cut carries on only if it penetrates, and an
		// intact member the cut cannot break stops it too (a stud stops a bullet).
		TArray<int32> Order;
		for (int32 l = 0; l < C.Layers.Num(); ++l) { Order.Add(l); }
		if (E.Flags & 1) { Algo::Reverse(Order); }
		bool bGo = true;
		bool bBreaks = false;
		FPolygon LastCutter;
		for (const int32 L : Order)
		{
			if (!bGo) { break; }
			const FSpallLayerConfig& Layer = C.Layers[L];
			if (Layer.Kind == ESpallLayerKind::Support)
			{
				if (LastCutter.Outer.Pts.Num() < 3) { continue; }
				for (const int32 m : MembersUnder(LastCutter, C.Members, C.Bounds))
				{
					if (Broken.IsValidIndex(m) && Broken[m]) { continue; }
					if (bBreaks && Layer.Breakable(E.Stimulus)) { BreakMember(m); }
					else { bGo = false; }
				}
				continue;
			}
			const int32 s = SheetOf(L);
			const FSpallResponse* R = Layer.Response(E.Stimulus);
			if (!R || R->Kind == ESpallResponseKind::None) { bGo = false; continue; }
			if (R->Kind == ESpallResponseKind::Shatter)
			{
				AddPieces(s, Shatter(States[s], Pos));
				bGo = R->bPenetrates;
				continue;
			}
			const int32 Stim = int32(E.Stimulus);
			FCutRequest Q = SpallCuts::PointRequest(*R, Layer.Custom.IsValidIndex(Stim) ? Layer.Custom[Stim] : TSharedPtr<const TArray<FPoint>>(),
				Layer.CustomJagged.IsValidIndex(Stim) && Layer.CustomJagged[Stim], Pos, E.Size, E.Dir, E.Seed());
			Q.Pattern = Layer.Pattern;
			AddPieces(s, ApplyCut(States[s], Pristine[s], Q, C.Anchors, IntactMembers(), Layer.SimplifyTolerance, Layer.MaxVertices, &LastCutter));
			bBreaks = R->bBreaksSupports;
			bGo = R->bPenetrates;
		}
	}

	// Members that just broke may have been the only thing holding a piece of a sheet.
	if (Change.SupportsNowBroken.Num() > 0)
	{
		const TArray<FRect> Intact = IntactMembers();
		for (int32 s = 0; s < States.Num(); ++s)
		{
			FCutOutcome O;
			O.Dropped = Prune(States[s], C.Anchors, Intact);
			AddPieces(s, O);
		}
	}

	uint64 After = 0;
	bool bOpenAfter = true;
	for (const FLayerState& S : States) { After = Mix64(After, Hash(S)); bOpenAfter &= !Contains(S, Pos); }
	Change.bChanged = After != Before || Change.SupportsNowBroken.Num() > 0;
	Change.bOpenedThrough = bSolidBefore && bOpenAfter;
	return Change;
}

void FSpallPanelJob::BuildTile(int32 s, int32 t, FSpallTileMesh& Out) const
{
	const FSpallPanelConfig& C = *Config;
	const FSpallLayerConfig& L = C.Layers[C.SheetLayers[s]];
	Out.Sheet = s;
	Out.Tile = t;
	FSpallMeshData& Face = Out.Face;
	FSpallMeshData& Rim = Out.Rim;
	auto Out_Decor = [&Out](const FTransform& T) { Out.Decor.Add(T); };
	const FRect R = C.TileRect(t);
	const double Z0 = L.DepthCm, Z1 = L.DepthCm + L.ThicknessCm;
	const FVector Front(0, 1, 0), Back(0, -1, 0);
	const TArray<FPolygon> Clip = ClipToRect(States[s], R);
	// Untouched, with an instance to draw it: nothing to build (O2). Its rims are the box's sides.
	if (bBoxes && Instanceable.IsValidIndex(s * C.NumTiles() + t) && Instanceable[s * C.NumTiles() + t] && IsFullRect(Clip, R))
	{
		Out.bInstance = true;
		return;
	}

	// Faces: the sheet clipped to the tile (the seams between tiles are coplanar and get no rim).
	for (const FPolygon& P : Clip)
	{
		UE::Geometry::FGeneralPolygon2d G;
		UE::Geometry::FPolygon2d Outer;
		for (const FPoint& Pt : P.Outer.Pts) { Outer.AppendVertex(FVector2d(Pt.X * CmPerUnit, Pt.Y * CmPerUnit)); }
		G.SetOuter(Outer);
		for (const FRing& H : P.Holes)
		{
			UE::Geometry::FPolygon2d Hole;
			for (const FPoint& Pt : H.Pts) { Hole.AppendVertex(FVector2d(Pt.X * CmPerUnit, Pt.Y * CmPerUnit)); }
			G.AddHole(Hole, false, false);
		}
		UE::Geometry::FDelaunay2 Delaunay;
		Delaunay.bAutomaticallyFixEdgesToDuplicateVertices = true;
		TArray<UE::Geometry::FIndex3i> Tris;
		TArray<FVector2d> Verts;
		Delaunay.Triangulate(G, &Tris, &Verts, true);
		for (const bool bFront : {true, false})
		{
			const int32 Base = Face.V.Num();
			for (const FVector2d& V2 : Verts)
			{
				Face.V.Add(Local(V2.X, V2.Y, bFront ? Z0 : Z1));
				Face.N.Add(bFront ? Front : Back);
				Face.UV.Add(FVector2D(V2.X / L.UVScaleCm, 1.0 - V2.Y / L.UVScaleCm));
			}
			for (const UE::Geometry::FIndex3i& T : Tris) { AddTri(Face, Base + T.A, Base + T.B, Base + T.C, bFront ? Front : Back); }
		}
	}

	// Edges that belong to the pristine sheet (the outline, doors, windows) get no decoration: only what a cut made.
	TArray<FSegment> PristineEdges;
	if (L.bEdgeDecor)
	{
		for (const FPolygon& P : Pristine[s].Components)
		{
			auto Add = [&PristineEdges](const FRing& Ring) { for (int32 i = 0; i < Ring.Pts.Num(); ++i) { PristineEdges.Add({Ring.Pts[i], Ring.Pts[(i + 1) % Ring.Pts.Num()]}); } };
			Add(P.Outer);
			for (const FRing& H : P.Holes) { Add(H); }
		}
	}
	auto OnPristine = [&PristineEdges](const FVector2d& A, const FVector2d& B)
	{
		// The two-point ring walks the edge both ways, so this asks for half of it on the pristine outline.
		FPolygon Edge;
		Edge.Outer.Pts = {FPoint{FCoord(A.X), FCoord(A.Y)}, FPoint{FCoord(B.X), FCoord(B.Y)}};
		return AnchoredLength(Edge, PristineEdges) >= (B - A).Length();
	};
	const double Spacing = FMath::Max(L.EdgeSpacingCm, 1.0);
	auto Decorate = [&](const FVector2d& A, const FVector2d& B, double Run, double Len, double T0, double T1, double SizeK)
	{
		// Pieces sit at fixed distances along the ring (Run), so neighbouring tiles agree on where they go, and their look
		// comes from where they sit, so a rebuild puts back the same ones.
		const FVector2d D = (B - A) / FMath::Max((B - A).Length(), 1e-9);
		const FVector Into(D.Y, 0.0, -D.X);  // out of the material, into the hole: panel (dy, -dx)
		const FVector Along(D.X, 0.0, D.Y);
		for (double At = (FMath::FloorToDouble((Run + T0 * Len) / Spacing) + 0.5) * Spacing; At < Run + T1 * Len; At += Spacing)
		{
			if (At < Run + T0 * Len) { continue; }
			const FVector2d P0 = A + (B - A) * ((At - Run) / Len);
			FXorShift Rng(uint32(HashCombine(GetTypeHash(int64(P0.X)), GetTypeHash(int64(P0.Y)))) ^ uint32(s * 7919));
			auto Unit = [&Rng]() { return double(Rng.Next() % 1001u) / 1000.0; };  // 0..1
			const bool bFront = (Rng.Next() & 1u) != 0;
			const double Tilt = FMath::DegreesToRadians(FMath::Lerp(L.EdgeTiltDegrees.X, L.EdgeTiltDegrees.Y, Unit()));
			const FVector Scale = L.EdgeScale * (SizeK * FMath::Lerp(L.EdgeScaleRange.X, L.EdgeScaleRange.Y, Unit()));
			// Not a dotted line: each piece slides along the edge (staying on it), turns in the face's plane and rolls.
			const double Slide = FMath::Clamp(At + (Unit() - 0.5) * 0.6 * Spacing, Run, Run + Len);
			const double Twist = FMath::DegreesToRadians((Unit() - 0.5) * 2.0 * EdgeTwistDegrees);
			const double Roll = FMath::DegreesToRadians((Unit() - 0.5) * 2.0 * EdgeRollDegrees);
			const FVector2d P = A + (B - A) * ((Slide - Run) / Len);
			const FVector Normal = bFront ? FVector(0, 1, 0) : FVector(0, -1, 0);
			const FVector In = Into * FMath::Cos(Twist) + Along * FMath::Sin(Twist);
			const FVector Side = Along * FMath::Cos(Twist) - Into * FMath::Sin(Twist);
			const FVector X = (In * FMath::Cos(Tilt) + Normal * FMath::Sin(Tilt)).GetSafeNormal();
			const FQuat Rotation = FQuat(X, Roll) * FRotationMatrix::MakeFromXY(X, Side).ToQuat();
			// Hinged on the edge at the face (a fifth of it inside the material), the rest sticking into the hole, bent
			// out of the face. The mesh is centred: the engine's 1 m cube.
			const FVector Hinge = Local(P.X * CmPerUnit, P.Y * CmPerUnit, bFront ? Z0 : Z1);
			Out_Decor(FTransform(Rotation, Hinge + X * (30.0 * Scale.X), Scale));
		}
	};

	// Rims: the sheet's real boundary edges, cut where they cross the tile, facing out of the material (outer rings CCW,
	// holes CW: (dy, -dx) is outward). A piece lying on a border two tiles share belongs to the tile on its far side.
	auto AddRing = [&](const FRing& Ring)
	{
		double Run = 0.0;  // cm along the ring: rim UVs run on across tiles
		const int32 N = Ring.Pts.Num();
		// Edge pieces shrink on small holes, or a bullet hole would be plugged by its own flaps.
		const FRect RB = Bounds(Ring);
		const double SizeK = FMath::Clamp(0.5 * double((RB.X1 - RB.X0) + (RB.Y1 - RB.Y0)) * CmPerUnit / EdgeFullSizeHoleCm, 0.2, 1.0);
		for (int32 i = 0; i < N; ++i)
		{
			const FVector2d A(Ring.Pts[i].X, Ring.Pts[i].Y), B(Ring.Pts[(i + 1) % N].X, Ring.Pts[(i + 1) % N].Y);
			const double Len = (B - A).Length() * CmPerUnit;
			double T0 = 0.0, T1 = 0.0;
			if (Len > 0.0 && ClipSegment(A, B, R, T0, T1))
			{
				const FVector2d PA = A + (B - A) * T0, PB = A + (B - A) * T1;
				const bool bOnSharedMinX = PA.X == R.X0 && PB.X == R.X0 && R.X0 != C.Bounds.X0;
				const bool bOnSharedMinY = PA.Y == R.Y0 && PB.Y == R.Y0 && R.Y0 != C.Bounds.Y0;
				if (!bOnSharedMinX && !bOnSharedMinY)
				{
					const FVector2d a = PA * CmPerUnit, b = PB * CmPerUnit, d = b - a;
					const FVector Out = FVector(d.Y, 0.0, -d.X).GetSafeNormal();  // panel (dy, -dx) in local (x = u, z = v)
					const int32 Base = Rim.V.Num();
					Rim.V.Append({Local(a.X, a.Y, Z0), Local(b.X, b.Y, Z0), Local(b.X, b.Y, Z1), Local(a.X, a.Y, Z1)});
					Rim.N.Append({Out, Out, Out, Out});
					const double U0 = (Run + T0 * Len) / L.UVScaleCm, U1 = (Run + T1 * Len) / L.UVScaleCm, T = L.ThicknessCm / L.UVScaleCm;
					Rim.UV.Append({FVector2D(U0, 0), FVector2D(U1, 0), FVector2D(U1, T), FVector2D(U0, T)});
					AddTri(Rim, Base, Base + 1, Base + 2, Out);
					AddTri(Rim, Base, Base + 2, Base + 3, Out);
					if (L.bEdgeDecor && !OnPristine(A, B)) { Decorate(A, B, Run, Len, T0, T1, SizeK); }
				}
			}
			Run += Len;
		}
	};
	// Only rings that reach the tile (bounds from Run, once per sheet): walking every ring of a damaged sheet for every
	// tile cost more than the tile's own triangulation.
	const TArray<FRect>& RB = RingBounds[s];
	int32 r = 0;
	auto Reaches = [&R](const FRect& B) { return B.X1 >= R.X0 && B.X0 <= R.X1 && B.Y1 >= R.Y0 && B.Y0 <= R.Y1; };
	for (const FPolygon& P : States[s].Components)
	{
		if (Reaches(RB[r++])) { AddRing(P.Outer); }
		for (const FRing& H : P.Holes) { if (Reaches(RB[r++])) { AddRing(H); } }
	}
}

void FSpallPanelJob::Run()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SpallPanelJob_Run);
	const FSpallPanelConfig& C = *Config;
	const int32 NumSheets = States.Num();
	TArray<uint64> BeforeHash;
	for (const FLayerState& S : DisplayBefore) { BeforeHash.Add(Hash(S)); }
	const TArray<FLayerState>& Before = DisplayBefore;
	const double T0 = FPlatformTime::Seconds();
	// The confirmed state: every machine applies the same ops in the same order.
	for (const FSpallPanelOp& Op : Ops)
	{
		if (Op.bSnapshot)
		{
			if (Op.Sheets.Num() == States.Num()) { States = Op.Sheets; }
			if (Op.Broken.Num() == Broken.Num()) { Broken = Op.Broken; }
			continue;
		}
		const FSpallChange Change = ApplyOne(Op.Event);
		if (!Op.bWasPredicted) { Changes.Add(Change); }  // a confirmed prediction was shown (and heard) already
	}
	Confirmed = States;
	ConfirmedBroken = Broken;
	ConfirmedHashes.Reset();
	for (const FLayerState& S : Confirmed) { ConfirmedHashes.Add(Hash(S)); }
	// The displayed state: this machine's pending predictions on top, replayed in order every time.
	for (int32 i = 0; i < Replay.Num(); ++i)
	{
		FSpallChange Change = ApplyOne(Replay[i]);
		if (ReplayIsNew.IsValidIndex(i) && ReplayIsNew[i])
		{
			Change.bPredicted = true;
			Changes.Add(Change);
		}
	}
	const double T1 = FPlatformTime::Seconds();
	SheetHashes.SetNum(NumSheets);
	RingBounds.SetNum(NumSheets);
	Whole.Init(false, NumSheets);
	TBitArray<> DirtyDecorations(bRebuild, DecorationSources.Num());
	TArray<TPair<int32, int32>> Work;  // (sheet, tile) to build
	for (int32 s = 0; s < NumSheets; ++s)
	{
		SheetHashes[s] = Hash(States[s]);
		// Untouched, with a box for the whole sheet: the box draws it, no tile is built (O2).
		Whole[s] = bBoxes && CanBeWhole.IsValidIndex(s) && CanBeWhole[s] && PristineHashes.IsValidIndex(s) && SheetHashes[s] == PristineHashes[s];
		const bool bChanged = !BeforeHash.IsValidIndex(s) || SheetHashes[s] != BeforeHash[s];
		if (bChanged && (Whole[s] || (WasWhole.IsValidIndex(s) && WasWhole[s])))
		{
			for (int32 i = 0; i < DecorationSources.Num(); ++i)
			{
				if (DecorationSources[i] && DecorationSources[i]->Sheet == s) { DirtyDecorations[i] = true; }
			}
		}
		if (Whole[s]) { continue; }
		// Leaving its box, every tile of the sheet is decided anew (instances for the untouched, meshes for the rest).
		const bool bLeavesBox = WasWhole.IsValidIndex(s) && WasWhole[s];
		if (!bRebuild && !bLeavesBox && BeforeHash.IsValidIndex(s) && SheetHashes[s] == BeforeHash[s]) { continue; }
		RingBounds[s].Reset();
		for (const FPolygon& P : States[s].Components)
		{
			RingBounds[s].Add(Bounds(P.Outer));
			for (const FRing& H : P.Holes) { RingBounds[s].Add(Bounds(H)); }
		}
		// The tiles to rebuild are exactly those the change reaches: the region covered by the old state or the new one but
		// not both. A far-away piece that fell out is in it; an untouched hole elsewhere is not.
		TBitArray<> Dirty(bRebuild || bLeavesBox, C.NumTiles());
		if (!bRebuild && !bLeavesBox && Before.IsValidIndex(s))
		{
			for (const FPolygon& Changed : SymmetricDifference(Before[s], States[s]))
			{
				const FRect B = Bounds(Changed.Outer);
				for (int32 i = 0; i < DecorationSources.Num(); ++i)
				{
					const auto& D = DecorationSources[i];
					if (D && D->Sheet == s && Overlaps(D->Window, B, 1)) { DirtyDecorations[i] = true; }
				}
				for (int32 t = 0; t < C.NumTiles(); ++t) { if (Overlaps(C.TileRect(t), B, 1)) { Dirty[t] = true; } }
			}
		}
		for (int32 t = 0; t < C.NumTiles(); ++t)
		{
			if (Dirty[t]) { Work.Emplace(s, t); }
		}
	}
	// Each tile is built from read-only inputs into its own slot, so tiles build in parallel with results identical to a
	// serial build (Spall.Panel.ParallelTilesMatchSerial). Triangulation was three quarters of a tile's cost.
	Tiles.SetNum(Work.Num());
	const bool bParallel = CVarSpallParallelTiles.GetValueOnAnyThread() != 0 && Work.Num() > 1;
	ParallelFor(TEXT("SpallPanelTiles"), Work.Num(), 1, [this, &Work](int32 i)
	{
		FSpallTileMesh& Out = Tiles[i];
		BuildTile(Work[i].Key, Work[i].Value, Out);
		if (!Out.bInstance)
		{
			// The component's mesh, built here rather than at publish (O3).
			const double C0 = FPlatformTime::Seconds();
			Out.Mesh = USpallLayerComponent::BuildTileMesh(Out.Face, Out.Rim, Out.Triangles);
			Out.ConvertMs = (FPlatformTime::Seconds() - C0) * 1000.0;
			Out.Face = FSpallMeshData();
			Out.Rim = FSpallMeshData();
		}
	},
		bParallel ? EParallelForFlags::Unbalanced : EParallelForFlags::ForceSingleThread);
	ClippedDecorations.SetNum(DecorationSources.Num());
	for (int32 i = 0; i < DecorationSources.Num(); ++i)
	{
		const auto& Source = DecorationSources[i];
		if (!DirtyDecorations[i] || !Source || !States.IsValidIndex(Source->Sheet)) { continue; }
		const int32 s = Source->Sheet;
		ClippedDecorations[i] = MakeUnique<UE::Geometry::FDynamicMesh3>(Source->Clip(States[s]));
	}
	CutMs = (T1 - T0) * 1000.0;
	MeshMs = (FPlatformTime::Seconds() - T1) * 1000.0;
	for (const FSpallTileMesh& M : Tiles) { ConvertMs = FMath::Max(ConvertMs, M.ConvertMs); }
	bDone = true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Components
// ---------------------------------------------------------------------------------------------------------------------

USpallLayerComponent::USpallLayerComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Fields, not setters: nothing that may create objects runs while the class default is built (CLAUDE.md).
	bEnableComplexCollision = true;
	CollisionType = CTF_UseComplexAsSimple;
	bUseAsyncCooking = true;
	DrawPath = EDynamicMeshDrawPath::StaticDraw;  // cached draw commands: the point of O3
	SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
}

UE::Geometry::FDynamicMesh3 USpallLayerComponent::BuildTileMesh(const FSpallMeshData& Face, const FSpallMeshData& Rim, int32 OutTriangles[2])
{
	using namespace UE::Geometry;
	FDynamicMesh3 Mesh;
	Mesh.EnableAttributes();
	FDynamicMeshAttributeSet* Attributes = Mesh.Attributes();
	Attributes->EnableMaterialID();
	Attributes->EnableTangents();
	FDynamicMeshNormalOverlay* Normals = Attributes->PrimaryNormals();
	FDynamicMeshNormalOverlay* Tangents = Attributes->PrimaryTangents();
	FDynamicMeshNormalOverlay* Bitangents = Attributes->PrimaryBiTangents();
	FDynamicMeshUVOverlay* UVs = Attributes->PrimaryUV();
	FDynamicMeshMaterialAttribute* Materials = Attributes->GetMaterialID();
	// Every vertex has exactly one normal, tangent, bitangent and UV, appended in step with it into a fresh mesh, so each
	// layer's element ids are the vertex ids: no index maps, and a triangle's vertex triple serves every layer.
	auto Add = [&](const FSpallMeshData& D, int32 Section)
	{
		const int32 Base = Mesh.MaxVertexID();
		FVector3f LastNormal(0.f), Tangent(1.f, 0.f, 0.f), Bitangent(0.f);
		for (int32 i = 0; i < D.V.Num(); ++i)
		{
			// Tangent +x on the surface (faces and horizontal rims: the procedural mesh's old basis exactly); on a rim whose
			// normal is +-x, +z instead (the procedural mesh left those with a zero bitangent). Bitangent = normal x tangent.
			// Faces and rim quads repeat their normal: the frame is worked out once per normal.
			const FVector3f Normal(D.N[i]);
			if (i == 0 || Normal != LastNormal)
			{
				const FVector3f Along = FMath::Abs(Normal.X) > 0.9f ? FVector3f(0.f, 0.f, 1.f) : FVector3f(1.f, 0.f, 0.f);
				Tangent = (Along - Normal * FVector3f::DotProduct(Along, Normal)).GetSafeNormal();
				Bitangent = FVector3f::CrossProduct(Normal, Tangent);
				LastNormal = Normal;
			}
			Mesh.AppendVertex(FVector3d(D.V[i]));
			Normals->AppendElement(Normal);
			Tangents->AppendElement(Tangent);
			Bitangents->AppendElement(Bitangent);
			UVs->AppendElement(FVector2f(D.UV[i]));
		}
		int32 Count = 0;
		for (int32 t = 0; t + 2 < D.T.Num(); t += 3)
		{
			const FIndex3i Tri(Base + D.T[t], Base + D.T[t + 1], Base + D.T[t + 2]);
			const int32 Id = Mesh.AppendTriangle(Tri);
			if (Id < 0) { continue; }  // a repeated or non-manifold triangle (none expected: every face and rim has its own vertices)
			Normals->SetTriangle(Id, Tri);
			Tangents->SetTriangle(Id, Tri);
			Bitangents->SetTriangle(Id, Tri);
			UVs->SetTriangle(Id, Tri);
			Materials->SetValue(Id, Section);
			++Count;
		}
		OutTriangles[Section] = Count;
	};
	Add(Face, 0);
	Add(Rim, 1);
	return Mesh;
}

void USpallLayerComponent::SetTileMesh(UE::Geometry::FDynamicMesh3&& Mesh, const int32 Triangles[2])
{
	TriangleCounts[0] = Triangles[0];
	TriangleCounts[1] = Triangles[1];
	bHasMesh = true;
	SetMesh(MoveTemp(Mesh));  // a new render proxy, and collision rebuilt (async when bUseAsyncCooking)
}

void USpallLayerComponent::SetTileMesh(const FSpallMeshData& Face, const FSpallMeshData& Rim)
{
	int32 Triangles[2] = {0, 0};
	UE::Geometry::FDynamicMesh3 Mesh = BuildTileMesh(Face, Rim, Triangles);
	SetTileMesh(MoveTemp(Mesh), Triangles);
}

void USpallLayerComponent::ClearTileMesh()
{
	bHasMesh = false;
	TriangleCounts[0] = TriangleCounts[1] = 0;
	SetMesh(UE::Geometry::FDynamicMesh3());
}

FSpallMeshData USpallLayerComponent::GetTileSection(int32 Section) const
{
	FSpallMeshData Out;
	ProcessMesh([&Out, Section](const UE::Geometry::FDynamicMesh3& Mesh)
	{
		const UE::Geometry::FDynamicMeshAttributeSet* Attributes = Mesh.Attributes();
		const UE::Geometry::FDynamicMeshMaterialAttribute* Materials = Attributes ? Attributes->GetMaterialID() : nullptr;
		const UE::Geometry::FDynamicMeshUVOverlay* UVs = Attributes ? Attributes->PrimaryUV() : nullptr;
		for (const int32 Id : Mesh.TriangleIndicesItr())
		{
			if (!Materials || Materials->GetValue(Id) != Section) { continue; }
			const UE::Geometry::FIndex3i Tri = Mesh.GetTriangle(Id);
			const UE::Geometry::FIndex3i UVTri = UVs ? UVs->GetTriangle(Id) : UE::Geometry::FIndex3i::Invalid();
			for (int32 k = 0; k < 3; ++k)
			{
				Out.T.Add(Out.V.Num());
				Out.V.Add(Mesh.GetVertex(Tri[k]));
				Out.UV.Add(UVs ? FVector2D(UVs->GetElement(UVTri[k])) : FVector2D::ZeroVector);
			}
		}
	});
	return Out;
}

void USpallLayerComponent::OnCreatePhysicsState()
{
	Super::OnCreatePhysicsState();
	// Both cook paths end here with the new body: at once when cooking synchronously, when the async cook lands
	// otherwise (UDynamicMeshComponent::FinishPhysicsAsyncCook). Telling the navmesh earlier re-tiles the old shape.
	// A tile registers before it has a mesh (empty bounds: the navmesh ignores it), so this refresh is also what puts it
	// in the navmesh at all: without it a floor panel never gets a navmesh (Spall.Host.PoC.NavRebuildsAfterCut, planted).
	// A physics state made before the first cook lands has no triangles yet and is not allowed to spend the refresh;
	// that guard is defensive, the test passes without it. A tile cut away entirely has nothing to wait for.
	const UWorld* World = GetWorld();
	const bool bHasTriangles = TriangleCounts[0] + TriangleCounts[1] > 0;
	const UBodySetup* Body = GetBodySetup();
	const bool bCollisionReady = !bHasTriangles || (Body && Body->TriMeshGeometries.Num() > 0);
	if (bNavigationDirty && bCollisionReady && World && World->IsGameWorld())
	{
		bNavigationDirty = false;
		++NumNavigationUpdates;
		FNavigationSystem::UpdateComponentData(*this);
	}
	// A tile taking over from an instance or the sheet's box: they go now, not before (a hole opens late, never early).
	if (bCollisionReady)
	{
		if (ASpallPanel* Panel = GetPanel()) { Panel->OnTileCollisionReady(this); }
	}
}

ASpallPanel* USpallLayerComponent::GetPanel() const
{
	return Cast<ASpallPanel>(GetOwner());
}

// ---------------------------------------------------------------------------------------------------------------------
// The panel
// ---------------------------------------------------------------------------------------------------------------------

ASpallPanel::ASpallPanel()
{
	PrimaryActorTick.bCanEverTick = false;
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;
}

int32 ASpallPanel::NewPanelId()
{
	const FGuid G = FGuid::NewGuid();
	const int32 Id = int32(GetTypeHash(G) & 0x7fffffff);
	return Id != 0 ? Id : 1;
}

void ASpallPanel::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	if (PanelId == 0) { PanelId = NewPanelId(); }
	Rebuild();
#if WITH_EDITORONLY_DATA
	// The editor's previews live in a transacted list: replay it, so undo and redo show exactly the previews they keep.
	if (GetWorld() && GetWorld()->WorldType == EWorldType::Editor)
	{
		for (const FSpallEvent& E : EditorPreviewEvents) { ApplyConfirmed(E); }
		if (EditorPreviewEvents.Num() > 0) { WaitForWork(); }
	}
#endif
	if (USpallSubsystem* Subsystem = GetWorld() ? GetWorld()->GetSubsystem<USpallSubsystem>() : nullptr)
	{
		Subsystem->RegisterPanel(this);  // also in editor worlds, so tests and previews can route events
	}
}

void ASpallPanel::PostRegisterAllComponents()
{
	Super::PostRegisterAllComponents();
	if (Preset && Sheets.Num() == 0 && !IsTemplate() && GetWorld()) { Rebuild(); }
}

void ASpallPanel::Destroyed()
{
	if (USpallSubsystem* Subsystem = GetWorld() ? GetWorld()->GetSubsystem<USpallSubsystem>() : nullptr)
	{
		Subsystem->UnregisterPanel(this);
	}
	Super::Destroyed();
}

#if WITH_EDITOR
void ASpallPanel::PostEditImport()
{
	Super::PostEditImport();
	PanelId = NewPanelId();  // a pasted panel is a new panel
}

void ASpallPanel::PostDuplicate(EDuplicateMode::Type DuplicateMode)
{
	Super::PostDuplicate(DuplicateMode);
	if (DuplicateMode == EDuplicateMode::Normal) { PanelId = NewPanelId(); }
}

void ASpallPanel::PostActorCreated()
{
	Super::PostActorCreated();
	if (!Preset && GetWorld() && GetWorld()->WorldType == EWorldType::Editor)
	{
		Preset = GetDefault<USpallSettings>()->DefaultPreset.LoadSynchronous();
	}
}

namespace
{
	/** Scale X and Z into WidthCm and HeightCm, scale back to 1. True when something changed. */
	bool ScaleToExtent(ASpallPanel& Panel)
	{
		const FVector S = Panel.GetActorScale3D();
		if (S.Equals(FVector::OneVector, 1e-4)) { return false; }
		Panel.WidthCm = FMath::Max(1.f, float(Panel.WidthCm * FMath::Abs(S.X)));
		Panel.HeightCm = FMath::Max(1.f, float(Panel.HeightCm * FMath::Abs(S.Z)));
		Panel.SetActorScale3D(FVector::OneVector);
		return true;
	}
}

void ASpallPanel::PostEditMove(bool bFinished)
{
	Super::PostEditMove(bFinished);
	// While a handle is dragged the panel stretches with the actor; on release it is rebuilt at its new size.
	if (bFinished && ScaleToExtent(*this)) { Rebuild(); }
}

void ASpallPanel::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	if (Event.ChangeType != EPropertyChangeType::Interactive) { ScaleToExtent(*this); }
	Super::PostEditChangeProperty(Event);  // reruns the construction script: Rebuild and the preview replay
}

void ASpallPanel::ApplyPreviewEvent(const FSpallEvent& Event, const FText& Label)
{
	if (!GEngine) { return; }
	GEngine->BeginTransaction(TEXT("Spall"), Label, this);
	Modify();
	EditorPreviewEvents.Add(Event);
	ApplyConfirmed(Event);
	WaitForWork();
	GEngine->EndTransaction();
}

void ASpallPanel::PreviewHit()
{
	FSpallEvent E;
	E.PanelId = PanelId;
	E.Type = ESpallEventType::Point;
	E.Stimulus = ESpallStimulus::Medium;
	E.Size = 128;
	E.Pos = FIntPoint(FMath::RoundToInt(WidthCm), FMath::RoundToInt(HeightCm));  // the centre, in 0.5 cm steps
	ApplyPreviewEvent(E, NSLOCTEXT("Spall", "PreviewHit", "Spall: preview hit"));
}

void ASpallPanel::PreviewBlast()
{
	FSpallEvent E;
	const FIntPoint Centre(FMath::RoundToInt(WidthCm), FMath::RoundToInt(HeightCm));
	if (!USpallGameplayLibrary::ResolveExplosion(*this, PanelUVToWorld(Centre, 0.f) + PanelNormal() * 150.0, 250.f, ESpallStimulus::ExplosionLarge, E)) { return; }
	ApplyPreviewEvent(E, NSLOCTEXT("Spall", "PreviewBlast", "Spall: preview blast"));
}

void ASpallPanel::ResetPreview()
{
	if (!GEngine) { return; }
	GEngine->BeginTransaction(TEXT("Spall"), NSLOCTEXT("Spall", "ResetPreview", "Spall: reset panel"), this);
	Modify();
	EditorPreviewEvents.Reset();
	Rebuild();
	GEngine->EndTransaction();
}

TArray<ASpallPanel::FProblem> ASpallPanel::FindProblems() const
{
	TArray<FProblem> Out;
	auto Add = [&Out](bool bError, const FText& Text) { Out.Add(FProblem{bError, Text}); };
	if (const UWorld* World = GetWorld())
	{
		for (TActorIterator<ASpallPanel> It(const_cast<UWorld*>(World)); It; ++It)
		{
			if (*It != this && It->PanelId == PanelId)
			{
				Add(true, FText::Format(NSLOCTEXT("Spall", "SharedId", "Panel id {0} is used by {1} too: events would reach the wrong panel."),
					FText::AsNumber(PanelId), FText::FromString(It->GetActorNameOrLabel())));
			}
		}
	}
	if (!Preset)
	{
		Add(false, NSLOCTEXT("Spall", "NoPreset", "No preset: the panel is empty."));
	}
	else
	{
		// B7: the preset's own problems and warnings (one support layer, materials and looks, the 16-member layout...).
		const FText PresetName = FText::FromString(Preset->GetName());
		for (const FText& T : Preset->Problems()) { Add(true, FText::Format(NSLOCTEXT("Spall", "PresetProblem", "Preset {0}: {1}"), PresetName, T)); }
		for (const FText& T : Preset->Warnings()) { Add(false, FText::Format(NSLOCTEXT("Spall", "PresetWarning", "Preset {0}: {1}"), PresetName, T)); }
		// B4: each layer material's own problems and warnings, once per material.
		TSet<const USpallMaterial*> Seen;
		for (const FSpallLayerDef& L : Preset->Layers)
		{
			bool bSeen = false;
			Seen.Add(L.Material, &bSeen);
			if (!L.Material || bSeen) { continue; }
			const FText Name = FText::FromString(L.Material->GetName());
			for (const FText& T : L.Material->Problems()) { Add(true, FText::Format(NSLOCTEXT("Spall", "MaterialProblem", "Material {0}: {1}"), Name, T)); }
			for (const FText& T : L.Material->Warnings()) { Add(false, FText::Format(NSLOCTEXT("Spall", "MaterialWarning", "Material {0}: {1}"), Name, T)); }
		}
		for (const TPair<UMaterialInterface*, TArray<FSpallInstancedMaterial>>& G : SpallMaterialRules::GroupByMaterial(SpallMaterialRules::MissingInstancedUsage(*Preset)))
		{
			FProblem& P = Out.Add_GetRef(FProblem{true, SpallMaterialRules::Describe(G.Key, G.Value)});
			if (G.Value[0].bCanFix) { P.FixUsage = G.Key; }
		}
	}
	if (MembersWanted > 16)
	{
		Add(true, FText::Format(NSLOCTEXT("Spall", "TooManyMembers", "The support layout asks for {0} members; an explosion's event carries 16, so only 16 are built. Split the panel or space the members wider."),
			FText::AsNumber(MembersWanted)));
	}
	if (!GetActorScale3D().Equals(FVector::OneVector, 1e-4))
	{
		Add(false, NSLOCTEXT("Spall", "Scaled", "The actor is scaled: size panels by WidthCm and HeightCm (scale breaks the panel's cm grid)."));
	}
	return Out;
}

void ASpallPanel::CheckForErrors()
{
	Super::CheckForErrors();
	FMessageLog MapCheck("MapCheck");
	for (const FProblem& P : FindProblems())
	{
		TSharedRef<FTokenizedMessage> Message = P.bError ? MapCheck.Error() : MapCheck.Warning();
		Message->AddToken(FUObjectToken::Create(this));
		Message->AddToken(FTextToken::Create(P.Text));
		if (P.FixUsage.IsValid()) { Message->AddToken(SpallMaterialRules::FixToken(P.FixUsage.Get())); }
	}
}
#endif

void ASpallPanel::BeginPlay()
{
	Super::BeginPlay();
	if (USpallSubsystem* Subsystem = GetWorld() ? GetWorld()->GetSubsystem<USpallSubsystem>() : nullptr)
	{
		Subsystem->RegisterPanel(this);
	}
	// The boxes and instances were made while the level loaded, before the navigation system was up, and what they told it
	// then was lost (tile meshes tell it later, when their collision lands): tell it again now (NavRebuildsAfterCut).
	for (USpallSheetBox* Box : SheetBoxes) { if (Box && Box->IsCollisionEnabled()) { RefreshNavigation(Box); } }
	for (USpallTileInstances* Instances : TileInstanceComponents) { if (Instances && Instances->IsCollisionEnabled()) { RefreshNavigation(Instances); } }
}

void ASpallPanel::EndPlay(const EEndPlayReason::Type Reason)
{
	if (USpallSubsystem* Subsystem = GetWorld() ? GetWorld()->GetSubsystem<USpallSubsystem>() : nullptr)
	{
		Subsystem->UnregisterPanel(this);
	}
	if (Running.IsValid() && !Running->bDone) { Running->Task.Wait(); }
	Running.Reset();
	Queued.Reset();
	Super::EndPlay(Reason);
}

USpallMaterial* ASpallPanel::GetLayerMaterial(int32 LayerIndex) const
{
	return Preset && Preset->Layers.IsValidIndex(LayerIndex) ? Preset->Layers[LayerIndex].Material.Get() : nullptr;
}

USpallLayerComponent* ASpallPanel::GetTileComponent(int32 SheetIndex, int32 Tile) const
{
	const int32 Index = SheetIndex * NumTiles() + Tile;
	return Tile >= 0 && Tile < NumTiles() && TileComponents.IsValidIndex(Index) ? TileComponents[Index].Get() : nullptr;
}

TArray<USpallLayerComponent*> ASpallPanel::GetSheetComponents(int32 SheetIndex) const
{
	TArray<USpallLayerComponent*> Out;
	for (int32 t = 0; t < NumTiles(); ++t) { if (USpallLayerComponent* C = GetTileComponent(SheetIndex, t)) { Out.Add(C); } }
	return Out;
}

UPrimitiveComponent* ASpallPanel::GetSheetComponentAt(int32 SheetIndex, FIntPoint UV) const
{
	const FCoord X = UV.X * UnitsPerEventStep, Y = UV.Y * UnitsPerEventStep;
	const int32 I = FMath::Clamp(int32((X - TileBounds.X0) / FMath::Max<FCoord>(TileSize, 1)), 0, TilesX - 1);
	const int32 J = FMath::Clamp(int32((Y - TileBounds.Y0) / FMath::Max<FCoord>(TileSize, 1)), 0, TilesY - 1);
	const int32 Tile = J * TilesX + I;
	switch (GetTileDraw(SheetIndex, Tile))
	{
	case ETileDraw::SheetBox: return GetSheetBox(SheetIndex);
	case ETileDraw::Instance:
	{
		const FTileSlot& Slot = TileSlots[SheetIndex * NumTiles() + Tile];
		return TileInstanceComponents.IsValidIndex(Slot.Component) ? TileInstanceComponents[Slot.Component].Get() : nullptr;
	}
	default: return GetTileComponent(SheetIndex, Tile);
	}
}

int32 ASpallPanel::NumSheetComponents() const
{
	int32 N = NumTileInstanceComponents();
	for (const TObjectPtr<USpallLayerComponent>& C : TileComponents) { N += C ? 1 : 0; }
	for (const TObjectPtr<USpallSheetBox>& B : SheetBoxes) { N += B ? 1 : 0; }
	return N;
}

ASpallPanel::ETileDraw ASpallPanel::GetTileDraw(int32 SheetIndex, int32 Tile) const
{
	const int32 Index = SheetIndex * NumTiles() + Tile;
	return Tile >= 0 && Tile < NumTiles() && TileDraw.IsValidIndex(Index) ? TileDraw[Index] : ETileDraw::None;
}

double ASpallPanel::GetDrawnFaceAreaCm2(int32 SheetIndex) const
{
	if (IsSheetWhole(SheetIndex))
	{
		return 2.0 * double(TileBounds.X1 - TileBounds.X0) * double(TileBounds.Y1 - TileBounds.Y0) * CmPerUnit * CmPerUnit;
	}
	double Sum = 0.0;
	for (int32 t = 0; t < NumTiles(); ++t)
	{
		const int32 Index = SheetIndex * NumTiles() + t;
		const FTileSlot* Slot = TileSlots.IsValidIndex(Index) ? &TileSlots[Index] : nullptr;
		if (Slot && Slot->Component != INDEX_NONE && Slot->bShown) { Sum += 2.0 * double(TileSize) * double(TileSize) * CmPerUnit * CmPerUnit; }
		USpallLayerComponent* C = GetTileComponent(SheetIndex, t);
		if (C && C->IsVisible())  // hidden: uploaded, waiting for its collision; its instance or the box still draws the tile
		{
			const FSpallMeshData Faces = C->GetTileSection(0);
			for (int32 i = 0; i + 2 < Faces.T.Num(); i += 3)
			{
				const FVector A = Faces.V[Faces.T[i]], B = Faces.V[Faces.T[i + 1]], D = Faces.V[Faces.T[i + 2]];
				Sum += 0.5 * FVector::CrossProduct(B - A, D - A).Size();
			}
		}
	}
	return Sum;
}

ASpallPanel* ASpallPanel::FromSheetComponent(const UPrimitiveComponent* Component, int32* OutLayerIndex)
{
	int32 Layer = INDEX_NONE;
	if (const USpallLayerComponent* Tile = Cast<USpallLayerComponent>(Component)) { Layer = Tile->LayerIndex; }
	else if (const USpallSheetBox* Box = Cast<USpallSheetBox>(Component)) { Layer = Box->LayerIndex; }
	else if (const USpallTileInstances* Instances = Cast<USpallTileInstances>(Component)) { Layer = Instances->LayerIndex; }
	ASpallPanel* Panel = Layer != INDEX_NONE ? Cast<ASpallPanel>(Component->GetOwner()) : nullptr;
	if (Panel && OutLayerIndex) { *OutLayerIndex = Layer; }
	return Panel;
}

int32 ASpallPanel::GetSheetTriangles(int32 SheetIndex, int32 Section) const
{
	int32 N = 0;
	for (USpallLayerComponent* C : GetSheetComponents(SheetIndex))
	{
		N += C->NumTileTriangles(Section);
	}
	return N;
}

float ASpallPanel::GetTotalThicknessCm() const
{
	return Preset ? Preset->TotalThicknessCm() : 0.f;
}

uint64 ASpallPanel::GetStateHash() const
{
	uint64 H = 0;
	for (int32 s = 0; s < Sheets.Num(); ++s) { H = Mix64(H, SheetHashes.IsValidIndex(s) ? SheetHashes[s] : Hash(Sheets[s].State)); }
	for (int32 i = 0; i < Broken.Num(); ++i) { H = Mix64(H, Broken[i] ? 0x9E3779B97F4A7C15ull : 0x7F4A7C159E3779B9ull); }
	return H;
}

bool ASpallPanel::IsOpenAt(FIntPoint UV) const
{
	const FPoint P{UV.X * UnitsPerEventStep, UV.Y * UnitsPerEventStep};
	for (const FSheet& S : Sheets) { if (Contains(S.State, P)) { return false; } }
	return Sheets.Num() > 0;
}

bool ASpallPanel::IsPassable(float MinWidthCm, float MinHeightCm) const
{
	if (Sheets.Num() == 0) { return false; }
	FLayerState Outline;  // without its openings: a door or a window is a way through
	Outline.Components.Add(FPolygon{PanelOutline, {}});
	TArray<FLayerState> Blocking;
	for (const FSheet& S : Sheets) { Blocking.Add(S.State); }
	if (Members.Count > 0)
	{
		// Intact members where they really run: clipped to the pristine sheet, so a door cuts its studs.
		FLayerState& Studs = Blocking.AddDefaulted_GetRef();
		const TArray<FRect> All = MemberRects(Members, TileBounds);
		for (int32 m = 0; m < All.Num(); ++m) { if (!IsMemberBroken(m)) { Studs.Components.Append(ClipToRect(Sheets[0].Pristine, All[m])); } }
	}
	const double W = double(MinWidthCm) * UnitsPerCm, H = double(MinHeightCm) * UnitsPerCm;
	for (const FPolygon& Open : ThroughOpenings(Outline, Blocking))
	{
		const FRect B = Bounds(Open.Outer);
		if (double(B.X1 - B.X0) >= W && double(B.Y1 - B.Y0) >= H) { return true; }
	}
	return false;
}

FIntPoint ASpallPanel::WorldToPanelUV(const FVector& World) const
{
	const FVector L = GetActorTransform().InverseTransformPosition(World);
	return FIntPoint(FMath::RoundToInt(L.X * 2.0), FMath::RoundToInt(L.Z * 2.0));
}

FVector ASpallPanel::PanelUVToWorld(FIntPoint UV, float DepthCm) const
{
	return GetActorTransform().TransformPosition(Local(UV.X * 0.5, UV.Y * 0.5, DepthCm));
}

TSharedRef<const FSpallPanelConfig> ASpallPanel::MakeConfig() const
{
	TSharedRef<FSpallPanelConfig> C = MakeShared<FSpallPanelConfig>();
	C->PanelId = PanelId;
	float Depth = 0.f;
	if (Preset)
	{
		for (int32 l = 0; l < Preset->Layers.Num(); ++l)
		{
			const FSpallLayerDef& Def = Preset->Layers[l];
			FSpallLayerConfig& L = C->Layers.AddDefaulted_GetRef();
			L.Kind = Def.Kind;
			L.DepthCm = Depth;
			L.ThicknessCm = Def.ThicknessCm;
			if (const USpallMaterial* M = Def.Material)
			{
				// One row per stimulus, project ones resolved here (their row or their LikeBuiltIn's): the worker indexes
				// this table and never reads the settings (tasks/optimization_plan.md B2).
				L.Responses.SetNum(SpallStimuli::Num());
				L.Custom.SetNum(L.Responses.Num());
				L.CustomJagged.Init(false, L.Responses.Num());
				for (int32 s = 0; s < L.Responses.Num(); ++s)
				{
					FSpallResponse& R = L.Responses[s];
					R = M->Response(ESpallStimulus(s));
					if (R.Shape != ESpallCutterShape::Custom) { continue; }
					// B3: the cutter's outline, shared with the job; an unusable or missing cutter cuts an ellipse.
					L.Custom[s] = R.Cutter ? R.Cutter->GetOutline() : nullptr;
					if (!L.Custom[s].IsValid()) { R.Shape = ESpallCutterShape::Ellipse; }
					else { L.CustomJagged[s] = R.Cutter->bJagged; }
				}
				L.UVScaleCm = M->UVScaleCm;
				if (M->bCutAlongPattern && M->HasValidPattern())
				{
					L.Pattern.Repeat = FMath::RoundToInt(double(L.UVScaleCm) * UnitsPerCm);
					L.Pattern.Origin = {FCoord(FMath::RoundToInt(M->PatternOffsetUV.X * L.Pattern.Repeat)),
						FCoord(FMath::RoundToInt(-M->PatternOffsetUV.Y * L.Pattern.Repeat))};
					L.Pattern.Columns = M->PatternCells.X;
					L.Pattern.Rows = M->PatternCells.Y;
					L.Pattern.bStagger = M->bStaggerRows;
				}
				L.SimplifyTolerance = FCoord(M->SimplifyToleranceMm * 10.f);
				L.MaxVertices = M->MaxVerticesPerLayer;
				L.bEdgeDecor = M->EdgeMesh != nullptr;
				L.EdgeSpacingCm = M->EdgeSpacingCm;
				L.EdgeScale = M->EdgeScale;
				L.EdgeScaleRange = M->EdgeScaleRange;
				L.EdgeTiltDegrees = M->EdgeTiltDegrees;
			}
			if (Def.Kind == ESpallLayerKind::Sheet) { C->SheetLayers.Add(l); }
			else if (C->SupportLayer == INDEX_NONE) { C->SupportLayer = l; }
			Depth += Def.ThicknessCm;
		}
	}
	C->Members = Members;
	// Bounds and anchors from the outline: edges on the left/right/bottom of its bounds and the edges along its top.
	FRing Outline;
	if (OutlineCm.Num() >= 3) { for (const FVector2D& P : OutlineCm) { Outline.Pts.Add(FPoint{FCoord(FMath::RoundToInt(P.X * 100.0)), FCoord(FMath::RoundToInt(P.Y * 100.0))}); } }
	else { Outline = RectRing(PanelRect(FCoord(FMath::RoundToInt(WidthCm * 100.f)), FCoord(FMath::RoundToInt(HeightCm * 100.f)))); }
	C->Bounds = Bounds(Outline);
	const FRect& B = C->Bounds;
	C->TileSize = FMath::Max<FCoord>(2500, FCoord(FMath::RoundToInt(TileSizeCm * 100.f)));
	C->TilesX = FMath::Max(1, int32((B.X1 - B.X0 + C->TileSize - 1) / C->TileSize));
	C->TilesY = FMath::Max(1, int32((B.Y1 - B.Y0 + C->TileSize - 1) / C->TileSize));
	const FCoord MidV = (B.Y0 + B.Y1) / 2;
	for (int32 i = 0; i < Outline.Pts.Num(); ++i)
	{
		const FPoint& A = Outline.Pts[i];
		const FPoint& Bp = Outline.Pts[(i + 1) % Outline.Pts.Num()];
		const bool bLeft = A.X == B.X0 && Bp.X == B.X0, bRight = A.X == B.X1 && Bp.X == B.X1;
		// Bottom and top are every non-vertical edge in the lower or upper half: a wall between pillars of different heights
		// slopes along both.
		const bool bBottom = !bLeft && !bRight && A.Y < MidV && Bp.Y < MidV;
		const bool bTop = !bLeft && !bRight && A.Y > MidV && Bp.Y > MidV;
		if ((bLeft && Anchors.bMinU) || (bRight && Anchors.bMaxU) || (bBottom && Anchors.bMinV) || (bTop && Anchors.bMaxV))
		{
			C->Anchors.Add({A, Bp});
		}
	}
	return C;
}

void ASpallPanel::BuildMembers()
{
	Members = FSupportLayout();
	MembersWanted = 0;
	SupportLayerIndex = INDEX_NONE;
	if (!Preset) { return; }
	for (int32 l = 0; l < Preset->Layers.Num(); ++l)
	{
		const FSpallLayerDef& Def = Preset->Layers[l];
		if (Def.Kind != ESpallLayerKind::Support) { continue; }
		SupportLayerIndex = l;
		const FSpallSupportLayoutDef& Lay = Def.Layout;
		int32 Count = Lay.MembersFor(Lay.bAlongV ? WidthCm : HeightCm);
		MembersWanted = Count;
		Count = FMath::Min(Count, 16);  // an explosion's event carries 16 member bits; the rest are not built
		Members.FirstCenter = FCoord(FMath::RoundToInt(Lay.FirstCenterCm * 100.f));
		Members.Spacing = FCoord(FMath::RoundToInt(Lay.SpacingCm * 100.f));
		Members.Width = FCoord(FMath::RoundToInt(Lay.WidthCm * 100.f));
		Members.Count = Count;
		Members.bAlongV = Lay.bAlongV;
		break;  // v1: one support layer
	}
}

void ASpallPanel::Rebuild()
{
	if (Running.IsValid() && !Running->bDone) { Running->Task.Wait(); }
	Running.Reset();
	Queued.Reset();
	BuildMembers();
	Broken.Init(false, Members.Count);
	ConfirmedBroken = Broken;
	Pending.Reset();
	bDisplayDirty = false;
	TSharedRef<const FSpallPanelConfig> Config = MakeConfig();

	// Pristine sheets: the outline minus the openings.
	FRing Outline;
	if (OutlineCm.Num() >= 3) { for (const FVector2D& P : OutlineCm) { Outline.Pts.Add(FPoint{FCoord(FMath::RoundToInt(P.X * 100.0)), FCoord(FMath::RoundToInt(P.Y * 100.0))}); } }
	else { Outline = RectRing(PanelRect(FCoord(FMath::RoundToInt(WidthCm * 100.f)), FCoord(FMath::RoundToInt(HeightCm * 100.f)))); }
	TArray<FRing> Openings;
	for (const FBox2D& O : OpeningsCm)
	{
		if (!O.bIsValid) { continue; }
		Openings.Add(RectRing(FRect{FCoord(FMath::RoundToInt(O.Min.X * 100.0)), FCoord(FMath::RoundToInt(O.Min.Y * 100.0)),
			FCoord(FMath::RoundToInt(O.Max.X * 100.0)), FCoord(FMath::RoundToInt(O.Max.Y * 100.0))}));
	}
	const FLayerState Untouched = Pristine(Outline, Openings);
	PanelOutline = Outline;
	Sheets.Reset();
	SheetHashes.Reset();
	for (const int32 l : Config->SheetLayers)
	{
		FSheet& S = Sheets.AddDefaulted_GetRef();
		S.LayerIndex = l;
		S.DepthCm = Config->Layers[l].DepthCm;
		S.ThicknessCm = Config->Layers[l].ThicknessCm;
		S.Pristine = Untouched;
		S.State = Untouched;
	}

	CacheDecorations();

	// One mesh component per sheet and tile (transient: rebuilt from the properties, never saved).
	TileBounds = Config->Bounds;
	TileSize = Config->TileSize;
	TilesX = Config->TilesX;
	TilesY = Config->TilesY;
	const int32 WantComponents = Sheets.Num() * NumTiles();
	for (TObjectPtr<UInstancedStaticMeshComponent>& D : DecorComponents) { if (IsValid(D)) { D->DestroyComponent(); } }
	DecorComponents.Reset();
	DecorComponents.SetNum(WantComponents);
	if (SupportComponent && !IsValid(SupportComponent)) { SupportComponent = nullptr; }
	// Tile meshes are made when a tile first needs one (GetOrCreateTileComponent): with untouched boxes, an untouched
	// wall has none at all.
	for (TObjectPtr<USpallLayerComponent>& C : TileComponents) { if (IsValid(C)) { RetireComponent(C); } }
	TileComponents.Reset();
	TileComponents.SetNum(WantComponents);
	bBoxes = bDrawUntouchedAsBoxes && CVarSpallUntouchedBoxes.GetValueOnGameThread() != 0 && GetWorld() != nullptr && !IsTemplate();
	PristineHashes.Init(Hash(Untouched), Sheets.Num());
	SheetWhole.Init(false, Sheets.Num());
	SheetModeKnown.Init(false, Sheets.Num());
	SheetFlipPending.Init(false, Sheets.Num());
	TileAwaiting.Init(false, WantComponents);
	TileDraw.Init(ETileDraw::None, WantComponents);
	BuildBoxes(*Config);

	// Members: instances of one mesh, broken ones scaled to nothing.
	if (Members.Count > 0)
	{
		if (!SupportComponent)
		{
			if (UObject* Old = StaticFindObjectFast(nullptr, this, TEXT("Supports"))) { RetireComponent(Cast<UActorComponent>(Old)); }
			SupportComponent = NewObject<UInstancedStaticMeshComponent>(this, TEXT("Supports"), RF_Transient);
			SupportComponent->SetNetAddressable();  // a movement base too (a character on a stud)
			SupportComponent->SetupAttachment(Root);
			SupportComponent->RegisterComponent();
			SupportComponent->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		}
		const FSpallLayerDef& Def = Preset->Layers[SupportLayerIndex];
		UStaticMesh* Mesh = Def.MemberMesh ? Def.MemberMesh.Get() : LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		SupportComponent->SetStaticMesh(Mesh);
		if (Def.RenderMaterial) { SupportComponent->SetMaterial(0, Def.RenderMaterial); }
		SupportComponent->ClearInstances();
		// Each member runs only where the pristine sheet is: a door or window splits it into a piece below and one above,
		// and a sloped top shortens it. One instance per piece; a broken member hides all of its pieces.
		const float Depth = Config->Layers[SupportLayerIndex].DepthCm, T = Def.ThicknessCm;
		const TArray<FRect> Strips = MemberRects(Members, Config->Bounds);
		MemberInstances.Reset();
		MemberInstanceTransforms.Reset();
		MemberInstances.SetNum(Strips.Num());
		TArray<int32> PieceMember;
		for (int32 m = 0; m < Strips.Num(); ++m)
		{
			for (const FPolygon& Piece : ClipToRect(Untouched, Strips[m]))
			{
				const FRect R = Bounds(Piece.Outer);
				const double U0 = R.X0 * CmPerUnit, U1 = R.X1 * CmPerUnit, V0 = R.Y0 * CmPerUnit, V1 = R.Y1 * CmPerUnit;
				const FVector Loc = Local(0.5 * (U0 + U1), 0.5 * (V0 + V1), Depth + T * 0.5f);
				const FVector Scale(FMath::Max(U1 - U0, 0.01) / 100.0, T / 100.0, FMath::Max(V1 - V0, 0.01) / 100.0);
				MemberInstanceTransforms.Add(FTransform(FRotator::ZeroRotator, Loc, Scale));
				PieceMember.Add(m);
			}
		}
		// All at once: one render-state and physics update instead of one per piece (load time, O2's measurements).
		const TArray<int32> Added = SupportComponent->AddInstances(MemberInstanceTransforms, /*bShouldReturnIndices*/ true);
		for (int32 i = 0; i < Added.Num() && i < PieceMember.Num(); ++i) { MemberInstances[PieceMember[i]].Add(Added[i]); }
	}
	else if (SupportComponent)
	{
		RetireComponent(SupportComponent);
		SupportComponent = nullptr;
	}

	// Draw the pristine sheets now: a rebuild job builds every mesh (none for sheets and tiles drawn as boxes).
	TSharedPtr<FSpallPanelJob> Job = MakeShared<FSpallPanelJob>();
	Job->Config = Config;
	for (const FSheet& S : Sheets) { Job->Pristine.Add(S.Pristine); Job->States.Add(S.State); }
	Job->Broken = Broken;
	Job->bRebuild = true;
	FillBoxInputs(*Job);
	Job->Run();
	Publish(Job);
}

void ASpallPanel::ApplyConfirmed(const FSpallEvent& Event, uint32 Nonce)
{
	FSpallPanelOp& Op = Queued.AddDefaulted_GetRef();
	Op.Event = Event;
	if (Nonce != 0)
	{
		const int32 Mine = Pending.IndexOfByPredicate([&Event, Nonce](const FPrediction& P)
		{
			return P.Nonce == Nonce && P.Event.PanelId == Event.PanelId && P.Event.Pos == Event.Pos;
		});
		if (Mine != INDEX_NONE)
		{
			Op.bWasPredicted = true;
			Pending.RemoveAt(Mine);
		}
	}
	Kick();
}

void ASpallPanel::ApplyPredicted(const FSpallEvent& Event, uint32 Nonce)
{
	Pending.Add(FPrediction{Event, Nonce, true});
	bDisplayDirty = true;
	Kick();
}

void ASpallPanel::ConfirmPredicted(uint32 Nonce)
{
	if (Pending.RemoveAll([Nonce](const FPrediction& P) { return P.Nonce == Nonce; }) > 0)
	{
		bDisplayDirty = true;
		Kick();
	}
}

void ASpallPanel::RejectPredicted(uint32 Nonce)
{
	ConfirmPredicted(Nonce);  // either way the prediction leaves the display; only a confirmed event adds anything
}

void ASpallPanel::SetConfirmedState(const TArray<FLayerState>& SheetStates, const TBitArray<>& BrokenMembers)
{
	FSpallPanelOp& Op = Queued.AddDefaulted_GetRef();
	Op.bSnapshot = true;
	Op.Sheets = SheetStates;
	Op.Broken = BrokenMembers;
	Kick();
}

void ASpallPanel::DebugPerturbConfirmed()
{
	WaitForWork();
	TArray<FLayerState> States;
	for (const FSheet& Sheet : Sheets) { States.Add(Sheet.Confirmed); }
	for (FLayerState& State : States)
	{
		if (State.Components.Num() > 0 && State.Components[0].Outer.Pts.Num() > 0)
		{
			State.Components[0].Outer.Pts[0].X += 1;
			break;
		}
	}
	SetConfirmedState(States, ConfirmedBroken);
	WaitForWork();
}

int32 ASpallPanel::GetMemberAt(FPoint P) const
{
	if (Members.Count <= 0 || Sheets.Num() == 0 || !Contains(Sheets[0].Pristine, P)) { return INDEX_NONE; }
	const TArray<FRect> Rects = MemberRects(Members, TileBounds);
	for (int32 m = 0; m < Rects.Num(); ++m)
	{
		const FRect& R = Rects[m];
		if (!IsMemberBroken(m) && P.X >= R.X0 && P.X <= R.X1 && P.Y >= R.Y0 && P.Y <= R.Y1) { return m; }
	}
	return INDEX_NONE;
}

float ASpallPanel::GetSupportDepthCm() const
{
	if (!Preset || !Preset->Layers.IsValidIndex(SupportLayerIndex)) { return 0.f; }
	float Depth = 0.f;
	for (int32 i = 0; i < SupportLayerIndex; ++i) { Depth += Preset->Layers[i].ThicknessCm; }
	return Depth;
}

float ASpallPanel::GetSupportThicknessCm() const
{
	return Preset && Preset->Layers.IsValidIndex(SupportLayerIndex) ? Preset->Layers[SupportLayerIndex].ThicknessCm : 0.f;
}

void ASpallPanel::RetireComponent(UActorComponent* Component)
{
	if (!Component) { return; }
	Component->DestroyComponent();
	// Out of the way: the next component of this index is created under the same stable name.
	Component->Rename(*MakeUniqueObjectName(this, Component->GetClass(), TEXT("RetiredSpallPart")).ToString(), nullptr,
		REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
}

void ASpallPanel::Kick()
{
	if (!bAsyncWork)
	{
		WaitForWork();
		return;
	}
	if (!Running.IsValid()) { StartJob(); }
}

uint64 ASpallPanel::GetConfirmedHash() const
{
	uint64 H = 0;
	for (int32 s = 0; s < Sheets.Num(); ++s) { H = Mix64(H, ConfirmedHashes.IsValidIndex(s) ? ConfirmedHashes[s] : Hash(Sheets[s].Confirmed)); }
	for (int32 i = 0; i < ConfirmedBroken.Num(); ++i) { H = Mix64(H, ConfirmedBroken[i] ? 0x9E3779B97F4A7C15ull : 0x7F4A7C159E3779B9ull); }
	return H;
}

void ASpallPanel::StartJob()
{
	if (Queued.Num() == 0 && !bDisplayDirty) { return; }
	TSharedPtr<FSpallPanelJob> Job = MakeShared<FSpallPanelJob>();
	Job->Config = MakeConfig();
	for (const FSheet& S : Sheets)
	{
		Job->Pristine.Add(S.Pristine);
		Job->States.Add(S.Confirmed);
		Job->DisplayBefore.Add(S.State);
	}
	Job->Broken = ConfirmedBroken;
	FillBoxInputs(*Job);
	Job->Ops = MoveTemp(Queued);
	Queued.Reset();
	for (FPrediction& P : Pending)
	{
		Job->Replay.Add(P.Event);
		Job->ReplayIsNew.Add(P.bNew);
		P.bNew = false;
	}
	bDisplayDirty = false;
	Running = Job;
	if (!bAsyncWork)
	{
		Job->Run();
		return;
	}
	TWeakObjectPtr<ASpallPanel> Weak(this);
	Job->Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Job, Weak]()
	{
		Job->Run();
		AsyncTask(ENamedThreads::GameThread, [Job, Weak]()
		{
			if (ASpallPanel* Panel = Weak.Get()) { Panel->Publish(Job); }
		});
	}, LowLevelTasks::ETaskPriority::BackgroundNormal);
}

bool ASpallPanel::HasPendingWork() const
{
	return Running.IsValid() || Queued.Num() > 0 || bDisplayDirty;
}

void ASpallPanel::WaitForWork()
{
	for (int32 Guard = 0; Guard < 64 && HasPendingWork(); ++Guard)
	{
		if (!Running.IsValid()) { StartJob(); }
		if (Running.IsValid())
		{
			if (Running->Task.IsValid()) { Running->Task.Wait(); }
			else if (!Running->bDone) { Running->Run(); }
			Publish(Running);
		}
	}
}

void ASpallPanel::Publish(TSharedPtr<FSpallPanelJob> Job)
{
	if (!Job.IsValid() || !Job->bDone) { return; }
	const bool bIsRunning = Running == Job;
	if (!bIsRunning && !Job->bRebuild) { return; }  // a stale job (the panel was rebuilt since)
	if (bIsRunning) { Running.Reset(); }
	TRACE_CPUPROFILER_EVENT_SCOPE(SpallPanel_Publish);
	const double T0 = FPlatformTime::Seconds();
	LastStats.Events = Job->Ops.Num();
	LastStats.CutMs = Job->CutMs;
	LastStats.MeshMs = Job->MeshMs;
	LastStats.ConvertMs = Job->ConvertMs;
	LastStats.UploadedTriangles = 0;
	LastStats.UploadedTiles = 0;
	if (Job->States.Num() == Sheets.Num())
	{
		SheetHashes = Job->SheetHashes;
		ConfirmedHashes = Job->ConfirmedHashes;
		for (int32 s = 0; s < Sheets.Num(); ++s)
		{
			Sheets[s].State = MoveTemp(Job->States[s]);
			if (Job->Confirmed.IsValidIndex(s)) { Sheets[s].Confirmed = MoveTemp(Job->Confirmed[s]); }
		}
		for (int32 i = 0; i < Job->ClippedDecorations.Num(); ++i)
		{
			if (!Job->ClippedDecorations[i]) { continue; }
			if (UDynamicMeshComponent* D = GetDecorationComponent(i))
			{
				D->SetMesh(MoveTemp(*Job->ClippedDecorations[i]));
			}
		}
		// Sheet modes first. Back to whole: the box at once. Leaving the box: once every new mesh of the sheet collides
		// (FinishFlip; at once when collision cooks synchronously), so the box blocks until then.
		for (int32 s = 0; s < Sheets.Num() && s < Job->Whole.Num(); ++s)
		{
			if (Job->Whole[s]) { SetSheetWhole(s, true); }
			else if (IsSheetWhole(s)) { SheetFlipPending[s] = true; }
			else if (!SheetModeKnown[s]) { SetSheetWhole(s, false); }
		}
		for (FSpallTileMesh& M : Job->Tiles)
		{
			const int32 Index = M.Sheet * NumTiles() + M.Tile;
			if (!TileDraw.IsValidIndex(Index)) { continue; }
			if (M.bInstance)
			{
				TileAwaiting[Index] = false;
				ShowTileInstance(M.Sheet, M.Tile, true);
				ClearTileMesh(M.Sheet, M.Tile);
				UploadDecor(M.Sheet, M.Tile, {});
				if (!IsSheetWhole(M.Sheet)) { TileDraw[Index] = ETileDraw::Instance; }
			}
			else
			{
				// Taking over from an instance or the box: uploaded hidden, handed over when its collision exists. Already a
				// mesh (or the first build): shown at once, its old collision blocking until the new one is cooked, as ever.
				const bool bTakesOver = TileDraw[Index] == ETileDraw::Instance || TileDraw[Index] == ETileDraw::SheetBox;
				USpallLayerComponent* Mesh = GetOrCreateTileComponent(M.Sheet, M.Tile);
				if (bTakesOver && Mesh)
				{
					TileAwaiting[Index] = true;
					Mesh->SetVisibility(false);
				}
				UploadTile(M.Sheet, M.Tile, M);
				UploadDecor(M.Sheet, M.Tile, M.Decor);
				if (!bTakesOver)
				{
					ShowTileInstance(M.Sheet, M.Tile, false);
					TileDraw[Index] = ETileDraw::Mesh;
				}
				else if (DecorComponents.IsValidIndex(Index) && DecorComponents[Index] && TileAwaiting[Index])
				{
					DecorComponents[Index]->SetVisibility(false);
				}
				LastStats.UploadedTriangles += M.Triangles[0] + M.Triangles[1];
			}
			++LastStats.UploadedTiles;
		}
		for (int32 s = 0; s < Sheets.Num(); ++s)
		{
			if (!SheetFlipPending[s]) { continue; }
			bool bWaiting = false;
			for (int32 t = 0; t < NumTiles() && !bWaiting; ++t) { bWaiting = TileAwaiting[s * NumTiles() + t]; }
			if (!bWaiting) { FinishFlip(s); }
		}
	}
	LastStats.Triangles = 0;
	for (int32 i = 0; i < TileComponents.Num(); ++i)
	{
		if (USpallLayerComponent* C = TileComponents[i].Get())
		{
			LastStats.Triangles += C->NumTileTriangles(0) + C->NumTileTriangles(1);
		}
	}
	// Members as displayed: hide the broken, and bring back any whose break a rejected prediction or a snapshot undid.
	if (Job->Broken.Num() == Broken.Num())
	{
		for (int32 m = 0; m < Broken.Num(); ++m)
		{
			if (Broken[m] == Job->Broken[m]) { continue; }
			Broken[m] = Job->Broken[m];
			if (!SupportComponent || !MemberInstances.IsValidIndex(m)) { continue; }
			for (const int32 Instance : MemberInstances[m])
			{
				const FTransform Shown = Broken[m] ? FTransform(FRotator::ZeroRotator, FVector::ZeroVector, FVector(0.0001))
					: (MemberInstanceTransforms.IsValidIndex(Instance) ? MemberInstanceTransforms[Instance] : FTransform::Identity);
				SupportComponent->UpdateInstanceTransform(Instance, Shown, false, true, true);
			}
		}
	}
	if (Job->ConfirmedBroken.Num() == Broken.Num()) { ConfirmedBroken = Job->ConfirmedBroken; }
#if WITH_EDITORONLY_DATA
	{
		FString Vertices;
		for (int32 i = 0; i < Job->States.Num(); ++i) { Vertices += FString::Printf(TEXT("%s%d"), i ? TEXT(" / ") : TEXT(""), VertexCount(Job->States[i])); }
		int32 BrokenCount = 0;
		for (int32 m = 0; m < Members.Count; ++m) { BrokenCount += IsMemberBroken(m) ? 1 : 0; }
		Info = FString::Printf(TEXT("id %d | hash %016llx | vertices %s | members %d (%d broken)"), PanelId, (unsigned long long)GetStateHash(), *Vertices, Members.Count, BrokenCount);
	}
#endif
	USpallSubsystem* Subsystem = GetWorld() ? GetWorld()->GetSubsystem<USpallSubsystem>() : nullptr;
	for (FSpallChange Change : Job->Changes)
	{
		for (FSpallPiece& P : Change.Pieces)
		{
			const float Depth = Job->Config->Layers.IsValidIndex(P.LayerIndex) ? Job->Config->Layers[P.LayerIndex].DepthCm : 0.f;
			P.Centre = GetActorTransform().TransformPosition(Local(P.Centre.X, P.Centre.Y, Depth));
		}
		if (Subsystem) { Subsystem->NotifyApplied(this, Change); }
		if (!Change.bChanged) { continue; }
		OnChanged.Broadcast(this, Change);
		if (Subsystem) { Subsystem->NotifyChanged(this, Change); }
	}
	LastStats.PublishMs = (FPlatformTime::Seconds() - T0) * 1000.0;
	if (Queued.Num() > 0 || bDisplayDirty) { StartJob(); }
}

void ASpallPanel::UploadTile(int32 s, int32 Tile, FSpallTileMesh& Built)
{
	USpallLayerComponent* C = GetOrCreateTileComponent(s, Tile);
	if (!C) { return; }
	C->bUseAsyncCooking = bAsyncCollision;
	C->bNavigationDirty = GetDefault<USpallSettings>()->bUpdateNavigation;
	const FSpallLayerDef* Def = Preset && Preset->Layers.IsValidIndex(Sheets[s].LayerIndex) ? &Preset->Layers[Sheets[s].LayerIndex] : nullptr;
	UMaterialInterface* FaceMat = Def && Def->RenderMaterial ? Def->RenderMaterial.Get() : UMaterial::GetDefaultMaterial(MD_Surface);
	UMaterialInterface* RimMat = Def && Def->Material && Def->Material->RimMaterial ? Def->Material->RimMaterial.Get() : FaceMat;
	if (C->GetMaterial(0) != FaceMat || C->GetMaterial(1) != RimMat || C->GetNumMaterials() != 2) { C->ConfigureMaterialSet({FaceMat, RimMat}); }
	C->SetTileMesh(MoveTemp(Built.Mesh), Built.Triangles);
}

void ASpallPanel::UploadDecor(int32 s, int32 Tile, const TArray<FTransform>& Decor)
{
	const int32 Index = s * NumTiles() + Tile;
	if (!DecorComponents.IsValidIndex(Index)) { return; }
	UInstancedStaticMeshComponent* D = DecorComponents[Index];
	if (!D && Decor.Num() == 0) { return; }
	const USpallMaterial* M = Sheets.IsValidIndex(s) ? GetLayerMaterial(Sheets[s].LayerIndex) : nullptr;
	if (!M || !M->EdgeMesh) { return; }
	if (!D)
	{
		D = NewObject<UInstancedStaticMeshComponent>(this, NAME_None, RF_Transient);
		D->SetupAttachment(Root);
		D->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		D->SetCastShadow(false);
		D->SetCanEverAffectNavigation(false);
		D->RegisterComponent();
		D->SetStaticMesh(M->EdgeMesh);
		UMaterialInterface* Mat = M->EdgeMaterial ? M->EdgeMaterial.Get() : (M->RimMaterial ? M->RimMaterial.Get() : nullptr);
		if (Mat) { D->SetMaterial(0, Mat); }
		DecorComponents[Index] = D;
	}
	D->ClearInstances();
	if (Decor.Num() > 0) { D->AddInstances(Decor, /*bShouldReturnIndices*/ false, /*bWorldSpace*/ false); }
}

USpallLayerComponent* ASpallPanel::GetOrCreateTileComponent(int32 s, int32 Tile)
{
	const int32 Index = s * NumTiles() + Tile;
	if (!TileComponents.IsValidIndex(Index) || !Sheets.IsValidIndex(s)) { return nullptr; }
	if (USpallLayerComponent* Existing = TileComponents[Index].Get()) { return Existing; }
	// Named by its index, the same on every machine, and net-addressable: a character standing on a tile replicates it as
	// its movement base, and an unstable name could not be sent (the first Steam playtest's host log: "SupportsObject:
	// SpallLayerComponent ... NOT Supported").
	const FName Name(TEXT("SpallTile"), Index + 1);
	if (UObject* Old = StaticFindObjectFast(nullptr, this, Name)) { RetireComponent(Cast<UActorComponent>(Old)); }
	USpallLayerComponent* C = NewObject<USpallLayerComponent>(this, Name, RF_Transient);
	C->SetNetAddressable();
	C->SetupAttachment(Root);
	C->LayerIndex = Sheets[s].LayerIndex;
	C->TileIndex = Tile;
	C->bUseAsyncCooking = bAsyncCollision;
	C->RegisterComponent();
	TileComponents[Index] = C;
	return C;
}

void ASpallPanel::FillBoxInputs(FSpallPanelJob& Job) const
{
	Job.DecorationSources = DecorationSources;
	Job.bBoxes = bBoxes;
	Job.PristineHashes = PristineHashes;
	Job.CanBeWhole.Reset();
	Job.WasWhole.Reset();
	for (int32 s = 0; s < Sheets.Num(); ++s)
	{
		Job.CanBeWhole.Add(GetSheetBox(s) != nullptr);
		// Leaving the box rebuilds every tile once; a sheet already waiting to leave it has its meshes uploaded (hidden), so
		// only the tiles that changed are rebuilt (the first measurement rebuilt all of them on every hit while the cooks
		// were pending: publish p95 2.0 ms).
		Job.WasWhole.Add(IsSheetWhole(s) && !SheetFlipPending[s]);
	}
	Job.Instanceable.Init(false, TileSlots.Num());
	for (int32 i = 0; i < TileSlots.Num(); ++i) { Job.Instanceable[i] = TileSlots[i].Component != INDEX_NONE; }
}

void ASpallPanel::BuildBoxes(const FSpallPanelConfig& C)
{
	for (TObjectPtr<USpallSheetBox>& B : SheetBoxes) { if (IsValid(B)) { RetireComponent(B); } }
	for (TObjectPtr<USpallTileInstances>& I : TileInstanceComponents) { if (IsValid(I)) { RetireComponent(I); } }
	SheetBoxes.Reset();
	SheetBoxes.SetNum(Sheets.Num());
	TileInstanceComponents.Reset();
	TileVariants.Reset();
	TileSlots.Reset();
	TileSlots.SetNum(Sheets.Num() * NumTiles());
	USpallSubsystem* Subsystem = GetWorld() ? GetWorld()->GetSubsystem<USpallSubsystem>() : nullptr;
	if (!bBoxes || !Subsystem || !Preset) { return; }
	// A whole-sheet box only for a plain rectangle: an opening or a sloped top keeps the sheet on its tiles.
	const bool bRectangle = OutlineCm.Num() < 3 && !OpeningsCm.ContainsByPredicate([](const FBox2D& O) { return O.bIsValid; });
	const double TileCm = double(C.TileSize) * CmPerUnit;
	for (int32 s = 0; s < Sheets.Num(); ++s)
	{
		const int32 L = Sheets[s].LayerIndex;
		const FSpallLayerDef& Def = Preset->Layers[L];
		const double S = C.Layers[L].UVScaleCm, Th = Sheets[s].ThicknessCm, Depth = Sheets[s].DepthCm;
		UMaterialInterface* Face = Def.RenderMaterial ? Def.RenderMaterial.Get() : UMaterial::GetDefaultMaterial(MD_Surface);
		UMaterialInterface* Rim = Def.Material && Def.Material->RimMaterial ? Def.Material->RimMaterial.Get() : Face;
		// Named by sheet (and variant), the same on every machine, net-addressable: a character can stand on them.
		// Each starts as the rebuild will show it (a plain rectangle: its box; otherwise: its instances), registered with
		// its collision already on: the navmesh decides relevance at registration, and a component switched on before the
		// navigation system is up was never added (Spall.Host.PoC.NavRebuildsAfterCut, 2026-10-24).
		auto Make = [this, Face, Rim](auto* Comp, UStaticMesh* Mesh, bool bShown)
		{
			Comp->SetNetAddressable();
			Comp->SetupAttachment(Root);
			Comp->SetStaticMesh(Mesh);
			Comp->SetMaterial(0, Face);
			Comp->SetMaterial(1, Rim);
			Comp->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
			Comp->SetVisibility(bShown);
			Comp->SetCollisionEnabled(bShown ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
			Comp->RegisterComponent();
		};
		auto Fresh = [this](const FString& Name) { if (UObject* Old = StaticFindObjectFast(nullptr, this, FName(*Name))) { RetireComponent(Cast<UActorComponent>(Old)); } return FName(*Name); };
		if (bRectangle)
		{
			USpallSheetBox* Box = NewObject<USpallSheetBox>(this, Fresh(FString::Printf(TEXT("SpallSheetBox_%d"), s)), RF_Transient);
			Box->LayerIndex = L;
			const double U0 = double(C.Bounds.X0) * CmPerUnit, V0 = double(C.Bounds.Y0) * CmPerUnit;
			Make(Box, Subsystem->GetBoxMesh(double(C.Bounds.X1 - C.Bounds.X0) * CmPerUnit, double(C.Bounds.Y1 - C.Bounds.Y0) * CmPerUnit, Th, S, U0, V0), true);
			Box->SetRelativeLocation(Local(U0, V0, Depth));
			SheetBoxes[s] = Box;
		}
		// One instances component per UV variant; a tile qualifies when it is full size and the pristine sheet covers it.
		// Recorded now, made when the sheet first leaves its box (EnsureInstances): an untouched wall carries none.
		TMap<FString, int32> Variants;
		for (int32 t = 0; t < NumTiles(); ++t)
		{
			const FRect R = C.TileRect(t);
			if (R.X1 - R.X0 != C.TileSize || R.Y1 - R.Y0 != C.TileSize || !IsFullRect(ClipToRect(Sheets[s].Pristine, R), R)) { continue; }
			const double U0 = double(R.X0) * CmPerUnit, V0 = double(R.Y0) * CmPerUnit;
			const FString Key = FString::Printf(TEXT("%.4f %.4f"), Spall::TileUVPhase(U0, S), Spall::TileUVPhase(V0, S));
			int32* Variant = Variants.Find(Key);
			if (!Variant)
			{
				Variant = &Variants.Add(Key, TileInstanceComponents.Add(nullptr));
				TileVariants.Add({s, U0, V0});
			}
			FTileSlot& Slot = TileSlots[s * NumTiles() + t];
			Slot.Component = *Variant;
			Slot.At = FTransform(Local(U0, V0, Depth));
			Slot.bShown = true;
		}
		if (!bRectangle) { EnsureInstances(s); }
	}
}

void ASpallPanel::EnsureInstances(int32 s)
{
	USpallSubsystem* Subsystem = GetWorld() ? GetWorld()->GetSubsystem<USpallSubsystem>() : nullptr;
	if (!Subsystem || !Preset || !Sheets.IsValidIndex(s)) { return; }
	const int32 L = Sheets[s].LayerIndex;
	const FSpallLayerDef& Def = Preset->Layers[L];
	const double S = Def.Material ? Def.Material->UVScaleCm : 100.0, Th = Sheets[s].ThicknessCm, TileCm = double(TileSize) * CmPerUnit;
	UMaterialInterface* Face = Def.RenderMaterial ? Def.RenderMaterial.Get() : UMaterial::GetDefaultMaterial(MD_Surface);
	UMaterialInterface* Rim = Def.Material && Def.Material->RimMaterial ? Def.Material->RimMaterial.Get() : Face;
	int32 Made = 0;  // variant number within the sheet: the name, the same on every machine
	for (int32 v = 0; v < TileVariants.Num(); ++v)
	{
		if (TileVariants[v].Sheet != s) { continue; }
		const int32 Number = Made++;
		if (TileInstanceComponents[v]) { continue; }
		const FName Name(*FString::Printf(TEXT("SpallTileInstances_%d_%d"), s, Number));
		if (UObject* Old = StaticFindObjectFast(nullptr, this, Name)) { RetireComponent(Cast<UActorComponent>(Old)); }
		USpallTileInstances* Instances = NewObject<USpallTileInstances>(this, Name, RF_Transient);
		Instances->LayerIndex = L;
		Instances->SetNetAddressable();  // a character can stand on it
		Instances->SetupAttachment(Root);
		Instances->SetStaticMesh(Subsystem->GetBoxMesh(TileCm, TileCm, Th, S, TileVariants[v].U0, TileVariants[v].V0));
		Instances->SetMaterial(0, Face);
		Instances->SetMaterial(1, Rim);
		Instances->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		// Registered with its collision on (the navmesh decides relevance at registration); SetSheetWhole decides after.
		Instances->RegisterComponent();
		for (int32 t = 0; t < NumTiles(); ++t)
		{
			FTileSlot& Slot = TileSlots[s * NumTiles() + t];
			if (Slot.Component != v) { continue; }
			const FTransform At = Slot.bShown ? Slot.At : FTransform(Slot.At.GetRotation(), Slot.At.GetLocation(), FVector(0.0001));
			Slot.Instance = Instances->AddInstance(At);
		}
		TileInstanceComponents[v] = Instances;
	}
}

int32 ASpallPanel::NumTileInstanceComponents() const
{
	int32 N = 0;
	for (const TObjectPtr<USpallTileInstances>& I : TileInstanceComponents) { N += I ? 1 : 0; }
	return N;
}

void ASpallPanel::SetSheetWhole(int32 s, bool bWhole)
{
	if (!SheetWhole.IsValidIndex(s)) { return; }
	USpallSheetBox* Box = GetSheetBox(s);
	bWhole = bWhole && Box != nullptr;
	if (SheetModeKnown[s] && SheetWhole[s] == bWhole) { return; }
	SheetModeKnown[s] = true;
	SheetWhole[s] = bWhole;
	if (!bWhole) { EnsureInstances(s); }
	const ECollisionEnabled::Type On = ECollisionEnabled::QueryAndPhysics, Off = ECollisionEnabled::NoCollision;
	if (Box)
	{
		Box->SetVisibility(bWhole);
		Box->SetCollisionEnabled(bWhole ? On : Off);
		RefreshNavigation(Box);
	}
	for (USpallTileInstances* Instances : TileInstanceComponents)
	{
		if (!Instances || Instances->LayerIndex != Sheets[s].LayerIndex) { continue; }
		Instances->SetVisibility(!bWhole);
		Instances->SetCollisionEnabled(bWhole ? Off : On);
		RefreshNavigation(Instances);
	}
	if (bWhole)
	{
		// The box draws all of it: every tile's mesh goes. The instances stay as they are, hidden with their component: the
		// next time the sheet leaves its box, that job rebuilds every tile and shows each instance it needs (a planted
		// "never reset them here" changed nothing, 2026-10-24).
		SheetFlipPending[s] = false;
		for (int32 t = 0; t < NumTiles(); ++t)
		{
			TileAwaiting[s * NumTiles() + t] = false;
			ClearTileMesh(s, t);
			UploadDecor(s, t, {});
			TileDraw[s * NumTiles() + t] = ETileDraw::SheetBox;
		}
	}
}

void ASpallPanel::OnTileCollisionReady(const USpallLayerComponent* TileMesh)
{
	const int32 Index = TileComponents.IndexOfByKey(TileMesh);
	if (Index == INDEX_NONE || !TileAwaiting.IsValidIndex(Index) || !TileAwaiting[Index]) { return; }
	TileAwaiting[Index] = false;
	const int32 s = Index / NumTiles(), t = Index % NumTiles();
	if (!SheetFlipPending[s])
	{
		HandOverTile(s, t);
		return;
	}
	for (int32 k = 0; k < NumTiles(); ++k) { if (TileAwaiting[s * NumTiles() + k]) { return; } }
	FinishFlip(s);
}

void ASpallPanel::HandOverTile(int32 s, int32 Tile)
{
	const int32 Index = s * NumTiles() + Tile;
	if (USpallLayerComponent* Mesh = GetTileComponent(s, Tile)) { Mesh->SetVisibility(true); }
	if (DecorComponents.IsValidIndex(Index) && DecorComponents[Index]) { DecorComponents[Index]->SetVisibility(true); }
	ShowTileInstance(s, Tile, false);
	TileDraw[Index] = ETileDraw::Mesh;
}

void ASpallPanel::FinishFlip(int32 s)
{
	SheetFlipPending[s] = false;
	SetSheetWhole(s, false);
	// Every tile the box covered: a mesh if the last job made one (it has sections), else its instance.
	for (int32 t = 0; t < NumTiles(); ++t)
	{
		const int32 Index = s * NumTiles() + t;
		if (TileDraw[Index] != ETileDraw::SheetBox) { continue; }
		const USpallLayerComponent* Mesh = GetTileComponent(s, t);
		if (Mesh && Mesh->HasTileMesh()) { HandOverTile(s, t); }
		else { TileDraw[Index] = TileSlots.IsValidIndex(Index) && TileSlots[Index].Component != INDEX_NONE ? ETileDraw::Instance : ETileDraw::None; }
	}
}

void ASpallPanel::ShowTileInstance(int32 s, int32 Tile, bool bShow)
{
	const int32 Index = s * NumTiles() + Tile;
	if (!TileSlots.IsValidIndex(Index)) { return; }
	FTileSlot& Slot = TileSlots[Index];
	if (!TileInstanceComponents.IsValidIndex(Slot.Component) || Slot.bShown == bShow) { return; }
	Slot.bShown = bShow;
	if (!TileInstanceComponents[Slot.Component]) { return; }  // not made yet: EnsureInstances makes it as the slot says
	// Zero scale, never RemoveInstance: every other tile keeps its instance index; zero scale also leaves collision.
	const FTransform T = bShow ? Slot.At : FTransform(Slot.At.GetRotation(), Slot.At.GetLocation(), FVector(0.0001));
	TileInstanceComponents[Slot.Component]->UpdateInstanceTransform(Slot.Instance, T, /*bWorldSpace*/ false, /*bMarkRenderStateDirty*/ true, /*bTeleport*/ true);
}

void ASpallPanel::ClearTileMesh(int32 s, int32 Tile)
{
	USpallLayerComponent* C = GetTileComponent(s, Tile);
	if (!C || !C->HasTileMesh()) { return; }
	C->bNavigationDirty = GetDefault<USpallSettings>()->bUpdateNavigation;
	C->ClearTileMesh();
}

void ASpallPanel::RefreshNavigation(UPrimitiveComponent* Component) const
{
	const UWorld* World = GetWorld();
	if (Component && World && World->IsGameWorld() && GetDefault<USpallSettings>()->bUpdateNavigation) { FNavigationSystem::UpdateComponentData(*Component); }
}

int32 ASpallPanel::NumEdgeDecor() const
{
	int32 N = 0;
	for (const TObjectPtr<UInstancedStaticMeshComponent>& D : DecorComponents) { N += D ? D->GetInstanceCount() : 0; }
	return N;
}

void ASpallPanel::GetEdgeDecorLocations(TArray<FVector>& Out) const
{
	for (const TObjectPtr<UInstancedStaticMeshComponent>& D : DecorComponents)
	{
		if (!D) { continue; }
		for (int32 i = 0; i < D->GetInstanceCount(); ++i)
		{
			FTransform T;
			if (D->GetInstanceTransform(i, T, /*bWorldSpace*/ true)) { Out.Add(T.GetLocation()); }
		}
	}
}
