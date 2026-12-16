// Spall.Perf.*: what a panel costs as holes pile up (SPEC-spall-panel "Spall.Perf.Panel"; the owner saw hitches with many
// holes in the first playtest, 2026-10-23). Measures each event's worker time (cuts, mesh) and game-thread publish time
// on a 300 x 300 cm stud wall, with collision cooked on the game thread so its cost is counted, and reports per block.

#include "Async/TaskGraphInterfaces.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "SpallGeometry.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "SpallMaterial.h"
#include "SpallPanel.h"
#include "SpallPanelPreset.h"
#include "SpallDebris.h"
#include "SpallGameplayLibrary.h"
#include "SpallNet.h"
#include "SpallSettings.h"
#include "SpallSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace SpallTests::Perf
{
namespace SpallPerfTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	struct FTestWorld
	{
		UWorld* World = nullptr;
		FTestWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Game, false, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("SpallPerfWorld")));
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
		}
		~FTestWorld()
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}
	};

	USpallPanelPreset* StudWall()
	{
		auto Layer = [](ESpallLayerKind Kind, float T)
		{
			FSpallLayerDef L;
			L.Kind = Kind;
			L.Material = NewObject<USpallMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
			L.ThicknessCm = T;
			L.Layout.SpacingCm = 40.f;
			L.Layout.WidthCm = 4.f;
			L.Layout.FirstCenterCm = 30.f;
			return L;
		};
		USpallPanelPreset* P = NewObject<USpallPanelPreset>(GetTransientPackage(), NAME_None, RF_Transient);
		P->Layers = {Layer(ESpallLayerKind::Sheet, 1.25f), Layer(ESpallLayerKind::Support, 9.f), Layer(ESpallLayerKind::Sheet, 1.25f)};
		return P;
	}

	double Percentile(TArray<double> V, double Q)
	{
		if (V.Num() == 0) { return 0.0; }
		V.Sort();
		return V[FMath::Clamp(int32(FMath::CeilToDouble(Q * V.Num())) - 1, 0, V.Num() - 1)];
	}

	/** One measurement for test.ps1 -Perf, which compares it with Tools/perf_budgets.json. The tests assert no budgets. */
	void Metric(FAutomationTestBase& Test, const TCHAR* Name, double Value)
	{
		Test.AddInfo(FString::Printf(TEXT("SPALL_METRIC %s %.4f"), Name, Value));
	}

	/** The 200 Medium hits Run makes, as events for any panel (fixed seed). */
	TArray<FSpallEvent> MediumHits(int32 PanelId, int32 Count)
	{
		FRandomStream Rng(424242);
		TArray<FSpallEvent> Out;
		for (int32 i = 0; i < Count; ++i)
		{
			FSpallEvent E;
			E.PanelId = PanelId;
			E.Stimulus = ESpallStimulus::Medium;
			E.Size = uint8(Rng.RandRange(0, 255));
			E.Pos = FIntPoint(Rng.RandRange(20, 580), Rng.RandRange(20, 580));
			Out.Add(E);
		}
		return Out;
	}

	struct FSample { double Cut, Mesh, Publish; int32 Triangles; double Convert = 0.0; };

	/** 200 Medium hits at fixed random spots; one sample per event. */
	TArray<FSample> Run(FTestWorld& W, bool bAsyncCollision)
	{
		ASpallPanel* Panel = W.World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), FTransform::Identity);
		Panel->WidthCm = 300.f;
		Panel->HeightCm = 300.f;
		Panel->Preset = StudWall();
		Panel->bAsyncWork = false;
		Panel->bAsyncCollision = bAsyncCollision;
		Panel->FinishSpawning(FTransform::Identity);
		TArray<FSample> Out;
		for (const FSpallEvent& E : MediumHits(Panel->PanelId, 200))
		{
			Panel->ApplyConfirmed(E);
			const FSpallPanelStats& S = Panel->GetLastStats();
			Out.Add({S.CutMs, S.MeshMs, S.PublishMs, S.Triangles, S.ConvertMs});
			// As a frame would: let finished async cooks land on the game thread (a tile taking over from its box or instance
			// waits for its collision, O2). Not counted in the publish time.
			if (bAsyncCollision)
			{
				for (int32 Pump = 0; Pump < 400 && Panel->IsAwaitingCollision(); ++Pump)
				{
					FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
					FPlatformProcess::Sleep(0.0005f);
				}
			}
		}
		return Out;
	}

	void Report(FAutomationTestBase& Test, const TCHAR* Label, const TArray<FSample>& Samples)
	{
		for (int32 Block = 0; Block * 50 < Samples.Num(); ++Block)
		{
			TArray<double> Cut, Mesh, Publish, Convert;
			int32 Tris = 0;
			for (int32 i = Block * 50; i < FMath::Min((Block + 1) * 50, Samples.Num()); ++i)
			{
				Convert.Add(Samples[i].Convert);
				Cut.Add(Samples[i].Cut);
				Mesh.Add(Samples[i].Mesh);
				Publish.Add(Samples[i].Publish);
				Tris = Samples[i].Triangles;
			}
			Test.AddInfo(FString::Printf(TEXT("SPALL_PERF %s events %3d-%3d: cut p50 %.3f p95 %.3f | mesh p50 %.3f p95 %.3f (dynamic mesh build p50 %.3f p95 %.3f) | publish p50 %.3f p95 %.3f max %.3f ms | triangles %d"),
				Label, Block * 50 + 1, (Block + 1) * 50, Percentile(Cut, 0.5), Percentile(Cut, 0.95), Percentile(Mesh, 0.5), Percentile(Mesh, 0.95),
				Percentile(Convert, 0.5), Percentile(Convert, 0.95), Percentile(Publish, 0.5), Percentile(Publish, 0.95), Percentile(Publish, 1.0), Tris));
		}
	}
}

using namespace SpallPerfTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPerfPanelGrowth, "Spall.Perf.PanelGrowth", Flags)
bool FSpallPerfPanelGrowth::RunTest(const FString&)
{
	FTestWorld W;
	const TArray<FSample> Sync = SpallPerfTest::Run(W, false);
	Report(*this, TEXT("cook-on-game-thread"), Sync);
	const TArray<FSample> Async = SpallPerfTest::Run(W, true);
	Report(*this, TEXT("async-cook"), Async);
	TestEqual(TEXT("200 events measured"), Sync.Num(), 200);
	TestTrue(TEXT("the mesh grew"), Sync.Last().Triangles > Sync[0].Triangles);
	// The showcase HUD asks for the state hash every frame. Before it was cached it hashed every sheet's whole geometry each
	// time (a copy, a sort and CityHash): measure that on the most damaged panel, and the cached call.
	{
		ASpallPanel* Damaged = nullptr;
		for (TActorIterator<ASpallPanel> It(W.World); It; ++It) { Damaged = *It; }
		if (TestNotNull(TEXT("a damaged panel"), Damaged))
		{
			const double T0 = FPlatformTime::Seconds();
			uint64 Sink = 0;
			for (int32 Repeat = 0; Repeat < 20; ++Repeat)
			{
				for (int32 s = 0; s < Damaged->NumSheetLayers(); ++s) { Sink ^= Spall::Geo::Hash(Damaged->GetSheetState(s)); }
			}
			const double Uncached = (FPlatformTime::Seconds() - T0) * 1000.0 / 20.0;
			const double T1 = FPlatformTime::Seconds();
			for (int32 Repeat = 0; Repeat < 20; ++Repeat) { Sink ^= Damaged->GetStateHash(); }
			const double Cached = (FPlatformTime::Seconds() - T1) * 1000.0 / 20.0;
			AddInfo(FString::Printf(TEXT("SPALL_PERF HUD state hash after 200 holes: hashing the geometry %.3f ms a frame, cached %.4f ms (%llu)"),
				Uncached, Cached, (unsigned long long)(Sink & 1)));
			TestTrue(TEXT("the cached hash costs under 0.05 ms"), Cached < 0.05);
		}
	}
	// SPEC.md 9.4 over all 200 events (before mesh tiles, events 151-200 alone had publish p95 1.0 ms). test.ps1 -Perf
	// holds them to Tools/perf_budgets.json.
	TArray<double> Publish, Worker;
	for (const FSample& S : Async) { Publish.Add(S.Publish); Worker.Add(S.Cut + S.Mesh); }
	Metric(*this, TEXT("panel.bullet_worker_p95_ms"), Percentile(Worker, 0.95));
	Metric(*this, TEXT("panel.publish_p95_ms"), Percentile(Publish, 0.95));
	Metric(*this, TEXT("panel.triangles_after_200"), Async.Last().Triangles);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPerfExplosion, "Spall.Perf.Explosion", Flags)
bool FSpallPerfExplosion::RunTest(const FString&)
{
	// SPEC.md 9.4: one Radial 60 cm on the 2-sheet + studs wall. Five blasts, each on a fresh wall with the first 150 of
	// the PanelGrowth hits; the worst counts.
	FTestWorld W;
	TArray<double> Worker;
	for (int32 k = 0; k < 5; ++k)
	{
		ASpallPanel* Panel = W.World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), FTransform(FVector(0.0, 1000.0 * k, 0.0)));
		Panel->WidthCm = 300.f;
		Panel->HeightCm = 300.f;
		Panel->Preset = StudWall();
		Panel->bAsyncWork = false;
		Panel->FinishSpawning(FTransform(FVector(0.0, 1000.0 * k, 0.0)));
		for (const FSpallEvent& E : MediumHits(Panel->PanelId, 150)) { Panel->ApplyConfirmed(E); }
		FSpallEvent Blast;
		Blast.PanelId = Panel->PanelId;
		Blast.Type = ESpallEventType::Radial;
		Blast.Stimulus = ESpallStimulus::ExplosionLarge;
		Blast.Pos = FIntPoint(150 + 75 * k, 200 + 50 * k);
		Blast.Size = 30;  // 60 cm
		Blast.SupportBreakMask = 0b0011100;
		Panel->ApplyConfirmed(Blast);
		const FSpallPanelStats& S = Panel->GetLastStats();
		TestTrue(TEXT("the blast opened the wall"), Panel->IsOpenAt(Blast.Pos));
		Worker.Add(S.CutMs + S.MeshMs);
		AddInfo(FString::Printf(TEXT("SPALL_PERF explosion %d on 150 holes: cut %.3f mesh %.3f ms, %d tiles"), k, S.CutMs, S.MeshMs, S.UploadedTiles));
	}
	Metric(*this, TEXT("panel.explosion_worker_ms"), Percentile(Worker, 1.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPerfGeometry, "Spall.Perf.Geometry", Flags)
bool FSpallPerfGeometry::RunTest(const FString&)
{
	// SPEC-spall-geometry: 200 Medium ellipse cuts (3-5 cm, merge 1.5 cm) on a 3 x 3 m sheet, p95 per cut; then one Radial
	// 60 cm cut on the sheet after 150 of them, five spots, the worst counts.
	using namespace Spall::Geo;
	const FRect Rect = PanelRect(30000, 30000);
	const FLayerState Untouched = Pristine(Rect);
	const TArray<FSegment> Anchors = RectAnchors(Rect, true, true, true, true);
	FRandomStream Rng(7777);
	TArray<FCutRequest> Cuts;
	for (int32 i = 0; i < 200; ++i)
	{
		FCutRequest Q;
		Q.Shape = ECutterShape::Ellipse;
		Q.Pos = {FCoord(Rng.RandRange(1000, 29000)), FCoord(Rng.RandRange(1000, 29000))};
		Q.Size = FCoord(Rng.RandRange(300, 500));
		Q.Seed = uint32(i);
		Q.MergeRadius = 150;
		Cuts.Add(Q);
	}
	FLayerState State = Untouched;
	TArray<double> Ms;
	FLayerState After150;
	for (int32 i = 0; i < Cuts.Num(); ++i)
	{
		const double T0 = FPlatformTime::Seconds();
		ApplyCut(State, Untouched, Cuts[i], Anchors, {}, 5, 4000);
		Ms.Add((FPlatformTime::Seconds() - T0) * 1000.0);
		if (i == 149) { After150 = State; }
	}
	AddInfo(FString::Printf(TEXT("SPALL_PERF geometry 200 cuts: p50 %.3f p95 %.3f max %.3f ms, %d components, %d vertices"),
		Percentile(Ms, 0.5), Percentile(Ms, 0.95), Percentile(Ms, 1.0), State.Components.Num(), VertexCount(State)));
	Metric(*this, TEXT("geometry.cut_p95_ms"), Percentile(Ms, 0.95));
	TArray<double> Radial;
	for (int32 k = 0; k < 5; ++k)
	{
		FLayerState S = After150;
		FCutRequest Q;
		Q.Shape = ECutterShape::Radial;
		Q.Pos = {FCoord(7500 + 3750 * k), FCoord(10000 + 2500 * k)};
		Q.Size = 6000;
		Q.Seed = uint32(k);
		Q.MergeRadius = 150;
		const double T0 = FPlatformTime::Seconds();
		ApplyCut(S, Untouched, Q, Anchors, {}, 5, 4000);
		Radial.Add((FPlatformTime::Seconds() - T0) * 1000.0);
	}
	AddInfo(FString::Printf(TEXT("SPALL_PERF geometry radial 60 cm on 150 holes: best %.3f worst %.3f ms"), Percentile(Radial, 0.0), Percentile(Radial, 1.0)));
	Metric(*this, TEXT("geometry.radial_150_holes_ms"), Percentile(Radial, 1.0));

	// tasks/optimization_plan.md B3: the same 200 cuts with the largest custom cutter, a 64-point star (tips at the size,
	// notches at 0.7 of it), turned by each cut.
	TArray<FPoint> StarPts;
	for (int32 k = 0; k < MaxCustomPoints; ++k)
	{
		const int64 R = k % 2 == 0 ? CustomUnit : CustomUnit * 7 / 10;
		const uint8 A = uint8(k * 256 / MaxCustomPoints);
		StarPts.Add(FPoint{FCoord(RoundDiv(R * Trig::Cos256(A), 32767)), FCoord(RoundDiv(R * Trig::Sin256(A), 32767))});
	}
	TestEqual(TEXT("the 64-point star is a usable cutter"), CustomProblems(StarPts, true).Num(), 0);
	const TSharedPtr<const TArray<FPoint>> Star = MakeShared<const TArray<FPoint>>(StarPts);
	FLayerState CustomState = Untouched;
	TArray<double> CustomMs;
	for (int32 i = 0; i < Cuts.Num(); ++i)
	{
		FCutRequest Q = Cuts[i];
		Q.Shape = ECutterShape::Custom;
		Q.Custom = Star;
		Q.Dir = uint8(i * 37);
		const double T0 = FPlatformTime::Seconds();
		ApplyCut(CustomState, Untouched, Q, Anchors, {}, 5, 4000);
		CustomMs.Add((FPlatformTime::Seconds() - T0) * 1000.0);
	}
	AddInfo(FString::Printf(TEXT("SPALL_PERF geometry 200 custom 64-point cuts: p50 %.3f p95 %.3f max %.3f ms, %d components, %d vertices"),
		Percentile(CustomMs, 0.5), Percentile(CustomMs, 0.95), Percentile(CustomMs, 1.0), CustomState.Components.Num(), VertexCount(CustomState)));
	Metric(*this, TEXT("geometry.custom64_cut_p95_ms"), Percentile(CustomMs, 0.95));
	TestTrue(TEXT("the sheet took the cuts"), VertexCount(State) > 1000);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPerfDebris, "Spall.Perf.Debris", Flags)
bool FSpallPerfDebris::RunTest(const FString&)
{
	// SPEC-spall-debris: building the request for a 64-chunk piece costs at most 0.1 ms (it runs on the game thread for
	// every piece of every change). Spawn's budget needs a renderer: SpallCapture.DebrisPoolReuses measures it.
	FTestWorld W;
	ASpallPanel* Panel = W.World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), FTransform::Identity);
	Panel->Preset = StudWall();
	Panel->bAsyncWork = false;
	Panel->FinishSpawning(FTransform::Identity);
	FSpallChange Change;
	Change.bChanged = true;
	FSpallPiece Piece;
	Piece.LayerIndex = 0;
	Piece.AreaCm2 = 30000.f;  // 3 m2: the 64-chunk cap
	Piece.Centre = FVector(150.0, 0.0, 150.0);
	const USpallSettings& S = *GetDefault<USpallSettings>();
	TArray<double> Ms;
	int32 Chunks = 0;
	for (int32 i = 0; i < 1000; ++i)
	{
		Change.Event.Pos = FIntPoint(i % 600, (i * 7) % 600);
		const double T0 = FPlatformTime::Seconds();
		Chunks += USpallDebrisSubsystem::BuildRequest(*Panel, Change, Piece, S).ChunkCount;
		Ms.Add((FPlatformTime::Seconds() - T0) * 1000.0);
	}
	AddInfo(FString::Printf(TEXT("SPALL_PERF debris BuildRequest (64 chunks): p50 %.4f p95 %.4f max %.4f ms"), Percentile(Ms, 0.5), Percentile(Ms, 0.95), Percentile(Ms, 1.0)));
	TestEqual(TEXT("every request is 64 chunks"), Chunks, 64000);
	Metric(*this, TEXT("debris.build_request_p95_ms"), Percentile(Ms, 0.95));
	return true;
}

namespace SpallPerfTest
{
	/** Average milliseconds of Body over Repeats calls. */
	template <typename F>
	double AverageMs(int32 Repeats, F&& Body)
	{
		const double T0 = FPlatformTime::Seconds();
		for (int32 i = 0; i < Repeats; ++i) { Body(); }
		return (FPlatformTime::Seconds() - T0) * 1000.0 / Repeats;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallPerfScale, "Spall.Perf.Scale", Flags)
bool FSpallPerfScale::RunTest(const FString&)
{
	// What grows with the level rather than with one wall (the optimisation survey, 2026-10-24): loading (every panel builds
	// all its tiles at BeginPlay), the per-shot queries that walk every panel, and the net state's per-frame bookkeeping.
	// Stud walls 3 x 3 m, 5 m apart; measured at 20 and at 200 panels. Budgets (O5, 2026-10-24): panel.load_ms and the two
	// net ticks at 200 panels (SPALL_METRIC lines for test.ps1 -Perf).
	FTestWorld W;
	USpallPanelPreset* Preset = StudWall();
	TArray<ASpallPanel*> Panels;
	auto SpawnUpTo = [&](int32 Count)
	{
		const double T0 = FPlatformTime::Seconds();
		const int32 First = Panels.Num();
		while (Panels.Num() < Count)
		{
			const int32 i = Panels.Num();
			const FTransform At(FVector(500.0 * (i % 20), 500.0 * (i / 20), 0.0));
			ASpallPanel* Panel = W.World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), At);
			Panel->WidthCm = 300.f;
			Panel->HeightCm = 300.f;
			Panel->Preset = Preset;
			Panel->bAsyncWork = false;
			Panel->FinishSpawning(At);
			Panels.Add(Panel);
		}
		return (FPlatformTime::Seconds() - T0) * 1000.0 / FMath::Max(1, Count - First);
	};
	const double LoadMs = SpawnUpTo(20);
	{
		const ASpallPanel& P = *Panels[0];
		int32 Sections = 0;
		TInlineComponentArray<UPrimitiveComponent*> Prims(&P);
		for (int32 s = 0; s < P.NumSheetLayers(); ++s)
		{
			for (int32 t = 0; t < P.NumTiles(); ++t) { Sections += P.GetTileComponent(s, t) && P.GetTileComponent(s, t)->HasTileMesh() ? 2 : 0; }
		}
		AddInfo(FString::Printf(TEXT("SPALL_PERF scale load: %.3f ms a panel on the game thread (all tiles built, collision cooked async); a pristine 3 x 3 m stud wall = %d primitive components, %d tile mesh sections, %d triangles"),
			LoadMs, Prims.Num(), Sections, P.GetLastStats().Triangles));
	}

	// One line through the first wall only (its centre, straight through), the shape of a shot's query.
	const FVector Through0 = Panels[0]->PanelUVToWorld(FIntPoint(300, 300), 0.f);
	const FVector N0 = Panels[0]->PanelNormal();
	const FVector A = Through0 + N0 * 200.0, B = Through0 - N0 * 200.0;
	const FVector Nowhere(-5000.0, -5000.0, 0.0);
	auto Queries = [&](const TCHAR* Label)
	{
		int32 Sink = 0;
		const double GetPanelsMs = AverageMs(2000, [&] { Sink += USpallSubsystem::Get(W.World)->GetPanels().Num(); });
		const double QueryMs = AverageMs(2000, [&] { Sink += USpallGameplayLibrary::QueryBlast(W.World, A, B).Num(); });
		const double PenetrationMs = AverageMs(2000, [&] { Sink += USpallGameplayLibrary::TracePenetration(W.World, A, B, ESpallStimulus::High).Layers.Num(); });
		const double ExplosionMs = AverageMs(200, [&] { Sink += USpallGameplayLibrary::ApplyExplosion(W.World, Nowhere, 150.f, ESpallStimulus::ExplosionLarge, nullptr); });
		AddInfo(FString::Printf(TEXT("SPALL_PERF scale queries with %s panels: GetPanels %.4f, QueryBlast %.4f, TracePenetration %.4f, ApplyExplosion reaching none %.4f ms (%d)"),
			Label, GetPanelsMs, QueryMs, PenetrationMs, ExplosionMs, Sink & 1));
		return PenetrationMs;
	};
	const double Penetration20 = Queries(TEXT("20"));

	// The net state's bookkeeping: every damaged panel holds up to CompactAfterEvents items. 40 hits each (the same spot,
	// so the cuts after the first cost little), then the server's tick and a client's. The client is a second net state
	// in the same world playing a client's part (not authority): it hears every item as replication would deliver it,
	// after the server filled in the hashes, so its tick runs the real hash check over every panel.
	ASpallNetState* Net = W.World->SpawnActor<ASpallNetState>();
	ASpallNetState* Client = W.World->SpawnActor<ASpallNetState>();
	if (!TestNotNull(TEXT("a net state"), Net) || !TestNotNull(TEXT("a client's net state"), Client)) { return false; }
	Client->SetRole(ROLE_SimulatedProxy);
	auto FillLog = [&](int32 From, int32 To)
	{
		const int32 Before = Net->Log.Items.Num();
		for (int32 p = From; p < To; ++p)
		{
			FSpallEvent E;
			E.PanelId = Panels[p]->PanelId;
			E.Stimulus = ESpallStimulus::Medium;
			E.Size = 128;
			E.Pos = FIntPoint(300, 300);
			for (int32 k = 0; k < 40; ++k) { Net->Append(E, 0); }
		}
		Net->Tick(0.016f);  // fills every panel's latest hash
		Client->Log.Items = Net->Log.Items;
		for (int32 i = Before; i < Net->Log.Items.Num(); ++i) { Client->OnItemReceived(Net->Log.Items[i]); }
		for (ASpallPanel* P : Panels) { P->WaitForWork(); }
	};
	auto NetTicks = [&](const TCHAR* Label)
	{
		const double ServerMs = AverageMs(50, [&] { Net->Tick(0.016f); });
		const double ClientMs = AverageMs(50, [&] { Client->Tick(0.016f); });
		AddInfo(FString::Printf(TEXT("SPALL_PERF scale net with %s damaged panels, %d log items: server tick %.4f ms a frame, client tick %.4f ms a frame (%llu hash checks, %d mismatches)"),
			Label, Net->Log.Items.Num(), ServerMs, ClientMs, (unsigned long long)Client->NumHashChecks, Client->NumHashMismatches));
		return TPair<double, double>(ServerMs, ClientMs);
	};
	FillLog(0, 20);
	const TPair<double, double> Net20 = NetTicks(TEXT("20"));

	const double Load200 = SpawnUpTo(200);
	AddInfo(FString::Printf(TEXT("SPALL_PERF scale load (panels 21-200): %.3f ms a panel"), Load200));
	Metric(*this, TEXT("panel.load_ms"), Load200);
	{
		// Where the load time goes: the same spawn with one sheet and no studs (the supports' instances and bodies left
		// out), and a bare actor (what spawning costs at all). Far away, so the queries below see none of them.
		USpallPanelPreset* Bare = NewObject<USpallPanelPreset>(GetTransientPackage(), NAME_None, RF_Transient);
		Bare->Layers = {Preset->Layers[0]};
		const double T0 = FPlatformTime::Seconds();
		for (int32 i = 0; i < 100; ++i)
		{
			const FTransform At(FVector(500.0 * (i % 20), -20000.0 - 500.0 * (i / 20), 0.0));
			ASpallPanel* Panel = W.World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), At);
			Panel->WidthCm = 300.f;
			Panel->HeightCm = 300.f;
			Panel->Preset = Bare;
			Panel->bAsyncWork = false;
			Panel->FinishSpawning(At);
		}
		const double OneSheet = (FPlatformTime::Seconds() - T0) * 10.0;
		const double T1 = FPlatformTime::Seconds();
		for (int32 i = 0; i < 100; ++i) { W.World->SpawnActor<AActor>(AActor::StaticClass(), FTransform(FVector(0.0, -40000.0 - 100.0 * i, 0.0))); }
		const double Actor = (FPlatformTime::Seconds() - T1) * 10.0;
		AddInfo(FString::Printf(TEXT("SPALL_PERF scale load breakdown: one sheet, no studs %.3f ms a panel; a bare actor %.3f ms"), OneSheet, Actor));
	}
	const double Penetration200 = Queries(TEXT("200"));
	FillLog(20, 200);
	const TPair<double, double> Net200 = NetTicks(TEXT("200"));
	Metric(*this, TEXT("net.server_tick_200_panels_ms"), Net200.Key);
	Metric(*this, TEXT("net.client_tick_200_panels_ms"), Net200.Value);
	AddInfo(FString::Printf(TEXT("SPALL_PERF scale growth 20 -> 200 panels: TracePenetration x%.1f, server + client tick x%.1f"),
		Penetration200 / FMath::Max(Penetration20, 1e-6), (Net200.Key + Net200.Value) / FMath::Max(Net20.Key + Net20.Value, 1e-6)));
	TestEqual(TEXT("200 panels"), Panels.Num(), 200);
	TestEqual(TEXT("8,000 log items"), Net->Log.Items.Num(), 8000);
	TestEqual(TEXT("the client checked every panel on every tick (20 x 50 + 200 x 50)"), Client->NumHashChecks, uint64(20 * 50 + 200 * 50));
	TestEqual(TEXT("and agreed with every hash"), Client->NumHashMismatches, 0);
	return true;
}
} // namespace SpallTests::Perf

#endif
