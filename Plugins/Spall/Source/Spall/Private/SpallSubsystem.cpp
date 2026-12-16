#include "SpallSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "SpallLog.h"
#include "SpallNet.h"
#include "SpallTileBox.h"
#include "Engine/StaticMesh.h"

bool ISpallEventRouter::HasAuthority(const UWorld& World) const
{
	return World.GetNetMode() != NM_Client;
}

void FSpallLocalRouter::SubmitHit(ASpallPanel& Panel, const FSpallEvent& Event, AController* Instigator)
{
	Panel.ApplyConfirmed(Event);
}

void FSpallLocalRouter::SubmitAuthoritative(ASpallPanel& Panel, const FSpallEvent& Event)
{
	Panel.ApplyConfirmed(Event);
}

USpallSubsystem* USpallSubsystem::Get(const UObject* WorldContext)
{
	UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull) : nullptr;
	return World ? World->GetSubsystem<USpallSubsystem>() : nullptr;
}

void USpallSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Router = MakeShared<FSpallLocalRouter>();
}

void USpallSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (InWorld.GetNetMode() == NM_Standalone) { return; }
	SetRouter(MakeShared<FSpallNetRouter>());
	if (InWorld.GetNetMode() != NM_Client && !NetState.IsValid())
	{
		FActorSpawnParameters Params;
		Params.Name = TEXT("SpallNetState");
		Params.ObjectFlags |= RF_Transient;
		InWorld.SpawnActor<ASpallNetState>(Params);  // registers itself in PostInitializeComponents
	}
	// Count the level's panels: in a cooked game they register at their own BeginPlay, after this (the registry would say 0).
	int32 InLevel = 0;
	for (TActorIterator<ASpallPanel> It(&InWorld); It; ++It) { ++InLevel; }
	UE_LOG(LogSpall, Log, TEXT("%s: the net router is in (%d panels in the level)"), InWorld.GetNetMode() == NM_Client ? TEXT("Client") : TEXT("Server"), InLevel);
}

ASpallNetState* USpallSubsystem::GetNetState() const
{
	return NetState.Get();
}

void USpallSubsystem::SetNetState(ASpallNetState* State)
{
	NetState = State;
}

void USpallSubsystem::Deinitialize()
{
	Panels.Reset();
	Router.Reset();
	Super::Deinitialize();
}

void USpallSubsystem::RegisterPanel(ASpallPanel* Panel)
{
	if (!Panel || Panel->PanelId == 0) { return; }
	// Drop a stale entry for this panel under an old id.
	for (auto It = Panels.CreateIterator(); It; ++It)
	{
		if (It.Value().Get() == Panel && It.Key() != Panel->PanelId) { It.RemoveCurrent(); }
		else if (!It.Value().IsValid()) { It.RemoveCurrent(); }
	}
	TWeakObjectPtr<ASpallPanel>& Slot = Panels.FindOrAdd(Panel->PanelId);
	if (Slot.IsValid() && Slot.Get() != Panel)
	{
		UE_LOG(LogSpall, Error, TEXT("Panel id %d is used by %s and %s; %s keeps it. Give the second panel a new id."),
			Panel->PanelId, *Slot->GetPathName(), *Panel->GetPathName(), *Slot->GetName());
		return;
	}
	Slot = Panel;
}

void USpallSubsystem::UnregisterPanel(ASpallPanel* Panel)
{
	if (!Panel) { return; }
	for (auto It = Panels.CreateIterator(); It; ++It)
	{
		if (It.Value().Get() == Panel || !It.Value().IsValid()) { It.RemoveCurrent(); }
	}
}

ASpallPanel* USpallSubsystem::FindPanel(int32 PanelId) const
{
	const TWeakObjectPtr<ASpallPanel>* Found = Panels.Find(PanelId);
	return Found ? Found->Get() : nullptr;
}

TArray<ASpallPanel*> USpallSubsystem::GetPanels() const
{
	TArray<ASpallPanel*> Out;
	for (const TPair<int32, TWeakObjectPtr<ASpallPanel>>& P : Panels)
	{
		if (ASpallPanel* Panel = P.Value.Get()) { Out.Add(Panel); }
	}
	return Out;
}

bool USpallSubsystem::SubmitEvent(const FSpallEvent& InEvent, AController* Instigator, bool bAuthoritative)
{
	// Only the back-face bit exists on the wire (FSpallEvent::NetSerialize): drop the rest here, so the event this
	// machine applies is the one every other machine receives.
	FSpallEvent Event = InEvent;
	Event.Flags &= 1;
	ASpallPanel* Panel = FindPanel(Event.PanelId);
	if (!Panel || !Router.IsValid()) { return false; }
	if (bAuthoritative)
	{
		if (!Router->HasAuthority(*GetWorld()))
		{
			UE_LOG(LogSpall, Warning, TEXT("A client tried to make an authoritative event (stimulus %d); explosions and melee are the server's."),
				int32(Event.Stimulus));
			return false;
		}
		Router->SubmitAuthoritative(*Panel, Event);
	}
	else
	{
		Router->SubmitHit(*Panel, Event, Instigator);
	}
	return true;
}

void USpallSubsystem::SetRouter(TSharedPtr<ISpallEventRouter> NewRouter)
{
	Router = NewRouter.IsValid() ? NewRouter : MakeShared<FSpallLocalRouter>();
}

void USpallSubsystem::NotifyApplied(ASpallPanel* Panel, const FSpallChange& Change)
{
	OnEventApplied.Broadcast(Panel, Change);
}

void USpallSubsystem::NotifyChanged(ASpallPanel* Panel, const FSpallChange& Change)
{
	OnPanelChanged.Broadcast(Panel, Change);
	for (const FSpallPiece& Piece : Change.Pieces)
	{
		if (Piece.bDropped) { OnPieceDropped.Broadcast(Panel, Piece); }
	}
}

UStaticMesh* USpallSubsystem::GetBoxMesh(double WidthCm, double HeightCm, double ThicknessCm, double UVScaleCm, double U0Cm, double V0Cm)
{
	const double PU = Spall::TileUVPhase(U0Cm, UVScaleCm), PV = Spall::TileUVPhase(V0Cm, UVScaleCm);
	const FString Key = FString::Printf(TEXT("%.2f %.2f %.3f %.2f %.4f %.4f"), WidthCm, HeightCm, ThicknessCm, UVScaleCm, PU, PV);
	TObjectPtr<UStaticMesh>& Mesh = BoxMeshes.FindOrAdd(Key);
	if (!Mesh) { Mesh = Spall::BuildTileBox(this, WidthCm, HeightCm, ThicknessCm, UVScaleCm, U0Cm, V0Cm); }
	return Mesh;
}
