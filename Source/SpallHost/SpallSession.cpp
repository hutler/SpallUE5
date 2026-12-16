#include "SpallSession.h"

#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "GameMapsSettings.h"
#include "Interfaces/OnlineExternalUIInterface.h"
#include "Kismet/GameplayStatics.h"
#include "Online/OnlineSessionNames.h"
#include "OnlineSubsystem.h"
#include "OnlineSubsystemUtils.h"

#if SPALL_WITH_STEAMWORKS
THIRD_PARTY_INCLUDES_START
#include "steam/steam_api.h"
THIRD_PARTY_INCLUDES_END
#endif

DEFINE_LOG_CATEGORY_STATIC(LogSpallSession, Log, All);

const FName USpallSessionSubsystem::SessionKey(TEXT("SPALLDEMO"));
const FString USpallSessionSubsystem::SessionValue(TEXT("Spall"));

namespace
{
	constexpr int32 MaxPlayers = 4;
}

USpallGameInstance::USpallGameInstance(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// The demo does not use voice chat or talking status callbacks.
	bEnableTalkingStatusDelegate = false;
	bAutoJoinSessionOnAcceptedUserInviteReceived = true;
	bAutoTravelOnAcceptedUserInviteReceived = true;
}

void USpallSessionSubsystem::Deinitialize()
{
	ClearDelegates();
	Super::Deinitialize();
}

IOnlineSessionPtr USpallSessionSubsystem::GetSessionInterface() const
{
	return Online::GetSessionInterface(GetWorld());
}

int32 USpallSessionSubsystem::LocalUserOf(const APlayerController* Controller) const
{
	const ULocalPlayer* LocalPlayer = Controller ? Controller->GetLocalPlayer() : nullptr;
	return LocalPlayer ? LocalPlayer->GetControllerId() : 0;
}

void USpallSessionSubsystem::ClearDelegates()
{
	if (const IOnlineSessionPtr Sessions = GetSessionInterface())
	{
		Sessions->ClearOnCreateSessionCompleteDelegate_Handle(CreateHandle);
		Sessions->ClearOnFindSessionsCompleteDelegate_Handle(FindHandle);
		Sessions->ClearOnJoinSessionCompleteDelegate_Handle(JoinHandle);
	}
	bBusy = false;
}

FString USpallSessionSubsystem::GetServiceLabel() const
{
	const IOnlineSubsystem* Online = Online::GetSubsystem(GetWorld());
	if (!Online) { return TEXT("offline"); }
	const FName Name = Online->GetSubsystemName();
	if (Name == STEAM_SUBSYSTEM) { return TEXT("Steam"); }
	if (Name == NULL_SUBSYSTEM) { return TEXT("LAN"); }
	return Name.ToString();
}

bool USpallSessionSubsystem::IsLan() const
{
	const IOnlineSubsystem* Online = Online::GetSubsystem(GetWorld());
	return !Online || Online->GetSubsystemName() == NULL_SUBSYSTEM;
}

FString USpallSessionSubsystem::GetRelayStatus() const
{
	if (IsLan()) { return FString(); }
#if SPALL_WITH_STEAMWORKS
	ISteamNetworkingUtils* Utils = SteamNetworkingUtils();
	if (!Utils) { return TEXT("unknown"); }
	switch (Utils->GetRelayNetworkStatus(nullptr))
	{
	case k_ESteamNetworkingAvailability_Current:    return TEXT("OK");
	case k_ESteamNetworkingAvailability_NeverTried:
	case k_ESteamNetworkingAvailability_Waiting:
	case k_ESteamNetworkingAvailability_Attempting:
	case k_ESteamNetworkingAvailability_Retrying:   return TEXT("connecting");
	case k_ESteamNetworkingAvailability_Unknown:    return TEXT("unknown");
	default:                                        return TEXT("unreachable");
	}
#else
	return FString();
#endif
}

bool USpallSessionSubsystem::IsRelayUnreachable() const
{
	return GetRelayStatus() == TEXT("unreachable");
}

bool USpallSessionSubsystem::IsInSession() const
{
	const IOnlineSessionPtr Sessions = GetSessionInterface();
	return Sessions.IsValid() && Sessions->GetNamedSession(NAME_GameSession) != nullptr;
}

void USpallSessionSubsystem::SetStatus(const FString& NewStatus)
{
	Status = NewStatus;
	UE_LOG(LogSpallSession, Display, TEXT("Online (%s): %s"), *GetServiceLabel(), *Status);
}

void USpallSessionSubsystem::DescribeResult(int32 Index, FString& OutHost, FString& OutPlayers, FString& OutPing) const
{
	if (!Results.IsValidIndex(Index)) { return; }
	const FOnlineSessionSearchResult& Result = Results[Index];
	OutHost = Result.Session.OwningUserName.IsEmpty() ? TEXT("?") : Result.Session.OwningUserName;
	// The NULL subsystem names a LAN host "<machine>-<32 hex digits>": the machine is the part a player recognises.
	int32 Dash = INDEX_NONE;
	if (OutHost.FindLastChar(TEXT('-'), Dash) && OutHost.Len() - Dash - 1 == 32)
	{
		const FString Tail = OutHost.Mid(Dash + 1);
		bool bHex = true;
		for (const TCHAR C : Tail) { bHex &= FChar::IsHexDigit(C); }
		if (bHex) { OutHost.LeftInline(Dash); }
	}
	const int32 Max = Result.Session.SessionSettings.NumPublicConnections;
	OutPlayers = FString::Printf(TEXT("%d / %d"), Max - Result.Session.NumOpenPublicConnections, Max);
	OutPing = Result.PingInMs >= 0 && Result.PingInMs < 9999 ? FString::Printf(TEXT("%d ms"), Result.PingInMs) : TEXT("-");
}

// --- Host ------------------------------------------------------------------------------------------------------------

void USpallSessionSubsystem::Host(APlayerController* Controller, const FString& Map)
{
	const IOnlineSessionPtr Sessions = GetSessionInterface();
	if (bBusy || !Controller || !Sessions) { return; }
	if (IsInSession())
	{
		SetStatus(TEXT("Already in a session: leave it first."));
		return;
	}
	FOnlineSessionSettings Settings;
	Settings.NumPublicConnections = MaxPlayers;
	Settings.bIsLANMatch = IsLan();
	Settings.bShouldAdvertise = true;
	Settings.bAllowJoinInProgress = true;  // a late joiner catches up from the log (SPEC-spall-net)
	Settings.bAllowInvites = true;
	Settings.bUsesPresence = true;
	Settings.bAllowJoinViaPresence = true;
	Settings.bUseLobbiesIfAvailable = true;  // Steam: a lobby, which a listen server with friends joining over P2P wants
	Settings.Set(SessionKey, SessionValue, EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);

	CreateHandle = Sessions->AddOnCreateSessionCompleteDelegate_Handle(
		FOnCreateSessionCompleteDelegate::CreateUObject(this, &USpallSessionSubsystem::OnCreateComplete));
	PendingController = Controller;
	PendingMap = Map;
	bBusy = true;
	SetStatus(TEXT("Creating a session..."));
	if (!Sessions->CreateSession(LocalUserOf(Controller), NAME_GameSession, Settings))
	{
		ClearDelegates();  // a synchronous refusal does not fire the delegate
		SetStatus(TEXT("Could not create a session."));
	}
}

void USpallSessionSubsystem::OnCreateComplete(FName SessionName, bool bWasSuccessful)
{
	ClearDelegates();
	if (!bWasSuccessful)
	{
		SetStatus(TEXT("Could not create a session. Is Steam running and logged in? (-nosteam plays over the LAN)"));
		return;
	}
	if (const IOnlineSessionPtr Sessions = GetSessionInterface()) { Sessions->StartSession(NAME_GameSession); }
	UWorld* World = GetWorld();
	if (IsRelayUnreachable())
	{
		UE_LOG(LogSpallSession, Warning, TEXT("Hosting while Steam's relay network is unreachable: nobody will be able to join over Steam"));
	}
	if (!World || World->GetNetMode() == NM_ListenServer)
	{
		SetStatus(TEXT("Hosting. Others can join from Find."));
		return;
	}
	SetStatus(FString::Printf(TEXT("Hosting. Opening %s as a listen server..."), *FPackageName::GetShortName(PendingMap)));
	UGameplayStatics::OpenLevel(World, FName(*PendingMap), /*bAbsolute=*/true, TEXT("listen"));
}

// --- Find ------------------------------------------------------------------------------------------------------------

void USpallSessionSubsystem::Find(APlayerController* Controller)
{
	const IOnlineSessionPtr Sessions = GetSessionInterface();
	if (bBusy || !Controller || !Sessions) { return; }
	Search = MakeShared<FOnlineSessionSearch>();
	Search->MaxSearchResults = 50;
	Search->bIsLanQuery = IsLan();
	Search->QuerySettings.Set(SEARCH_LOBBIES, true, EOnlineComparisonOp::Equals);
	Search->QuerySettings.Set(SessionKey, SessionValue, EOnlineComparisonOp::Equals);
	FindHandle = Sessions->AddOnFindSessionsCompleteDelegate_Handle(
		FOnFindSessionsCompleteDelegate::CreateUObject(this, &USpallSessionSubsystem::OnFindComplete));
	PendingController = Controller;
	Results.Reset();
	bBusy = true;
	SetStatus(TEXT("Searching..."));
	if (!Sessions->FindSessions(LocalUserOf(Controller), Search.ToSharedRef()))
	{
		ClearDelegates();
		SetStatus(TEXT("Could not search."));
	}
}

void USpallSessionSubsystem::OnFindComplete(bool bWasSuccessful)
{
	ClearDelegates();
	Results.Reset();
	if (!bWasSuccessful || !Search.IsValid())
	{
		SetStatus(TEXT("Search failed."));
		return;
	}
	// The key goes to the backend as a filter, but a backend may ignore it: check it here too.
	for (const FOnlineSessionSearchResult& Result : Search->SearchResults)
	{
		FString Value;
		if (Result.IsValid() && Result.Session.SessionSettings.Get(SessionKey, Value) && Value == SessionValue) { Results.Add(Result); }
	}
	SetStatus(Results.Num() > 0
		? FString::Printf(TEXT("Found %d session(s) (%d seen)."), Results.Num(), Search->SearchResults.Num())
		: FString::Printf(TEXT("No Spall sessions (%d other sessions seen)."), Search->SearchResults.Num()));
}

// --- Join ------------------------------------------------------------------------------------------------------------

void USpallSessionSubsystem::Join(APlayerController* Controller, int32 ResultIndex)
{
	const IOnlineSessionPtr Sessions = GetSessionInterface();
	if (bBusy || !Controller || !Sessions || !Results.IsValidIndex(ResultIndex)) { return; }
	if (IsInSession()) { Sessions->DestroySession(NAME_GameSession); }  // one game session at a time
	JoinHandle = Sessions->AddOnJoinSessionCompleteDelegate_Handle(
		FOnJoinSessionCompleteDelegate::CreateUObject(this, &USpallSessionSubsystem::OnJoinComplete));
	PendingController = Controller;
	bBusy = true;
	FString HostName, Players, Ping;
	DescribeResult(ResultIndex, HostName, Players, Ping);
	SetStatus(FString::Printf(TEXT("Joining %s..."), *HostName));
	if (!Sessions->JoinSession(LocalUserOf(Controller), NAME_GameSession, Results[ResultIndex]))
	{
		ClearDelegates();
		SetStatus(TEXT("Could not join that session."));
	}
}

void USpallSessionSubsystem::OnJoinComplete(FName SessionName, EOnJoinSessionCompleteResult::Type Result)
{
	ClearDelegates();
	const IOnlineSessionPtr Sessions = GetSessionInterface();
	FString Address;
	APlayerController* Controller = PendingController.Get();
	if (Result != EOnJoinSessionCompleteResult::Success || !Sessions || !Controller || !Sessions->GetResolvedConnectString(NAME_GameSession, Address))
	{
		// Usually the session is gone (its host left or restarted: Steam answers "chat doesn't exist"), and the list
		// is stale - the owner's playtest clicked one dead row 40 times. Drop the list and search again.
		UE_LOG(LogSpallSession, Warning, TEXT("Join failed (%s): searching again"), LexToString(Result));
		if (Sessions && Sessions->GetNamedSession(NAME_GameSession)) { Sessions->DestroySession(NAME_GameSession); }
		Results.Reset();
		if (Controller)
		{
			Find(Controller);
			SetStatus(TEXT("That session is gone (its host left or restarted). Searching again..."));
		}
		else
		{
			SetStatus(FString::Printf(TEXT("Could not join that session (%s)."), LexToString(Result)));
		}
		return;
	}
	SetStatus(TEXT("Joined. Travelling..."));
	Controller->ClientTravel(Address, TRAVEL_Absolute);
}

// --- Invite ----------------------------------------------------------------------------------------------------------

void USpallSessionSubsystem::Invite(APlayerController* Controller)
{
	if (!Controller) { return; }
	if (!IsInSession())
	{
		SetStatus(TEXT("Host a session first, then invite."));
		return;
	}
	const IOnlineExternalUIPtr ExternalUI = Online::GetExternalUIInterface(GetWorld());
	const bool bShown = ExternalUI.IsValid() && ExternalUI->ShowInviteUI(LocalUserOf(Controller), NAME_GameSession);
	SetStatus(bShown ? TEXT("Invite dialog open (Steam overlay).") : TEXT("No invite dialog: that needs Steam and its overlay."));
}

// --- Leave -----------------------------------------------------------------------------------------------------------

void USpallSessionSubsystem::Leave(APlayerController* Controller)
{
	const IOnlineSessionPtr Sessions = GetSessionInterface();
	if (Sessions.IsValid() && Sessions->GetNamedSession(NAME_GameSession)) { Sessions->DestroySession(NAME_GameSession); }
	SetStatus(TEXT("Left the session."));
	if (UWorld* World = GetWorld(); World && World->GetNetMode() != NM_Standalone)
	{
		const FString DefaultMap = UGameMapsSettings::GetGameDefaultMap();
		UGameplayStatics::OpenLevel(World, FName(*FSoftObjectPath(DefaultMap).GetLongPackageName()), /*bAbsolute=*/true);
	}
}
