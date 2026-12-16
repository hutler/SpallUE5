// Spall.Geometry.*: the integer core, pinned with exact values (SPEC-spall-geometry "Tests").

#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "SpallGeometry.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace SpallTests::Geometry
{
namespace SpallGeometryTest
{
	using namespace Spall::Geo;
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	FLayerState Sheet(FCoord W, FCoord H) { return Pristine(PanelRect(W, H)); }

	TArray<FSegment> AllEdges(FCoord W, FCoord H) { return RectAnchors(PanelRect(W, H), true, true, true, true); }

	FCutRequest Ellipse(FCoord X, FCoord Y, FCoord Size, FCoord Merge = 0)
	{
		FCutRequest R;
		R.Shape = ECutterShape::Ellipse;
		R.Pos = {X, Y};
		R.Size = Size;
		R.MergeRadius = Merge;
		return R;
	}

	/** A bar: half-length Size along Dir, half-width HalfW across it. */
	FCutRequest Bar(FCoord X, FCoord Y, FCoord Size, FCoord HalfW, uint8 Dir)
	{
		FCutRequest R;
		R.Shape = ECutterShape::Rect;
		R.Pos = {X, Y};
		R.Size = Size;
		R.Aspect16 = uint16(Size * 16 / HalfW);
		R.Dir = Dir;
		return R;
	}

	int32 HoleCount(const FLayerState& S)
	{
		int32 N = 0;
		for (const FPolygon& P : S.Components) { N += P.Holes.Num(); }
		return N;
	}
}

using namespace SpallGeometryTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallTrigTableIsExact, "Spall.Geometry.Trig.TableIsExact", SpallGeometryTest::Flags)
bool FSpallTrigTableIsExact::RunTest(const FString&)
{
	TestEqual(TEXT("sin 0"), int32(Trig::Sin256(0)), 0);
	TestEqual(TEXT("sin 64"), int32(Trig::Sin256(64)), 32767);
	TestEqual(TEXT("sin 128"), int32(Trig::Sin256(128)), 0);
	TestEqual(TEXT("sin 192"), int32(Trig::Sin256(192)), -32767);
	int32 Asym = 0;
	for (int32 k = 0; k < 128; ++k) { Asym += Trig::Sin256(uint8(k)) == -Trig::Sin256(uint8(k + 128)) ? 0 : 1; }
	TestEqual(TEXT("sin(k + 128) == -sin(k) for every k"), Asym, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallTrigTableMatchesGenerator, "Spall.Tools.TrigTableMatchesGenerator", SpallGeometryTest::Flags)
bool FSpallTrigTableMatchesGenerator::RunTest(const FString&)
{
	// Tools/make_trig_table.py prints this checksum; a hand-edited table cannot match it.
	TestEqual(TEXT("table checksum"), Trig::TableChecksum(), int64(-341755008));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallHashCanonicalIsStable, "Spall.Geometry.Hash.CanonicalIsStable", SpallGeometryTest::Flags)
bool FSpallHashCanonicalIsStable::RunTest(const FString&)
{
	FLayerState A = Sheet(10000, 10000);
	ApplyCut(A, Sheet(10000, 10000), Ellipse(5000, 5000, 1000), AllEdges(10000, 10000), {});
	const uint64 H = Hash(A);
	FLayerState B = A;
	Algo::Reverse(B.Components[0].Outer.Pts);                        // wrong winding
	TArray<FPoint>& HolePts = B.Components[0].Holes[0].Pts;
	const FPoint First = HolePts[0];  // a copy: TArray asserts when an element of itself is added to it
	HolePts.Add(First);               // rotated start (the old first point moves to the end)
	HolePts.RemoveAt(0);
	TestEqual(TEXT("rotated and reversed rings hash the same"), Hash(B), H);
	FLayerState C = A;
	C.Components[0].Holes[0].Pts[3].X += 1;
	TestNotEqual(TEXT("one unit moved changes the hash"), Hash(C), H);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCutterEllipse, "Spall.Geometry.Cutter.EllipseIsSimpleAndSymmetric", SpallGeometryTest::Flags)
bool FSpallCutterEllipse::RunTest(const FString&)
{
	const FPolygon C = MakeCutter(Ellipse(5000, 5000, 1000));
	TestEqual(TEXT("clamp(8 + 1000/200, 8, 32) vertices"), C.Outer.Pts.Num(), 13);
	FString Why;
	TestTrue(TEXT("valid"), Validate(C, &Why));
	TestTrue(TEXT("counter-clockwise"), Area2(C.Outer) > 0);
	TestEqual(TEXT("vertex 0 x"), C.Outer.Pts[0].X, 6000);
	TestEqual(TEXT("vertex 0 y"), C.Outer.Pts[0].Y, 5000);
	FCutRequest R = Ellipse(5000, 5000, 6000);
	TestEqual(TEXT("big cutters cap at 32 vertices"), MakeCutter(R).Outer.Pts.Num(), 32);
	R.Shape = ECutterShape::Radial;
	TestEqual(TEXT("radial: 32 vertices"), MakeCutter(R).Outer.Pts.Num(), 32);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCutterSplinter, "Spall.Geometry.Cutter.SplinterIsDeterministic", SpallGeometryTest::Flags)
bool FSpallCutterSplinter::RunTest(const FString&)
{
	FCutRequest R = Ellipse(5000, 5000, 1500);
	R.Shape = ECutterShape::Splinter;
	R.Aspect16 = 80;
	R.Dir = 32;
	R.Seed = 1234;
	const FPolygon A = MakeCutter(R), B = MakeCutter(R);
	TestEqual(TEXT("10 points"), A.Outer.Pts.Num(), 10);
	TestTrue(TEXT("same seed, same points"), A.Outer.Pts == B.Outer.Pts);
	R.Seed = 1235;
	TestFalse(TEXT("next seed, different points"), MakeCutter(R).Outer.Pts == A.Outer.Pts);
	int32 TooFar = 0;
	for (const FPoint& P : A.Outer.Pts)
	{
		const double D = FMath::Sqrt(FMath::Square(double(P.X - 5000)) + FMath::Square(double(P.Y - 5000)));
		TooFar += D <= 1.4 * 1500 + 2 ? 0 : 1;
	}
	TestEqual(TEXT("no point beyond 1.4 x the half-length"), TooFar, 0);
	TestTrue(TEXT("valid"), Validate(A));
	R.Shape = ECutterShape::Rect;
	R.Dir = 64;
	const FPolygon Rect = MakeCutter(R);
	TestEqual(TEXT("rect: 4 corners"), Rect.Outer.Pts.Num(), 4);
	TestTrue(TEXT("rect valid"), Validate(Rect));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCutterRagged, "Spall.Geometry.Cutter.RaggedIsTornAndBounded", SpallGeometryTest::Flags)
bool FSpallCutterRagged::RunTest(const FString&)
{
	// Owner (2026-10-23): holes "not just round". A ragged ring keeps every vertex within [1 - Jag, 1 + Jag / 2] of the
	// clean one, never crosses itself, and comes from the seed alone.
	auto Radii = [](const FPolygon& P, double& MinR, double& MaxR)
	{
		MinR = TNumericLimits<double>::Max();
		MaxR = 0.0;
		for (const FPoint& Pt : P.Outer.Pts)
		{
			const double D = FMath::Sqrt(FMath::Square(double(Pt.X - 50000)) + FMath::Square(double(Pt.Y - 50000)));
			MinR = FMath::Min(MinR, D);
			MaxR = FMath::Max(MaxR, D);
		}
	};
	FCutRequest R = Ellipse(50000, 50000, 10000);
	R.Shape = ECutterShape::Radial;
	R.Jag = 500;
	R.Seed = 77;
	const FPolygon A = MakeCutter(R);
	TestEqual(TEXT("ragged radial: 48 vertices"), A.Outer.Pts.Num(), 48);
	FString Why;
	TestTrue(*(TEXT("valid: ") + Why), Validate(A, &Why));
	TestTrue(TEXT("counter-clockwise"), Area2(A.Outer) > 0);
	TestTrue(TEXT("same seed, same points"), MakeCutter(R).Outer.Pts == A.Outer.Pts);
	double MinR, MaxR;
	Radii(A, MinR, MaxR);
	TestTrue(*FString::Printf(TEXT("no vertex nearer than 0.5 x the size (nearest %.0f)"), MinR), MinR >= 5000.0 - 2.0);
	TestTrue(*FString::Printf(TEXT("no vertex further than 1.25 x the size (furthest %.0f)"), MaxR), MaxR <= 12500.0 + 2.0);
	TestTrue(*FString::Printf(TEXT("torn: radii spread over more than a fifth of the size (%.0f..%.0f)"), MinR, MaxR), MaxR - MinR > 2000.0);
	R.Seed = 78;
	TestFalse(TEXT("next seed, a different tear"), MakeCutter(R).Outer.Pts == A.Outer.Pts);
	R.Jag = 0;
	const FPolygon Clean = MakeCutter(R);
	TestEqual(TEXT("jag 0: the clean 32-gon"), Clean.Outer.Pts.Num(), 32);
	Radii(Clean, MinR, MaxR);
	TestTrue(*FString::Printf(TEXT("jag 0: every vertex on the circle (%.0f..%.0f)"), MinR, MaxR), MinR >= 10000.0 - 2.0 && MaxR <= 10000.0 + 2.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCutterRadialAspect, "Spall.Geometry.Cutter.RadialHonoursAspect", SpallGeometryTest::Flags)
bool FSpallCutterRadialAspect::RunTest(const FString&)
{
	// A blast takes the material's stretch (wood along its boards): Aspect 2 is twice as wide as it is tall.
	FCutRequest R = Ellipse(50000, 50000, 10000);
	R.Shape = ECutterShape::Radial;
	R.Aspect16 = 32;
	const FRect B = Bounds(MakeCutter(R).Outer);
	TestTrue(*FString::Printf(TEXT("width 2 x 10000 (%lld)"), int64(B.X1 - B.X0)), FMath::Abs(int64(B.X1 - B.X0) - 20000) <= 2);
	TestTrue(*FString::Printf(TEXT("height 10000 (%lld)"), int64(B.Y1 - B.Y0)), FMath::Abs(int64(B.Y1 - B.Y0) - 10000) <= 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallThroughOpeningsSplitByMembers, "Spall.Geometry.ThroughOpenings.MembersSplitTheOpening", SpallGeometryTest::Flags)
bool FSpallThroughOpeningsSplitByMembers::RunTest(const FString&)
{
	// A 300 x 300 cm panel with no sheet left and 7 members 5 cm wide at 20, 60 ... 260 cm: eight open strips, the
	// widest 37.5 cm (260 + 2.5 .. 300). With a sheet piece lying across members 1 and 2 the strips stay eight.
	const FRect Panel = PanelRect(30000, 30000);
	FLayerState Outline = Sheet(30000, 30000);
	FSupportLayout L;
	L.FirstCenter = 2000;
	L.Spacing = 4000;
	L.Width = 500;
	L.Count = 7;
	L.bAlongV = true;
	FLayerState Members;
	for (const FRect& R : MemberRects(L, Panel)) { Members.Components.Append(ClipToRect(Outline, R)); }
	TestEqual(TEXT("seven member pieces"), Members.Components.Num(), 7);
	auto Widest = [](const TArray<FPolygon>& Open)
	{
		FCoord W = 0;
		for (const FPolygon& P : Open) { const FRect B = Bounds(P.Outer); W = FMath::Max(W, B.X1 - B.X0); }
		return W;
	};
	const TArray<FPolygon> Open = ThroughOpenings(Outline, {Members});
	TestEqual(TEXT("eight strips"), Open.Num(), 8);
	TestEqual(TEXT("the widest is 37.5 cm"), Widest(Open), FCoord(3750));
	FLayerState Plank = Pristine(FRect{5000, 10000, 11000, 12000});  // across members 1 (60 cm) and 2 (100 cm)
	const TArray<FPolygon> WithPlank = ThroughOpenings(Outline, {Plank, Members});
	TestEqual(TEXT("a sheet piece on two members: still no strip wider than 37.5 cm"), Widest(WithPlank), FCoord(3750));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCutFarHolesSetAside, "Spall.Geometry.Cut.FarHolesSetAsideChangeNothing", SpallGeometryTest::Flags)
bool FSpallCutFarHolesSetAside::RunTest(const FString&)
{
	// ApplyCut gives the engine only the holes near a cut (perf pass, 2026-10-23). The same 230 cuts with it on and off
	// must leave byte-identical states and report the same cut-away, dropped and web areas after every cut: ellipses and
	// splinters with merge, blasts, a window opening, and slots that split the sheet so far holes must land in the right
	// piece.
	const FRect Rect = PanelRect(30000, 30000);
	const FLayerState Untouched = Pristine(RectRing(Rect), {RectRing(FRect{20000, 18000, 26000, 26000})});
	const TArray<FSegment> Anchors = RectAnchors(Rect, true, true, true, false);
	FRandomStream Rng(31337);
	TArray<FCutRequest> Cuts;
	for (int32 i = 0; i < 230; ++i)
	{
		FCutRequest Q;
		Q.Pos = {FCoord(Rng.RandRange(500, 29500)), FCoord(Rng.RandRange(500, 29500))};
		Q.Seed = uint32(i * 977);
		Q.MergeRadius = i % 3 == 0 ? 0 : 150;
		if (i % 50 == 49) { Q.Shape = ECutterShape::Radial; Q.Size = 4000; Q.Jag = 450; }
		else if (i % 7 == 3) { Q.Shape = ECutterShape::Splinter; Q.Size = FCoord(Rng.RandRange(600, 1500)); Q.Aspect16 = 64; Q.Dir = uint8(Rng.RandRange(0, 255)); }
		else if (i == 120 || i == 200) { Q.Shape = ECutterShape::Rect; Q.Pos = {15000, i == 120 ? 22000 : 9000}; Q.Size = 16000; Q.Aspect16 = 16 * 160; }  // a slot across
		else { Q.Shape = ECutterShape::Ellipse; Q.Size = FCoord(Rng.RandRange(200, 600)); Q.Jag = uint16(Rng.RandRange(0, 400)); }
		Cuts.Add(Q);
	}
	FLayerState On = Untouched, Off = Untouched;
	int32 Differ = 0, FirstDiffer = -1, Splits = 0, ClipDiffer = 0, XorDiffer = 0;
	// The tile clips and the change region the panel asks for, both ways.
	auto Clipped = [](const FLayerState& S, const FRect& R)
	{
		FLayerState C;
		C.Components = ClipToRect(S, R);
		Canonicalize(C);
		return Hash(C);
	};
	const FRect Tiles[3] = {FRect{0, 0, 10000, 10000}, FRect{10000, 10000, 20000, 20000}, FRect{20000, 20000, 30000, 30000}};
	for (int32 i = 0; i < Cuts.Num(); ++i)
	{
		const FLayerState Before = On;
		GSetAsideFarHoles = true;
		const FCutOutcome A = ApplyCut(On, Untouched, Cuts[i], Anchors, {}, 5, 4000);
		GSetAsideFarHoles = false;
		const FCutOutcome B = ApplyCut(Off, Untouched, Cuts[i], Anchors, {}, 5, 4000);
		GSetAsideFarHoles = true;
		int64 AwayA = 0, AwayB = 0, DropA = 0, DropB = 0;
		for (const FPolygon& P : A.CutAway) { AwayA += Area(P); }
		for (const FPolygon& P : B.CutAway) { AwayB += Area(P); }
		for (const FPolygon& P : A.Dropped) { DropA += Area(P); }
		for (const FPolygon& P : B.Dropped) { DropB += Area(P); }
		const bool bSame = Hash(On) == Hash(Off) && AwayA == AwayB && DropA == DropB && A.WebArea == B.WebArea && A.bChanged == B.bChanged;
		if (!bSame) { ++Differ; if (FirstDiffer < 0) { FirstDiffer = i; } }
		for (const FRect& T : Tiles)
		{
			GSetAsideFarHoles = true;
			const uint64 HOn = Clipped(On, T);
			GSetAsideFarHoles = false;
			ClipDiffer += HOn == Clipped(On, T) ? 0 : 1;
		}
		GSetAsideFarHoles = true;
		const int64 XorOn = SymmetricDifferenceArea(Before, On);
		GSetAsideFarHoles = false;
		XorDiffer += XorOn == SymmetricDifferenceArea(Before, On) ? 0 : 1;
		GSetAsideFarHoles = true;
		Splits = FMath::Max(Splits, On.Components.Num());
	}
	AddInfo(FString::Printf(TEXT("%d cuts; most pieces at once %d; final %d vertices"), Cuts.Num(), Splits, VertexCount(On)));
	TestEqual(*FString::Printf(TEXT("cuts whose results differ (first at %d)"), FirstDiffer), Differ, 0);
	TestEqual(TEXT("tile clips that differ"), ClipDiffer, 0);
	TestEqual(TEXT("change regions (xor areas) that differ"), XorDiffer, 0);
	TestTrue(TEXT("the slots split the sheet (far holes had to find their piece)"), Splits >= 2);
	TestTrue(TEXT("states valid"), Validate(On));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCutFullyInside, "Spall.Geometry.Cut.FullyInsideIsExactArea", SpallGeometryTest::Flags)
bool FSpallCutFullyInside::RunTest(const FString&)
{
	FLayerState S = Sheet(10000, 10000);
	const FCutRequest R = Ellipse(5000, 5000, 1000);
	const FCutOutcome O = ApplyCut(S, Sheet(10000, 10000), R, AllEdges(10000, 10000), {});
	TestTrue(TEXT("changed"), O.bChanged);
	TestEqual(TEXT("one component"), S.Components.Num(), 1);
	TestEqual(TEXT("one hole"), HoleCount(S), 1);
	if (HoleCount(S) == 1) { TestEqual(TEXT("the hole has the cutter's 13 vertices"), S.Components[0].Holes[0].Pts.Num(), 13); }
	TestEqual(TEXT("area = sheet - cutter, exactly"), Area(S), int64(100000000) - Area(MakeCutter(R)));
	TestEqual(TEXT("cut away = the cutter"), O.CutAway.Num() == 1 ? Area(O.CutAway[0]) : int64(-1), Area(MakeCutter(R)));
	TestTrue(TEXT("valid"), Validate(S));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCutIntoHole, "Spall.Geometry.Cut.IntoHoleChangesNothing", SpallGeometryTest::Flags)
bool FSpallCutIntoHole::RunTest(const FString&)
{
	FLayerState S = Sheet(10000, 10000);
	ApplyCut(S, Sheet(10000, 10000), Ellipse(5000, 5000, 1000), AllEdges(10000, 10000), {});
	const uint64 H = Hash(S);
	const FCutOutcome O = ApplyCut(S, Sheet(10000, 10000), Ellipse(5000, 5000, 800), AllEdges(10000, 10000), {});
	TestFalse(TEXT("a cutter inside the hole changes nothing"), O.bChanged);
	TestEqual(TEXT("no cut-away"), O.CutAway.Num(), 0);
	TestEqual(TEXT("hash unchanged"), Hash(S), H);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCutEdge, "Spall.Geometry.Cut.EdgeCutKeepsOneComponent", SpallGeometryTest::Flags)
bool FSpallCutEdge::RunTest(const FString&)
{
	FLayerState S = Sheet(10000, 10000);
	ApplyCut(S, Sheet(10000, 10000), Ellipse(5000, 0, 1000), AllEdges(10000, 10000), {});
	TestEqual(TEXT("one component"), S.Components.Num(), 1);
	TestEqual(TEXT("no hole: the bite is in the outline"), HoleCount(S), 0);
	TestTrue(TEXT("valid"), Validate(S));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallMergeTwoHoles, "Spall.Geometry.Merge.TwoHolesBecomeOne", SpallGeometryTest::Flags)
bool FSpallMergeTwoHoles::RunTest(const FString&)
{
	// Two 3 cm holes with a 2 cm web: merge radius 1.5 cm (web < 2r) joins them, 0.5 cm keeps them apart.
	for (const FCoord Merge : {150, 50})
	{
		FLayerState S = Sheet(10000, 10000);
		ApplyCut(S, Sheet(10000, 10000), Ellipse(4750, 5000, 150, Merge), AllEdges(10000, 10000), {});
		const FCutOutcome O = ApplyCut(S, Sheet(10000, 10000), Ellipse(5250, 5000, 150, Merge), AllEdges(10000, 10000), {});
		TestEqual(*FString::Printf(TEXT("holes with merge radius %d"), Merge), HoleCount(S), Merge == 150 ? 1 : 2);
		if (Merge == 150) { TestTrue(TEXT("the web's area was removed"), O.WebArea > 0); }
		TestTrue(TEXT("valid"), Validate(S));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallMergeCorners, "Spall.Geometry.Merge.RestoresPanelCorners", SpallGeometryTest::Flags)
bool FSpallMergeCorners::RunTest(const FString&)
{
	FLayerState S = Sheet(10000, 10000);
	ApplyCut(S, Sheet(10000, 10000), Ellipse(5000, 5000, 300, 150), AllEdges(10000, 10000), {});
	FLayerState Expected = Sheet(10000, 10000);
	TestEqual(TEXT("one component"), S.Components.Num(), 1);
	if (S.Components.Num() == 1)
	{
		TestTrue(TEXT("the outer ring is still exactly the sheet's four corners"),
			S.Components[0].Outer.Pts == Expected.Components[0].Outer.Pts);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallSimplifyTolerance, "Spall.Geometry.Simplify.NeverMovesPastTolerance", SpallGeometryTest::Flags)
bool FSpallSimplifyTolerance::RunTest(const FString&)
{
	// A 400-point circle (test data, so doubles are fine here).
	FRing Ring;
	for (int32 i = 0; i < 400; ++i)
	{
		const double A = -2.0 * PI * i / 400.0;  // clockwise: it will be a hole
		Ring.Pts.Add(FPoint{FCoord(FMath::RoundHalfFromZero(5000 + 3000 * FMath::Cos(A))), FCoord(FMath::RoundHalfFromZero(5000 + 3000 * FMath::Sin(A)))});
	}
	FLayerState S = Sheet(10000, 10000);
	S.Components[0].Holes.Add(Ring);
	const TArray<FPoint> Original = Ring.Pts;
	Simplify(S, 20);
	const TArray<FPoint>& Kept = S.Components[0].Holes[0].Pts;
	TestTrue(TEXT("simplify removed points"), Kept.Num() < 400);
	int32 Moved = 0;
	for (const FPoint& P : Original)
	{
		double Best = TNumericLimits<double>::Max();
		for (int32 i = 0, j = Kept.Num() - 1; i < Kept.Num(); j = i++)
		{
			const FVector2d A(Kept[j].X, Kept[j].Y), B(Kept[i].X, Kept[i].Y), Q(P.X, P.Y);
			const FVector2d D = B - A;
			const double T = FMath::Clamp(FVector2d::DotProduct(Q - A, D) / FMath::Max(D.SquaredLength(), 1e-9), 0.0, 1.0);
			Best = FMath::Min(Best, FVector2d::Distance(A + D * T, Q));
		}
		Moved += Best <= 20.0 + 1e-6 ? 0 : 1;
	}
	TestEqual(TEXT("every original point within 20 units of the simplified ring"), Moved, 0);

	FLayerState Capped = Sheet(10000, 10000);
	Capped.Components[0].Holes.Add(Ring);
	ApplyCut(Capped, Sheet(10000, 10000), Ellipse(500, 500, 200), AllEdges(10000, 10000), {}, 5, 64);
	TestTrue(*FString::Printf(TEXT("vertex cap 64 holds (got %d)"), VertexCount(Capped)), VertexCount(Capped) <= 64);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPruneIsland, "Spall.Geometry.Prune.DropsIslandWithoutAnchorOrSupport", SpallGeometryTest::Flags)
bool FSpallPruneIsland::RunTest(const FString&)
{
	// Four bars (2 cm wide) around a 20 x 20 cm island; the last bar frees it: exactly 400 cm^2 drops.
	FLayerState S = Sheet(10000, 10000);
	const TArray<FSegment> Anchors = AllEdges(10000, 10000);
	ApplyCut(S, Sheet(10000, 10000), Bar(5000, 6100, 1200, 100, 0), Anchors, {});
	ApplyCut(S, Sheet(10000, 10000), Bar(5000, 3900, 1200, 100, 0), Anchors, {});
	ApplyCut(S, Sheet(10000, 10000), Bar(3900, 5000, 1200, 100, 64), Anchors, {});
	const FCutOutcome O = ApplyCut(S, Sheet(10000, 10000), Bar(6100, 5000, 1200, 100, 64), Anchors, {});
	TestEqual(TEXT("one piece dropped"), O.Dropped.Num(), 1);
	TestEqual(TEXT("the island is exactly 20 x 20 cm"), O.Dropped.Num() == 1 ? Area(O.Dropped[0]) : int64(-1), int64(4000000));
	TestEqual(TEXT("the frame stays as one component"), S.Components.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPruneSupport, "Spall.Geometry.Prune.SupportKeepsIsland", SpallGeometryTest::Flags)
bool FSpallPruneSupport::RunTest(const FString&)
{
	FLayerState S = Sheet(10000, 10000);
	const TArray<FSegment> Anchors = AllEdges(10000, 10000);
	const TArray<FRect> Stud = {FRect{4900, 0, 5100, 10000}};
	ApplyCut(S, Sheet(10000, 10000), Bar(5000, 6100, 1200, 100, 0), Anchors, Stud);
	ApplyCut(S, Sheet(10000, 10000), Bar(5000, 3900, 1200, 100, 0), Anchors, Stud);
	ApplyCut(S, Sheet(10000, 10000), Bar(3900, 5000, 1200, 100, 64), Anchors, Stud);
	const FCutOutcome O = ApplyCut(S, Sheet(10000, 10000), Bar(6100, 5000, 1200, 100, 64), Anchors, Stud);
	TestEqual(TEXT("an intact stud under the island keeps it"), O.Dropped.Num(), 0);
	TestEqual(TEXT("frame and island"), S.Components.Num(), 2);
	const TArray<FPolygon> Dropped = Prune(S, Anchors, {});
	TestEqual(TEXT("with the stud broken the island drops"), Dropped.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPruneFreeTop, "Spall.Geometry.Prune.FreeTopEdgeDropsStrip", SpallGeometryTest::Flags)
bool FSpallPruneFreeTop::RunTest(const FString&)
{
	// Only the floor edge anchored: a slot across the whole width near the top frees the strip above it.
	FLayerState S = Sheet(10000, 10000);
	const TArray<FSegment> Floor = RectAnchors(PanelRect(10000, 10000), false, false, true, false);
	const FCutOutcome O = ApplyCut(S, Sheet(10000, 10000), Bar(5000, 9000, 5100, 100, 0), Floor, {});
	TestEqual(TEXT("the strip above drops"), O.Dropped.Num(), 1);
	TestEqual(TEXT("100 x 9 cm"), O.Dropped.Num() == 1 ? Area(O.Dropped[0]) : int64(-1), int64(9000000));
	return true;
}

// ---- The minimum hold (owner, 2026-10-23: "a minimum hold so pieces hanging by a thread drop") --------------------------

namespace SpallGeometryTest
{
	/** A polygon from cm corners, counter-clockwise. */
	FPolygon Poly(std::initializer_list<FVector2D> CornersCm)
	{
		FPolygon P;
		for (const FVector2D& C : CornersCm) { P.Outer.Pts.Add(FPoint{FCoord(C.X * 100.0), FCoord(C.Y * 100.0)}); }
		return P;
	}

	FLayerState One(const FPolygon& P)
	{
		FLayerState S;
		S.Components.Add(P);
		Canonicalize(S);
		return S;
	}

	/** A 20 x 20 cm island at (40..60, 50..70) cm hanging from the top edge (y 100 cm) of a 100 cm sheet by a tab W cm wide. */
	FPolygon IslandOnTab(double W)
	{
		const double L = 50.0 - 0.5 * W, R = 50.0 + 0.5 * W;
		return Poly({{40, 50}, {60, 50}, {60, 70}, {R, 70}, {R, 100}, {L, 100}, {L, 70}, {40, 70}});
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallHoldContactLength, "Spall.Geometry.Hold.ContactLengthIsMeasured", SpallGeometryTest::Flags)
bool FSpallHoldContactLength::RunTest(const FString&)
{
	const TArray<FSegment> Top = RectAnchors(PanelRect(10000, 10000), false, false, false, true);
	const TArray<FSegment> All = AllEdges(10000, 10000);
	TestEqual(TEXT("a 20 cm edge on the top edge: 20 cm"), AnchoredLength(Poly({{40, 80}, {60, 80}, {60, 100}, {40, 100}}), Top), 2000.0, 1e-6);
	TestEqual(TEXT("a corner on the top edge: 0"), AnchoredLength(Poly({{50, 80}, {60, 90}, {50, 100}, {40, 90}}), Top), 0.0, 1e-6);
	TestEqual(TEXT("an edge crossing an anchor is not lying on it: 0"), AnchoredLength(Poly({{45, 99}, {55, 99}, {50, 100.05}}), Top), 0.0, 1e-6);
	TestEqual(TEXT("a corner piece lies along two held edges: 10 + 10 cm"), AnchoredLength(Poly({{0, 0}, {10, 0}, {10, 10}, {0, 10}}), All), 2000.0, 1e-6);
	TestEqual(TEXT("within 1 mm of the edge still counts"), AnchoredLength(Poly({{40, 80}, {60, 80}, {60, 99.95}, {40, 99.95}}), Top), 2000.0, 1e-6);
	TestEqual(TEXT("2 mm away does not"), AnchoredLength(Poly({{40, 80}, {60, 80}, {60, 99.8}, {40, 99.8}}), Top), 0.0, 1e-6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallHoldThinTab, "Spall.Geometry.Prune.ThinTabDrops", SpallGeometryTest::Flags)
bool FSpallHoldThinTab::RunTest(const FString&)
{
	const TArray<FSegment> Top = RectAnchors(PanelRect(10000, 10000), false, false, false, true);
	FLayerState Thin = One(IslandOnTab(1.0));
	TestEqual(TEXT("hanging by a 1 cm tab (under the 3 cm hold): it drops"), Prune(Thin, Top, {}).Num(), 1);
	FLayerState Edge = One(IslandOnTab(3.0));
	TestEqual(TEXT("a 3 cm tab is exactly the hold: it stays"), Prune(Edge, Top, {}).Num(), 0);
	FLayerState Wide = One(IslandOnTab(5.0));
	TestEqual(TEXT("a 5 cm tab holds"), Prune(Wide, Top, {}).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallHoldStudSliver, "Spall.Geometry.Prune.StudSliverDrops", SpallGeometryTest::Flags)
bool FSpallHoldStudSliver::RunTest(const FString&)
{
	const FPolygon Island = Poly({{40, 40}, {60, 40}, {60, 60}, {40, 60}});
	const TArray<FSegment> Edges = AllEdges(10000, 10000);
	FLayerState A = One(Island);
	TestEqual(TEXT("over a stud by 1 mm x 20 cm (2 cm2, under 4): it drops"), Prune(A, Edges, {FRect{5990, 0, 6390, 10000}}).Num(), 1);
	FLayerState B = One(Island);
	TestEqual(TEXT("over a stud by 1 cm x 20 cm (20 cm2): it stays"), Prune(B, Edges, {FRect{5900, 0, 6300, 10000}}).Num(), 0);
	TestEqual(TEXT("supported area is measured exactly"), SupportedArea(Island, {FRect{5900, 0, 6300, 10000}}), 200000.0, 1e-6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallHoldCorner, "Spall.Geometry.Prune.CornerTouchDrops", SpallGeometryTest::Flags)
bool FSpallHoldCorner::RunTest(const FString&)
{
	const TArray<FSegment> Floor = RectAnchors(PanelRect(10000, 10000), false, false, true, false);
	FLayerState Diamond = One(Poly({{50, 0}, {60, 10}, {50, 20}, {40, 10}}));
	TestEqual(TEXT("standing on the floor on one corner: it drops"), Prune(Diamond, Floor, {}).Num(), 1);
	FLayerState Flat = One(Poly({{48, 0}, {52, 0}, {60, 10}, {50, 20}, {40, 10}}));
	TestEqual(TEXT("on a 4 cm foot: it stays"), Prune(Flat, Floor, {}).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallShatterOne, "Spall.Geometry.Shatter.RemovesOnlyTheHitComponent", SpallGeometryTest::Flags)
bool FSpallShatterOne::RunTest(const FString&)
{
	FLayerState S;
	S.Components.Add(FPolygon{RectRing(FRect{0, 0, 1000, 1000}), {}});
	S.Components.Add(FPolygon{RectRing(FRect{2000, 0, 3000, 1000}), {}});
	Canonicalize(S);
	FLayerState Other;
	Other.Components.Add(S.Components[1]);
	const uint64 OtherHash = Hash(Other);
	const FCutOutcome O = Shatter(S, FPoint{500, 500});
	TestTrue(TEXT("changed"), O.bChanged);
	TestEqual(TEXT("one dropped"), O.Dropped.Num(), 1);
	TestEqual(TEXT("the other component is untouched"), Hash(S), OtherHash);
	TestFalse(TEXT("a point in no component changes nothing"), Shatter(S, FPoint{1500, 500}).bChanged);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallMembersUnder, "Spall.Geometry.MembersUnder.ExactIndices", SpallGeometryTest::Flags)
bool FSpallMembersUnder::RunTest(const FString&)
{
	FSupportLayout L;
	L.FirstCenter = 0; L.Spacing = 4000; L.Width = 400; L.Count = 7;  // member 3: 118..122 cm, member 4: 158..162 cm
	const FRect B = PanelRect(30000, 30000);
	TestEqual(TEXT("seven member rects"), MemberRects(L, B).Num(), 7);
	TestTrue(TEXT("at 120 cm: {3}"), MembersUnder(MakeCutter(Ellipse(12000, 15000, 600)), L, B) == TArray<int32>{3});
	TestEqual(TEXT("at 140 cm: none"), MembersUnder(MakeCutter(Ellipse(14000, 15000, 600)), L, B).Num(), 0);
	TestEqual(TEXT("at 128 cm: none (only near member 3's edge)"), MembersUnder(MakeCutter(Ellipse(12800, 15000, 600)), L, B).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPristineOpenings, "Spall.Geometry.Pristine.OutlineWithOpenings", SpallGeometryTest::Flags)
bool FSpallPristineOpenings::RunTest(const FString&)
{
	// S-R6: a 300 x 300 cm wall with a 90 x 210 cm door on the floor and a 120 x 120 cm window.
	const FRing Outline = RectRing(FRect{0, 0, 30000, 30000});
	const FRing Door = RectRing(FRect{4000, 0, 13000, 21000});
	const FRing Window = RectRing(FRect{17000, 10000, 29000 - 0, 22000});
	const FLayerState WithDoor = Pristine(Outline, {Door});
	TestEqual(TEXT("door: one component"), WithDoor.Components.Num(), 1);
	TestEqual(TEXT("door: no hole (the door opens the outline)"), HoleCount(WithDoor), 0);
	TestEqual(TEXT("door: 8 outline points"), WithDoor.Components.Num() == 1 ? WithDoor.Components[0].Outer.Pts.Num() : -1, 8);
	TestEqual(TEXT("door: area exactly 900 m2 x 1e4 - door"), Area(WithDoor), int64(900000000) - int64(9000) * 21000);
	const FLayerState Both = Pristine(Outline, {Door, Window});
	TestEqual(TEXT("window: a hole"), HoleCount(Both), 1);
	TestEqual(TEXT("both: area exact"), Area(Both), int64(900000000) - int64(9000) * 21000 - int64(12000) * 12000);
	TestTrue(TEXT("valid"), Validate(Both));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Custom cutters (tasks/optimization_plan.md B3): an outline in per mille, scaled and turned exactly as the Rect is.
// ---------------------------------------------------------------------------------------------------------------------

namespace SpallGeometryTest
{
	TSharedPtr<const TArray<FPoint>> Outline(const TArray<FPoint>& Pts) { return MakeShared<const TArray<FPoint>>(Pts); }

	FCutRequest Custom(const TSharedPtr<const TArray<FPoint>>& Pts, FPoint Pos, FCoord Size, uint16 Aspect16, uint8 Dir)
	{
		FCutRequest R;
		R.Shape = ECutterShape::Custom;
		R.Custom = Pts;
		R.Pos = Pos;
		R.Size = Size;
		R.Aspect16 = Aspect16;
		R.Dir = Dir;
		return R;
	}

	/** A star around the origin: Points tips at radius Outer, notches at Inner between them, counter-clockwise. */
	TArray<FPoint> Star(int32 Points, int32 Outer, int32 Inner)
	{
		TArray<FPoint> Out;
		for (int32 k = 0; k < 2 * Points; ++k)
		{
			const int64 R = k % 2 == 0 ? Outer : Inner;
			const uint8 A = uint8(k * 256 / (2 * Points));
			Out.Add(FPoint{FCoord(RoundDiv(R * Trig::Cos256(A), 32767)), FCoord(RoundDiv(R * Trig::Sin256(A), 32767))});
		}
		return Out;
	}

	bool HasProblem(const TArray<FPoint>& Pts, bool bJagged, const TCHAR* Part)
	{
		for (const FString& P : CustomProblems(Pts, bJagged)) { if (P.Contains(Part)) { return true; } }
		return false;
	}

	double Dist(FPoint A, FPoint B) { return FMath::Sqrt(FMath::Square(double(A.X - B.X)) + FMath::Square(double(A.Y - B.Y))); }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallRoundDivKeepsSign, "Spall.Geometry.RoundDivKeepsItsSignInLoops", SpallGeometryTest::Flags)
bool FSpallRoundDivKeepsSign::RunTest(const FString&)
{
	// MSVC 14.44.35207 at /O2 compiled the old RoundDiv (magnitudes, then the sign put back) inlined in this very loop
	// without the sign: every star point came out in the first quadrant (tasks/optimization_plan.md B3). The points below
	// are what /Od and the maths give.
	TestTrue(TEXT("the ten-point star, exactly"), Star(5, 1000, 400) == TArray<FPoint>({{1000, 0}, {327, 230}, {314, 950}, {-116, 383},
		{-803, 596}, {-400, 0}, {-818, -576}, {-125, -380}, {290, -957}, {321, -238}}));
	TestEqual(TEXT("-3804800 / 32767"), RoundDiv(-3804800, 32767), int64(-116));
	const int64 Cases[][3] = {{7, 2, 4}, {-7, 2, -4}, {7, -2, -4}, {-7, -2, 4}, {5, 10, 1}, {-5, 10, -1}, {4, 10, 0}, {-4, 10, 0},
		{15, 10, 2}, {-15, 10, -2}, {14, 10, 1}, {-14, 10, -1}, {0, 7, 0}, {3000000000000, 3, 1000000000000}};
	for (const auto& C : Cases)
	{
		TestEqual(*FString::Printf(TEXT("%lld / %lld rounds half away from zero"), C[0], C[1]), RoundDiv(C[0], C[1]), C[2]);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCustomSquareIsRect, "Spall.Geometry.Custom.SquareIsExactlyTheRect", SpallGeometryTest::Flags)
bool FSpallCustomSquareIsRect::RunTest(const FString&)
{
	// A new cutter is the square. At every size, stretch and turn it must give the Rect's very points (drawn either way
	// round), which pins the custom scaling to the Rect's: X by the size along the shot, Y by size / aspect across it.
	const TSharedPtr<const TArray<FPoint>> Square = Outline({{1000, -1000}, {1000, 1000}, {-1000, 1000}, {-1000, -1000}});
	const TSharedPtr<const TArray<FPoint>> Clockwise = Outline({{-1000, -1000}, {-1000, 1000}, {1000, 1000}, {1000, -1000}});
	int32 Cases = 0, Same = 0, SameClockwise = 0;
	for (const int32 Size : {1, 37, 500, 1500, 12345, 400000})
	{
		for (const int32 Aspect16 : {16, 23, 80, 4096})
		{
			for (const int32 Dir : {0, 1, 17, 64, 100, 200, 255})
			{
				FCutRequest Q = Custom(Square, {31234, -777}, Size, uint16(Aspect16), uint8(Dir));
				Q.Shape = ECutterShape::Rect;
				const TArray<FPoint> Rect = MakeCutter(Q).Outer.Pts;
				Q.Shape = ECutterShape::Custom;
				Same += MakeCutter(Q).Outer.Pts == Rect ? 1 : 0;
				Q.Custom = Clockwise;
				SameClockwise += MakeCutter(Q).Outer.Pts == Rect ? 1 : 0;
				++Cases;
			}
		}
	}
	TestEqual(TEXT("6 sizes x 4 stretches x 7 turns"), Cases, 168);
	TestEqual(TEXT("the square gives the Rect's points in every case"), Same, Cases);
	TestEqual(TEXT("... drawn clockwise too"), SameClockwise, Cases);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCustomIsExact, "Spall.Geometry.Custom.PointsAreExactAndSeeded", SpallGeometryTest::Flags)
bool FSpallCustomIsExact::RunTest(const FString&)
{
	// A triangle with its tip along the shot: exact points at the plain size, half as wide at aspect 2, and a quarter
	// turn at Dir 64 (the table's sin 64 is exactly 32767).
	const TSharedPtr<const TArray<FPoint>> Tri = Outline({{1000, 0}, {-1000, 1000}, {-1000, -1000}});
	const FPolygon A = MakeCutter(Custom(Tri, {5000, 5000}, 1000, 16, 0));
	TestTrue(TEXT("size 1000: (6000, 5000) (4000, 6000) (4000, 4000)"), A.Outer.Pts == TArray<FPoint>({{6000, 5000}, {4000, 6000}, {4000, 4000}}));
	TestEqual(TEXT("... area 2,000,000 units2 (20 cm2)"), Area(A), int64(2000000));
	const FPolygon Narrow = MakeCutter(Custom(Tri, {5000, 5000}, 1000, 32, 0));
	TestTrue(TEXT("aspect 2: half as wide"), Narrow.Outer.Pts == TArray<FPoint>({{6000, 5000}, {4000, 5500}, {4000, 4500}}));
	const FPolygon Turned = MakeCutter(Custom(Tri, {5000, 5000}, 1000, 16, 64));
	TestTrue(TEXT("Dir 64: a quarter turn"), Turned.Outer.Pts == TArray<FPoint>({{5000, 6000}, {4000, 4000}, {6000, 4000}}));
	TestTrue(TEXT("a clockwise outline comes out counter-clockwise"),
		Area2(MakeCutter(Custom(Outline({{-1000, -1000}, {-1000, 1000}, {1000, 0}}), {5000, 5000}, 1000, 16, 9)).Outer) > 0);

	// Torn: a star (star-shaped round its origin) at Jag 400. Same seed, same points; every point within [0.6, 1.2] of its
	// clean distance from the centre; another seed, another tear.
	const TSharedPtr<const TArray<FPoint>> Star5 = Outline(Star(5, 1000, 400));
	FCutRequest Q = Custom(Star5, {50000, 50000}, 10000, 16, 21);
	const FPolygon Clean = MakeCutter(Q);
	Q.Jag = 400;
	Q.Seed = 99;
	const FPolygon Torn = MakeCutter(Q);
	TestTrue(TEXT("seed 99 twice: the same points"), MakeCutter(Q).Outer.Pts == Torn.Outer.Pts);
	TestTrue(TEXT("torn and clean have the same ten points"), Torn.Outer.Pts.Num() == 10 && Clean.Outer.Pts.Num() == 10);
	int32 OutOfBand = 0, Moved = 0;
	for (int32 k = 0; k < FMath::Min(Torn.Outer.Pts.Num(), Clean.Outer.Pts.Num()); ++k)
	{
		const double C = Dist(Clean.Outer.Pts[k], Q.Pos), T = Dist(Torn.Outer.Pts[k], Q.Pos);
		OutOfBand += (T >= 0.6 * C - 2.0 && T <= 1.2 * C + 2.0) ? 0 : 1;
		Moved += FMath::Abs(T - C) > 2.0 ? 1 : 0;
	}
	TestEqual(TEXT("every torn point within [0.6, 1.2] of its clean distance"), OutOfBand, 0);
	TestTrue(*FString::Printf(TEXT("the tear moved most points (%d of 10)"), Moved), Moved >= 6);
	Q.Seed = 100;
	TestFalse(TEXT("seed 100: another tear"), MakeCutter(Q).Outer.Pts == Torn.Outer.Pts);

	// No seed may make a torn star cross itself (the reason jagged outlines must be star-shaped).
	int32 Crossed = 0;
	for (uint32 Seed = 1; Seed <= 200; ++Seed)
	{
		FCutRequest S = Custom(Star5, {0, 0}, 700, 16, uint8(Seed * 37));
		S.Jag = 600;
		S.Seed = Seed;
		Crossed += HasProblem(MakeCutter(S).Outer.Pts, false, TEXT("crosses")) ? 1 : 0;
	}
	TestEqual(TEXT("200 seeds at Jag 600: no torn star crosses itself"), Crossed, 0);

	// Without a usable outline the request cuts the ellipse it would have been.
	FCutRequest E = Custom(nullptr, {5000, 5000}, 1000, 24, 40);
	E.Jag = 200;
	E.Seed = 5;
	FCutRequest Ellipse = E;
	Ellipse.Shape = ECutterShape::Ellipse;
	TestTrue(TEXT("no outline: the ellipse"), MakeCutter(E).Outer.Pts == MakeCutter(Ellipse).Outer.Pts);
	E.Custom = Outline({{1000, 0}, {-1000, 0}});
	TestTrue(TEXT("two points: the ellipse"), MakeCutter(E).Outer.Pts == MakeCutter(Ellipse).Outer.Pts);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCustomProblems, "Spall.Geometry.Custom.ProblemsAreFound", SpallGeometryTest::Flags)
bool FSpallCustomProblems::RunTest(const FString&)
{
	const TArray<FPoint> Square = {{1000, -1000}, {1000, 1000}, {-1000, 1000}, {-1000, -1000}};
	TestEqual(TEXT("the square: no problems"), CustomProblems(Square, false).Num(), 0);
	TestEqual(TEXT("... jagged too (the origin sees every edge)"), CustomProblems(Square, true).Num(), 0);
	TestEqual(TEXT("a ten-point star, jagged: no problems"), CustomProblems(Star(5, 1000, 400), true).Num(), 0);
	TestTrue(TEXT("two points"), HasProblem({{0, 0}, {1000, 0}}, false, TEXT("at least 3")));
	TestEqual(TEXT("64 points: allowed"), CustomProblems(Star(32, 1000, 900), false).Num(), 0);
	TArray<FPoint> Many = Star(32, 1000, 900);
	Many.Add({1000, -10});
	TestTrue(TEXT("65 points"), HasProblem(Many, false, TEXT("at most 64")));
	TestTrue(TEXT("a point at 1001"), HasProblem({{1001, 0}, {-1000, 1000}, {-1000, -1000}}, false, TEXT("outside")));
	TestEqual(TEXT("an edge of exactly 10: allowed"), CustomProblems({{-1000, -1000}, {1000, -1000}, {1000, -990}}, false).Num(), 0);
	TestTrue(TEXT("an edge of 9"), HasProblem({{-1000, -1000}, {1000, -1000}, {1000, -991}}, false, TEXT("shorter than 10")));
	TestTrue(TEXT("three points on a line"), HasProblem({{0, 0}, {500, 0}, {1000, 0}}, false, TEXT("no area")));
	TestTrue(TEXT("a bow tie"), HasProblem({{-1000, -1000}, {1000, 1000}, {1000, -500}, {-1000, 1000}}, false, TEXT("crosses")));
	TestTrue(TEXT("a point on another edge"), HasProblem({{-1000, -1000}, {1000, -1000}, {1000, 1000}, {0, -1000}}, false, TEXT("crosses")));
	TestTrue(TEXT("an edge folding back on the one before"), HasProblem({{-1000, -1000}, {1000, -1000}, {1000, 1000}, {1000, 0}}, false, TEXT("crosses")));
	const TArray<FPoint> Away = {{100, 100}, {1000, 100}, {1000, 1000}, {100, 1000}};
	TestEqual(TEXT("a square beside the origin: fine plain"), CustomProblems(Away, false).Num(), 0);
	TestTrue(TEXT("... but not jagged (the origin does not see every edge)"), HasProblem(Away, true, TEXT("jagged")));
	return true;
}
} // namespace SpallTests::Geometry

#endif
