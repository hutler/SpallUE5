#pragma once

// What a game calls (SPEC-spall-gameplay): a weapon says how hard it hit and where; this finds the panel, builds the
// event and hands it to the world's router. In the proof of concept the router applies it at once (SpallSubsystem.h).

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "SpallTypes.h"
#include "SpallGameplayLibrary.generated.h"

class AController;
class ASpallPanel;
class USpallMaterial;
struct FHitResult;

/** One destructible layer a blast meets on its way from an origin to a target (QueryBlast). */
USTRUCT(BlueprintType)
struct SPALL_API FSpallBlastLayer
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	TObjectPtr<ASpallPanel> Panel;

	/** The layer's index in the panel's preset. */
	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	int32 LayerIndex = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	TObjectPtr<USpallMaterial> Material;

	/** From the origin to where the line enters the layer. */
	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	float DistanceCm = 0.f;

	/** Material is still there (false: the line passes through a hole cut in it). */
	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	bool bIntact = false;

	/** A member (stud, joist) of the support layer, not a sheet (TracePenetration only). */
	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	bool bSupport = false;
};

/** What a bullet loses on its way through the panels between two points (TracePenetration): wallbangs. */
USTRUCT(BlueprintType)
struct SPALL_API FSpallPenetration
{
	GENERATED_BODY()

	/** Something on the way does not let this stimulus through (metal, a stopping material). */
	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	bool bStopped = false;

	/** The share of the damage left at the end point: the product of PenetrationKeep over every intact layer and member
	 *  crossed; 0 when stopped, 1 through holes or no panel at all. */
	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	float DamageKept = 1.f;

	/** From the start to where it stopped (when stopped). */
	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	float StoppedAtCm = 0.f;

	/** Every layer and member crossed, nearest first, up to where it stopped. */
	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	TArray<FSpallBlastLayer> Layers;
};

UCLASS()
class SPALL_API USpallGameplayLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Pure: the panel under a hit and the event the hit makes. Null (Out untouched) when the hit is not on a panel. */
	static ASpallPanel* ResolveHit(const FHitResult& Hit, ESpallStimulus Stimulus, uint8 Size, const FVector& ShotDir, FSpallEvent& Out);

	/** A player's hit. False when the hit is not on a panel. */
	UFUNCTION(BlueprintCallable, Category = "Spall")
	static bool ApplyHit(const FHitResult& Hit, ESpallStimulus Stimulus, uint8 Size, const FVector& ShotDir, AController* Instigator);

	/** Server only: Melee at Size 128 along the trace. */
	UFUNCTION(BlueprintCallable, Category = "Spall")
	static bool ApplyMelee(const FHitResult& Hit, AController* Instigator);

	/** Server only: one radial event per panel within the radius. Returns the number of panels hit. */
	UFUNCTION(BlueprintCallable, Category = "Spall", meta = (WorldContext = "WorldContext"))
	static int32 ApplyExplosion(UObject* WorldContext, const FVector& Origin, float RadiusCm, ESpallStimulus Stimulus, AController* Instigator);

	/** Pure: the radial event an explosion makes on one panel. False when the panel is out of reach or blocked. */
	static bool ResolveExplosion(ASpallPanel& Panel, const FVector& Origin, float RadiusCm, ESpallStimulus Stimulus, FSpallEvent& Out);

	/** The sheet layers a line from Origin to Target passes through, nearest first; supports are left out, and so are
	 *  openings (doors, windows). For a game's own blast rules (Siege-style shrapnel): loop over the result. */
	UFUNCTION(BlueprintCallable, Category = "Spall", meta = (WorldContext = "WorldContext"))
	static TArray<FSpallBlastLayer> QueryBlast(UObject* WorldContext, const FVector& Origin, const FVector& Target);

	/** The Spall material under a hit: the hit's physical material, the layer's material, or a MaterialLinks entry. */
	UFUNCTION(BlueprintCallable, Category = "Spall")
	static USpallMaterial* GetMaterialAt(const FHitResult& Hit);

	/** A stimulus by name: a built-in (Low ... HardBreach) or one of Project Settings > Spall > Stimuli, whose value is 8 +
	 *  its place in that list. Pass it wherever a stimulus goes (ApplyHit, ApplyExplosion, TracePenetration). */
	UFUNCTION(BlueprintPure, Category = "Spall")
	static bool FindStimulus(FName Name, ESpallStimulus& Stimulus);

	/** A stimulus's name: a built-in's, or the project stimulus's; None for a value beyond the list. */
	UFUNCTION(BlueprintPure, Category = "Spall")
	static FName GetStimulusName(ESpallStimulus Stimulus);

	/** Wallbangs: what a bullet of this stimulus keeps going from Start to End through the panels in between, measured on
	 *  the panels' states (sheets and intact members, holes cost nothing). Panels only: the game traces its own walls and
	 *  characters. Measure before the shot's own hole is cut: the bullet goes through the material that hole was. */
	UFUNCTION(BlueprintCallable, Category = "Spall", meta = (WorldContext = "WorldContext"))
	static FSpallPenetration TracePenetration(UObject* WorldContext, const FVector& Start, const FVector& End, ESpallStimulus Stimulus);
};
