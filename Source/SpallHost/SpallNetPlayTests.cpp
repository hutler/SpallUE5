// Spall.Host.Net.*: the replicated log end to end (SPEC-spall-net "Tests"). Each test plays L_Showcase as a dedicated
// server with two clients, all in this process (the T4 spike's verdict A), acts through Spall's real entry points, waits
// until every machine has settled, and checks that every client's panels hash exactly as the server's.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Factories/Factory.h"
#include "Sound/SoundBase.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "SpallCombat.h"
#include "SpallGameplayLibrary.h"
#include "SpallTestPawn.h"
#include "SpallTestPlayerController.h"
#include "SpallNet.h"
#include "SpallPanel.h"
#include "SpallPanelPreset.h"
#include "SpallCutter.h"
#include "SpallCuts.h"
#include "SpallDebris.h"
#include "SpallGeometry.h"
#include "SpallMaterial.h"
#include "SpallSettings.h"
#include "SpallStimuli.h"
#include "SpallSubsystem.h"
#include "Tests/AutomationEditorCommon.h"

namespace SpallNetPlay
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	struct FWorlds
	{
		UWorld* Server = nullptr;
		TArray<UWorld*> Clients;
	};

	FWorlds Find()
	{
		FWorlds W;
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (Context.WorldType != EWorldType::PIE || !World) { continue; }
			if (World->GetNetMode() == NM_DedicatedServer || World->GetNetMode() == NM_ListenServer) { W.Server = World; }
			else if (World->GetNetMode() == NM_Client) { W.Clients.Add(World); }
		}
		return W;
	}

	USpallReporterComponent* LocalReporter(const UWorld* Client)
	{
		return USpallReporterComponent::Find(Client->GetFirstPlayerController());
	}

	ASpallPanel* PanelOf(const UWorld* World, int32 PanelId)
	{
		const USpallSubsystem* Spall = World ? World->GetSubsystem<USpallSubsystem>() : nullptr;
		return Spall ? Spall->FindPanel(PanelId) : nullptr;
	}

	/** The showcase's stud wall (DA_Spall_StudWall), 0 when there is none. */
	int32 StudWallId(const UWorld* World)
	{
		for (ASpallPanel* Panel : World->GetSubsystem<USpallSubsystem>()->GetPanels())
		{
			if (Panel->Preset && Panel->Preset->GetName() == TEXT("DA_Spall_StudWall")) { return Panel->PanelId; }
		}
		return 0;
	}

	/** The server's reporters, one per connected player. */
	TArray<USpallReporterComponent*> ServerReporters(const UWorld* Server)
	{
		TArray<USpallReporterComponent*> Out;
		for (FConstPlayerControllerIterator It = Server->GetPlayerControllerIterator(); It; ++It)
		{
			if (USpallReporterComponent* R = USpallReporterComponent::Find(It->Get())) { Out.Add(R); }
		}
		return Out;
	}

	bool Ready(const FWorlds& W, FString& Why)
	{
		if (!W.Server || W.Clients.Num() != 2) { Why = TEXT("worlds"); return false; }
		if (!ASpallNetState::Get(W.Server)) { Why = TEXT("no net state on the server"); return false; }
		if (ServerReporters(W.Server).Num() != 2) { Why = TEXT("the server has not got two reporters"); return false; }
		for (const UWorld* Client : W.Clients)
		{
			if (!ASpallNetState::Get(Client)) { Why = TEXT("a client has no net state yet"); return false; }
			const APlayerController* PC = Client->GetFirstPlayerController();
			if (!PC || !PC->GetPawn() || !LocalReporter(Client)) { Why = TEXT("a client has no possessed pawn or reporter yet"); return false; }
		}
		return true;
	}

	/** Has every machine settled, and does every client hash every panel exactly as the server does? */
	bool Agree(const FWorlds& W, FString& Why)
	{
		if (!W.Server) { Why = TEXT("no server"); return false; }
		const TArray<ASpallPanel*> Panels = W.Server->GetSubsystem<USpallSubsystem>()->GetPanels();
		for (const ASpallPanel* P : Panels) { if (P->HasPendingWork()) { Why = TEXT("the server is still cutting"); return false; } }
		for (int32 c = 0; c < W.Clients.Num(); ++c)
		{
			const ASpallNetState* Net = ASpallNetState::Get(W.Clients[c]);
			if (!Net || !Net->IsSettled()) { Why = FString::Printf(TEXT("client %d waits for items"), c); return false; }
			for (const ASpallPanel* SP : Panels)
			{
				const ASpallPanel* CP = PanelOf(W.Clients[c], SP->PanelId);
				if (!CP) { Why = FString::Printf(TEXT("client %d lacks panel %d"), c, SP->PanelId); return false; }
				if (CP->HasPendingWork() || CP->PendingCount() > 0)
				{
					Why = FString::Printf(TEXT("client %d panel %d busy (%d predicted)"), c, SP->PanelId, CP->PendingCount());
					return false;
				}
				if (CP->GetConfirmedHash() != SP->GetConfirmedHash())
				{
					Why = FString::Printf(TEXT("client %d panel %d: %016llx, server %016llx"), c, SP->PanelId,
						(unsigned long long)CP->GetConfirmedHash(), (unsigned long long)SP->GetConfirmedHash());
					return false;
				}
				if (CP->GetStateHash() != CP->GetConfirmedHash()) { Why = FString::Printf(TEXT("client %d panel %d shows more than it confirmed"), c, SP->PanelId); return false; }
			}
		}
		return true;
	}

	FSpallEvent Point(int32 PanelId, int32 U2, int32 V2, ESpallStimulus S, uint8 Size = 128)
	{
		FSpallEvent E;
		E.PanelId = PanelId;
		E.Type = ESpallEventType::Point;
		E.Stimulus = S;
		E.Pos = FIntPoint(U2, V2);
		E.Size = Size;
		E.Dir = uint8((U2 * 7 + V2 * 3) & 0xff);
		return E;
	}

	/** Hits a player makes through Spall's entry point (on a client: predicted and reported by the router). */
	void PlayerHit(UWorld* World, const FSpallEvent& E)
	{
		World->GetSubsystem<USpallSubsystem>()->SubmitEvent(E, World->GetFirstPlayerController(), false);
	}

	using FAct = TFunction<void(const FWorlds&)>;
	using FDone = TFunction<bool(const FWorlds&, FString&)>;

	struct FRun
	{
		EPlayNetMode OldMode = PIE_Standalone;
		int32 OldClients = 1;
		bool bOldOneProcess = true;
		double Since = 0.0;
		bool bFailed = false;
		FString Why;
		float OldPredictionTimeout = 10.f;
		int32 OldCompactAfterEvents = 48;
	};

	/** Starts the session, waits until it is ready, acts, waits until Done (or TimeoutSec), checks, and ends it.
	 *  BeforePlay runs on the editor level once it has loaded, before the session starts (B11 places a panel there). */
	void Run(FAutomationTestBase* Test, FAct Act, FDone Done, FAct Check, double TimeoutSec = 60.0, TFunction<void(UWorld*)> BeforePlay = nullptr)
	{
		if (!Test->TestNotNull(TEXT("L_Showcase loads"), UEditorLoadingAndSavingUtils::LoadMap(TEXT("/Game/Maps/L_Showcase")))) { return; }
		if (BeforePlay) { BeforePlay(GEditor->GetEditorWorldContext().World()); }
		ULevelEditorPlaySettings* Play = GetMutableDefault<ULevelEditorPlaySettings>();
		const TSharedRef<FRun> R = MakeShared<FRun>();
		Play->GetPlayNetMode(R->OldMode);
		Play->GetPlayNumberOfClients(R->OldClients);
		Play->GetRunUnderOneProcess(R->bOldOneProcess);
		Play->SetPlayNetMode(PIE_Client);
		Play->SetPlayNumberOfClients(2);
		Play->SetRunUnderOneProcess(true);
		R->OldPredictionTimeout = GetDefault<USpallSettings>()->PredictionTimeoutSec;
		R->OldCompactAfterEvents = GetDefault<USpallSettings>()->CompactAfterEvents;
		ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
		ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([R]() { R->Since = FPlatformTime::Seconds(); return true; }));
		ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Test, R]() -> bool
		{
			if (Ready(Find(), R->Why)) { return true; }
			if (FPlatformTime::Seconds() - R->Since < 60.0) { return false; }
			Test->AddError(FString::Printf(TEXT("the session never got ready: %s"), *R->Why));
			R->bFailed = true;
			return true;
		}));
		ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([R, Act]()
		{
			if (!R->bFailed) { Act(Find()); }
			R->Since = FPlatformTime::Seconds();
			return true;
		}));
		ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Test, R, Done, TimeoutSec]() -> bool
		{
			if (R->bFailed || Done(Find(), R->Why))
			{
				if (!R->bFailed) { Test->AddInfo(FString::Printf(TEXT("settled after %.2f s"), FPlatformTime::Seconds() - R->Since)); }
				return true;
			}
			if (FPlatformTime::Seconds() - R->Since < TimeoutSec) { return false; }
			Test->AddError(FString::Printf(TEXT("not settled after %.0f s: %s"), TimeoutSec, *R->Why));
			R->bFailed = true;
			return true;
		}));
		ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([R, Check]()
		{
			if (!R->bFailed) { Check(Find()); }
			return true;
		}));
		ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
		ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([R]()
		{
			ULevelEditorPlaySettings* Play = GetMutableDefault<ULevelEditorPlaySettings>();
			Play->SetPlayNetMode(R->OldMode);
			Play->SetPlayNumberOfClients(R->OldClients);
			Play->SetRunUnderOneProcess(R->bOldOneProcess);
			for (const TCHAR* Hook : {TEXT("spall.net.DebugPerturbClient"), TEXT("spall.net.DebugDropReports")})
			{
				if (IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(Hook)) { V->Set(0, ECVF_SetByCode); }
			}
			GetMutableDefault<USpallSettings>()->PredictionTimeoutSec = R->OldPredictionTimeout;
			GetMutableDefault<USpallSettings>()->CompactAfterEvents = R->OldCompactAfterEvents;
			return true;
		}));
	}
}

using namespace SpallNetPlay;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetServerOrdersAndClientsAgree, "Spall.Host.Net.ServerOrdersAndClientsAgree", SpallNetPlay::Flags)
bool FSpallNetServerOrdersAndClientsAgree::RunTest(const FString&)
{
	// Two players shoot the same stretch of the stud wall in the same frames while the server lands a melee and two
	// charges in the middle of it: the server orders the lot, the shooters see their own hits at once, and every machine
	// ends identical.
	struct FShared { int32 Id = 0; uint64 Pristine = 0; int32 Blasts = 0; };
	const TSharedRef<FShared> S = MakeShared<FShared>();
	Run(this, [this, S](const FWorlds& W)
	{
		S->Id = StudWallId(W.Server);
		if (!TestNotEqual(TEXT("the showcase has its stud wall"), S->Id, 0)) { return; }
		S->Pristine = PanelOf(W.Server, S->Id)->GetConfirmedHash();
		const ASpallPanel* Wall = PanelOf(W.Server, S->Id);
		for (int32 i = 0; i < 20; ++i)
		{
			PlayerHit(W.Clients[0], Point(S->Id, 120 + (i % 10) * 36, 200 + (i / 10) * 60 + (i % 3) * 20, ESpallStimulus::High, uint8(i * 11)));
			PlayerHit(W.Clients[1], Point(S->Id, 135 + (i % 10) * 36, 215 + (i / 10) * 60 + (i % 2) * 25, ESpallStimulus::High, uint8(i * 7)));
			if (i == 6) { W.Server->GetSubsystem<USpallSubsystem>()->SubmitEvent(Point(S->Id, 300, 280, ESpallStimulus::Melee), nullptr, true); }
			if (i == 9 || i == 15)
			{
				const FVector Origin = Wall->PanelUVToWorld(FIntPoint(i == 9 ? 200 : 420, 300), 0.f) + Wall->PanelNormal() * 50.0;
				S->Blasts += USpallGameplayLibrary::ApplyExplosion(W.Server, Origin, 120.f, ESpallStimulus::ExplosionLarge, nullptr) > 0 ? 1 : 0;
			}
		}
		TestEqual(TEXT("both charges reached a panel"), S->Blasts, 2);
		const ASpallPanel* Mine = PanelOf(W.Clients[0], S->Id);
		TestEqual(TEXT("client 0 shows its twenty hits at once (pending)"), Mine->PendingCount(), 20);
		TestEqual(TEXT("its confirmed state has not moved"), Mine->GetConfirmedHash(), S->Pristine);
	},
	[](const FWorlds& W, FString& Why) { return Agree(W, Why); },
	[this, S](const FWorlds& W)
	{
		const ASpallNetState* Net = ASpallNetState::Get(W.Server);
		int32 Radial = 0;
		for (const FSpallEventItem& I : Net->Log.Items) { Radial += I.Event.PanelId == S->Id && I.Event.Type == ESpallEventType::Radial ? 1 : 0; }
		TestTrue(TEXT("a charge's radial event is in the stud wall's log"), Radial >= 1);
		TestEqual(TEXT("the log holds 20 + 20 hits, the melee and the charges"), Net->NumItemsFor(S->Id), 41 + Radial);
		int32 Accepted = 0;
		for (const USpallReporterComponent* R : ServerReporters(W.Server)) { Accepted += R->NumAccepted; }
		TestEqual(TEXT("the server accepted all forty reports"), Accepted, 40);
		for (int32 c = 0; c < 2; ++c) { TestEqual(*FString::Printf(TEXT("client %d: nothing rejected"), c), LocalReporter(W.Clients[c])->NumRejected, 0); }
		TestNotEqual(TEXT("the wall is shot"), PanelOf(W.Server, S->Id)->GetConfirmedHash(), S->Pristine);
		FString Why;
		TestTrue(TEXT("every client equals the server on every panel"), Agree(W, Why));
		AddInfo(FString::Printf(TEXT("server hash %016llx"), (unsigned long long)PanelOf(W.Server, S->Id)->GetConfirmedHash()));
	});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetRejectedHitIsUndone, "Spall.Host.Net.RejectedHitIsUndone", SpallNetPlay::Flags)
bool FSpallNetRejectedHitIsUndone::RunTest(const FString&)
{
	// A client claims a melee (the server's to make) and a hit well outside the panel: both shown at once, both rejected,
	// both undone; nothing reaches the log.
	struct FShared { int32 Id = 0; uint64 Pristine = 0; };
	const TSharedRef<FShared> S = MakeShared<FShared>();
	Run(this, [this, S](const FWorlds& W)
	{
		S->Id = StudWallId(W.Server);
		if (!TestNotEqual(TEXT("the showcase has its stud wall"), S->Id, 0)) { return; }
		ASpallPanel* Mine = PanelOf(W.Clients[0], S->Id);
		S->Pristine = Mine->GetStateHash();
		USpallReporterComponent* Reporter = LocalReporter(W.Clients[0]);
		Reporter->Predict(Point(S->Id, 300, 300, ESpallStimulus::Melee));
		const float Tol2 = GetDefault<USpallSettings>()->HitToleranceCm * 2.f;
		Reporter->Predict(Point(S->Id, -FMath::RoundToInt(Tol2) - 20, 300, ESpallStimulus::Full, 255));
		TestEqual(TEXT("both shown"), Mine->PendingCount(), 2);
		Mine->WaitForWork();  // the map's panels cut on a worker: publish now, before the rejection can arrive
		TestNotEqual(TEXT("the melee hole shows at once"), Mine->GetStateHash(), S->Pristine);
	},
	[S](const FWorlds& W, FString& Why)
	{
		if (LocalReporter(W.Clients[0])->NumRejected < 2) { Why = TEXT("waiting for two rejections"); return false; }
		return Agree(W, Why);
	},
	[this, S](const FWorlds& W)
	{
		TestEqual(TEXT("two rejections heard"), LocalReporter(W.Clients[0])->NumRejected, 2);
		TestEqual(TEXT("nothing pending"), PanelOf(W.Clients[0], S->Id)->PendingCount(), 0);
		TestEqual(TEXT("the shooter's wall is back to new"), PanelOf(W.Clients[0], S->Id)->GetStateHash(), S->Pristine);
		TestEqual(TEXT("as is the server's"), PanelOf(W.Server, S->Id)->GetConfirmedHash(), S->Pristine);
		TestEqual(TEXT("nothing in the log"), ASpallNetState::Get(W.Server)->NumItemsFor(S->Id), 0);
	});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetOutOfRectIsRejected, "Spall.Host.Net.OutOfRectIsRejected", SpallNetPlay::Flags)
bool FSpallNetOutOfRectIsRejected::RunTest(const FString&)
{
	// A hit claimed 10 cm off the panel's edge is within HitToleranceCm and lands; one 50 cm off is rejected.
	struct FShared { int32 Id = 0; };
	const TSharedRef<FShared> S = MakeShared<FShared>();
	Run(this, [this, S](const FWorlds& W)
	{
		S->Id = StudWallId(W.Server);
		if (!TestNotEqual(TEXT("the showcase has its stud wall"), S->Id, 0)) { return; }
		TestTrue(TEXT("the tolerance is 15 cm (the default this test is written for)"), FMath::IsNearlyEqual(GetDefault<USpallSettings>()->HitToleranceCm, 15.f));
		USpallReporterComponent* Reporter = LocalReporter(W.Clients[0]);
		Reporter->Predict(Point(S->Id, -20, 300, ESpallStimulus::Full, 255));    // 10 cm left of the edge
		Reporter->Predict(Point(S->Id, -100, 300, ESpallStimulus::Full, 255));   // 50 cm left of it
	},
	[](const FWorlds& W, FString& Why)
	{
		if (LocalReporter(W.Clients[0])->NumOutstanding() > 0) { Why = TEXT("reports unanswered"); return false; }
		return Agree(W, Why);
	},
	[this, S](const FWorlds& W)
	{
		int32 Accepted = 0;
		for (const USpallReporterComponent* R : ServerReporters(W.Server)) { Accepted += R->NumAccepted; }
		TestEqual(TEXT("the one within tolerance landed"), Accepted, 1);
		TestEqual(TEXT("the one 50 cm off was rejected"), LocalReporter(W.Clients[0])->NumRejected, 1);
		TestEqual(TEXT("one item in the log"), ASpallNetState::Get(W.Server)->NumItemsFor(S->Id), 1);
	});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetPredictionTimesOut, "Spall.Host.Net.PredictionTimesOut", SpallNetPlay::Flags)
bool FSpallNetPredictionTimesOut::RunTest(const FString&)
{
	// A report the server never hears (spall.net.DebugDropReports): the shooter's hole stays only until
	// PredictionTimeoutSec, then goes.
	struct FShared { int32 Id = 0; uint64 Pristine = 0; };
	const TSharedRef<FShared> S = MakeShared<FShared>();
	Run(this, [this, S](const FWorlds& W)
	{
		S->Id = StudWallId(W.Server);
		if (!TestNotEqual(TEXT("the showcase has its stud wall"), S->Id, 0)) { return; }
		GetMutableDefault<USpallSettings>()->PredictionTimeoutSec = 1.f;
		IConsoleManager::Get().FindConsoleVariable(TEXT("spall.net.DebugDropReports"))->Set(1, ECVF_SetByCode);
		ASpallPanel* Mine = PanelOf(W.Clients[0], S->Id);
		S->Pristine = Mine->GetStateHash();
		PlayerHit(W.Clients[0], Point(S->Id, 300, 300, ESpallStimulus::High));
		Mine->WaitForWork();
		TestEqual(TEXT("shown"), Mine->PendingCount(), 1);
		TestNotEqual(TEXT("the hole shows"), Mine->GetStateHash(), S->Pristine);
	},
	[](const FWorlds& W, FString& Why)
	{
		if (LocalReporter(W.Clients[0])->NumTimedOut < 1) { Why = TEXT("not timed out yet"); return false; }
		return Agree(W, Why);
	},
	[this, S](const FWorlds& W)
	{
		IConsoleManager::Get().FindConsoleVariable(TEXT("spall.net.DebugDropReports"))->Set(0, ECVF_SetByCode);
		TestEqual(TEXT("one prediction timed out"), LocalReporter(W.Clients[0])->NumTimedOut, 1);
		TestEqual(TEXT("its hole is gone"), PanelOf(W.Clients[0], S->Id)->GetStateHash(), S->Pristine);
		TestEqual(TEXT("the server never heard of it"), ASpallNetState::Get(W.Server)->NumItemsFor(S->Id), 0);
	}, 20.0);
	return true;
}

namespace SpallNetPlay
{
	/** Sets the project's stimulus list before a session (the server sends its hash as it spawns its net state) and
	 *  returns the old one, for RestoreStimuli: call that after Run, so its latent command comes after the session's. */
	TArray<FSpallStimulusDef> SetStimuli(const TArray<FSpallStimulusDef>& List)
	{
		TArray<FSpallStimulusDef> Old = GetDefault<USpallSettings>()->ProjectStimuli;
		GetMutableDefault<USpallSettings>()->ProjectStimuli = List;
		return Old;
	}

	void RestoreStimuli(const TArray<FSpallStimulusDef>& Old)
	{
		ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Old]() { GetMutableDefault<USpallSettings>()->ProjectStimuli = Old; return true; }));
	}

	FSpallStimulusDef Stim(const TCHAR* Name, ESpallStimulus Like, bool bClient = true)
	{
		FSpallStimulusDef D;
		D.Name = Name;
		D.LikeBuiltIn = Like;
		D.bClientMayReport = bClient;
		return D;
	}

	void WireCost(FAutomationTestBase* Test, ESpallStimulus Stimulus, const TCHAR* Metric, int32 EventBits);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetWireCostPerBullet, "Spall.Host.Net.WireCostPerBullet", SpallNetPlay::Flags)
bool FSpallNetWireCostPerBullet::RunTest(const FString&)
{
	WireCost(this, ESpallStimulus::Low, TEXT("net.bytes_per_bullet"), 86);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetWireCostPerProjectBullet, "Spall.Host.Net.WireCostPerProjectBullet", SpallNetPlay::Flags)
bool FSpallNetWireCostPerProjectBullet::RunTest(const FString&)
{
	// The same 840 bullets with a project stimulus (B2): 6 bits more each on the wire (the escape after the value 7).
	const TArray<FSpallStimulusDef> Old = SetStimuli({Stim(TEXT("Slug"), ESpallStimulus::Low)});
	WireCost(this, ESpallStimulus::Count, TEXT("net.bytes_per_project_bullet"), 92);
	RestoreStimuli(Old);
	return true;
}

void SpallNetPlay::WireCost(FAutomationTestBase* Test, ESpallStimulus Stimulus, const TCHAR* Metric, int32 EventBits)
{
	// What a bullet costs on the wire (SPEC-spall-net "Objective"; SPEC.md 5.4 "Bandwidth": 600 events well under 12 KB,
	// so under 20 bytes each). Client 1 counts the bytes and packets it receives while the server logs 840 hits (120 on
	// each panel, compaction held off for the test so no snapshot is sent), and over two idle seconds before and after.
	// The idle session costs a nearly fixed amount per packet (headers, acks, the odd property), and fewer packets go
	// out while the machines are busy cutting, so the idle cost is taken off per packet, not per second (per second
	// over-subtracts by however long the cutting took). The late hash changes are included.
	struct FCount { int64 Bytes = 0, Packets = 0; };
	struct FShared
	{
		int32 Phase = 0, Bullets = 0;
		double T = 0.0, Settled = 0.0, WindowSec = 0.0;
		FCount Start, Idle, Window;
	};
	const TSharedRef<FShared> S = MakeShared<FShared>();
	auto Count = [](const FWorlds& W) -> FCount
	{
		const UNetDriver* Driver = W.Clients[1]->GetNetDriver();
		const UNetConnection* C = Driver ? Driver->ServerConnection.Get() : nullptr;
		return C ? FCount{C->InTotalBytes, C->InTotalPackets} : FCount();
	};
	auto Since = [](const FCount& Now, const FCount& Then) { return FCount{Now.Bytes - Then.Bytes, Now.Packets - Then.Packets}; };
	const FString MetricName = Metric;
	Run(Test, [S, Count](const FWorlds& W)
	{
		S->T = FPlatformTime::Seconds();
		S->Start = Count(W);
	},
	[S, Count, Since, Stimulus](const FWorlds& W, FString& Why)
	{
		const double Now = FPlatformTime::Seconds();
		switch (S->Phase)
		{
		case 0:  // idle, before
		{
			if (Now - S->T < 2.0) { Why = TEXT("measuring the idle traffic"); return false; }
			const FCount Idle = Since(Count(W), S->Start);
			S->Idle.Bytes += Idle.Bytes;
			S->Idle.Packets += Idle.Packets;
			GetMutableDefault<USpallSettings>()->CompactAfterEvents = 100000;  // restored by Run
			S->T = Now;
			S->Start = Count(W);
			for (ASpallPanel* Panel : W.Server->GetSubsystem<USpallSubsystem>()->GetPanels())
			{
				const int32 U = FMath::RoundToInt(Panel->WidthCm * 2.f), V = FMath::RoundToInt(Panel->HeightCm * 2.f);
				for (int32 i = 0; i < 120; ++i)
				{
					PlayerHit(W.Server, Point(Panel->PanelId, U * (1 + i % 11) / 12, V * (1 + i / 11) / 12, Stimulus, uint8(i * 5)));
					++S->Bullets;
				}
			}
			S->Phase = 1;
			Why = TEXT("shooting");
			return false;
		}
		case 1:  // until every machine agrees, then half a second for the late hashes
			if (!Agree(W, Why)) { return false; }
			S->Settled = Now;
			S->Phase = 2;
			return false;
		case 2:
			if (Now - S->Settled < 0.5) { Why = TEXT("waiting for the late hashes"); return false; }
			S->WindowSec = Now - S->T;
			S->Window = Since(Count(W), S->Start);
			S->T = Now;
			S->Start = Count(W);
			S->Phase = 3;
			return false;
		default:  // idle, after
		{
			if (Now - S->T < 2.0) { Why = TEXT("measuring the idle traffic again"); return false; }
			const FCount Idle = Since(Count(W), S->Start);
			S->Idle.Bytes += Idle.Bytes;
			S->Idle.Packets += Idle.Packets;
			return true;
		}
		}
	},
	[Test, S, MetricName, EventBits](const FWorlds& W)
	{
		const double IdlePerPacket = S->Idle.Packets > 0 ? double(S->Idle.Bytes) / double(S->Idle.Packets) : 0.0;
		const double Bytes = double(S->Window.Bytes) - IdlePerPacket * double(S->Window.Packets);
		const double PerBullet = Bytes / FMath::Max(1, S->Bullets);
		Test->AddInfo(FString::Printf(TEXT("%d bullets: %lld bytes in %lld packets over %.2f s; idle %.1f bytes a packet (%lld packets) -> %.0f bytes of bullets"),
			S->Bullets, S->Window.Bytes, S->Window.Packets, S->WindowSec, IdlePerPacket, S->Idle.Packets, Bytes));
		Test->AddInfo(FString::Printf(TEXT("SPALL_METRIC %s %.1f"), *MetricName, PerBullet));
		// The budgets (20 bytes, SPEC.md 5.4; 21 for project stimuli, B2) are test.ps1 -Perf's, in Tools/perf_budgets.json;
		// here, only that the measure measures: at least the event's own bits, and well under the unpacked item's 37.5 bytes.
		Test->TestTrue(*FString::Printf(TEXT("at least the event's own %d bits a bullet (else the measure is broken)"), EventBits), PerBullet >= EventBits / 8.0);
		Test->TestTrue(TEXT("well under the unpacked item's 37.5 bytes"), PerBullet < 30.0);
	}, 120.0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetMeleeIsServerOnly, "Spall.Host.Net.MeleeIsServerOnly", SpallNetPlay::Flags)
bool FSpallNetMeleeIsServerOnly::RunTest(const FString&)
{
	// A client that asks Spall itself for a melee or an explosion is refused on the spot: nothing shown, nothing
	// reported, nothing logged (the showcase pawn sends those to the server by RPC instead).
	struct FShared { int32 Id = 0; uint64 Pristine = 0; };
	const TSharedRef<FShared> S = MakeShared<FShared>();
	Run(this, [this, S](const FWorlds& W)
	{
		S->Id = StudWallId(W.Server);
		if (!TestNotEqual(TEXT("the showcase has its stud wall"), S->Id, 0)) { return; }
		UWorld* Client = W.Clients[0];
		ASpallPanel* Mine = PanelOf(Client, S->Id);
		S->Pristine = Mine->GetStateHash();
		const bool bMelee = Client->GetSubsystem<USpallSubsystem>()->SubmitEvent(Point(S->Id, 300, 300, ESpallStimulus::Melee), Client->GetFirstPlayerController(), true);
		TestFalse(TEXT("a client's melee is refused"), bMelee);
		const FVector Origin = Mine->PanelUVToWorld(FIntPoint(300, 300), 0.f) + Mine->PanelNormal() * 50.0;
		TestEqual(TEXT("a client's charge reaches no panel"), USpallGameplayLibrary::ApplyExplosion(Client, Origin, 120.f, ESpallStimulus::ExplosionLarge, Client->GetFirstPlayerController()), 0);
		Mine->WaitForWork();
		TestEqual(TEXT("nothing predicted"), Mine->PendingCount(), 0);
		TestEqual(TEXT("nothing shown"), Mine->GetStateHash(), S->Pristine);
		TestEqual(TEXT("nothing reported"), LocalReporter(Client)->NumOutstanding(), 0);
	},
	[](const FWorlds& W, FString& Why) { return Agree(W, Why); },
	[this, S](const FWorlds& W)
	{
		TestEqual(TEXT("nothing in the server's log"), ASpallNetState::Get(W.Server)->NumItemsFor(S->Id), 0);
		TestEqual(TEXT("the server's wall is untouched"), PanelOf(W.Server, S->Id)->GetConfirmedHash(), S->Pristine);
	});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetProjectStimulusEndToEnd, "Spall.Host.Net.ProjectStimulusEndToEnd", SpallNetPlay::Flags)
bool FSpallNetProjectStimulusEndToEnd::RunTest(const FString&)
{
	// B2 on a server and two clients: Slug (like High, clients may report it) and Torch (like Melee, server-only). The
	// stud wall's drywall answers Slug with its own 15 cm row. Every machine has the server's list hash; client 0's Slug
	// is predicted, accepted and agreed on, cuts the row's 15 cm hole (not High's), and asks for debris and a sound;
	// client 0's Torch is refused by the server and undone; the server's own Torch (on another panel) lands everywhere.
	USpallMaterial* Drywall = LoadObject<USpallMaterial>(nullptr, TEXT("/Spall/Materials/PM_Spall_Drywall.PM_Spall_Drywall"));
	if (!TestNotNull(TEXT("the shipped drywall"), Drywall)) { return false; }
	const TArray<FSpallProjectResponse> OldRows = Drywall->ProjectResponses;
	FSpallProjectResponse Row;
	Row.Stimulus = TEXT("Slug");
	Row.Response = Drywall->Responses[int32(ESpallStimulus::High)];
	Row.Response.MinSizeCm = Row.Response.MaxSizeCm = 15.f;
	Drywall->ProjectResponses = {Row};
	const TArray<FSpallStimulusDef> OldList = SetStimuli({Stim(TEXT("Slug"), ESpallStimulus::High), Stim(TEXT("Torch"), ESpallStimulus::Melee, false)});
	const ESpallStimulus Slug = ESpallStimulus(8), Torch = ESpallStimulus(9);
	struct FShared { int32 Id = 0, OtherId = 0, Phase = 0; uint64 Pristine = 0; int32 Bursts = 0, Sounds = 0; };
	const TSharedRef<FShared> S = MakeShared<FShared>();
	Run(this, [this, S, Slug](const FWorlds& W)
	{
		S->Id = StudWallId(W.Server);
		if (!TestNotEqual(TEXT("the showcase has its stud wall"), S->Id, 0)) { return; }
		for (ASpallPanel* Panel : W.Server->GetSubsystem<USpallSubsystem>()->GetPanels()) { if (Panel->PanelId != S->Id && !S->OtherId) { S->OtherId = Panel->PanelId; } }
		const uint32 ServerHash = ASpallNetState::Get(W.Server)->ContentHash;
		TestEqual(TEXT("the server sends this list's hash, with the level's cutters"), ServerHash,
			HashCombineFast(SpallStimuli::ListHash(), SpallCutters::InPlayHash(W.Server)));
		for (UWorld* Client : W.Clients)
		{
			const ASpallNetState* Net = ASpallNetState::Get(Client);
			TestTrue(TEXT("each client received the same hash"), Net && Net->ContentHash == ServerHash);
			TestTrue(TEXT("... and found no mismatch"), Net && Net->NumContentMismatches == 0);
		}
		ASpallPanel* Mine = PanelOf(W.Clients[0], S->Id);
		S->Pristine = Mine->GetStateHash();
		if (USpallDebrisSubsystem* Debris = W.Clients[1]->GetSubsystem<USpallDebrisSubsystem>()) { S->Bursts = Debris->NumBurstsRequested; S->Sounds = Debris->NumSoundsPlayed; }
		PlayerHit(W.Clients[0], Point(S->Id, 150, 400, Slug, 128));
		Mine->WaitForWork();
		TestEqual(TEXT("client 0 shows its Slug at once"), Mine->PendingCount(), 1);
	},
	[S, Torch](const FWorlds& W, FString& Why)
	{
		if (S->Phase == 0)
		{
			if (!Agree(W, Why)) { return false; }
			S->Phase = 1;
			// The server-only Torch from a client: predicted, refused by the server, undone.
			PlayerHit(W.Clients[0], Point(S->Id, 450, 400, Torch, 128));
			Why = TEXT("a client's Torch");
			return false;
		}
		if (S->Phase == 1)
		{
			if (LocalReporter(W.Clients[0])->NumRejected < 1) { Why = TEXT("the server has not refused the client's Torch yet"); return false; }
			if (!Agree(W, Why)) { return false; }
			S->Phase = 2;
			// The server's own Torch: an authoritative event, everywhere.
			W.Server->GetSubsystem<USpallSubsystem>()->SubmitEvent(Point(S->OtherId, 100, 100, Torch, 128), nullptr, true);
			Why = TEXT("the server's Torch");
			return false;
		}
		if (ASpallNetState::Get(W.Server)->NumItemsFor(S->OtherId) < 1) { Why = TEXT("the server's Torch is not logged yet"); return false; }
		return Agree(W, Why);
	},
	[this, S, Slug](const FWorlds& W)
	{
		TestEqual(TEXT("the stud wall logged Slug only (the client's Torch was refused)"), ASpallNetState::Get(W.Server)->NumItemsFor(S->Id), 1);
		TestEqual(TEXT("the other panel logged the server's Torch"), ASpallNetState::Get(W.Server)->NumItemsFor(S->OtherId), 1);
		TestEqual(TEXT("client 0 heard one refusal"), LocalReporter(W.Clients[0])->NumRejected, 1);
		// The row's hole: radius 15 cm, so about pi x 225 = 707 cm2 off the front sheet (High's own row cuts far less).
		for (UWorld* World : {W.Server, W.Clients[0], W.Clients[1]})
		{
			const ASpallPanel* Wall = PanelOf(World, S->Id);
			const double Lost = double(Spall::Geo::Area(Wall->GetSheetPristine(0)) - Spall::Geo::Area(Wall->GetSheetState(0))) / 1e4;
			TestTrue(*FString::Printf(TEXT("%s: the front sheet lost the Slug row's 15 cm hole (%.0f cm2, 600-820 expected)"),
				World == W.Server ? TEXT("server") : TEXT("a client"), Lost), Lost > 600.0 && Lost < 820.0);
		}
		if (USpallDebrisSubsystem* Debris = W.Clients[1]->GetSubsystem<USpallDebrisSubsystem>())
		{
			TestTrue(TEXT("client 1 asked for debris for the hits"), Debris->NumBurstsRequested > S->Bursts);
			TestTrue(TEXT("... and chose sounds"), Debris->NumSoundsPlayed > S->Sounds);
		}
	}, 60.0);
	RestoreStimuli(OldList);
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Drywall, OldRows]() { Drywall->ProjectResponses = OldRows; return true; }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetCustomCutterEndToEnd, "Spall.Host.Net.CustomCutterEndToEnd", SpallNetPlay::Flags)
bool FSpallNetCustomCutterEndToEnd::RunTest(const FString&)
{
	// B3 on a server and two clients: the shipped drywall's Low row cuts a custom triangle (12 cm, aspect 1.5). Every
	// machine has the same content hash, with the cutter in it; client 0's shot is predicted, accepted and agreed on, and
	// every machine's front sheet loses exactly the triangle the row and the event make.
	USpallMaterial* Drywall = LoadObject<USpallMaterial>(nullptr, TEXT("/Spall/Materials/PM_Spall_Drywall.PM_Spall_Drywall"));
	if (!TestNotNull(TEXT("the shipped drywall"), Drywall)) { return false; }
	const int32 Low = int32(ESpallStimulus::Low);
	const FSpallResponse OldRow = Drywall->Responses[Low];
	USpallCutter* Tri = NewObject<USpallCutter>(GetTransientPackage(), NAME_None, RF_Transient);
	Tri->Points = {{1000, 0}, {-1000, 1000}, {-1000, -1000}};
	FSpallResponse& Row = Drywall->Responses[Low];
	Row.Shape = ESpallCutterShape::Custom;
	Row.Cutter = Tri;
	Row.MinSizeCm = Row.MaxSizeCm = 12.f;
	Row.Aspect = 1.5f;
	struct FShared { int32 Id = 0; FSpallEvent Shot; };
	const TSharedRef<FShared> S = MakeShared<FShared>();
	Run(this, [this, S, Tri](const FWorlds& W)
	{
		S->Id = StudWallId(W.Server);
		if (!TestNotEqual(TEXT("the showcase has its stud wall"), S->Id, 0)) { return; }
		const uint32 ServerHash = ASpallNetState::Get(W.Server)->ContentHash;
		TestEqual(TEXT("the server sends its list and the level's cutters"), ServerHash, HashCombineFast(SpallStimuli::ListHash(), SpallCutters::InPlayHash(W.Server)));
		TestNotEqual(TEXT("... and the triangle is among them"), SpallCutters::InPlayHash(W.Server), SpallCutters::InPlayHash(nullptr));
		for (UWorld* Client : W.Clients)
		{
			const ASpallNetState* Net = ASpallNetState::Get(Client);
			TestTrue(TEXT("each client received the same content hash"), Net && Net->ContentHash == ServerHash);
			TestTrue(TEXT("... and found no mismatch"), Net && Net->NumContentMismatches == 0);
		}
		S->Shot = Point(S->Id, 150, 400, ESpallStimulus::Low, 128);
		PlayerHit(W.Clients[0], S->Shot);
		ASpallPanel* Mine = PanelOf(W.Clients[0], S->Id);
		Mine->WaitForWork();
		TestEqual(TEXT("client 0 shows its shot at once"), Mine->PendingCount(), 1);
	},
	[](const FWorlds& W, FString& Why) { return Agree(W, Why); },
	[this, S, Tri](const FWorlds& W)
	{
		TestEqual(TEXT("the stud wall logged the shot"), ASpallNetState::Get(W.Server)->NumItemsFor(S->Id), 1);
		Spall::Geo::FCutRequest Q;
		Q.Shape = Spall::Geo::ECutterShape::Custom;
		Q.Custom = Tri->GetOutline();
		Q.Pos = {S->Shot.Pos.X * 50, S->Shot.Pos.Y * 50};
		Q.Size = 1200;
		Q.Aspect16 = 24;
		Q.Dir = S->Shot.Dir;
		Q.Seed = S->Shot.Seed();
		const int64 Want = Spall::Geo::Area(Spall::Geo::MakeCutter(Q));
		for (UWorld* World : {W.Server, W.Clients[0], W.Clients[1]})
		{
			const ASpallPanel* Wall = PanelOf(World, S->Id);
			TestEqual(*FString::Printf(TEXT("%s: the front sheet lost exactly the triangle (%.1f cm2)"), World == W.Server ? TEXT("server") : TEXT("a client"), double(Want) / 1e4),
				Spall::Geo::Area(Wall->GetSheetPristine(0)) - Spall::Geo::Area(Wall->GetSheetState(0)), Want);
		}
	}, 60.0);
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Drywall, OldRow, Low]() { Drywall->Responses[Low] = OldRow; return true; }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetContentMismatch, "Spall.Host.Net.ContentMismatchIsCaught", SpallNetPlay::Flags)
bool FSpallNetContentMismatch::RunTest(const FString&)
{
	// The server sends a hash that is not the clients' (a test hook XORs it): each client must notice at join, log it and
	// count it. The hook that keeps the connection lets the session end normally; the real path leaves the server.
	IConsoleManager::Get().FindConsoleVariable(TEXT("spall.net.DebugContentHashSalt"))->Set(0x5a5a, ECVF_SetByCode);
	IConsoleManager::Get().FindConsoleVariable(TEXT("spall.net.DebugKeepConnectionOnContentMismatch"))->Set(1, ECVF_SetByCode);
	AddExpectedErrorPlain(TEXT("This server uses different Spall stimuli or cutters"), EAutomationExpectedErrorFlags::Contains, 2);
	Run(this, [](const FWorlds& W) {},
	[](const FWorlds& W, FString& Why)
	{
		for (UWorld* Client : W.Clients)
		{
			const ASpallNetState* Net = ASpallNetState::Get(Client);
			if (!Net || Net->NumContentMismatches < 1) { Why = TEXT("a client has not noticed the different content"); return false; }
		}
		return true;
	},
	[this](const FWorlds& W)
	{
		for (UWorld* Client : W.Clients) { TestEqual(TEXT("each client noticed once"), ASpallNetState::Get(Client)->NumContentMismatches, 1); }
		TestEqual(TEXT("the server's own content is not checked against itself"), ASpallNetState::Get(W.Server)->NumContentMismatches, 0);
	}, 30.0);
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([]()
	{
		IConsoleManager::Get().FindConsoleVariable(TEXT("spall.net.DebugContentHashSalt"))->Set(0, ECVF_SetByCode);
		IConsoleManager::Get().FindConsoleVariable(TEXT("spall.net.DebugKeepConnectionOnContentMismatch"))->Set(0, ECVF_SetByCode);
		return true;
	}));
	return true;
}

namespace SpallNetPlay
{
	/** The server's controller of a client's player (matched by player id). */
	APlayerController* ServerControllerOf(const FWorlds& W, int32 Client)
	{
		const APlayerController* Local = W.Clients[Client]->GetFirstPlayerController();
		const APlayerState* LocalState = Local ? Local->PlayerState.Get() : nullptr;
		if (!LocalState) { return nullptr; }
		for (FConstPlayerControllerIterator It = W.Server->GetPlayerControllerIterator(); It; ++It)
		{
			if (It->Get() && It->Get()->PlayerState && It->Get()->PlayerState->GetPlayerId() == LocalState->GetPlayerId()) { return It->Get(); }
		}
		return nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetWallbangHurtsAndRespawns, "Spall.Host.Net.WallbangHurtsAndRespawns", SpallNetPlay::Flags)
bool FSpallNetWallbangHurtsAndRespawns::RunTest(const FString&)
{
	// Client 0 three metres in front of the test range's stud wall, client 1 a metre behind it, on one line through the
	// drywall between two studs. A High bullet (35) through two intact drywall sheets (keep 0.85 each) leaves 74.71;
	// the next ones go through the hole the first cut, losing nothing: 39.71, 4.71, dead - four shots. Then a respawn.
	struct FShared
	{
		int32 Phase = 0, Shots = 0;
		double T = 0.0;
		float FirstHealth = -1.f;
		TWeakObjectPtr<ASpallTestPawn> Victim;
	};
	const TSharedRef<FShared> S = MakeShared<FShared>();
	Run(this, [S](const FWorlds& W)
	{
		for (int32 c = 0; c < 2; ++c)
		{
			if (ASpallTestPlayerController* PC = Cast<ASpallTestPlayerController>(W.Clients[c]->GetFirstPlayerController())) { PC->SpallStage(c); }
		}
		S->T = FPlatformTime::Seconds();
	},
	[this, S](const FWorlds& W, FString& Why)
	{
		const double Now = FPlatformTime::Seconds();
		ASpallTestPlayerController* Shooter = Cast<ASpallTestPlayerController>(W.Clients[0]->GetFirstPlayerController());
		APlayerController* VictimController = ServerControllerOf(W, 1);
		if (!Shooter || !VictimController) { Why = TEXT("controllers"); return false; }
		ASpallTestPawn* Victim = Cast<ASpallTestPawn>(VictimController->GetPawn());
		switch (S->Phase)
		{
		case 0:  // a second for the staging to reach every machine, then the first shot
			if (Now - S->T < 1.0) { Why = TEXT("staging"); return false; }
			S->Victim = Victim;
			Shooter->SpallFireAtPlayer();
			++S->Shots;
			S->T = Now;
			S->Phase = 1;
			return false;
		case 1:  // the first hit lands
			if (!Victim || Victim->Health >= 100.f) { Why = TEXT("waiting for the first hit"); return false; }
			S->FirstHealth = Victim->Health;
			S->T = Now;
			S->Phase = 2;
			return false;
		case 2:  // shoot until it falls (a quarter second apart, well over the server's rate limit)
			if (S->Victim.IsValid() && S->Victim->bDead) { S->T = Now; S->Phase = 3; return false; }
			if (S->Shots >= 8) { Why = TEXT("eight shots and still standing"); return false; }
			if (Now - S->T >= 0.25) { Shooter->SpallFireAtPlayer(); ++S->Shots; S->T = Now; }
			Why = TEXT("shooting");
			return false;
		default:  // the respawn: a new pawn, alive, full health
			if (!Victim || Victim == S->Victim.Get() || Victim->bDead) { Why = TEXT("waiting for the respawn"); return false; }
			return true;
		}
	},
	[this, S](const FWorlds& W)
	{
		AddInfo(FString::Printf(TEXT("first hit left %.4f; dead after %d shots"), S->FirstHealth, S->Shots));
		TestEqual(TEXT("the first bullet through two drywall sheets: 100 - 35 x 0.85 x 0.85"), S->FirstHealth, 100.f - 35.f * 0.85f * 0.85f, 0.01f);
		TestEqual(TEXT("four shots: the rest through the first one's hole"), S->Shots, 4);
		const APlayerController* VictimController = ServerControllerOf(W, 1);
		const APlayerController* ShooterController = ServerControllerOf(W, 0);
		const ASpallTestPawn* Fresh = VictimController ? Cast<ASpallTestPawn>(VictimController->GetPawn()) : nullptr;
		TestTrue(TEXT("respawned at full health"), Fresh && FMath::IsNearlyEqual(Fresh->Health, 100.f) && !Fresh->bDead);
		const ASpallTestPlayerState* VictimState = VictimController ? VictimController->GetPlayerState<ASpallTestPlayerState>() : nullptr;
		const ASpallTestPlayerState* ShooterState = ShooterController ? ShooterController->GetPlayerState<ASpallTestPlayerState>() : nullptr;
		TestTrue(TEXT("one death for the victim"), VictimState && VictimState->Deaths == 1);
		TestTrue(TEXT("one kill for the shooter"), ShooterState && ShooterState->Kills == 1);
	}, 60.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetRateLimitHolds, "Spall.Host.Net.RateLimitHolds", SpallNetPlay::Flags)
bool FSpallNetRateLimitHolds::RunTest(const FString&)
{
	// Sixty reports in one frame against a bucket of MaxReportsPerSecond: about that many land, the rest are rejected and
	// undone on the shooter, and the machines still agree.
	struct FShared { int32 Id = 0; double Start = 0.0; };
	const TSharedRef<FShared> S = MakeShared<FShared>();
	constexpr int32 Sent = 60;
	Run(this, [this, S](const FWorlds& W)
	{
		S->Id = StudWallId(W.Server);
		if (!TestNotEqual(TEXT("the showcase has its stud wall"), S->Id, 0)) { return; }
		S->Start = FPlatformTime::Seconds();
		for (int32 i = 0; i < Sent; ++i) { PlayerHit(W.Clients[0], Point(S->Id, 60 + (i % 10) * 50, 60 + (i / 10) * 80, ESpallStimulus::Low, 0)); }
	},
	[S](const FWorlds& W, FString& Why)
	{
		const USpallReporterComponent* R = LocalReporter(W.Clients[0]);
		int32 Accepted = 0;
		for (const USpallReporterComponent* SR : ServerReporters(W.Server)) { Accepted += SR->NumAccepted; }
		if (Accepted + R->NumRejected < Sent) { Why = FString::Printf(TEXT("%d accepted + %d rejected of %d"), Accepted, R->NumRejected, Sent); return false; }
		return Agree(W, Why);
	},
	[this, S](const FWorlds& W)
	{
		const int32 Rate = GetDefault<USpallSettings>()->MaxReportsPerSecond;
		int32 Accepted = 0;
		for (const USpallReporterComponent* SR : ServerReporters(W.Server)) { Accepted += SR->NumAccepted; }
		const int32 Rejected = LocalReporter(W.Clients[0])->NumRejected;
		AddInfo(FString::Printf(TEXT("%d accepted, %d rejected (bucket %d a second)"), Accepted, Rejected, Rate));
		TestEqual(TEXT("every report answered once"), Accepted + Rejected, Sent);
		TestTrue(TEXT("the bucket's worth landed"), Accepted >= Rate);
		TestTrue(TEXT("and not much more (refill while they arrived)"), Accepted <= Rate + 5);
		FString Why;
		TestTrue(TEXT("every client equals the server"), Agree(W, Why));
	});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetCompactionBoundsTheLog, "Spall.Host.Net.CompactionBoundsTheLog", SpallNetPlay::Flags)
bool FSpallNetCompactionBoundsTheLog::RunTest(const FString&)
{
	// Sixty server hits on one panel: past CompactAfterEvents the server folds them into one snapshot, and the clients
	// (who may see the events, the snapshot, or both) end identical.
	struct FShared { int32 Id = 0; };
	const TSharedRef<FShared> S = MakeShared<FShared>();
	Run(this, [this, S](const FWorlds& W)
	{
		S->Id = StudWallId(W.Server);
		if (!TestNotEqual(TEXT("the showcase has its stud wall"), S->Id, 0)) { return; }
		for (int32 i = 0; i < 60; ++i) { PlayerHit(W.Server, Point(S->Id, 40 + (i % 12) * 45, 40 + (i / 12) * 110, ESpallStimulus::Medium, uint8(i * 4))); }
	},
	[S](const FWorlds& W, FString& Why)
	{
		const int32 Items = ASpallNetState::Get(W.Server)->NumItemsFor(S->Id);
		if (Items > GetDefault<USpallSettings>()->CompactAfterEvents) { Why = FString::Printf(TEXT("%d items, not compacted yet"), Items); return false; }
		for (const UWorld* C : W.Clients)
		{
			if (ASpallNetState::Get(C)->NumItemsFor(S->Id) != Items) { Why = TEXT("a client's copy of the log is not compacted yet"); return false; }
		}
		return Agree(W, Why);
	},
	[this, S](const FWorlds& W)
	{
		const ASpallNetState* Net = ASpallNetState::Get(W.Server);
		TestEqual(TEXT("one snapshot holds the panel"), Net->NumSnapshotsFor(S->Id), 1);
		TestEqual(TEXT("and nothing else"), Net->NumItemsFor(S->Id), 1);
		for (int32 c = 0; c < 2; ++c)
		{
			TestEqual(*FString::Printf(TEXT("client %d's copy of the log is as short"), c), ASpallNetState::Get(W.Clients[c])->NumItemsFor(S->Id), 1);
		}
		FString Why;
		TestTrue(TEXT("every client equals the server"), Agree(W, Why));
	});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallNetHashMismatchTriggersSnapshot, "Spall.Host.Net.HashMismatchTriggersSnapshot", SpallNetPlay::Flags)
bool FSpallNetHashMismatchTriggersSnapshot::RunTest(const FString&)
{
	// The clients nudge their confirmed state after each event (spall.net.DebugPerturbClient): the hash check notices,
	// they ask for a snapshot, and the snapshot puts them back in step.
	struct FShared { int32 Id = 0; };
	const TSharedRef<FShared> S = MakeShared<FShared>();
	Run(this, [this, S](const FWorlds& W)
	{
		S->Id = StudWallId(W.Server);
		if (!TestNotEqual(TEXT("the showcase has its stud wall"), S->Id, 0)) { return; }
		IConsoleManager::Get().FindConsoleVariable(TEXT("spall.net.DebugPerturbClient"))->Set(1, ECVF_SetByCode);
		PlayerHit(W.Server, Point(S->Id, 300, 300, ESpallStimulus::High));
	},
	[S](const FWorlds& W, FString& Why)
	{
		for (const UWorld* C : W.Clients)
		{
			if (ASpallNetState::Get(C)->NumSnapshotsApplied < 1) { Why = TEXT("a client has not had its snapshot"); return false; }
		}
		return Agree(W, Why);
	},
	[this, S](const FWorlds& W)
	{
		IConsoleManager::Get().FindConsoleVariable(TEXT("spall.net.DebugPerturbClient"))->Set(0, ECVF_SetByCode);
		// Both drifted; whichever noticed first asked, and that one snapshot may put the other right before its own check
		// runs - so at least one request, and every client applied a snapshot.
		int32 Requests = 0;
		for (int32 c = 0; c < 2; ++c)
		{
			const ASpallNetState* Net = ASpallNetState::Get(W.Clients[c]);
			Requests += Net->NumSnapshotRequests;
			TestTrue(*FString::Printf(TEXT("client %d applied a snapshot"), c), Net->NumSnapshotsApplied >= 1);
		}
		AddInfo(FString::Printf(TEXT("%d snapshot request(s) from the clients"), Requests));
		TestTrue(TEXT("a drifted client asked for a snapshot"), Requests >= 1);
		TestTrue(TEXT("the server's log now holds a snapshot of the panel"), ASpallNetState::Get(W.Server)->NumSnapshotsFor(S->Id) >= 1);
		FString Why;
		TestTrue(TEXT("every client equals the server again"), Agree(W, Why));
	});
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// B11: the user path end to end (tasks/optimization_plan.md B11). Everything is made the way a user makes it: a project
// stimulus in the settings; a cutter, a material and a preset from the Content Browser's factories, each copying a
// starter-library template and then changed; a panel placed in the editor level. Then a dedicated server and two
// clients: client 0 shoots the panel with the new stimulus, and every machine cuts exactly the new outline, the
// clients ask for debris in the material's chunk mesh and colours and choose the sound the event picks from its list,
// and both clients hash every panel as the server does.
// ---------------------------------------------------------------------------------------------------------------------

namespace SpallNetPlay
{
	/** A new asset from the create menu's factory (FactoryClassPath: the SpallEditor factories are not exported, and the
	 *  menu itself only knows them as UFactory), copying Template as the picker would, in a package nothing saves. */
	UObject* MakeThroughFactory(const TCHAR* FactoryClassPath, UClass* AssetClass, UObject* Template, const TCHAR* Name)
	{
		UClass* FactoryClass = FindObject<UClass>(nullptr, FactoryClassPath);
		if (!FactoryClass) { return nullptr; }
		UFactory* Factory = NewObject<UFactory>(GetTransientPackage(), FactoryClass);
		if (FObjectPropertyBase* TemplateProperty = CastField<FObjectPropertyBase>(FactoryClass->FindPropertyByName(TEXT("Template"))))
		{
			TemplateProperty->SetObjectPropertyValue_InContainer(Factory, Template);
		}
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/SpallUserPath/%s"), Name));
		return Factory->FactoryCreateNew(AssetClass, Package, FName(Name), RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn);
	}

	/** Leaves nothing behind for an unattended editor to ask about. */
	void Discard(UObject* Asset)
	{
		if (!Asset) { return; }
		Asset->ClearFlags(RF_Standalone | RF_Public);
		Asset->GetPackage()->SetDirtyFlag(false);
		Asset->MarkAsGarbage();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallUserMadeContentEndToEnd, "Spall.Editor.UserMadeContentWorksEndToEnd", SpallNetPlay::Flags)
bool FSpallUserMadeContentEndToEnd::RunTest(const FString&)
{
	USpallCutter* RectTemplate = LoadObject<USpallCutter>(nullptr, TEXT("/Spall/Cutters/SC_Spall_Rect.SC_Spall_Rect"));
	USpallMaterial* DrywallTemplate = LoadObject<USpallMaterial>(nullptr, TEXT("/Spall/Materials/PM_Spall_Drywall.PM_Spall_Drywall"));
	USpallPanelPreset* SheetTemplate = LoadObject<USpallPanelPreset>(nullptr, TEXT("/Spall/Presets/DA_Spall_Plywood.DA_Spall_Plywood"));
	USpallMaterial* Glass = LoadObject<USpallMaterial>(nullptr, TEXT("/Spall/Materials/PM_Spall_Glass.PM_Spall_Glass"));
	UStaticMesh* Shard = LoadObject<UStaticMesh>(nullptr, TEXT("/Spall/Meshes/SM_Spall_Chunk_Shard0.SM_Spall_Chunk_Shard0"));
	if (!TestTrue(TEXT("the starter library's templates, a chunk mesh and sounds to borrow"), RectTemplate && DrywallTemplate && SheetTemplate && Glass && Shard)) { return false; }

	// 1. A project stimulus (Project Settings > Spall > Stimuli): Breacher, answered like Full, clients may report it.
	const TArray<FSpallStimulusDef> OldList = SetStimuli({Stim(TEXT("Breacher"), ESpallStimulus::Full)});
	const ESpallStimulus Breacher = ESpallStimulus(SpallStimuli::NumBuiltIn);

	// 2. A cutter: New > Spall Cutter from the Rect template, then redrawn as a plus.
	USpallCutter* Plus = Cast<USpallCutter>(MakeThroughFactory(TEXT("/Script/SpallEditor.SpallCutterFactory"), USpallCutter::StaticClass(), RectTemplate, TEXT("SC_UserPlus")));
	if (!TestNotNull(TEXT("the cutter factory made a cutter"), Plus)) { RestoreStimuli(OldList); return false; }
	TestTrue(TEXT("... starting as the Rect template's square"), Plus->Points == RectTemplate->Points);
	Plus->Points = {{1000, -350}, {1000, 350}, {350, 350}, {350, 1000}, {-350, 1000}, {-350, 350}, {-1000, 350}, {-1000, -350},
		{-350, -350}, {-350, -1000}, {350, -1000}, {350, -350}};
	TestEqual(TEXT("the plus is a usable outline"), Plus->Problems().Num(), 0);

	// 3. A material: New > Spall Material from the drywall template, with a Breacher row cutting the plus, 10 cm, and its
	// own chunk mesh, colours and sounds.
	USpallMaterial* Plaster = Cast<USpallMaterial>(MakeThroughFactory(TEXT("/Script/SpallEditor.SpallMaterialFactory"), USpallMaterial::StaticClass(), DrywallTemplate, TEXT("PM_UserPlaster")));
	if (!TestNotNull(TEXT("the material factory made a material"), Plaster)) { RestoreStimuli(OldList); return false; }
	FSpallProjectResponse Row;
	Row.Stimulus = TEXT("Breacher");
	Row.Response = Plaster->Responses[int32(ESpallStimulus::Full)];
	Row.Response.Kind = ESpallResponseKind::Cut;
	Row.Response.Shape = ESpallCutterShape::Custom;
	Row.Response.Cutter = Plus;
	Row.Response.MinSizeCm = Row.Response.MaxSizeCm = 10.f;
	Row.Response.Aspect = 1.f;
	Row.Response.bBreaksSupports = false;
	Row.Response.Jaggedness = 0.f;
	Plaster->ProjectResponses = {Row};
	Plaster->ChunkMeshes = {Shard};
	Plaster->DebrisColor = FLinearColor(0.85f, 0.2f, 0.15f, 1.f);
	Plaster->DustColor = FLinearColor(0.3f, 0.8f, 0.3f, 0.4f);
	Plaster->HitSounds = Glass->HitSounds;
	Plaster->BreakSounds = Glass->BreakSounds;
	TestEqual(TEXT("the material has no problems"), Plaster->Problems().Num(), 0);

	// 4. A preset: New > Spall Panel Preset from the plywood sheet, its sheet now the new material.
	USpallPanelPreset* Wall = Cast<USpallPanelPreset>(MakeThroughFactory(TEXT("/Script/SpallEditor.SpallPanelPresetFactory"), USpallPanelPreset::StaticClass(), SheetTemplate, TEXT("DA_UserWall")));
	if (!TestTrue(TEXT("the preset factory made a one-sheet preset"), Wall && Wall->Layers.Num() == 1)) { RestoreStimuli(OldList); return false; }
	Wall->Layers[0].Material = Plaster;
	Wall->Layers[0].ThicknessCm = 1.25f;
	TestEqual(TEXT("the preset has no problems"), Wall->Problems().Num(), 0);

	struct FShared { int32 Id = 0; FSpallEvent Shot; TWeakObjectPtr<ASpallPanel> Placed; int32 Bursts[2] = {0, 0}; };
	const TSharedRef<FShared> S = MakeShared<FShared>();
	Run(this, [this, S, Breacher](const FWorlds& W)
	{
		ASpallPanel* OnServer = PanelOf(W.Server, S->Id);
		if (!TestNotNull(TEXT("the placed panel is in the server's world"), OnServer)) { return; }
		for (UWorld* Client : W.Clients) { TestNotNull(TEXT("... and in each client's"), PanelOf(Client, S->Id)); }
		const uint32 ServerHash = ASpallNetState::Get(W.Server)->ContentHash;
		TestEqual(TEXT("the server sends the new list's hash and the level's cutters"), ServerHash, HashCombineFast(SpallStimuli::ListHash(), SpallCutters::InPlayHash(W.Server)));
		TestNotEqual(TEXT("... the plus among them"), SpallCutters::InPlayHash(W.Server), SpallCutters::InPlayHash(nullptr));
		for (UWorld* Client : W.Clients)
		{
			const ASpallNetState* Net = ASpallNetState::Get(Client);
			TestTrue(TEXT("each client has the same content and found no mismatch"), Net && Net->ContentHash == ServerHash && Net->NumContentMismatches == 0);
		}
		for (int32 c = 0; c < 2; ++c) { if (USpallDebrisSubsystem* Debris = W.Clients[c]->GetSubsystem<USpallDebrisSubsystem>()) { S->Bursts[c] = Debris->NumBurstsRequested; } }
		// 6. Client 0 shoots the middle of the panel with Breacher: shown at once, reported, accepted.
		S->Shot = Point(S->Id, 200, 250, Breacher, 128);
		PlayerHit(W.Clients[0], S->Shot);
		ASpallPanel* Mine = PanelOf(W.Clients[0], S->Id);
		if (TestNotNull(TEXT("client 0's panel"), Mine))
		{
			Mine->WaitForWork();
			TestEqual(TEXT("client 0 shows its Breacher shot at once"), Mine->PendingCount(), 1);
		}
	},
	[S](const FWorlds& W, FString& Why)
	{
		if (ASpallNetState::Get(W.Server)->NumItemsFor(S->Id) < 1) { Why = TEXT("the server has not logged the shot yet"); return false; }
		return Agree(W, Why);
	},
	[this, S, Plus, Plaster, Shard](const FWorlds& W)
	{
		TestEqual(TEXT("the server logged the client's shot"), ASpallNetState::Get(W.Server)->NumItemsFor(S->Id), 1);
		TestEqual(TEXT("... and refused nothing"), LocalReporter(W.Clients[0])->NumRejected, 0);
		// The expected hole: the plus the Breacher row and the event make, through the same request builder the panel uses.
		const Spall::Geo::FCutRequest Q = SpallCuts::PointRequest(Plaster->ProjectResponses[0].Response, Plus->GetOutline(), Plus->bJagged,
			Spall::Geo::FPoint{S->Shot.Pos.X * 50, S->Shot.Pos.Y * 50}, S->Shot.Size, S->Shot.Dir, S->Shot.Seed());
		const int64 Want = Spall::Geo::Area(Spall::Geo::MakeCutter(Q));
		TestTrue(*FString::Printf(TEXT("a 10 cm plus is 20 cm across: %.1f cm2 (a 20 cm square less four 6.5 cm corners: 231 cm2)"), double(Want) / 1e4), FMath::Abs(double(Want) / 1e4 - 231.0) < 1.0);
		for (UWorld* World : {W.Server, W.Clients[0], W.Clients[1]})
		{
			const ASpallPanel* Panel = PanelOf(World, S->Id);
			TestEqual(*FString::Printf(TEXT("%s: the sheet lost exactly the plus"), World == W.Server ? TEXT("server") : TEXT("a client")),
				Spall::Geo::Area(Panel->GetSheetPristine(0)) - Spall::Geo::Area(Panel->GetSheetState(0)), Want);
		}
		// Debris and sound on both clients (a dedicated server makes neither): the material's chunk mesh and colours, and
		// the hit sound the event's seed picks from the material's list.
		const FName Sound = Plaster->HitSounds[USpallDebrisSubsystem::PickSound(Plaster->HitSounds.Num(), S->Shot)]->GetFName();
		for (int32 c = 0; c < 2; ++c)
		{
			const USpallDebrisSubsystem* Debris = W.Clients[c]->GetSubsystem<USpallDebrisSubsystem>();
			if (!TestNotNull(TEXT("a client's debris subsystem"), Debris)) { continue; }
			const FSpallDebrisRequest& R = Debris->LastRequest;
			TestTrue(*FString::Printf(TEXT("client %d asked for a burst"), c), Debris->NumBurstsRequested > S->Bursts[c] && R.ChunkCount > 0);
			TestTrue(*FString::Printf(TEXT("client %d: in the material's chunk mesh, every chunk"), c),
				R.Meshes.Num() == 1 && R.Meshes[0] == Shard && !R.MeshIndices.ContainsByPredicate([](int32 i) { return i != 0; }));
			TestEqual(*FString::Printf(TEXT("client %d: the material's chunk colour"), c), R.ChunkColor, Plaster->DebrisColor);
			TestEqual(*FString::Printf(TEXT("client %d: the material's dust"), c), R.DustColor, Plaster->DustColor);
			TestEqual(*FString::Printf(TEXT("client %d: the hit sound the event picks from the material's list"), c), Debris->LastSound, Sound);
		}
	}, 60.0,
	[S, Wall](UWorld* Editor)
	{
		// 5. Placed in the editor level as a dropped preset is (a fresh panel id), before the session copies the level.
		FActorSpawnParameters Params;
		Params.bDeferConstruction = true;
		const FTransform At(FRotator::ZeroRotator, FVector(0.0, -2500.0, 0.0));
		ASpallPanel* Panel = Editor->SpawnActor<ASpallPanel>(ASpallPanel::StaticClass(), At, Params);
		if (!Panel) { return; }
		Panel->WidthCm = 200.f;
		Panel->HeightCm = 250.f;
		Panel->Preset = Wall;
		Panel->FinishSpawning(At);
		S->Id = Panel->PanelId;
		S->Placed = Panel;
	});
	RestoreStimuli(OldList);
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([S, Plus, Plaster, Wall]()
	{
		if (ASpallPanel* Panel = S->Placed.Get())
		{
			UWorld* Editor = Panel->GetWorld();
			Panel->Destroy();
			if (Editor) { Editor->GetOutermost()->SetDirtyFlag(false); }
		}
		for (UObject* Asset : {static_cast<UObject*>(Wall), static_cast<UObject*>(Plaster), static_cast<UObject*>(Plus)}) { Discard(Asset); }
		return true;
	}));
	return true;
}

#endif
