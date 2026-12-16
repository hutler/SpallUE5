#pragma once

// Demo controller with client prediction and a canvas lobby.
//
// Dev commands (console, or one per line in Saved/<-SpallDevCommands= file>, read every half second; Tools/net_check.py
// drives two games this way): SpallHost [map], SpallFind, SpallJoin <n>, SpallLeave, SpallInvite, SpallLobby, SpallFireAt <preset>
// <u> <v> <stimulus>, SpallLookAt <preset>, SpallStandOn <preset>, SpallInputState, SpallHashes. -SpallAutoHost / -SpallAutoFind act once the first map is up.

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "SpallTestPlayerController.generated.h"

class ASpallTestPawn;
class USpallReporterComponent;
class USpallSessionSubsystem;

UCLASS()
class SPALLHOST_API ASpallTestPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	ASpallTestPlayerController();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Spall")
	TObjectPtr<USpallReporterComponent> Reporter;

	/** Hosts on Map (L_Showcase, L_PoC or a long package name; empty: the lobby's choice). */
	UFUNCTION(Exec)
	void SpallHost(const FString& Map = TEXT(""));

	UFUNCTION(Exec)
	void SpallFind();

	UFUNCTION(Exec)
	void SpallJoin(int32 Index = 0);

	UFUNCTION(Exec)
	void SpallLeave();

	/** The Steam overlay's invite dialog (in a session). */
	UFUNCTION(Exec)
	void SpallInvite();

	/** Opens or closes the lobby page. */
	UFUNCTION(Exec)
	void SpallLobby();

	/** A player's hit on the first panel whose preset is DA_Spall_<Preset>, at (U, V) in 0.5 cm units; stimulus 0-3 =
	 *  Low..Full. Goes through Spall's entry point: a client predicts and reports it. */
	UFUNCTION(Exec)
	void SpallFireAt(const FString& Preset, int32 U2, int32 V2, int32 Stimulus = 2);

	/** Puts this player's pawn 1 m above the centre of the first panel whose preset is DA_Spall_<Preset> (a floor): it lands
	 *  on the panel, which becomes its movement base (Tools/net_check.py: the base must be referencable over the network). */
	UFUNCTION(Exec)
	void SpallStandOn(const FString& Preset);

	/** Turns the view to the centre of the first panel whose preset is DA_Spall_<Preset>. */
	UFUNCTION(Exec)
	void SpallLookAt(const FString& Preset);

	/** Logs "SPALL_INPUT capture=<viewport mouse capture mode> cursor=<0|1> lobby=<0|1>" (Tools/net_check.py checks a
	 *  hosted or joined game looks around without a button held). */
	UFUNCTION(Exec)
	void SpallInputState();

	/** Puts this player's pawn at a scripted spot by the test range's stud wall (server): 0 three metres in front of it,
	 *  1 a metre behind it, both on the same line through the wall between two studs (Tools/net_check.py, the wallbang
	 *  tests). */
	UFUNCTION(Exec)
	void SpallStage(int32 Slot);

	UFUNCTION(Server, Reliable)
	void Server_Stage(int32 Slot);

	/** Turns to the nearest other living player's chest and fires once (High). */
	UFUNCTION(Exec)
	void SpallFireAtPlayer();

	/** Turns to the nearest other living player's chest (Tools/net_check.py's screenshot of a body and its name tag). */
	UFUNCTION(Exec)
	void SpallLookAtPlayer();

	/** Logs "SPALL_STATUS health=<h> dead=<0|1> kills=<k> deaths=<d> others=<other living players whose body this machine
	 *  draws> tracers=<tracers this process drew>" for this player. */
	UFUNCTION(Exec)
	void SpallStatus();

	/** A line for the kill feed (the game mode sends it to everyone). */
	UFUNCTION(Client, Reliable)
	void Client_KillFeed(const FString& Line);

	/** Logs one line per panel: "SPALL_HASH <id> <confirmed hash> pending=<n>", then "SPALL_HASHES <panels> <log items>". */
	UFUNCTION(Exec)
	void SpallHashes();

	TArray<FString> LobbyLines() const;

	virtual void BeginPlay() override;
	virtual void PlayerTick(float DeltaTime) override;

protected:
	virtual void SetupInputComponent() override;

private:
	/** The nearest other living player's pawn, or null. */
	ASpallTestPawn* NearestOtherPlayer() const;

	bool CanShowScreens() const;
	USpallSessionSubsystem* Sessions() const;
	void OpenLobby();
	void CloseLobby();
	void ApplyInputMode();
	/** Re-applies the input mode when the viewport disagrees with the lobby being open or not (every frame). */
	void EnforceInputMode();
	void PollDevCommands(float DeltaTime);

	bool bLobbyOpen = false;
	int32 MapChoice = 0;
	bool bAutoOnlineDone = false;
	bool bAutoJoinPending = false;
	float DevCommandPoll = 0.f;
};
