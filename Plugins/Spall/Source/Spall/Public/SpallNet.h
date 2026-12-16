#pragma once

// The ordered event log, prediction and snapshots (SPEC-spall-net). The server orders every event in one replicated
// log; clients apply each panel's events strictly in that panel's order; the shooter shows its own hit at once and is
// corrected only when the server disagrees; a late joiner catches up from the log; a client whose state drifts notices
// through the hashes and receives a snapshot.

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameFramework/Info.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "SpallGeometry.h"
#include "SpallSubsystem.h"
#include "SpallTypes.h"
#include "UObject/Interface.h"
#include "SpallNet.generated.h"

class APlayerController;
class ASpallNetState;
class ASpallPanel;

/** One item of the log: an event, or a snapshot of one panel's confirmed state. On the wire (NetSerialize) it is
 *  PanelSeq, the event's 93 bits and three presence bits, then the nonce (16 bits), the hash (32) and the payload only
 *  when there is one: 17 bytes for a server's bullet, 19 for a client's, with the fast array's item id. */
USTRUCT()
struct SPALL_API FSpallEventItem : public FFastArraySerializerItem
{
	GENERATED_BODY()

	/** Global and monotonic, for the server's logs and tests (not sent); compaction leaves gaps. */
	UPROPERTY()
	uint32 Seq = 0;

	/** Per panel: the order that matters (wraps; compared modulo 2^16). */
	UPROPERTY()
	uint16 PanelSeq = 0;

	UPROPERTY()
	FSpallEvent Event;

	/** The shooter's prediction id (1..65535, sent as 16 bits); 0 for events the server made. */
	UPROPERTY()
	uint32 Nonce = 0;

	/** Low 32 bits of the panel's confirmed hash after this item; 0 = not known yet (a real 0 is stored as 1). */
	UPROPERTY()
	uint32 StateHash32 = 0;

	UPROPERTY()
	bool bSnapshot = false;

	/** Snapshot only: the compressed confirmed state (SpallSnapshot::Write). */
	UPROPERTY()
	TArray<uint8> Payload;

	void PostReplicatedAdd(const struct FSpallEventLog& Log);
	void PostReplicatedChange(const struct FSpallEventLog& Log);
	bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess);
};

template<>
struct TStructOpsTypeTraits<FSpallEventItem> : public TStructOpsTypeTraitsBase2<FSpallEventItem>
{
	enum { WithNetSerializer = true };
};

USTRUCT()
struct SPALL_API FSpallEventLog : public FFastArraySerializer
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FSpallEventItem> Items;

	ASpallNetState* Owner = nullptr;

	bool NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParms)
	{
		return FFastArraySerializer::FastArrayDeltaSerialize<FSpallEventItem, FSpallEventLog>(Items, DeltaParms, *this);
	}
};

template<>
struct TStructOpsTypeTraits<FSpallEventLog> : public TStructOpsTypeTraitsBase2<FSpallEventLog>
{
	enum { WithNetDeltaSerializer = true };
};

/** A panel's confirmed state as bytes (SPEC-spall-net "Snapshot payload"): versioned, integer, compressed. */
namespace SpallSnapshot
{
	SPALL_API TArray<uint8> Write(const TArray<Spall::Geo::FLayerState>& Sheets, const TBitArray<>& Broken);
	SPALL_API bool Read(const TArray<uint8>& Bytes, TArray<Spall::Geo::FLayerState>& OutSheets, TBitArray<>& OutBroken);
	SPALL_API TArray<uint8> OfPanel(const ASpallPanel& Panel);
}

/** True when A comes before B in a 16-bit sequence that wraps. */
inline bool SpallSeqBefore(uint16 A, uint16 B) { return int16(uint16(A - B)) < 0; }

/** A client's queue for one panel: applies the log's items strictly in PanelSeq order (SPEC-spall-net "Client inbox").
 *  Fast arrays deliver items in any order, so later ones wait for their predecessors; it starts on PanelSeq 1 or on a
 *  snapshot, and a snapshot supersedes everything before it (compaction removes the items it replaces). */
class SPALL_API FSpallPanelInbox
{
public:
	TFunction<void(const FSpallEventItem&)> Apply;

	void Receive(const FSpallEventItem& Item);
	bool IsStarted() const { return bStarted; }
	/** The last PanelSeq applied (meaningful once started). */
	uint16 LastApplied() const { return uint16(Next - 1); }
	int32 NumBuffered() const { return Buffer.Num(); }

private:
	void ApplyAndAdvance(const FSpallEventItem& Item);
	void Drain();

	bool bStarted = false;
	uint16 Next = 1;
	TMap<uint16, FSpallEventItem> Buffer;
};

/** The world's log (one per world, spawned by the server, always relevant). */
UCLASS(NotPlaceable, Transient)
class SPALL_API ASpallNetState : public AInfo
{
	GENERATED_BODY()

public:
	ASpallNetState();

	static ASpallNetState* Get(const UWorld* World);

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void PostInitializeComponents() override;
	virtual void Tick(float DeltaSeconds) override;

	// ---- Server ------------------------------------------------------------------------------------------------------

	/** Orders the event, applies it to the server's panel, and logs it. Returns its Seq (0: no such panel). */
	uint32 Append(const FSpallEvent& Event, uint32 Nonce);
	/** Replaces the panel's items with one snapshot of its confirmed state (compaction and resync). */
	void AppendSnapshot(int32 PanelId);
	/** Diagnostics (tests, HUD): scan the log, on the server or a client. The ticks never call them. */
	int32 NumItemsFor(int32 PanelId) const;
	int32 NumSnapshotsFor(int32 PanelId) const;

	// ---- Client ------------------------------------------------------------------------------------------------------

	void OnItemReceived(const FSpallEventItem& Item);
	void OnItemChanged(const FSpallEventItem& Item);
	int32 NumBuffered(int32 PanelId) const;
	bool IsSettled() const;
	int32 NumSnapshotRequests = 0;
	/** A client buffering more than this for one panel has fallen too far behind: it asks for a snapshot instead. */
	static constexpr int32 MaxBufferedPerPanel = 256;
	int32 NumSnapshotsApplied = 0;
	/** Client diagnostics: hash checks made (an idle panel against the hash on its last applied item), and mismatches. */
	uint64 NumHashChecks = 0;
	int32 NumHashMismatches = 0;

	UPROPERTY(Replicated)
	FSpallEventLog Log;

	/** The server's content hash (LocalContentHash), sent once at join: a client whose stimulus list or cutters differ
	 *  would cut other holes for the same events, so it leaves instead. 0 until received. */
	UPROPERTY(ReplicatedUsing = OnRep_ContentHash)
	uint32 ContentHash = 0;

	/** Client diagnostics: the times the server's content hash differed from this machine's. */
	int32 NumContentMismatches = 0;

	/** This machine's stimulus list (SpallStimuli::ListHash, tasks/optimization_plan.md B2) combined with the cutters its
	 *  level's panels can cut with (SpallCutters::InPlayHash, B3). Never 0. */
	uint32 LocalContentHash() const;

	/** True when ServerHash is this machine's content hash. Otherwise logs an error, counts it, and leaves the server
	 *  through the engine's outdated-client failure (spall.net.DebugKeepConnectionOnContentMismatch keeps it, for tests). */
	bool CheckContent(uint32 ServerHash);

	UFUNCTION()
	void OnRep_ContentHash();

private:
	void ServerTick();
	void ClientTick();
	/** AppendSnapshot without rebuilding the server's index (the tick compacts several panels, then rebuilds once). */
	void ReplaceWithSnapshot(int32 PanelId);
	void RebuildServerIndex();
	/** Client: remembers the newest item heard for its panel, and its hash once the server has filled it in. */
	void NoteHash(const FSpallEventItem& Item);
	void ApplyItem(const FSpallEventItem& Item);
	FSpallPanelInbox& InboxFor(int32 PanelId);
	ASpallPanel* FindPanel(int32 PanelId) const;

	uint32 GlobalSeq = 0;
	TMap<int32, uint16> PanelSeqs;                  // server: the last PanelSeq given, per panel
	TMap<int32, FSpallPanelInbox> Inboxes;          // client
	TMap<int32, double> LastSnapshotRequest;        // client: per panel, for the cooldown

	/** Server, per panel: its items in the log, where its latest one is, and whether that one still waits for its hash.
	 *  Kept up as items are appended, rebuilt after a compaction moves them, so the tick never scans the log (it called
	 *  NumItemsFor for every panel every frame: 1.22 ms at 200 damaged panels, Spall.Perf.Scale). */
	struct FPanelItems
	{
		int32 Count = 0;
		int32 Latest = INDEX_NONE;
		bool bHashPending = false;
	};
	TMap<int32, FPanelItems> ServerItems;

	/** Client, per panel: the newest item heard and its hash (0 until the server fills it in). The tick compares an idle
	 *  panel against it instead of searching the log for its last applied item (0.46 ms at 200 panels). */
	struct FHashMark
	{
		uint16 PanelSeq = 0;
		uint32 Hash = 0;
	};
	TMap<int32, FHashMark> HashMarks;

	/** Client: asks for a panel's snapshot, at most once per cooldown. */
	void RequestSnapshot(int32 PanelId, const TCHAR* Why);
};

/** The client's link to the server, on its PlayerController: predicts, reports, hears rejections. */
UCLASS(ClassGroup = Spall, meta = (BlueprintSpawnableComponent))
class SPALL_API USpallReporterComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	USpallReporterComponent();

	static USpallReporterComponent* Find(const AController* Controller);

	/** Client: shows the hit at once and reports it. Returns the nonce (0 when there is no such panel). */
	uint32 Predict(const FSpallEvent& Event);

	UFUNCTION(Server, Reliable, WithValidation)
	void Server_ReportHit(FSpallEvent Event, uint32 Nonce);

	UFUNCTION(Server, Reliable)
	void Server_RequestSnapshot(int32 PanelId);

	UFUNCTION(Client, Reliable)
	void Client_RejectHit(int32 PanelId, uint32 Nonce);

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	int32 NumRejected = 0;      // client: rejections heard (tests)
	int32 NumTimedOut = 0;      // client: predictions the server never answered, undone (tests)
	int32 NumAccepted = 0;      // server: reports appended (tests)
	int32 NumOutstanding() const { return Outstanding.Num(); }

protected:
	virtual void BeginPlay() override;

private:
	bool TakeToken();
	struct FOutstanding { int32 PanelId = 0; uint32 Nonce = 0; double SentAt = 0.0; };
	TArray<FOutstanding> Outstanding;   // client: reported, not yet confirmed or rejected
	uint32 Salt = 1;
	uint32 Counter = 0;
	double Tokens = 0.0;
	double LastRefill = -1.0;
	TMap<int32, double> LastSnapshotServed;
};

UINTERFACE(MinimalAPI)
class USpallHitValidator : public UInterface
{
	GENERATED_BODY()
};

/** Implemented by a GameMode that wants a say in reported hits (line of sight, weapon, cooldowns). */
class SPALL_API ISpallHitValidator
{
	GENERATED_BODY()

public:
	virtual bool ValidateHit(APlayerController* Reporter, const FSpallEvent& Event, ASpallPanel* Panel) = 0;
};

/** The networked router: the server appends to the log; a client predicts and reports a player's hit. */
class SPALL_API FSpallNetRouter : public ISpallEventRouter
{
public:
	virtual void SubmitHit(ASpallPanel& Panel, const FSpallEvent& Event, AController* Instigator) override;
	virtual void SubmitAuthoritative(ASpallPanel& Panel, const FSpallEvent& Event) override;
	virtual FName GetName() const override { return TEXT("Net"); }
};
