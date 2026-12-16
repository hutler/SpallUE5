#pragma once

// The network demo's small game on top of the destruction (the owner's pick after the first Steam playtest, 2026-10-24):
// players see each other, shots show, bullets go through walls by what the walls let through (Spall's
// TracePenetration), and a player who dies respawns. The pawn (SpallTestPawn) holds health and the shot; this file holds
// the score and the shot's look.

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerState.h"
#include "SpallCombat.generated.h"

class UStaticMeshComponent;

/** Kills and deaths (replicated: everyone's HUD shows everyone's). */
UCLASS()
class SPALLHOST_API ASpallTestPlayerState : public APlayerState
{
	GENERATED_BODY()

public:
	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Spall")
	int32 Kills = 0;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Spall")
	int32 Deaths = 0;

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
};

/** A shot's look on this machine only: a tracer from the muzzle to where it ended, and a flash at the muzzle. */
UCLASS(NotPlaceable, Transient)
class SPALLHOST_API ASpallTracer : public AActor
{
	GENERATED_BODY()

public:
	ASpallTracer();

	/** Spawns one (not replicated: every machine makes its own from the shot it hears about). */
	static void Spawn(UWorld* World, const FVector& Muzzle, const FVector& End);

	/** Tracers this process has drawn (SpallStatus prints it: Tools/net_check.py checks the other players' shots show). */
	static int32 NumSpawned;

	UPROPERTY(VisibleAnywhere, Category = "Spall")
	TObjectPtr<UStaticMeshComponent> Beam;

	UPROPERTY(VisibleAnywhere, Category = "Spall")
	TObjectPtr<UStaticMeshComponent> Flash;
};
