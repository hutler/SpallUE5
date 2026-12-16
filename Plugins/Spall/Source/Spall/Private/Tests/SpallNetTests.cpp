// Spall.Net.*: the log's client side without a network (SPEC-spall-net "Tests"). The inbox's ordering, the 16-bit
// sequence, the snapshot format and a late joiner's catch-up are pure enough to pin here; the replicated paths run in
// the host's Spall.Host.Net.* (a dedicated server and two clients in this process).

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "SpallMaterial.h"
#include "SpallNet.h"
#include "SpallPanel.h"
#include "SpallPanelPreset.h"
#include "SpallSettings.h"
#include "SpallSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace SpallTests::Net
{
namespace SpallNetTest
{
	using namespace Spall::Geo;
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	struct FTestWorld
	{
		UWorld* World = nullptr;
		FTestWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Game, false, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("SpallNetWorld")));
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
		}
		~FTestWorld()
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}
	};

	FSpallLayerDef Sheet(float T)
	{
		FSpallLayerDef L;
		L.Kind = ESpallLayerKind::Sheet;
		L.Material = NewObject<USpallMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
		L.ThicknessCm = T;
		return L;
	}

	/** The standard 300 x 300 stud wall: drywall, 7 studs, drywall. */
	USpallPanelPreset* StudWall()
	{
		USpallPanelPreset* P = NewObject<USpallPanelPreset>(GetTransientPackage(), NAME_None, RF_Transient);
		P->Layers.Add(Sheet(1.25f));
		FSpallLayerDef Studs;
		Studs.Kind = ESpallLayerKind::Support;
		Studs.Material = NewObject<USpallMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
		Studs.ThicknessCm = 9.f;
		Studs.Layout.SpacingCm = 40.f;
		Studs.Layout.WidthCm = 4.f;
		Studs.Layout.FirstCenterCm = 30.f;
		Studs.Layout.bAlongV = true;
		P->Layers.Add(Studs);
		P->Layers.Add(Sheet(1.25f));
		return P;
	}

	ASpallPanel* Spawn(FTestWorld& W, double Y)
	{
		const FTransform At(FVector(0.0, Y, 0.0));
		ASpallPanel* Panel = W.World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), At);
		Panel->WidthCm = 300.f;
		Panel->HeightCm = 300.f;
		Panel->Preset = StudWall();
		Panel->bAsyncWork = false;
		Panel->bAsyncCollision = false;
		Panel->FinishSpawning(At);
		return Panel;
	}

	FSpallEventItem Item(uint16 PanelSeq, bool bSnapshot = false)
	{
		FSpallEventItem I;
		I.PanelSeq = PanelSeq;
		I.bSnapshot = bSnapshot;
		I.Event.Type = bSnapshot ? ESpallEventType::Snapshot : ESpallEventType::Point;
		return I;
	}

	/** An inbox that writes down the PanelSeq of each item it applies. */
	struct FRecorder
	{
		FSpallPanelInbox Inbox;
		TArray<int32> Applied;
		FRecorder() { Inbox.Apply = [this](const FSpallEventItem& I) { Applied.Add(I.PanelSeq); }; }
	};

	FString Join(const TArray<int32>& A)
	{
		return FString::JoinBy(A, TEXT(","), [](int32 V) { return FString::FromInt(V); });
	}

	/** Twenty point hits spread over the wall, a few of them Full (studs break), from a fixed seed. */
	TArray<FSpallEvent> Shots(int32 PanelId, int32 Seed, int32 Count = 20)
	{
		FRandomStream R(Seed);
		TArray<FSpallEvent> Out;
		for (int32 i = 0; i < Count; ++i)
		{
			FSpallEvent E;
			E.PanelId = PanelId;
			E.Type = ESpallEventType::Point;
			E.Stimulus = i % 5 == 4 ? ESpallStimulus::Full : ESpallStimulus::High;
			E.Pos = FIntPoint(R.RandRange(40, 560), R.RandRange(40, 560));
			E.Size = uint8(R.RandRange(0, 255));
			E.Dir = uint8(R.RandRange(0, 255));
			Out.Add(E);
		}
		return Out;
	}

	bool SameState(const ASpallPanel* A, const ASpallPanel* B)
	{
		if (A->NumSheetLayers() != B->NumSheetLayers()) { return false; }
		return A->GetConfirmedHash() == B->GetConfirmedHash();
	}
}

using namespace SpallNetTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallSnapshotRegistration, "Spall.Net.SnapshotAfterPanelRegistration", Flags)
bool FSpallSnapshotRegistration::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, 0.0);
	ASpallNetState* Net = W.World->SpawnActor<ASpallNetState>();
	USpallSubsystem* Subsystem = W.World->GetSubsystem<USpallSubsystem>();
	if (!TestNotNull(TEXT("net state"), Net) || !TestNotNull(TEXT("subsystem"), Subsystem)) { return false; }
	USpallReporterComponent* Reporter = NewObject<USpallReporterComponent>(Net);
	Reporter->RegisterComponent();
	const int32 Id = Panel->PanelId;
	Subsystem->UnregisterPanel(Panel);
	Reporter->Server_RequestSnapshot(Id);
	TestEqual(TEXT("no snapshot while absent"), Net->Log.Items.Num(), 0);
	Subsystem->RegisterPanel(Panel);
	Reporter->Server_RequestSnapshot(Id);
	TestEqual(TEXT("first valid request succeeds immediately"), Net->NumSnapshotsFor(Id), 1);
	if (Net->Log.Items.IsEmpty()) { return false; }
	const auto Seq = Net->Log.Items.Last().Seq;
	Reporter->Server_RequestSnapshot(Id);
	TestEqual(TEXT("a repeat request respects the cooldown"), Net->Log.Items.Last().Seq, Seq);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetSubmitMasksFlags, "Spall.Net.SubmitMasksFlags", Flags)
bool FSpallNetSubmitMasksFlags::RunTest(const FString&)
{
	// The wire carries one flag bit, so the event a machine applies must carry one too, or the server would cut with
	// bits its clients never see. SubmitEvent masks the rest before routing.
	FTestWorld W;
	ASpallPanel* Panel = Spawn(W, 0.0);
	TArray<uint8> Seen;
	const FDelegateHandle Handle = W.World->GetSubsystem<USpallSubsystem>()->OnEventApplied.AddLambda(
		[&Seen](ASpallPanel*, const FSpallChange& Change) { Seen.Add(Change.Event.Flags); });
	for (const uint8 In : { uint8(0xFF), uint8(0xFE), uint8(1), uint8(0) })
	{
		FSpallEvent E = Shots(Panel->PanelId, In, 1)[0];
		E.Flags = In;
		TestTrue(*FString::Printf(TEXT("submitted (flags %02x)"), In), W.World->GetSubsystem<USpallSubsystem>()->SubmitEvent(E, nullptr, false));
		Panel->WaitForWork();
	}
	W.World->GetSubsystem<USpallSubsystem>()->OnEventApplied.Remove(Handle);
	if (TestEqual(TEXT("four events applied"), Seen.Num(), 4))
	{
		TestEqual(TEXT("0xFF applied as 1"), int32(Seen[0]), 1);
		TestEqual(TEXT("0xFE applied as 0"), int32(Seen[1]), 0);
		TestEqual(TEXT("1 stays 1"), int32(Seen[2]), 1);
		TestEqual(TEXT("0 stays 0"), int32(Seen[3]), 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetSeqWraps, "Spall.Net.SeqWraps", Flags)
bool FSpallNetSeqWraps::RunTest(const FString&)
{
	TestTrue(TEXT("1 before 2"), SpallSeqBefore(1, 2));
	TestFalse(TEXT("2 not before 1"), SpallSeqBefore(2, 1));
	TestFalse(TEXT("a number is not before itself"), SpallSeqBefore(7, 7));
	TestTrue(TEXT("65535 before 0 (it wraps)"), SpallSeqBefore(65535, 0));
	TestTrue(TEXT("65530 before 3"), SpallSeqBefore(65530, 3));
	TestFalse(TEXT("3 not before 65530"), SpallSeqBefore(3, 65530));
	// The inbox across the wrap: the next after 65535 is 0.
	FRecorder R;
	R.Inbox.Receive(Item(65533, true));
	R.Inbox.Receive(Item(0));
	R.Inbox.Receive(Item(65535));
	R.Inbox.Receive(Item(65534));
	R.Inbox.Receive(Item(1));
	TestEqual(TEXT("applied across the wrap, in order"), Join(R.Applied), FString(TEXT("65533,65534,65535,0,1")));
	TestEqual(TEXT("last applied"), int32(R.Inbox.LastApplied()), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetInboxWaitsForPredecessor, "Spall.Net.InboxWaitsForPredecessor", Flags)
bool FSpallNetInboxWaitsForPredecessor::RunTest(const FString&)
{
	FRecorder R;
	R.Inbox.Receive(Item(3));
	R.Inbox.Receive(Item(2));
	TestEqual(TEXT("nothing applied before PanelSeq 1"), R.Applied.Num(), 0);
	TestFalse(TEXT("not started"), R.Inbox.IsStarted());
	TestEqual(TEXT("two buffered"), R.Inbox.NumBuffered(), 2);
	R.Inbox.Receive(Item(1));
	TestEqual(TEXT("1 unlocks 2 and 3"), Join(R.Applied), FString(TEXT("1,2,3")));
	R.Inbox.Receive(Item(5));
	TestEqual(TEXT("5 waits for 4"), Join(R.Applied), FString(TEXT("1,2,3")));
	R.Inbox.Receive(Item(2));
	TestEqual(TEXT("a stale 2 is dropped"), Join(R.Applied), FString(TEXT("1,2,3")));
	R.Inbox.Receive(Item(4));
	TestEqual(TEXT("4 unlocks 5"), Join(R.Applied), FString(TEXT("1,2,3,4,5")));
	TestEqual(TEXT("nothing buffered"), R.Inbox.NumBuffered(), 0);
	TestEqual(TEXT("last applied"), int32(R.Inbox.LastApplied()), 5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetInboxStartsOnSnapshot, "Spall.Net.InboxStartsOnSnapshot", Flags)
bool FSpallNetInboxStartsOnSnapshot::RunTest(const FString&)
{
	// A late joiner after compaction: the log holds a snapshot at 40 and events 41, 42, arriving in any order.
	FRecorder R;
	R.Inbox.Receive(Item(42));
	R.Inbox.Receive(Item(41));
	TestEqual(TEXT("events wait for the snapshot"), R.Applied.Num(), 0);
	R.Inbox.Receive(Item(40, true));
	TestEqual(TEXT("the snapshot, then 41, 42"), Join(R.Applied), FString(TEXT("40,41,42")));

	// A running client: a snapshot (resync or compaction) supersedes what it buffered before it.
	FRecorder S;
	S.Inbox.Receive(Item(1));
	S.Inbox.Receive(Item(3));   // 2 never arrives: compaction removed it
	S.Inbox.Receive(Item(5));
	S.Inbox.Receive(Item(4, true));
	TestEqual(TEXT("1, the snapshot (3 superseded), then 5"), Join(S.Applied), FString(TEXT("1,4,5")));
	TestEqual(TEXT("nothing left buffered"), S.Inbox.NumBuffered(), 0);
	S.Inbox.Receive(Item(3, true));
	TestEqual(TEXT("an older snapshot is stale"), Join(S.Applied), FString(TEXT("1,4,5")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetSnapshotRoundTrips, "Spall.Net.SnapshotRoundTrips", Flags)
bool FSpallNetSnapshotRoundTrips::RunTest(const FString&)
{
	FTestWorld W;
	ASpallPanel* Shot = Spawn(W, 0.0);
	ASpallPanel* Copy = Spawn(W, 1000.0);
	for (const FSpallEvent& E : Shots(Shot->PanelId, 7, 60)) { Shot->ApplyConfirmed(E); }
	int32 Holes = 0, Points = 0, Broken = 0;
	for (int32 s = 0; s < Shot->NumSheetLayers(); ++s)
	{
		for (const FPolygon& P : Shot->GetConfirmedSheetState(s).Components)
		{
			Holes += P.Holes.Num();
			Points += P.Outer.Pts.Num();
			for (const FRing& H : P.Holes) { Points += H.Pts.Num(); }
		}
	}
	for (int32 m = 0; m < Shot->GetConfirmedBroken().Num(); ++m) { Broken += Shot->GetConfirmedBroken()[m] ? 1 : 0; }
	AddInfo(FString::Printf(TEXT("60 hits: %d holes, %d points, %d studs broken"), Holes, Points, Broken));
	TestTrue(TEXT("the wall is well shot (hundreds of points; pristine has 8)"), Points >= 300);
	TestTrue(TEXT("and some studs broke"), Broken >= 1);

	const TArray<uint8> Bytes = SpallSnapshot::OfPanel(*Shot);
	AddInfo(FString::Printf(TEXT("SPALL_METRIC net.snapshot_bytes_60_hits %d"), Bytes.Num()));
	TestTrue(TEXT("fits the 64 KB budget"), Bytes.Num() > 0 && Bytes.Num() <= 64 * 1024);

	TArray<FLayerState> Sheets;
	TBitArray<> BrokenBits;
	TestTrue(TEXT("reads back"), SpallSnapshot::Read(Bytes, Sheets, BrokenBits));
	TestEqual(TEXT("every sheet"), Sheets.Num(), Shot->NumSheetLayers());
	bool bExact = Sheets.Num() == Shot->NumSheetLayers();
	for (int32 s = 0; bExact && s < Sheets.Num(); ++s)
	{
		const FLayerState& A = Shot->GetConfirmedSheetState(s);
		bExact = A.Components.Num() == Sheets[s].Components.Num();
		for (int32 c = 0; bExact && c < A.Components.Num(); ++c)
		{
			const FPolygon& PA = A.Components[c];
			const FPolygon& PB = Sheets[s].Components[c];
			bExact = PA.Outer.Pts == PB.Outer.Pts && PA.Holes.Num() == PB.Holes.Num();
			for (int32 h = 0; bExact && h < PA.Holes.Num(); ++h) { bExact = PA.Holes[h].Pts == PB.Holes[h].Pts; }
		}
	}
	TestTrue(TEXT("every point, bit for bit"), bExact);
	TestTrue(TEXT("the broken studs"), BrokenBits == Shot->GetConfirmedBroken());

	Copy->SetConfirmedState(Sheets, BrokenBits);
	TestEqual(TEXT("a panel given the snapshot hashes the same"), Copy->GetConfirmedHash(), Shot->GetConfirmedHash());
	TestEqual(TEXT("and shows it"), Copy->GetStateHash(), Shot->GetStateHash());
	TestEqual(TEXT("its studs too"), Copy->IsMemberBroken(2), Shot->IsMemberBroken(2));

	TArray<uint8> Bad = Bytes;
	Bad.SetNum(Bad.Num() / 2);
	TestFalse(TEXT("a cut-short payload is refused"), SpallSnapshot::Read(Bad, Sheets, BrokenBits));
	Bad = Bytes;
	Bad[Bad.Num() - 3] ^= 0x10;
	TestFalse(TEXT("a damaged payload is refused"), SpallSnapshot::Read(Bad, Sheets, BrokenBits));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetLateJoinerReplaysTheLog, "Spall.Net.LateJoinerReplaysTheLog", Flags)
bool FSpallNetLateJoinerReplaysTheLog::RunTest(const FString&)
{
	// What the server's log holds after compaction: one snapshot (of the first 30 events), then 20 more events. A late
	// joiner receives the lot in whatever order the fast array delivers it and must end where the server is.
	FTestWorld W;
	ASpallPanel* Server = Spawn(W, 0.0);
	ASpallPanel* Joiner = Spawn(W, 1000.0);
	const TArray<FSpallEvent> Events = Shots(Server->PanelId, 11, 50);
	TArray<FSpallEventItem> Log;
	for (int32 i = 0; i < Events.Num(); ++i)
	{
		Server->ApplyConfirmed(Events[i]);
		if (i == 29)
		{
			FSpallEventItem S = Item(uint16(i + 2), true);  // compaction appends the snapshot after event 30
			S.Payload = SpallSnapshot::OfPanel(*Server);
			Log.Add(S);
		}
		else if (i >= 30)
		{
			FSpallEventItem E = Item(uint16(i + 2));
			E.Event = Events[i];
			Log.Add(E);
		}
	}
	FRandomStream R(5);
	for (int32 i = Log.Num() - 1; i > 0; --i) { Log.Swap(i, R.RandRange(0, i)); }

	FSpallPanelInbox Inbox;
	Inbox.Apply = [Joiner](const FSpallEventItem& I)
	{
		if (I.bSnapshot)
		{
			TArray<FLayerState> Sheets;
			TBitArray<> Broken;
			if (SpallSnapshot::Read(I.Payload, Sheets, Broken)) { Joiner->SetConfirmedState(Sheets, Broken); }
			return;
		}
		FSpallEvent E = I.Event;
		E.PanelId = Joiner->PanelId;
		Joiner->ApplyConfirmed(E);
	};
	for (const FSpallEventItem& I : Log) { Inbox.Receive(I); }
	TestEqual(TEXT("everything applied"), Inbox.NumBuffered(), 0);
	TestEqual(TEXT("up to the last PanelSeq"), int32(Inbox.LastApplied()), 51);
	TestTrue(TEXT("the joiner's panel equals the server's"), SameState(Joiner, Server));
	TestEqual(TEXT("and shows it"), Joiner->GetStateHash(), Server->GetStateHash());
	return true;
}

namespace SpallNetTest
{
	uint32 Low32Of(uint64 Hash)
	{
		const uint32 L = uint32(Hash & 0xffffffffull);
		return L != 0 ? L : 1;
	}

	/** Each item's StateHash32 in log order, as "panel:seq=hash" for a readable failure. */
	FString Hashes(const ASpallNetState& Net)
	{
		return FString::JoinBy(Net.Log.Items, TEXT(" "), [](const FSpallEventItem& I) { return FString::Printf(TEXT("%d:%d=%08x"), I.Event.PanelId % 1000, I.PanelSeq, I.StateHash32); });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetServerIndexFollowsTheLog, "Spall.Net.ServerIndexFollowsTheLog", Flags)
bool FSpallNetServerIndexFollowsTheLog::RunTest(const FString&)
{
	// The server tick reads a per-panel index (count, latest item, hash pending) instead of scanning the log (2026-10-24).
	// Three panels' hits interleaved; the tick must put each panel's hash on exactly its latest item; a panel past
	// CompactAfterEvents compacts to one snapshot, which moves the others' items, and their next hashes must still land on
	// their own latest items; and a quiet tick must change nothing.
	FTestWorld W;
	ASpallPanel* Panels[3] = {Spawn(W, 0.0), Spawn(W, 1000.0), Spawn(W, 2000.0)};
	ASpallNetState* Net = W.World->SpawnActor<ASpallNetState>();
	if (!TestNotNull(TEXT("a net state"), Net)) { return false; }
	const int32 Compact = GetDefault<USpallSettings>()->CompactAfterEvents;
	TArray<FSpallEvent> S[3] = {Shots(Panels[0]->PanelId, 1, 60), Shots(Panels[1]->PanelId, 2, 60), Shots(Panels[2]->PanelId, 3, 60)};
	for (int32 i = 0; i < 10; ++i) { for (int32 p = 0; p < 3; ++p) { Net->Append(S[p][i], 0); } }
	Net->Tick(0.016f);
	auto CheckLatest = [&](const TCHAR* When)
	{
		for (int32 p = 0; p < 3; ++p)
		{
			const FSpallEventItem* Latest = nullptr;
			for (const FSpallEventItem& I : Net->Log.Items) { if (I.Event.PanelId == Panels[p]->PanelId) { Latest = &I; } }
			TestTrue(*FString::Printf(TEXT("%s: panel %d's latest item carries its hash (%s)"), When, p, *Hashes(*Net)),
				Latest && Latest->StateHash32 == Low32Of(Panels[p]->GetConfirmedHash()));
		}
	};
	CheckLatest(TEXT("after 30 interleaved hits"));
	int32 Hashed = 0;
	for (const FSpallEventItem& I : Net->Log.Items) { Hashed += I.StateHash32 != 0 ? 1 : 0; }
	TestEqual(TEXT("only the three latest items carry a hash"), Hashed, 3);

	// Panel 1 goes past the compaction limit; 0 and 2 keep their items, which now sit at other indices.
	for (int32 i = 10; i <= Compact; ++i) { Net->Append(S[1][i], 0); }
	Net->Tick(0.016f);
	TestEqual(TEXT("panel 1 compacted to one item"), Net->NumItemsFor(Panels[1]->PanelId), 1);
	TestEqual(TEXT("... a snapshot"), Net->NumSnapshotsFor(Panels[1]->PanelId), 1);
	TestEqual(TEXT("panel 0 keeps its 10 items"), Net->NumItemsFor(Panels[0]->PanelId), 10);
	TestEqual(TEXT("panel 2 keeps its 10 items"), Net->NumItemsFor(Panels[2]->PanelId), 10);
	Net->Append(S[0][10], 0);
	Net->Append(S[2][10], 0);
	Net->Tick(0.016f);
	CheckLatest(TEXT("after the compaction moved the items"));

	// A quiet tick: no hash rewritten, nothing compacted again.
	const FString Before = Hashes(*Net);
	TArray<uint32> Seqs;
	for (const FSpallEventItem& I : Net->Log.Items) { Seqs.Add(I.Seq); }
	Net->Tick(0.016f);
	TArray<uint32> SeqsAfter;
	for (const FSpallEventItem& I : Net->Log.Items) { SeqsAfter.Add(I.Seq); }
	TestEqual(TEXT("a quiet tick leaves every hash"), Hashes(*Net), Before);
	TestTrue(TEXT("a quiet tick compacts nothing again"), Seqs == SeqsAfter);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetClientChecksTheLatestHash, "Spall.Net.ClientChecksTheLatestHash", Flags)
bool FSpallNetClientChecksTheLatestHash::RunTest(const FString&)
{
	// The client tick compares an idle panel with the hash of the newest item it heard (2026-10-24: no log search). The
	// hash usually arrives late (the server fills it in once the panel is idle), so: no check before it arrives, one check
	// per tick after, a mismatch once the panel drifts, and a late change to an older item moves nothing.
	FTestWorld ServerWorld, ClientWorld;
	ASpallPanel* Server = Spawn(ServerWorld, 0.0);
	ASpallPanel* Mirror = ClientWorld.World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), FTransform::Identity);
	Mirror->WidthCm = 300.f;
	Mirror->HeightCm = 300.f;
	Mirror->Preset = StudWall();
	Mirror->bAsyncWork = false;
	Mirror->bAsyncCollision = false;
	Mirror->PanelId = Server->PanelId;
	Mirror->FinishSpawning(FTransform::Identity);
	ASpallNetState* Net = ServerWorld.World->SpawnActor<ASpallNetState>();
	ASpallNetState* Client = ClientWorld.World->SpawnActor<ASpallNetState>();
	if (!TestNotNull(TEXT("net states"), Net) || !TestNotNull(TEXT("..."), Client)) { return false; }
	Client->SetRole(ROLE_SimulatedProxy);
	for (const FSpallEvent& E : Shots(Server->PanelId, 7, 5)) { Net->Append(E, 0); }
	// The items reach the client before the server's tick has hashed the latest one.
	for (const FSpallEventItem& I : Net->Log.Items) { Client->OnItemReceived(I); }
	Client->Tick(0.016f);
	TestEqual(TEXT("no hash yet: nothing to check"), Client->NumHashChecks, uint64(0));
	Net->Tick(0.016f);
	const FSpallEventItem& Last = Net->Log.Items.Last();
	TestTrue(TEXT("the server hashed its latest item"), Last.StateHash32 != 0);
	Client->OnItemChanged(Last);  // the late hash
	Client->Tick(0.016f);
	Client->Tick(0.016f);
	TestEqual(TEXT("then one check a tick"), Client->NumHashChecks, uint64(2));
	TestEqual(TEXT("... in agreement"), Client->NumHashMismatches, 0);
	// An older item's change heard late must not pull the check back to it.
	FSpallEventItem Older = Net->Log.Items[2];
	Older.StateHash32 = 0x12345678;
	Client->OnItemChanged(Older);
	Client->Tick(0.016f);
	TestEqual(TEXT("an older item heard late changes nothing: still checked against the latest"), Client->NumHashChecks, uint64(3));
	TestEqual(TEXT("... and still in agreement"), Client->NumHashMismatches, 0);
	Mirror->DebugPerturbConfirmed();
	Client->Tick(0.016f);
	TestEqual(TEXT("a drifted panel is caught"), Client->NumHashMismatches, 1);
	return true;
}
} // namespace SpallTests::Net

#endif
