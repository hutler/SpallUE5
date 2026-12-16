#include "SpallNet.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Compression.h"
#include "Net/UnrealNetwork.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "SpallCutter.h"
#include "SpallLog.h"
#include "SpallPanel.h"
#include "SpallSettings.h"
#include "SpallStimuli.h"

using namespace Spall::Geo;

namespace
{
	/** Test hook (SPEC-spall-net HashMismatchTriggersSnapshot): a client nudges one vertex of a panel's confirmed state
	 *  after each event it applies, so its hash drifts from the server's. */
	TAutoConsoleVariable<int32> CVarDebugPerturbClient(TEXT("spall.net.DebugPerturbClient"), 0,
		TEXT("Test hook: a client moves one vertex of each panel it applies an event to (forces a hash mismatch)."));

	/** Test hook (PredictionTimesOut): a client predicts but never sends the report, as if the connection had dropped it. */
	TAutoConsoleVariable<int32> CVarDebugDropReports(TEXT("spall.net.DebugDropReports"), 0,
		TEXT("Test hook: a client shows its hits but never reports them (its predictions time out)."));

	uint32 Low32(uint64 Hash)
	{
		const uint32 L = uint32(Hash & 0xffffffffull);
		return L != 0 ? L : 1;  // 0 means "not known yet"
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Snapshots: [uint8 version][uint8 sheets][per sheet: uint16 components, per component: ring, uint16 holes, rings]
// [uint16 member count][member bits], a ring being [uint16 count][int32 x, int32 y]...; then compressed, with the raw size
// and a CRC of the compressed bytes in front (a damaged payload is refused before it reaches the decompressor).
// ---------------------------------------------------------------------------------------------------------------------

namespace SpallSnapshot
{
	namespace
	{
		constexpr uint8 Version = 1;
		constexpr int32 HeaderBytes = sizeof(int32) + sizeof(uint32);  // raw size, CRC

		void WriteRing(FArchive& Ar, const FRing& R)
		{
			uint16 N = uint16(R.Pts.Num());
			Ar << N;
			for (FPoint P : R.Pts) { Ar << P.X << P.Y; }
		}

		bool ReadRing(FArchive& Ar, FRing& R)
		{
			uint16 N = 0;
			Ar << N;
			R.Pts.SetNum(N);
			for (FPoint& P : R.Pts) { Ar << P.X << P.Y; }
			return !Ar.IsError();
		}
	}

	TArray<uint8> Write(const TArray<FLayerState>& Sheets, const TBitArray<>& Broken)
	{
		TArray<uint8> Raw;
		FMemoryWriter Ar(Raw);
		uint8 V = Version, NumSheets = uint8(Sheets.Num());
		Ar << V << NumSheets;
		for (const FLayerState& S : Sheets)
		{
			uint16 NumComponents = uint16(S.Components.Num());
			Ar << NumComponents;
			for (const FPolygon& P : S.Components)
			{
				WriteRing(Ar, P.Outer);
				uint16 NumHoles = uint16(P.Holes.Num());
				Ar << NumHoles;
				for (const FRing& H : P.Holes) { WriteRing(Ar, H); }
			}
		}
		uint16 NumMembers = uint16(Broken.Num());
		Ar << NumMembers;
		for (int32 m = 0; m < Broken.Num(); ++m) { uint8 B = Broken[m] ? 1 : 0; Ar << B; }

		int32 RawSize = Raw.Num();
		int32 Bound = FCompression::CompressMemoryBound(NAME_Oodle, RawSize);
		TArray<uint8> Out;
		Out.SetNum(HeaderBytes + Bound);
		int32 Packed = Bound;
		if (!FCompression::CompressMemory(NAME_Oodle, Out.GetData() + HeaderBytes, Packed, Raw.GetData(), RawSize))
		{
			UE_LOG(LogSpall, Error, TEXT("Snapshot: compression failed (%d bytes)"), RawSize);
			return {};
		}
		Out.SetNum(HeaderBytes + Packed);
		const uint32 Crc = FCrc::MemCrc32(Out.GetData() + HeaderBytes, Packed);
		FMemory::Memcpy(Out.GetData(), &RawSize, sizeof(int32));
		FMemory::Memcpy(Out.GetData() + sizeof(int32), &Crc, sizeof(uint32));
		return Out;
	}

	bool Read(const TArray<uint8>& Bytes, TArray<FLayerState>& OutSheets, TBitArray<>& OutBroken)
	{
		if (Bytes.Num() <= HeaderBytes) { return false; }
		int32 RawSize = 0;
		uint32 Crc = 0;
		FMemory::Memcpy(&RawSize, Bytes.GetData(), sizeof(int32));
		FMemory::Memcpy(&Crc, Bytes.GetData() + sizeof(int32), sizeof(uint32));
		const int32 Packed = Bytes.Num() - HeaderBytes;
		if (RawSize <= 0 || RawSize > 64 * 1024 * 1024 || FCrc::MemCrc32(Bytes.GetData() + HeaderBytes, Packed) != Crc) { return false; }
		TArray<uint8> Raw;
		Raw.SetNum(RawSize);
		if (!FCompression::UncompressMemory(NAME_Oodle, Raw.GetData(), RawSize, Bytes.GetData() + HeaderBytes, Packed)) { return false; }
		FMemoryReader Ar(Raw);
		uint8 V = 0, NumSheets = 0;
		Ar << V << NumSheets;
		if (V != Version) { return false; }
		OutSheets.SetNum(NumSheets);
		for (FLayerState& S : OutSheets)
		{
			uint16 NumComponents = 0;
			Ar << NumComponents;
			S.Components.SetNum(NumComponents);
			for (FPolygon& P : S.Components)
			{
				if (!ReadRing(Ar, P.Outer)) { return false; }
				uint16 NumHoles = 0;
				Ar << NumHoles;
				P.Holes.SetNum(NumHoles);
				for (FRing& H : P.Holes) { if (!ReadRing(Ar, H)) { return false; } }
			}
		}
		uint16 NumMembers = 0;
		Ar << NumMembers;
		OutBroken.Init(false, NumMembers);
		for (int32 m = 0; m < NumMembers; ++m) { uint8 B = 0; Ar << B; OutBroken[m] = B != 0; }
		return !Ar.IsError();
	}

	TArray<uint8> OfPanel(const ASpallPanel& Panel)
	{
		TArray<FLayerState> Sheets;
		for (int32 s = 0; s < Panel.NumSheetLayers(); ++s) { Sheets.Add(Panel.GetConfirmedSheetState(s)); }
		return Write(Sheets, Panel.GetConfirmedBroken());
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// The inbox
// ---------------------------------------------------------------------------------------------------------------------

void FSpallPanelInbox::Receive(const FSpallEventItem& Item)
{
	// A snapshot at or after where this panel is supersedes everything before it.
	if (Item.bSnapshot && (!bStarted || !SpallSeqBefore(Item.PanelSeq, Next)))
	{
		for (auto It = Buffer.CreateIterator(); It; ++It)
		{
			if (!SpallSeqBefore(Item.PanelSeq, It.Key())) { It.RemoveCurrent(); }  // at or before the snapshot
		}
		bStarted = true;
		ApplyAndAdvance(Item);
		Drain();
		return;
	}
	if (!bStarted)
	{
		if (Item.PanelSeq == 1)
		{
			bStarted = true;
			ApplyAndAdvance(Item);
			Drain();
		}
		else
		{
			Buffer.Add(Item.PanelSeq, Item);  // its predecessors are in flight
		}
		return;
	}
	if (SpallSeqBefore(Item.PanelSeq, Next)) { return; }  // stale: already applied
	if (Item.PanelSeq == Next)
	{
		ApplyAndAdvance(Item);
		Drain();
	}
	else
	{
		Buffer.Add(Item.PanelSeq, Item);
	}
}

void FSpallPanelInbox::ApplyAndAdvance(const FSpallEventItem& Item)
{
	if (Apply) { Apply(Item); }
	Next = uint16(Item.PanelSeq + 1);
}

void FSpallPanelInbox::Drain()
{
	FSpallEventItem Item;
	while (Buffer.RemoveAndCopyValue(Next, Item)) { ApplyAndAdvance(Item); }
}

// ---------------------------------------------------------------------------------------------------------------------
// The log
// ---------------------------------------------------------------------------------------------------------------------

bool FSpallEventItem::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Ar << PanelSeq;
	bool bEventOk = true;
	Event.NetSerialize(Ar, Map, bEventOk);
	uint8 bHasNonce = Nonce != 0 ? 1 : 0, bHasHash = StateHash32 != 0 ? 1 : 0, bSnap = bSnapshot ? 1 : 0;
	Ar.SerializeBits(&bHasNonce, 1);
	Ar.SerializeBits(&bHasHash, 1);
	Ar.SerializeBits(&bSnap, 1);
	uint16 ShortNonce = uint16(Nonce);
	if (bHasNonce) { Ar << ShortNonce; }
	uint32 Hash = StateHash32;
	if (bHasHash) { Ar << Hash; }
	uint32 Bytes = bSnap ? uint32(Payload.Num()) : 0;
	if (bSnap) { Ar.SerializeIntPacked(Bytes); }
	if (Ar.IsLoading())
	{
		Nonce = bHasNonce ? ShortNonce : 0;
		StateHash32 = bHasHash ? Hash : 0;
		bSnapshot = bSnap != 0;
		if (Bytes > 1024 * 1024) { Ar.SetError(); bOutSuccess = false; return true; }  // a snapshot is 64 KB at most
		Payload.SetNumUninitialized(int32(Bytes));
	}
	if (Bytes > 0) { Ar.Serialize(Payload.GetData(), int64(Bytes)); }
	bOutSuccess = bEventOk && !Ar.IsError();
	return true;
}

void FSpallEventItem::PostReplicatedAdd(const FSpallEventLog& Log)
{
	if (Log.Owner) { Log.Owner->OnItemReceived(*this); }
}

void FSpallEventItem::PostReplicatedChange(const FSpallEventLog& Log)
{
	if (Log.Owner) { Log.Owner->OnItemChanged(*this); }
}

ASpallNetState::ASpallNetState()
{
	bReplicates = true;
	bAlwaysRelevant = true;
	PrimaryActorTick.bCanEverTick = true;
	SetNetUpdateFrequency(GetDefault<USpallSettings>()->NetUpdateFrequency);
}

ASpallNetState* ASpallNetState::Get(const UWorld* World)
{
	const USpallSubsystem* Subsystem = World ? World->GetSubsystem<USpallSubsystem>() : nullptr;
	return Subsystem ? Subsystem->GetNetState() : nullptr;
}

void ASpallNetState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASpallNetState, Log);
	DOREPLIFETIME_CONDITION(ASpallNetState, ContentHash, COND_InitialOnly);
}

namespace
{
	TAutoConsoleVariable<int32> CVarSpallDebugContentHashSalt(TEXT("spall.net.DebugContentHashSalt"), 0,
		TEXT("Tests: the server sends its content hash XOR this, so clients see stimuli or cutters that differ."));
	TAutoConsoleVariable<int32> CVarSpallDebugKeepConnection(TEXT("spall.net.DebugKeepConnectionOnContentMismatch"), 0,
		TEXT("Tests: a client whose stimuli or cutters differ from the server's logs and counts it but stays connected."));
}

uint32 ASpallNetState::LocalContentHash() const
{
	const uint32 Hash = HashCombineFast(SpallStimuli::ListHash(), SpallCutters::InPlayHash(GetWorld()));
	return Hash ? Hash : 1;  // 0 means "not received yet"
}

bool ASpallNetState::CheckContent(uint32 ServerHash)
{
	const uint32 Mine = LocalContentHash();
	if (ServerHash == 0 || ServerHash == Mine) { return true; }
	++NumContentMismatches;
	const FString Why = FString::Printf(TEXT("This server uses different Spall stimuli or cutters (its content %08x, this game's %08x): "
		"both need the same Project Settings > Spall > Stimuli and the same Spall Cutter assets."), ServerHash, Mine);
	UE_LOG(LogSpall, Error, TEXT("%s"), *Why);
	UWorld* World = GetWorld();
	if (CVarSpallDebugKeepConnection.GetValueOnGameThread() == 0 && GEngine && World)
	{
		GEngine->HandleNetworkFailure(World, World->GetNetDriver(), ENetworkFailure::OutdatedClient, Why);
	}
	return false;
}

void ASpallNetState::OnRep_ContentHash()
{
	CheckContent(ContentHash);
}

void ASpallNetState::PostInitializeComponents()
{
	Super::PostInitializeComponents();
	Log.Owner = this;
	// Spawned at the world's BeginPlay (USpallSubsystem), so the level's panels, and with them its cutters, are all here.
	if (HasAuthority()) { ContentHash = LocalContentHash() ^ uint32(CVarSpallDebugContentHashSalt.GetValueOnGameThread()); }
	if (USpallSubsystem* Subsystem = GetWorld() ? GetWorld()->GetSubsystem<USpallSubsystem>() : nullptr) { Subsystem->SetNetState(this); }
}

ASpallPanel* ASpallNetState::FindPanel(int32 PanelId) const
{
	const USpallSubsystem* Subsystem = GetWorld() ? GetWorld()->GetSubsystem<USpallSubsystem>() : nullptr;
	return Subsystem ? Subsystem->FindPanel(PanelId) : nullptr;
}

uint32 ASpallNetState::Append(const FSpallEvent& Event, uint32 Nonce)
{
	check(HasAuthority());
	ASpallPanel* Panel = FindPanel(Event.PanelId);
	if (!Panel) { return 0; }
	FSpallEventItem& Item = Log.Items.AddDefaulted_GetRef();
	Item.Seq = ++GlobalSeq;
	Item.PanelSeq = ++PanelSeqs.FindOrAdd(Event.PanelId);
	Item.Event = Event;
	Item.Nonce = Nonce;
	Log.MarkItemDirty(Item);
	FPanelItems& Index = ServerItems.FindOrAdd(Event.PanelId);
	++Index.Count;
	Index.Latest = Log.Items.Num() - 1;
	Index.bHashPending = true;
	const uint32 Seq = Item.Seq;
	Panel->ApplyConfirmed(Event, Nonce);
	return Seq;
}

void ASpallNetState::AppendSnapshot(int32 PanelId)
{
	ReplaceWithSnapshot(PanelId);
	RebuildServerIndex();
}

void ASpallNetState::RebuildServerIndex()
{
	ServerItems.Reset();
	for (int32 i = 0; i < Log.Items.Num(); ++i)
	{
		FPanelItems& Index = ServerItems.FindOrAdd(Log.Items[i].Event.PanelId);
		++Index.Count;
		Index.Latest = i;  // a panel's items stay in append order, so its last one is its latest
		Index.bHashPending = Log.Items[i].StateHash32 == 0;
	}
}

void ASpallNetState::ReplaceWithSnapshot(int32 PanelId)
{
	check(HasAuthority());
	ASpallPanel* Panel = FindPanel(PanelId);
	if (!Panel) { return; }
	Panel->WaitForWork();  // the snapshot is of everything appended so far
	Log.Items.RemoveAll([PanelId](const FSpallEventItem& I) { return I.Event.PanelId == PanelId; });
	Log.MarkArrayDirty();
	FSpallEventItem& Item = Log.Items.AddDefaulted_GetRef();
	Item.Seq = ++GlobalSeq;
	Item.PanelSeq = ++PanelSeqs.FindOrAdd(PanelId);
	Item.Event.PanelId = PanelId;
	Item.Event.Type = ESpallEventType::Snapshot;
	Item.bSnapshot = true;
	Item.Payload = SpallSnapshot::OfPanel(*Panel);
	Item.StateHash32 = Low32(Panel->GetConfirmedHash());
	Log.MarkItemDirty(Item);
}

int32 ASpallNetState::NumItemsFor(int32 PanelId) const
{
	int32 N = 0;
	for (const FSpallEventItem& I : Log.Items) { N += I.Event.PanelId == PanelId ? 1 : 0; }
	return N;
}

int32 ASpallNetState::NumSnapshotsFor(int32 PanelId) const
{
	int32 N = 0;
	for (const FSpallEventItem& I : Log.Items) { N += I.Event.PanelId == PanelId && I.bSnapshot ? 1 : 0; }
	return N;
}

void ASpallNetState::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (HasAuthority()) { ServerTick(); }
	else { ClientTick(); }
}

void ASpallNetState::ServerTick()
{
	// Once a panel has done all its work, its confirmed hash belongs to its latest item: fill it in for the clients'
	// check. Then compact a panel whose items piled up.
	const USpallSettings* Settings = GetDefault<USpallSettings>();
	TArray<int32> ToCompact;
	for (TPair<int32, FPanelItems>& P : ServerItems)
	{
		FPanelItems& Index = P.Value;
		if (!Index.bHashPending && Index.Count <= Settings->CompactAfterEvents) { continue; }
		ASpallPanel* Panel = FindPanel(P.Key);
		if (!Panel || Panel->HasPendingWork()) { continue; }
		if (Index.bHashPending && Log.Items.IsValidIndex(Index.Latest))
		{
			FSpallEventItem& Item = Log.Items[Index.Latest];
			Item.StateHash32 = Low32(Panel->GetConfirmedHash());
			Log.MarkItemDirty(Item);
			Index.bHashPending = false;
		}
		if (Index.Count > Settings->CompactAfterEvents) { ToCompact.Add(P.Key); }
	}
	for (const int32 PanelId : ToCompact) { ReplaceWithSnapshot(PanelId); }
	if (ToCompact.Num() > 0) { RebuildServerIndex(); }
}

FSpallPanelInbox& ASpallNetState::InboxFor(int32 PanelId)
{
	FSpallPanelInbox& Inbox = Inboxes.FindOrAdd(PanelId);
	if (!Inbox.Apply) { Inbox.Apply = [this](const FSpallEventItem& Item) { ApplyItem(Item); }; }
	return Inbox;
}

void ASpallNetState::NoteHash(const FSpallEventItem& Item)
{
	FHashMark* Mark = HashMarks.Find(Item.Event.PanelId);
	if (!Mark)
	{
		HashMarks.Add(Item.Event.PanelId, {Item.PanelSeq, Item.StateHash32});
	}
	else if (Item.PanelSeq == Mark->PanelSeq)
	{
		if (Item.StateHash32 != 0) { Mark->Hash = Item.StateHash32; }  // the late hash
	}
	else if (SpallSeqBefore(Mark->PanelSeq, Item.PanelSeq))
	{
		*Mark = {Item.PanelSeq, Item.StateHash32};  // a newer item; an older one heard late changes nothing
	}
}

void ASpallNetState::OnItemReceived(const FSpallEventItem& Item)
{
	if (HasAuthority()) { return; }
	NoteHash(Item);
	FSpallPanelInbox& Inbox = InboxFor(Item.Event.PanelId);
	Inbox.Receive(Item);
	if (Inbox.NumBuffered() > MaxBufferedPerPanel) { RequestSnapshot(Item.Event.PanelId, TEXT("too far behind")); }
}

void ASpallNetState::RequestSnapshot(int32 PanelId, const TCHAR* Why)
{
	const double Now = GetWorld()->GetTimeSeconds();
	const double* Last = LastSnapshotRequest.Find(PanelId);
	if (Last && Now - *Last < GetDefault<USpallSettings>()->SnapshotRequestCooldownSec) { return; }
	LastSnapshotRequest.Add(PanelId, Now);
	if (USpallReporterComponent* Reporter = USpallReporterComponent::Find(GetWorld()->GetFirstPlayerController()))
	{
		UE_LOG(LogSpall, Warning, TEXT("Panel %d: %s, asking for a snapshot"), PanelId, Why);
		Reporter->Server_RequestSnapshot(PanelId);
		++NumSnapshotRequests;
	}
}

void ASpallNetState::OnItemChanged(const FSpallEventItem& Item)
{
	// The late hash: nothing to apply; the client tick compares against it.
	if (!HasAuthority()) { NoteHash(Item); }
}

void ASpallNetState::ApplyItem(const FSpallEventItem& Item)
{
	ASpallPanel* Panel = FindPanel(Item.Event.PanelId);
	if (!Panel) { return; }
	if (Item.bSnapshot)
	{
		TArray<FLayerState> Sheets;
		TBitArray<> Broken;
		if (SpallSnapshot::Read(Item.Payload, Sheets, Broken) && Sheets.Num() == Panel->NumSheetLayers())
		{
			Panel->SetConfirmedState(Sheets, Broken);
			++NumSnapshotsApplied;
		}
		else
		{
			UE_LOG(LogSpall, Error, TEXT("Panel %d: a snapshot that does not fit it (%d bytes)"), Item.Event.PanelId, Item.Payload.Num());
		}
		return;
	}
	Panel->ApplyConfirmed(Item.Event, Item.Nonce);
	if (CVarDebugPerturbClient.GetValueOnGameThread() != 0) { Panel->DebugPerturbConfirmed(); }
}

int32 ASpallNetState::NumBuffered(int32 PanelId) const
{
	const FSpallPanelInbox* Inbox = Inboxes.Find(PanelId);
	return Inbox ? Inbox->NumBuffered() : 0;
}

bool ASpallNetState::IsSettled() const
{
	for (const TPair<int32, FSpallPanelInbox>& I : Inboxes) { if (I.Value.NumBuffered() > 0) { return false; } }
	return true;
}

void ASpallNetState::ClientTick()
{
	// The hash check: once a panel is idle, its confirmed hash must equal the one the server put on the last item it
	// applied. If not, ask for a snapshot (at most once per cooldown).
	for (const TPair<int32, FSpallPanelInbox>& I : Inboxes)
	{
		if (!I.Value.IsStarted() || I.Value.NumBuffered() > 0) { continue; }
		ASpallPanel* Panel = FindPanel(I.Key);
		if (!Panel || Panel->HasPendingWork()) { continue; }
		// The newest item heard is the last one applied whenever nothing is buffered; its hash may still be on the way.
		const uint16 Seq = I.Value.LastApplied();
		const FHashMark* Mark = HashMarks.Find(I.Key);
		if (!Mark || Mark->PanelSeq != Seq || Mark->Hash == 0) { continue; }
		const uint32 Mine = Low32(Panel->GetConfirmedHash());
		++NumHashChecks;
		if (Mine == Mark->Hash) { continue; }
		++NumHashMismatches;
		RequestSnapshot(I.Key, *FString::Printf(TEXT("drifted at PanelSeq %d (mine %08x, the server's %08x)"), Seq, Mine, Mark->Hash));
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// The reporter
// ---------------------------------------------------------------------------------------------------------------------

USpallReporterComponent::USpallReporterComponent()
{
	SetIsReplicatedByDefault(true);
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = 0.25f;
}

void USpallReporterComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (Outstanding.Num() == 0) { return; }
	// A confirmed prediction leaves the panel's pending list; one never answered (a lost connection) is undone.
	const USpallSubsystem* Subsystem = USpallSubsystem::Get(this);
	const double Now = GetWorld()->GetTimeSeconds();
	const double Timeout = GetDefault<USpallSettings>()->PredictionTimeoutSec;
	for (int32 i = Outstanding.Num() - 1; i >= 0; --i)
	{
		const FOutstanding& O = Outstanding[i];
		ASpallPanel* Panel = Subsystem ? Subsystem->FindPanel(O.PanelId) : nullptr;
		if (!Panel || !Panel->IsPending(O.Nonce)) { Outstanding.RemoveAtSwap(i); continue; }
		if (Now - O.SentAt < Timeout) { continue; }
		UE_LOG(LogSpall, Warning, TEXT("Panel %d: no answer to a reported hit after %.0f s (nonce %u): undone"), O.PanelId, Timeout, O.Nonce);
		Panel->RejectPredicted(O.Nonce);
		++NumTimedOut;
		Outstanding.RemoveAtSwap(i);
	}
}

USpallReporterComponent* USpallReporterComponent::Find(const AController* Controller)
{
	return Controller ? Controller->FindComponentByClass<USpallReporterComponent>() : nullptr;
}

void USpallReporterComponent::BeginPlay()
{
	Super::BeginPlay();
	Salt = uint32(FMath::Rand() % 65535);  // where this player's nonces start
}

uint32 USpallReporterComponent::Predict(const FSpallEvent& Event)
{
	const USpallSubsystem* Subsystem = USpallSubsystem::Get(this);
	ASpallPanel* Panel = Subsystem ? Subsystem->FindPanel(Event.PanelId) : nullptr;
	if (!Panel) { return 0; }
	const uint32 Nonce = 1 + (Salt + ++Counter) % 65535;  // 16 bits on the wire, never 0
	Panel->ApplyPredicted(Event, Nonce);
	Outstanding.Add(FOutstanding{Event.PanelId, Nonce, GetWorld()->GetTimeSeconds()});
	if (CVarDebugDropReports.GetValueOnGameThread() == 0) { Server_ReportHit(Event, Nonce); }
	return Nonce;
}

bool USpallReporterComponent::Server_ReportHit_Validate(FSpallEvent Event, uint32 Nonce)
{
	return true;  // every field is an integer; the checks that can fail without malice are in the implementation
}

bool USpallReporterComponent::TakeToken()
{
	const double Rate = double(GetDefault<USpallSettings>()->MaxReportsPerSecond);
	const double Now = GetWorld()->GetTimeSeconds();
	if (LastRefill < 0.0) { Tokens = Rate; LastRefill = Now; }
	Tokens = FMath::Min(Rate, Tokens + (Now - LastRefill) * Rate);
	LastRefill = Now;
	if (Tokens < 1.0) { return false; }
	Tokens -= 1.0;
	return true;
}

void USpallReporterComponent::Server_ReportHit_Implementation(FSpallEvent Event, uint32 Nonce)
{
	const USpallSettings* Settings = GetDefault<USpallSettings>();
	const USpallSubsystem* Subsystem = USpallSubsystem::Get(this);
	ASpallPanel* Panel = Subsystem ? Subsystem->FindPanel(Event.PanelId) : nullptr;
	APlayerController* PC = Cast<APlayerController>(GetOwner());
	const TCHAR* Why = nullptr;
	const int32 Tol2 = FMath::RoundToInt(Settings->HitToleranceCm * 2.f);  // event positions are 0.5 cm steps
	if (!Panel) { Why = TEXT("no such panel"); }
	else if (Event.Type != ESpallEventType::Point) { Why = TEXT("only point hits may be reported"); }
	else if (!SpallStimuli::IsKnown(Event.Stimulus)) { Why = TEXT("an unknown stimulus"); }
	else if (SpallStimuli::IsServerOnly(Event.Stimulus)) { Why = TEXT("an authoritative stimulus"); }
	else if (Event.Pos.X < -Tol2 || Event.Pos.Y < -Tol2 || Event.Pos.X > FMath::RoundToInt(Panel->WidthCm * 2.f) + Tol2
		|| Event.Pos.Y > FMath::RoundToInt(Panel->HeightCm * 2.f) + Tol2) { Why = TEXT("outside the panel"); }
	else if (!TakeToken()) { Why = TEXT("rate limit"); }
	else if (const UWorld* World = GetWorld())
	{
		AGameModeBase* Mode = World->GetAuthGameMode();
		if (ISpallHitValidator* Validator = Cast<ISpallHitValidator>(Mode))
		{
			if (!Validator->ValidateHit(PC, Event, Panel)) { Why = TEXT("the game's validator"); }
		}
	}
	if (Why)
	{
		UE_LOG(LogSpall, Verbose, TEXT("Rejected a hit on panel %d (nonce %u): %s"), Event.PanelId, Nonce, Why);
		Client_RejectHit(Event.PanelId, Nonce);
		return;
	}
	if (ASpallNetState* Net = ASpallNetState::Get(GetWorld()))
	{
		Net->Append(Event, Nonce);
		++NumAccepted;
	}
}

void USpallReporterComponent::Server_RequestSnapshot_Implementation(int32 PanelId)
{
	// Ignore requests for panels that are not registered yet. Only a served request starts a cooldown.
	const USpallSubsystem* Subsystem = USpallSubsystem::Get(this);
	ASpallNetState* Net = Subsystem ? Subsystem->GetNetState() : nullptr;
	if (!Net || !Subsystem->FindPanel(PanelId)) { return; }
	const double Now = GetWorld()->GetTimeSeconds();
	const double* Last = LastSnapshotServed.Find(PanelId);
	if (Last && Now - *Last < GetDefault<USpallSettings>()->SnapshotRequestCooldownSec) { return; }
	LastSnapshotServed.Add(PanelId, Now);
	Net->AppendSnapshot(PanelId);
}

void USpallReporterComponent::Client_RejectHit_Implementation(int32 PanelId, uint32 Nonce)
{
	++NumRejected;
	Outstanding.RemoveAllSwap([Nonce](const FOutstanding& O) { return O.Nonce == Nonce; });
	const USpallSubsystem* Subsystem = USpallSubsystem::Get(this);
	if (ASpallPanel* Panel = Subsystem ? Subsystem->FindPanel(PanelId) : nullptr) { Panel->RejectPredicted(Nonce); }
}

// ---------------------------------------------------------------------------------------------------------------------
// The router
// ---------------------------------------------------------------------------------------------------------------------

void FSpallNetRouter::SubmitHit(ASpallPanel& Panel, const FSpallEvent& Event, AController* Instigator)
{
	UWorld* World = Panel.GetWorld();
	if (World && HasAuthority(*World))
	{
		// The server's own players (a listen server's host) and its AI: straight into the log, nothing to predict.
		if (ASpallNetState* Net = ASpallNetState::Get(World)) { Net->Append(Event, 0); }
		else { Panel.ApplyConfirmed(Event); }
		return;
	}
	// A client only hears about hits its own player made; with no instigator given, that is the local player.
	const AController* Controller = Instigator ? Instigator : (World ? World->GetFirstPlayerController() : nullptr);
	if (USpallReporterComponent* Reporter = USpallReporterComponent::Find(Controller)) { Reporter->Predict(Event); }
	else { UE_LOG(LogSpall, Warning, TEXT("A client hit with no USpallReporterComponent on its PlayerController: dropped")); }
}

void FSpallNetRouter::SubmitAuthoritative(ASpallPanel& Panel, const FSpallEvent& Event)
{
	if (ASpallNetState* Net = ASpallNetState::Get(Panel.GetWorld())) { Net->Append(Event, 0); }
	else { Panel.ApplyConfirmed(Event); }
}
