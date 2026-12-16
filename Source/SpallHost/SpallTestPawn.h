#pragma once

// The host's showcase pawn (SPEC-spall-gameplay "Showcase pawn", tasks/poc.md P12): walk up to a wall and break it.
//   LMB  the chosen stimulus (1-4: Low, Medium, High, Full; Medium to start)
//   RMB  Full
//   F    an explosion 50 cm off the surface under the crosshair
//   H    a hard breach (thermite-like: HardBreach, 100 cm) 10 cm off the surface
//   V    melee
//   R    every panel back to new
// Legacy key bindings on purpose: the host carries no input assets, and the bindings live in code a reader can see.
//
// In a networked game (SPEC-spall-net) a client's shots go through Spall's router (shown at once, reported, confirmed
// by the server); explosions, hard breaches, melee and the reset are the server's, so a client asks for them by RPC.
//
// The small game on top (owner, 2026-10-24): players have bodies, health and a respawn; a bullet hurts a player behind a
// wall by what the wall lets through (USpallGameplayLibrary::TracePenetration), measured on the shooter's machine
// before the shot's own hole is cut, and checked by the server (rate, where it came from, walls the game owns).

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "SpallTypes.h"
#include "SpallTestPawn.generated.h"

class UCameraComponent;
class UStaticMeshComponent;

UCLASS()
class SPALLHOST_API ASpallTestPawn : public ACharacter
{
	GENERATED_BODY()

public:
	ASpallTestPawn();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Spall")
	TObjectPtr<UCameraComponent> Camera;

	/** What the others see: engine shapes in this player's colour. The owner sees only ViewGun. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Spall")
	TObjectPtr<UStaticMeshComponent> Body;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Spall")
	TObjectPtr<UStaticMeshComponent> Head;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Spall")
	TObjectPtr<UStaticMeshComponent> Gun;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Spall")
	TObjectPtr<UStaticMeshComponent> ViewGun;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall")
	ESpallStimulus PrimaryStimulus = ESpallStimulus::Medium;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall", meta = (Units = "cm"))
	float RangeCm = 5000.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall", meta = (Units = "cm"))
	float ExplosionRadiusCm = 120.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall", meta = (Units = "cm"))
	float ExplosionStandoffCm = 50.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall", meta = (Units = "cm"))
	float HardBreachRadiusCm = 100.f;

	// ---- Health ------------------------------------------------------------------------------------------------------

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Combat")
	float MaxHealth = 100.f;

	UPROPERTY(ReplicatedUsing = OnRep_Health, BlueprintReadOnly, Category = "Spall|Combat")
	float Health = 100.f;

	UPROPERTY(ReplicatedUsing = OnRep_Dead, BlueprintReadOnly, Category = "Spall|Combat")
	bool bDead = false;

	/** A bullet's damage at the muzzle, by stimulus (a wall scales it down by what it lets through). */
	static float BaseDamage(ESpallStimulus Stimulus);

	/** Server: takes damage; at zero the pawn dies and the game mode scores it and respawns its player. */
	void TakeHit(float Amount, AController* Attacker, const FString& How);

	/** The other living player the shot from Start to End reaches first, where, and not behind a wall the game owns (Spall
	 *  panels are left to TracePenetration). */
	class ASpallTestPawn* FindTarget(const FVector& Start, const FVector& End, FVector& OutHitPoint) const;

	/** When this machine last heard its shot hit a player (the HUD's hit marker), and whether it killed. */
	double LastHitConfirmTime = -10.0;
	bool bLastHitKilled = false;
	/** When this pawn was last hurt (the HUD's red flash). */
	double LastHurtTime = -10.0;
	/** When this machine saw it die (the HUD's respawn countdown). */
	double DeathTime = -10.0;

	// ---- Actions -------------------------------------------------------------------------------------------------------

	/** What the crosshair is on (eyes along the view rotation). */
	bool TraceView(FHitResult& OutHit) const;

	/** Shoots along the view. True when a panel took the hit. */
	UFUNCTION(BlueprintCallable, Category = "Spall")
	bool Fire(ESpallStimulus Stimulus);

	/** Blows up a charge on the surface under the crosshair. Returns the panels it reached. */
	UFUNCTION(BlueprintCallable, Category = "Spall")
	int32 Explode();

	/** A hard breach on the surface under the crosshair (server; breaks every member in reach). */
	UFUNCTION(BlueprintCallable, Category = "Spall")
	int32 HardBreach();

	UFUNCTION(BlueprintCallable, Category = "Spall")
	bool Melee();

	/** Rebuilds every panel in the world to its pristine state. */
	UFUNCTION(BlueprintCallable, Category = "Spall")
	void ResetPanels();

	/** One line about the last action, for the HUD. */
	FString LastAction;

	virtual void Tick(float DeltaSeconds) override;
	virtual void BeginPlay() override;
	virtual void PossessedBy(AController* NewController) override;
	virtual void OnRep_PlayerState() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** A client's explosion or hard breach: the server sets it off at the origin the client aimed at. */
	UFUNCTION(Server, Reliable)
	void Server_Blast(ESpallStimulus Stimulus, float RadiusCm, FVector_NetQuantize Origin);

	/** A client's melee: the server traces the same segment and lands it. */
	UFUNCTION(Server, Reliable)
	void Server_Melee(FVector_NetQuantize Start, FVector_NetQuantize End);

	UFUNCTION(Server, Reliable)
	void Server_ResetPanels();

	/** A shot: its look for everyone, and the damage to Target scaled by DamageKept (what the walls let through, measured
	 *  by the shooter). The server checks the rate, where it came from, and walls the game owns. */
	UFUNCTION(Server, Reliable)
	void Server_Fire(FVector_NetQuantize Start, FVector_NetQuantize End, ESpallStimulus Stimulus, ASpallTestPawn* Target, float DamageKept);

	UFUNCTION(NetMulticast, Unreliable)
	void Multicast_ShotFx(FVector_NetQuantize Muzzle, FVector_NetQuantize End);

	UFUNCTION(Client, Reliable)
	void Client_HitConfirmed(bool bKilled);

protected:
	virtual void SetupPlayerInputComponent(UInputComponent* Input) override;

private:
	void FirePrimary() { Fire(PrimaryStimulus); }
	void FireFull() { Fire(ESpallStimulus::Full); }
	void DoExplode() { Explode(); }
	void DoHardBreach() { HardBreach(); }
	int32 Blast(ESpallStimulus Stimulus, float RadiusCm, float StandoffCm, const TCHAR* What);
	/** Server: hurts every living player near a blast by distance and by what the walls in between let through. */
	void BlastDamage(const FVector& Origin, float RadiusCm, ESpallStimulus Stimulus);
	void DoMelee() { Melee(); }
	void Choose1() { PrimaryStimulus = ESpallStimulus::Low; }
	void Choose2() { PrimaryStimulus = ESpallStimulus::Medium; }
	void Choose3() { PrimaryStimulus = ESpallStimulus::High; }
	void Choose4() { PrimaryStimulus = ESpallStimulus::Full; }
	void Turn(float V) { AddControllerYawInput(V); }
	void LookUp(float V) { AddControllerPitchInput(-V); }

	FVector MuzzleLocation() const;
	void ApplyColour();
	void ApplyDeadLook();

	UFUNCTION()
	void OnRep_Health(float OldHealth);

	UFUNCTION()
	void OnRep_Dead();

	double LastServerShotTime = -10.0;
};

/** Crosshair, hit marker, damage flash and name tags with the canvas lobby. */
UCLASS()
class SPALLHOST_API ASpallTestHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;

private:
	void DrawNameTags();
};

UCLASS()
class SPALLHOST_API ASpallTestGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ASpallTestGameMode();

	/** Seconds from a death to the respawn. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall")
	float RespawnDelaySec = 3.f;

	/** Scores the death, tells everyone, and respawns the victim's player after RespawnDelaySec. */
	void PawnKilled(ASpallTestPawn* Victim, AController* Killer, const FString& How);
};
