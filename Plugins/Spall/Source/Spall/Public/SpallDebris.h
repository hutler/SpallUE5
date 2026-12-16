#pragma once

// Cosmetic debris, dust and break sounds (SPEC-spall-debris): every applied change of every panel becomes a burst of
// chunks and dust per piece, through the one Niagara system NS_Spall_Debris (authored once in the editor over MCP), and
// one sound picked from the material. Nothing here is replicated, collides with pawns or blocks a trace: each machine
// makes its own from the same changes. Requests are pure (BuildRequest) so tests pin them without Niagara.

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "SpallTypes.h"
#include "SpallDebris.generated.h"

class ASpallPanel;
class UAudioComponent;
class UNiagaraComponent;
class UNiagaraSystem;
class UStaticMesh;
class USoundAttenuation;
class USoundBase;
class USoundConcurrency;
class USpallMaterial;
class USpallSettings;

/** The user parameters of NS_Spall_Debris (and of a material's own debris system), by name (bare, no "User."). Spawn sets
 *  exactly these; USpallDebrisSubsystem::ContractProblems checks a system declares exactly these with these types, so a
 *  typo on either side fails a test or a validation instead of being ignored by Niagara. */
struct SPALL_API FSpallDebrisParams
{
	static constexpr int32 MaxChunkMeshes = 4;

	static const FName ChunkCount;
	/** Array of positions (world): where each chunk starts, sampled inside the piece (B8). */
	static const FName ChunkPositions;
	/** Array of int32: which of ChunkMesh0-3 each chunk draws. */
	static const FName ChunkMeshIndices;
	/** Static meshes: the material's chunk meshes (the engine cube where it has fewer than MaxChunkMeshes). */
	static const FName ChunkMeshes[MaxChunkMeshes];
	static const FName ChunkDirection;
	static const FName ChunkSpeed;
	static const FName ChunkScale;
	static const FName ChunkColor;
	static const FName DustCount;
	static const FName DustRadius;
	static const FName DustColor;
};

/** One burst: what NS_Spall_Debris is told through its user parameters. */
USTRUCT(BlueprintType)
struct SPALL_API FSpallDebrisRequest
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Spall") int32 ChunkCount = 0;
	/** World centre of the burst: the piece, half a centimetre off the face that was hit (the dust starts there). */
	UPROPERTY(BlueprintReadOnly, Category = "Spall") FVector Centre = FVector::ZeroVector;
	/** The panel's rotation. */
	UPROPERTY(BlueprintReadOnly, Category = "Spall") FQuat Orientation = FQuat::Identity;
	/** Where each chunk starts (world): inside the piece's outline, half a centimetre off the face that was hit. */
	UPROPERTY(BlueprintReadOnly, Category = "Spall") TArray<FVector> Positions;
	/** Each chunk's mesh, round-robin over Meshes (all 0 when the material has none: the engine cube). */
	UPROPERTY(BlueprintReadOnly, Category = "Spall") TArray<int32> MeshIndices;
	/** The material's chunk meshes, at most FSpallDebrisParams::MaxChunkMeshes. */
	UPROPERTY(BlueprintReadOnly, Category = "Spall") TArray<TObjectPtr<UStaticMesh>> Meshes;
	/** The material's own debris system; null: Project Settings' one. */
	UPROPERTY(BlueprintReadOnly, Category = "Spall") TObjectPtr<UNiagaraSystem> System;
	/** World direction the chunks fly (cone of 35 degrees in the effect). */
	UPROPERTY(BlueprintReadOnly, Category = "Spall") FVector Direction = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category = "Spall") float Speed = 0.f;
	/** Scale of the 1 m cube (0.03 = 3 cm), varied 0.5x to 1.5x in the effect. */
	UPROPERTY(BlueprintReadOnly, Category = "Spall") float ChunkScale = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Spall") FLinearColor ChunkColor = FLinearColor::White;
	UPROPERTY(BlueprintReadOnly, Category = "Spall") int32 DustCount = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Spall") float DustRadius = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Spall") FLinearColor DustColor = FLinearColor::Transparent;

	bool IsEmpty() const { return ChunkCount == 0 && DustCount == 0; }
};

/** What a change sounds like (USpallDebrisSubsystem::BuildSound). */
struct FSpallSoundPlay
{
	/** Null: silence. */
	USoundBase* Sound = nullptr;
	FVector Location = FVector::ZeroVector;
	float Pitch = 1.f;
	/** The material's, else Project Settings', else the built-in one. */
	USoundAttenuation* Attenuation = nullptr;
	USoundConcurrency* Concurrency = nullptr;
	/** Whose break or hit it is (null when the layer has no material). */
	const USpallMaterial* Material = nullptr;
	/** A break sound, not a hit sound. */
	bool bBreak = false;
	/** The project stimulus's own sound: the material has none for this. */
	bool bFromStimulus = false;
	/** What happened, whether or not any sound exists for it (a bridge to FMOD, whose materials carry no Unreal sounds,
	 *  maps these to its own events): something broke (a piece fell out, a blast landed, a member broke) and whose; the
	 *  material of the first layer the stimulus met. */
	bool bBroke = false;
	const USpallMaterial* BrokenMaterial = nullptr;
	const USpallMaterial* HitMaterial = nullptr;
};

UCLASS()
class SPALL_API USpallDebrisSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/** Pure and deterministic: the burst one piece of one change makes. */
	static FSpallDebrisRequest BuildRequest(const ASpallPanel& Panel, const FSpallChange& Change, const FSpallPiece& Piece, const USpallSettings& Settings);

	/** What a debris system lacks against FSpallDebrisParams: a missing user parameter, one of another type, or one more.
	 *  Empty = it takes every burst as Spawn sets it. */
	static TArray<FString> ContractProblems(const UNiagaraSystem& System);

	/** Which of NumSounds to play for an event (deterministic from its seed). -1 when there are none. */
	static int32 PickSound(int32 NumSounds, const FSpallEvent& Event);

	/** The sound a change makes and how it is heard (B9), without playing it: a break sound when something fell out,
	 *  shattered, a blast landed or a member broke; a hit sound otherwise, from the first layer the shot met (also when
	 *  nothing changed, like metal). A material without that sound gives way to a project stimulus's own; Sound null =
	 *  silence. Deterministic from the event's seed. A sound bridge (FMOD) may call it to reuse the choice. */
	FSpallSoundPlay BuildSound(const ASpallPanel& Panel, const FSpallChange& Change) const;

	/** Plays it: an audio component at its location with its attenuation and concurrency, destroyed when it ends. Null
	 *  for silence, without an audio device (-NoSound), or when concurrency or distance culls it. */
	UAudioComponent* PlaySound(const FSpallSoundPlay& Play);

	/** What a material without its own attenuation or concurrency is heard with: Project Settings' asset, else the
	 *  built-in one (SoundFalloffCm; MaxConcurrentSounds, farthest first). */
	USoundAttenuation* GetDefaultAttenuation() const;
	USoundConcurrency* GetDefaultConcurrency() const;

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** Spawns one burst from the world's Niagara component pool (auto-release). */
	void Spawn(const FSpallDebrisRequest& Request);

	/** Off: requests are counted, nothing is spawned or played (tests without rendering or audio). */
	bool bSpawnEffects = true;

	// What happened, for tests and the HUD.
	int32 NumBurstsRequested = 0;
	/** The last burst asked for, spawned or not (B11's test reads the material's meshes and colours from it). */
	FSpallDebrisRequest LastRequest;
	int32 NumBurstsSpawned = 0;
	int32 NumSoundsPlayed = 0;
	FName LastSound;
	/** The audio component of the last sound played (B9's test reads its attenuation and concurrency). */
	TWeakObjectPtr<UAudioComponent> LastSoundComponent;
	/** Game-thread time of the last Spawn, ms (Spall.Perf.Debris's budget is 0.1), and its three parts: the pool hands
	 *  out a component and places it, the user parameters are set, the component activates. */
	double LastSpawnMs = 0.0;
	double LastSpawnAcquireMs = 0.0;
	double LastSpawnParamsMs = 0.0;
	double LastSpawnActivateMs = 0.0;

	/** Distinct Niagara components bursts have used: the engine's pool hands finished ones back out. */
	int32 NumDistinctComponents() const { return Components.Num(); }

private:
	void OnEventApplied(ASpallPanel* Panel, const FSpallChange& Change);

	FDelegateHandle AppliedHandle;
	uint64 BurstFrame = 0;
	int32 BurstsThisFrame = 0;
	TSet<TWeakObjectPtr<UNiagaraComponent>> Components;

	/** Used when neither the material nor Project Settings name an asset. */
	UPROPERTY(Transient)
	TObjectPtr<USoundAttenuation> BuiltInAttenuation;

	UPROPERTY(Transient)
	TObjectPtr<USoundConcurrency> BuiltInConcurrency;

	/** The project stimuli's own sounds and Project Settings' sound assets, loaded once and held (no load mid-game). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UObject>> PreloadedSounds;

	/** The debris effect, resolved once (a soft-pointer lookup per burst showed in Spawn's time). */
	UPROPERTY(Transient)
	TObjectPtr<UNiagaraSystem> System;

	/** The chunk mesh a material without meshes of its own draws (the engine cube). */
	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> DefaultChunkMesh;
};
