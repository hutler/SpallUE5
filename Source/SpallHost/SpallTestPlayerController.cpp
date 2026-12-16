#include "SpallTestPlayerController.h"

#include "Components/InputComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "SpallGameplayLibrary.h"
#include "SpallMaterial.h"
#include "SpallNet.h"
#include "SpallPanel.h"
#include "SpallPanelPreset.h"
#include "SpallSession.h"
#include "SpallSubsystem.h"
#include "SpallCombat.h"
#include "SpallTestPawn.h"

DEFINE_LOG_CATEGORY_STATIC(LogSpallDemo, Log, All);

namespace
{
	struct FDemoMap
	{
		const TCHAR* Package;
		const TCHAR* Label;
		const TCHAR* Note;
	};
	const FDemoMap DemoMaps[] = {
		{TEXT("/Game/Maps/L_Showcase"), TEXT("Test range"), TEXT("seven panels, five materials")},
		{TEXT("/Game/Maps/L_PoC"), TEXT("Proof of concept"), TEXT("the walls the owner played")},
	};

	const TCHAR* StimulusName(ESpallStimulus S)
	{
		static const TCHAR* Names[] = {TEXT("Low"), TEXT("Medium"), TEXT("High"), TEXT("Full")};
		return int32(S) < UE_ARRAY_COUNT(Names) ? Names[int32(S)] : TEXT("?");
	}

}

ASpallTestPlayerController::ASpallTestPlayerController()
{
	Reporter = CreateDefaultSubobject<USpallReporterComponent>(TEXT("SpallReporter"));
}

USpallSessionSubsystem* ASpallTestPlayerController::Sessions() const
{
	const UGameInstance* GI = GetGameInstance();
	return GI ? GI->GetSubsystem<USpallSessionSubsystem>() : nullptr;
}

bool ASpallTestPlayerController::CanShowScreens() const
{
	// Not under automation (the PIE tests drive the pawn, and run with a null RHI), not without a viewport.
	return IsLocalController() && !GIsAutomationTesting && FApp::CanEverRender() && GetWorld() && GetWorld()->GetGameViewport();
}

void ASpallTestPlayerController::BeginPlay()
{
	Super::BeginPlay();
	if (!CanShowScreens()) { return; }
	FString Map;
	if (FParse::Value(FCommandLine::Get(), TEXT("SpallMap="), Map)) { MapChoice = Map.Contains(TEXT("PoC")) ? 1 : 0; }
	if (GetNetMode() == NM_Standalone) { OpenLobby(); }  // the game starts in the lobby
	else { ApplyInputMode(); }  // a hosted or joined map: the lobby's click-to-capture mode must not carry over
}

void ASpallTestPlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();
	InputComponent->BindKey(EKeys::M, IE_Pressed, this, &ASpallTestPlayerController::SpallLobby);
}

void ASpallTestPlayerController::OpenLobby()
{
	if (!CanShowScreens()) { return; }
	if (bLobbyOpen) { return; }
	bLobbyOpen = true;
	UE_LOG(LogSpallDemo, Display, TEXT("Spall demo: lobby open (%s)"), Sessions() ? *Sessions()->GetServiceLabel() : TEXT("offline"));
	ApplyInputMode();
}

void ASpallTestPlayerController::CloseLobby()
{
	bLobbyOpen = false;
	ApplyInputMode();
}

void ASpallTestPlayerController::ApplyInputMode()
{
	if (bLobbyOpen)
	{
		// GameAndUI releases the viewport's permanent mouse capture; M restores game input.
		FInputModeGameAndUI Mode;
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		Mode.SetHideCursorDuringCapture(false);
		SetInputMode(Mode);
		SetShowMouseCursor(true);
	}
	else
	{
		SetInputMode(FInputModeGameOnly());
		SetShowMouseCursor(false);
	}
}

void ASpallTestPlayerController::EnforceInputMode()
{
	// Compared with the viewport itself, never with a remembered flag: the game
	// viewport outlives the map, so the lobby's capture-on-click mode survives hosting and joining, and the new
	// controller would never undo it - the owner's playtest (2026-10-23): the camera turned only with a button held.
	const UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr;
	if (!Viewport || !CanShowScreens()) { return; }
	const bool bPage = bLobbyOpen;
	const bool bViewportOnPage = Viewport->GetMouseCaptureMode() == EMouseCaptureMode::CaptureDuringMouseDown;
	if (bPage == bViewportOnPage && bPage == bShowMouseCursor) { return; }
	ApplyInputMode();
}

void ASpallTestPlayerController::SpallLobby()
{
	if (bLobbyOpen) { CloseLobby(); }
	else { OpenLobby(); }
}

TArray<FString> ASpallTestPlayerController::LobbyLines() const
{
	TArray<FString> Lines;
	if (!bLobbyOpen) { return Lines; }
	Lines.Add(TEXT("M  Play / close   |   Console (~) for sessions"));
	Lines.Add(TEXT("SpallHost L_Showcase   |   SpallHost L_PoC   |   SpallLeave"));
	Lines.Add(TEXT("SpallFind   |   SpallJoin <index>   |   SpallInvite"));
	if (const USpallSessionSubsystem* S = Sessions())
	{
		Lines.Add(S->GetServiceLabel() + TEXT("   ") + S->GetStatus());
		for (int32 i = 0; i < FMath::Min(8, S->GetResultCount()); ++i)
		{
			FString Host, Players, Ping;
			S->DescribeResult(i, Host, Players, Ping);
			Lines.Add(FString::Printf(TEXT("[%d] %s    %s    %s"), i, *Host, *Players, *Ping));
		}
	}
	return Lines;
}

// --- Commands --------------------------------------------------------------------------------------------------------

namespace
{
	/** The lowest-id panel whose preset is DA_Spall_<Preset>. */
	ASpallPanel* PanelWithPreset(const UObject* WorldContext, const FString& Preset)
	{
		const USpallSubsystem* Spall = USpallSubsystem::Get(WorldContext);
		const FString Wanted = TEXT("DA_Spall_") + Preset;
		ASpallPanel* Found = nullptr;
		for (ASpallPanel* Panel : Spall ? Spall->GetPanels() : TArray<ASpallPanel*>())
		{
			if (Panel->Preset && Panel->Preset->GetName() == Wanted && (!Found || Panel->PanelId < Found->PanelId)) { Found = Panel; }
		}
		return Found;
	}
}

void ASpallTestPlayerController::SpallHost(const FString& Map)
{
	FString Package = DemoMaps[MapChoice].Package;
	for (const FDemoMap& M : DemoMaps)
	{
		if (!Map.IsEmpty() && FString(M.Package).EndsWith(Map)) { Package = M.Package; }
	}
	if (!Map.IsEmpty() && Map.StartsWith(TEXT("/"))) { Package = Map; }
	if (USpallSessionSubsystem* S = Sessions()) { S->Host(this, Package); }
}

void ASpallTestPlayerController::SpallFind()
{
	if (USpallSessionSubsystem* S = Sessions()) { S->Find(this); }
}

void ASpallTestPlayerController::SpallJoin(int32 Index)
{
	if (USpallSessionSubsystem* S = Sessions()) { S->Join(this, Index); }
}

void ASpallTestPlayerController::SpallLeave()
{
	if (USpallSessionSubsystem* S = Sessions()) { S->Leave(this); }
}

void ASpallTestPlayerController::SpallInvite()
{
	if (USpallSessionSubsystem* S = Sessions()) { S->Invite(this); }
}

void ASpallTestPlayerController::SpallFireAt(const FString& Preset, int32 U2, int32 V2, int32 Stimulus)
{
	USpallSubsystem* Spall = USpallSubsystem::Get(this);
	ASpallPanel* Target = PanelWithPreset(this, Preset);
	if (!Spall || !Target)
	{
		UE_LOG(LogSpallDemo, Warning, TEXT("SpallFireAt: no panel with preset DA_Spall_%s"), *Preset);
		return;
	}
	FSpallEvent E;
	E.PanelId = Target->PanelId;
	E.Type = ESpallEventType::Point;
	E.Stimulus = ESpallStimulus(FMath::Clamp(Stimulus, 0, 3));
	E.Pos = FIntPoint(U2, V2);
	E.Size = 128;
	E.Dir = uint8((U2 * 7 + V2 * 3) & 0xff);
	const bool bSent = Spall->SubmitEvent(E, this, false);
	UE_LOG(LogSpallDemo, Display, TEXT("SpallFireAt: panel %d (%s) at %d,%d %s: %s"), E.PanelId, *Preset, U2, V2, StimulusName(E.Stimulus),
		bSent ? TEXT("sent") : TEXT("refused"));
}

void ASpallTestPlayerController::SpallStandOn(const FString& Preset)
{
	const ASpallPanel* Panel = PanelWithPreset(this, Preset);
	APawn* Legs = GetPawn();
	if (!Panel || !Legs) { return; }
	const FVector Centre = Panel->PanelUVToWorld(FIntPoint(FMath::RoundToInt(Panel->WidthCm), FMath::RoundToInt(Panel->HeightCm)), 0.f);
	Legs->TeleportTo(Centre + FVector(0.0, 0.0, 100.0), Legs->GetActorRotation());
	UE_LOG(LogSpallDemo, Display, TEXT("SpallStandOn: %s dropped onto panel %d"), *Legs->GetName(), Panel->PanelId);
}

void ASpallTestPlayerController::SpallLookAt(const FString& Preset)
{
	const ASpallPanel* Panel = PanelWithPreset(this, Preset);
	if (!Panel || !GetPawn()) { return; }
	const FVector Centre = Panel->PanelUVToWorld(FIntPoint(FMath::RoundToInt(Panel->WidthCm), FMath::RoundToInt(Panel->HeightCm)), 0.f);
	SetControlRotation((Centre - GetPawn()->GetPawnViewLocation()).Rotation());
}

void ASpallTestPlayerController::SpallInputState()
{
	const UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr;
	const EMouseCaptureMode Mode = Viewport ? Viewport->GetMouseCaptureMode() : EMouseCaptureMode::NoCapture;
	UE_LOG(LogSpallDemo, Display, TEXT("SPALL_INPUT capture=%s cursor=%d lobby=%d"),
		*StaticEnum<EMouseCaptureMode>()->GetNameStringByValue(int64(Mode)), bShowMouseCursor ? 1 : 0,
		bLobbyOpen ? 1 : 0);
}

void ASpallTestPlayerController::SpallStage(int32 Slot)
{
	Server_Stage(Slot);
}

void ASpallTestPlayerController::Server_Stage_Implementation(int32 Slot)
{
	const ASpallPanel* Wall = PanelWithPreset(this, TEXT("StudWall"));
	APawn* Legs = GetPawn();
	if (!Wall || !Legs) { return; }
	// U = 50 cm (between the studs at 30 and 70 cm), at eye height: a level line through two drywall sheets only.
	const FVector Front = Wall->PanelUVToWorld(FIntPoint(100, 304), 0.f);
	const FVector Ground = Wall->PanelUVToWorld(FIntPoint(100, 0), 0.f);
	const FVector Normal = Wall->PanelNormal();
	const double Thickness = Wall->GetTotalThicknessCm();
	FVector At = Slot == 0 ? Front + Normal * 300.0 : Front - Normal * (Thickness + 100.0);
	At.Z = Ground.Z + 92.0;  // the capsule's centre, standing on the ground
	const FRotator Facing = (Slot == 0 ? -Normal : Normal).Rotation();
	Legs->TeleportTo(At, FRotator(0.0, Facing.Yaw, 0.0));
	ClientSetRotation(FRotator(0.0, Facing.Yaw, 0.0));
	UE_LOG(LogSpallDemo, Display, TEXT("SpallStage: %s at slot %d"), *Legs->GetName(), Slot);
}

ASpallTestPawn* ASpallTestPlayerController::NearestOtherPlayer() const
{
	const APawn* Me = GetPawn();
	if (!Me) { return nullptr; }
	ASpallTestPawn* Nearest = nullptr;
	for (TActorIterator<ASpallTestPawn> It(GetWorld()); It; ++It)
	{
		if (*It == Me || It->bDead) { continue; }
		if (!Nearest || FVector::Dist(It->GetActorLocation(), Me->GetActorLocation()) < FVector::Dist(Nearest->GetActorLocation(), Me->GetActorLocation())) { Nearest = *It; }
	}
	return Nearest;
}

void ASpallTestPlayerController::SpallFireAtPlayer()
{
	ASpallTestPawn* Me = Cast<ASpallTestPawn>(GetPawn());
	const ASpallTestPawn* Nearest = NearestOtherPlayer();
	if (!Me || !Nearest) { UE_LOG(LogSpallDemo, Warning, TEXT("SpallFireAtPlayer: nobody to shoot")); return; }
	SetControlRotation((Nearest->GetActorLocation() + FVector(0.0, 0.0, 30.0) - Me->GetPawnViewLocation()).Rotation());
	Me->Fire(ESpallStimulus::High);
	UE_LOG(LogSpallDemo, Display, TEXT("SpallFireAtPlayer: %s"), *Me->LastAction);
}

void ASpallTestPlayerController::SpallLookAtPlayer()
{
	const APawn* Me = GetPawn();
	const ASpallTestPawn* Nearest = NearestOtherPlayer();
	if (!Me || !Nearest) { UE_LOG(LogSpallDemo, Warning, TEXT("SpallLookAtPlayer: nobody to look at")); return; }
	SetControlRotation((Nearest->GetActorLocation() + FVector(0.0, 0.0, 30.0) - Me->GetPawnViewLocation()).Rotation());
	UE_LOG(LogSpallDemo, Display, TEXT("SpallLookAtPlayer: %s"), *Nearest->GetName());
}

void ASpallTestPlayerController::SpallStatus()
{
	const ASpallTestPawn* Me = Cast<ASpallTestPawn>(GetPawn());
	const ASpallTestPlayerState* PS = GetPlayerState<ASpallTestPlayerState>();
	int32 Others = 0;
	for (TActorIterator<ASpallTestPawn> It(GetWorld()); It; ++It)
	{
		if (*It != Me && !It->bDead && It->Body && It->Body->IsVisible() && !It->IsHidden()) { ++Others; }
	}
	UE_LOG(LogSpallDemo, Display, TEXT("SPALL_STATUS health=%.2f dead=%d kills=%d deaths=%d others=%d tracers=%d"), Me ? Me->Health : -1.f,
		Me && Me->bDead ? 1 : 0, PS ? PS->Kills : -1, PS ? PS->Deaths : -1, Others, ASpallTracer::NumSpawned);
}

void ASpallTestPlayerController::Client_KillFeed_Implementation(const FString& Line)
{
	UE_LOG(LogSpallDemo, Display, TEXT("SPALL_FEED %s"), *Line);
	ClientMessage(Line);
}

void ASpallTestPlayerController::SpallHashes()
{
	const USpallSubsystem* Spall = USpallSubsystem::Get(this);
	if (!Spall) { return; }
	TArray<ASpallPanel*> Panels = Spall->GetPanels();
	Panels.Sort([](const ASpallPanel& A, const ASpallPanel& B) { return A.PanelId < B.PanelId; });
	for (const ASpallPanel* Panel : Panels)
	{
		UE_LOG(LogSpallDemo, Display, TEXT("SPALL_HASH %d %016llx pending=%d busy=%d"), Panel->PanelId, (unsigned long long)Panel->GetConfirmedHash(),
			Panel->PendingCount(), Panel->HasPendingWork() ? 1 : 0);
	}
	const ASpallNetState* Net = ASpallNetState::Get(GetWorld());
	UE_LOG(LogSpallDemo, Display, TEXT("SPALL_HASHES %d %d %s rejected=%d"), Panels.Num(), Net ? Net->Log.Items.Num() : -1,
		GetNetMode() == NM_Client ? TEXT("client") : GetNetMode() == NM_Standalone ? TEXT("standalone") : TEXT("server"), Reporter ? Reporter->NumRejected : 0);
}

// --- Every frame -----------------------------------------------------------------------------------------------------

void ASpallTestPlayerController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);
	if (!IsLocalController()) { return; }

	if (!bAutoOnlineDone && GetNetMode() == NM_Standalone && GetPawn())
	{
		bAutoOnlineDone = true;
		if (FParse::Param(FCommandLine::Get(), TEXT("SpallAutoHost"))) { SpallHost(); }
		else if (FParse::Param(FCommandLine::Get(), TEXT("SpallAutoFind"))) { SpallFind(); bAutoJoinPending = true; }
	}
	if (bAutoJoinPending && Sessions() && !Sessions()->IsBusy())
	{
		bAutoJoinPending = false;
		if (Sessions()->GetResultCount() > 0) { SpallJoin(0); }
	}

	EnforceInputMode();
	PollDevCommands(DeltaTime);
}

void ASpallTestPlayerController::PollDevCommands(float DeltaTime)
{
#if !UE_BUILD_SHIPPING
	DevCommandPoll += DeltaTime;
	if (DevCommandPoll < 0.5f) { return; }
	DevCommandPoll = 0.f;
	// Two games started from one project share its Saved folder: each reads its own file.
	FString FileName;
	if (!FParse::Value(FCommandLine::Get(), TEXT("SpallDevCommands="), FileName)) { return; }
	if (FileName != FPaths::GetCleanFilename(FileName) || !FileName.StartsWith(TEXT("SpallDev_")) ||
		!FileName.EndsWith(TEXT(".txt")) || !FPaths::ValidatePath(FileName)) { return; }
	const FString File = FPaths::ProjectSavedDir() / FileName;
	TArray<FString> Lines;
	if (IFileManager::Get().FileExists(*File) && FFileHelper::LoadFileToStringArray(Lines, *File))
	{
		IFileManager::Get().Delete(*File);
		for (const FString& Line : Lines)
		{
			if (Line.TrimStartAndEnd().IsEmpty()) { continue; }
			UE_LOG(LogSpallDemo, Display, TEXT("Dev command: %s"), *Line);
			ConsoleCommand(Line);
		}
	}
#endif
}
