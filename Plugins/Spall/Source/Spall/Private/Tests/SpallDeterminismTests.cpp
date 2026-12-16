// Spall.Determinism.*: the same events give the same bytes (SPEC-spall-geometry "Determinism notes").

#include "Misc/AutomationTest.h"
#include "SpallGeometry.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace SpallTests::Determinism
{
namespace SpallDeterminismTest
{
	using namespace Spall::Geo;
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** A fixed pseudo-random volley on a 300 x 300 cm sheet: ellipses with the merge rule and splinters. */
	TArray<FCutRequest> Volley(int32 Count, uint32 Seed)
	{
		FXorShift Rng(Seed);
		TArray<FCutRequest> Out;
		for (int32 i = 0; i < Count; ++i)
		{
			FCutRequest R;
			R.Pos = {FCoord(Rng.Next() % 30000u), FCoord(Rng.Next() % 30000u)};
			R.Dir = uint8(Rng.Next());
			R.Seed = Rng.Next();
			if (Rng.Next() % 4u == 0u)
			{
				R.Shape = ECutterShape::Splinter;
				R.Size = FCoord(600 + Rng.Next() % 1200u);
				R.Aspect16 = 80;
			}
			else
			{
				R.Shape = ECutterShape::Ellipse;
				R.Size = FCoord(150 + Rng.Next() % 650u);
				R.MergeRadius = 150;
			}
			Out.Add(R);
		}
		return Out;
	}

	TArray<uint64> Run(const TArray<FCutRequest>& Events, FLayerState* OutFinal = nullptr)
	{
		const FRect Panel = PanelRect(30000, 30000);
		const TArray<FSegment> Anchors = RectAnchors(Panel, true, true, true, true);
		const FLayerState Untouched = Pristine(Panel);
		FLayerState S = Untouched;
		TArray<uint64> Hashes;
		for (const FCutRequest& R : Events)
		{
			ApplyCut(S, Untouched, R, Anchors, {});
			Hashes.Add(Hash(S));
		}
		if (OutFinal) { *OutFinal = S; }
		return Hashes;
	}
}

using namespace SpallDeterminismTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallDeterminismSameBytes, "Spall.Determinism.SameSequenceSameBytes", SpallDeterminismTest::Flags)
bool FSpallDeterminismSameBytes::RunTest(const FString&)
{
	const TArray<FCutRequest> Events = Volley(200, 42);
	const TArray<uint64> A = Run(Events);
	const TArray<uint64> B = Run(Events);
	int32 Different = 0;
	for (int32 i = 0; i < A.Num(); ++i) { Different += A[i] == B[i] ? 0 : 1; }
	TestEqual(TEXT("200 events run twice: identical hash after every event"), Different, 0);
	TestNotEqual(TEXT("the volley changed the sheet"), A.Last(), Hash(Pristine(PanelRect(30000, 30000))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallDeterminismPermutations, "Spall.Determinism.PermutationsAgree", SpallDeterminismTest::Flags)
bool FSpallDeterminismPermutations::RunTest(const FString&)
{
	// How much does the order of events show in the result? The net design does not rely on the answer (it enforces the
	// order), but the spec said order "almost never" shows, and that needs a number. The merge rule makes order matter
	// for real: which holes get bridged depends on which exist when a cut lands. Measured 2026-10-23: no full shuffle is
	// byte-identical; the worst full shuffle of 50 events differs by about 1.2% of the area cut. What prediction replay
	// actually does is swap two neighbouring events (one prediction overtaken by one server event), so that case gets
	// the tight bound and full shuffles only a sanity bound.
	const TArray<FCutRequest> Events = Volley(50, 7);
	FLayerState Reference;
	Run(Events, &Reference);
	const int64 CutArea = int64(30000) * 30000 - Area(Reference);
	TestTrue(TEXT("the volley cut something"), CutArea > 0);
	auto Percent = [CutArea](int64 A) { return CutArea > 0 ? 100.0 * double(A) / double(CutArea) : 0.0; };

	int32 SwapIdentical = 0;
	int64 SwapWorst = 0;
	for (int32 i = 0; i + 1 < Events.Num(); ++i)
	{
		TArray<FCutRequest> Swapped = Events;
		Swapped.Swap(i, i + 1);
		FLayerState Final;
		Run(Swapped, &Final);
		SwapIdentical += Hash(Final) == Hash(Reference) ? 1 : 0;
		SwapWorst = FMath::Max(SwapWorst, SymmetricDifferenceArea(Final, Reference));
	}
	FXorShift Rng(99);
	int32 Identical = 0;
	int64 Worst = 0;
	for (int32 p = 0; p < 20; ++p)
	{
		TArray<FCutRequest> Shuffled = Events;
		for (int32 i = Shuffled.Num() - 1; i > 0; --i) { Shuffled.Swap(i, int32(Rng.Next() % uint32(i + 1))); }
		FLayerState Final;
		Run(Shuffled, &Final);
		Identical += Hash(Final) == Hash(Reference) ? 1 : 0;
		Worst = FMath::Max(Worst, SymmetricDifferenceArea(Final, Reference));
	}
	AddInfo(FString::Printf(TEXT("adjacent swaps: %d of 49 byte-identical, worst %.2f cm2 (%.3f%% of %.1f cm2 cut); "
		"full shuffles: %d of 20 byte-identical, worst %.2f cm2 (%.3f%%)"), SwapIdentical, SwapWorst / 1.0e4, Percent(SwapWorst),
		CutArea / 1.0e4, Identical, Worst / 1.0e4, Percent(Worst)));
	TestTrue(TEXT("swapping two neighbouring events changes at most 0.5% of the area cut"), SwapWorst * 200 <= CutArea);
	TestTrue(TEXT("a full shuffle changes at most 5% of the area cut"), Worst * 20 <= CutArea);
	return true;
}
} // namespace SpallTests::Determinism

#endif
