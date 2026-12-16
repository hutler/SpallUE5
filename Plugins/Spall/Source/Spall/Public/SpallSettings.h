#pragma once

// Project settings for Spall (SPEC-spall-gameplay). Shipped defaults live here; the host project must not save a
// [/Script/Spall.SpallSettings] section (Spall.Tools.ShippedDefaultsAreUntouched checks it).

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Engine/EngineTypes.h"
#include "SpallTypes.h"
#include "SpallSettings.generated.h"

class UNiagaraSystem;
class UPhysicalMaterial;
class USoundAttenuation;
class USoundConcurrency;
class USpallMaterial;
class USpallPanelPreset;

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Spall"))
class SPALL_API USpallSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	/** Actors with this tag stop explosion damage to panels behind them (Siege's indestructible beams). */
	UPROPERTY(Config, EditAnywhere, Category = "Explosions")
	FName BlockerTag = TEXT("Spall.Blocker");

	/** Also treat any blocking hit on the trace channel as a blocker, tagged or not. */
	UPROPERTY(Config, EditAnywhere, Category = "Explosions")
	bool bExplosionsRespectWorld = false;

	UPROPERTY(Config, EditAnywhere, Category = "Explosions")
	TEnumAsByte<ECollisionChannel> ExplosionTraceChannel = ECC_Visibility;

	/** The preset a panel placed in the editor starts with (SPEC-spall-editor "Placement": the stud wall). */
	UPROPERTY(Config, EditAnywhere, Category = "Panels")
	TSoftObjectPtr<USpallPanelPreset> DefaultPreset;

	/** Re-tile a dynamic navmesh where a panel changed (the tile's new collision is what the navmesh reads). Off for
	 *  projects with their own scheme. The project's navmesh needs Runtime Generation = Dynamic. */
	UPROPERTY(Config, EditAnywhere, Category = "Navigation")
	bool bUpdateNavigation = true;

	/** For projects whose physical materials cannot derive from USpallMaterial: which Spall material each one means. */
	UPROPERTY(Config, EditAnywhere, Category = "Materials")
	TMap<TSoftObjectPtr<UPhysicalMaterial>, TSoftObjectPtr<USpallMaterial>> MaterialLinks;

	/** The project's own stimuli, after the eight built-ins (tasks/optimization_plan.md B2): each is the ESpallStimulus value
	 *  8 + its place here, at most 63. Server and clients must have the same list (checked at join); a panel reads it for
	 *  each job it starts. Materials answer them in their project rows. */
	UPROPERTY(Config, EditAnywhere, Category = "Stimuli", meta = (TitleProperty = "Name"))
	TArray<FSpallStimulusDef> ProjectStimuli;

	/** The project stimuli's names (the options of a material's project row). */
	UFUNCTION()
	static TArray<FName> GetProjectStimulusNames();

	USpallSettings();

	/** The debris effect (SPEC-spall-debris): chunks and dust, driven per burst through its user parameters. */
	UPROPERTY(Config, EditAnywhere, Category = "Debris")
	TSoftObjectPtr<UNiagaraSystem> DebrisSystem;

	UPROPERTY(Config, EditAnywhere, Category = "Debris")
	bool bDebris = true;


	UPROPERTY(Config, EditAnywhere, Category = "Debris", meta = (ClampMin = "0"))
	int32 MaxChunksPerPiece = 64;

	/** Bursts spawned in one frame at most; the rest are skipped (sound still plays). */
	UPROPERTY(Config, EditAnywhere, Category = "Debris", meta = (ClampMin = "1"))
	int32 MaxBurstsPerFrame = 8;

	/** Pieces smaller than this make dust only. */
	UPROPERTY(Config, EditAnywhere, Category = "Debris", meta = (ClampMin = "0.0"))
	float MinPieceAreaCm2 = 20.f;

	UPROPERTY(Config, EditAnywhere, Category = "Debris", meta = (ClampMin = "0.0", Units = "cm/s"))
	float ChunkSpeedCmPerSec = 350.f;

	/** Off: Spall still decides each change's sound (USpallDebrisSubsystem::BuildSound) but plays nothing; a game that
	 *  routes Spall's changes to its own audio (FMOD, SPEC-spall-debris) turns it off. */
	UPROPERTY(Config, EditAnywhere, Category = "Sounds")
	bool bSounds = true;

	/** How Spall's sounds are heard, unless their material has its own (B9). Empty: a sphere of 3 m, then fading out
	 *  by SoundFalloffCm. */
	UPROPERTY(Config, EditAnywhere, Category = "Sounds")
	TSoftObjectPtr<USoundAttenuation> SoundAttenuation;

	/** Break and hit sounds fade out by this distance (when SoundAttenuation is empty). */
	UPROPERTY(Config, EditAnywhere, Category = "Sounds", meta = (ClampMin = "100.0", Units = "cm"))
	float SoundFalloffCm = 4000.f;

	/** How many Spall sounds play at once, unless their material has its own (B9). Empty: at most MaxConcurrentSounds
	 *  in one group for every material without its own, the farthest stopped first. */
	UPROPERTY(Config, EditAnywhere, Category = "Sounds")
	TSoftObjectPtr<USoundConcurrency> SoundConcurrency;

	/** The limit when SoundConcurrency is empty. */
	UPROPERTY(Config, EditAnywhere, Category = "Sounds", meta = (ClampMin = "1"))
	int32 MaxConcurrentSounds = 12;

	/** How far outside the panel a reported hit may land and still count (SPEC-spall-net "Validation"). */
	UPROPERTY(Config, EditAnywhere, Category = "Network", meta = (ClampMin = "0.0", Units = "cm"))
	float HitToleranceCm = 15.f;

	/** Each player's reported hits per second at most (a token bucket); the rest are rejected and undone. */
	UPROPERTY(Config, EditAnywhere, Category = "Network", meta = (ClampMin = "1"))
	int32 MaxReportsPerSecond = 40;

	/** A panel with more items than this in the log is compacted into one snapshot (bounds what a late joiner gets). */
	UPROPERTY(Config, EditAnywhere, Category = "Network", meta = (ClampMin = "2"))
	int32 CompactAfterEvents = 48;

	/** A client asks for one panel's snapshot at most this often, and the server serves it at most this often. */
	UPROPERTY(Config, EditAnywhere, Category = "Network", meta = (ClampMin = "0.0", Units = "s"))
	float SnapshotRequestCooldownSec = 2.f;

	UPROPERTY(Config, EditAnywhere, Category = "Network", meta = (ClampMin = "1.0"))
	float NetUpdateFrequency = 30.f;

	/** A prediction the server has not answered after this long (a lost connection) is undone. */
	UPROPERTY(Config, EditAnywhere, Category = "Network", meta = (ClampMin = "1.0", Units = "s"))
	float PredictionTimeoutSec = 10.f;

	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
#if WITH_EDITOR
	/** Logs the stimulus list's mistakes as it is edited (SpallStimuli::Problems). */
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif
};
