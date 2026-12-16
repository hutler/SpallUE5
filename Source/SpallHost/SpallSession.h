#pragma once

// Demo sessions use the default online subsystem.
// Steam when it is up (DefaultPlatformService=Steam, Spacewar app 480); NULL (LAN) in the editor, with -nosteam, or when
// Steam is not running - the same calls work against both.
//
// AdvancedSessions provides the game instance (an accepted Steam overlay invite joins and travels by itself). Its
// create/find proxies are MinimalAPI, so another module's C++ cannot link them: this class talks to IOnlineSession.

#include "CoreMinimal.h"
#include "AdvancedFriendsGameInstance.h"
#include "Interfaces/OnlineSessionInterface.h"
#include "OnlineSessionSettings.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "SpallSession.generated.h"

class APlayerController;

UCLASS()
class SPALLHOST_API USpallGameInstance : public UAdvancedFriendsGameInstance
{
	GENERATED_BODY()

public:
	USpallGameInstance(const FObjectInitializer& ObjectInitializer);
};

UCLASS()
class SPALLHOST_API USpallSessionSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Deinitialize() override;

	/** "Steam" when the Steam subsystem is up, "LAN" for NULL. */
	FString GetServiceLabel() const;
	bool IsLan() const;
	/** Steam's relay network, which every Steam connection goes through: "OK", "connecting", "unreachable"; empty on
	 *  the LAN. Unreachable (a firewall, a VPN, a blocked network) means nobody can join this machine over Steam -
	 *  what a friend's host hit in the owner's first playtest (2026-10-23). */
	FString GetRelayStatus() const;
	bool IsRelayUnreachable() const;
	bool IsBusy() const { return bBusy; }
	bool IsInSession() const;
	const FString& GetStatus() const { return Status; }
	int32 GetResultCount() const { return Results.Num(); }
	void DescribeResult(int32 Index, FString& OutHost, FString& OutPlayers, FString& OutPing) const;

	/** Creates the session, then reopens Map (a long package name) as a listen server. */
	void Host(APlayerController* Controller, const FString& Map);
	void Find(APlayerController* Controller);
	void Join(APlayerController* Controller, int32 ResultIndex);
	/** Ends the session and goes back to the game's default map, alone. */
	void Leave(APlayerController* Controller);
	/** The Steam overlay's invite dialog for this session (friends far away: Find only sees nearby lobbies). */
	void Invite(APlayerController* Controller);

	/** Every demo session carries SPALLDEMO=Spall and every search filters on it (app 480's lobby list is shared). */
	static const FName SessionKey;
	static const FString SessionValue;

private:
	IOnlineSessionPtr GetSessionInterface() const;
	int32 LocalUserOf(const APlayerController* Controller) const;
	void ClearDelegates();
	void SetStatus(const FString& NewStatus);

	void OnCreateComplete(FName SessionName, bool bWasSuccessful);
	void OnFindComplete(bool bWasSuccessful);
	void OnJoinComplete(FName SessionName, EOnJoinSessionCompleteResult::Type Result);

	TSharedPtr<FOnlineSessionSearch> Search;
	TArray<FOnlineSessionSearchResult> Results;
	FDelegateHandle CreateHandle;
	FDelegateHandle FindHandle;
	FDelegateHandle JoinHandle;
	TWeakObjectPtr<APlayerController> PendingController;
	FString PendingMap;
	FString Status;
	bool bBusy = false;
};
