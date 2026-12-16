#pragma once

// What a material does to each stimulus (SPEC-spall-panel). A physical material, so it also gives the game its
// surface for footsteps and impact effects; a project whose own physical material class cannot derive from this one
// maps its materials through USpallSettings::MaterialLinks instead.

#include "CoreMinimal.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "SpallTypes.h"
#include "SpallMaterial.generated.h"

class UMaterialInterface;
class UNiagaraSystem;
class USoundAttenuation;
class USoundBase;
class USoundConcurrency;
class UStaticMesh;

UCLASS(BlueprintType)
class SPALL_API USpallMaterial : public UPhysicalMaterial
{
	GENERATED_BODY()

public:
	USpallMaterial();

#if WITH_EDITORONLY_DATA
	/** What this asset is for and what to change in a copy (tasks/optimization_plan.md B10: the starter library's notes,
	 *  shown when a new asset picks its template; a copy keeps them, so rewrite them for your own). Editor only; a plain
	 *  string, not text: notes set by script would be culture-invariant text, which the editor flags on every asset. */
	UPROPERTY(EditAnywhere, Category = "Spall", meta = (MultiLine = true))
	FString Description;
#endif

	/** One row per stimulus, in ESpallStimulus order (each row titled by its stimulus). */
	UPROPERTY(EditAnywhere, EditFixedSize, BlueprintReadOnly, Category = "Spall", meta = (TitleProperty = "Stimulus"))
	TArray<FSpallResponse> Responses;

	/** Rows for the project's own stimuli (Project Settings > Spall > Stimuli; tasks/optimization_plan.md B2), by name. A
	 *  project stimulus without a row here answers as its LikeBuiltIn row above. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall", meta = (TitleProperty = "Stimulus"))
	TArray<FSpallProjectResponse> ProjectResponses;

	/** Drawn on the faces a cut opens (gypsum core, end grain). Empty: the face material. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall")
	TObjectPtr<UMaterialInterface> RimMaterial;

	/** For the game's audio and for a sound bridge: what this material sounds like when it breaks. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall")
	FName SoundTag;

	/** Played where a shot lands in this material (a hole, or nothing for metal). One a change, picked by the event's seed. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Feedback")
	TArray<TObjectPtr<USoundBase>> HitSounds;

	/** Played when a piece of this material falls out, a pane shatters, a blast opens it or a member of it breaks. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Feedback")
	TArray<TObjectPtr<USoundBase>> BreakSounds;

	/** How this material's hit and break sounds are heard: distance, falloff, spatialisation (B9). Empty: Project
	 *  Settings > Spall > Sounds. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Feedback")
	TObjectPtr<USoundAttenuation> SoundAttenuation;

	/** How many of these sounds play at once and which give way (B9); every material naming the same asset shares its
	 *  limit. Empty: Project Settings > Spall > Sounds (one group for all materials without their own). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Feedback")
	TObjectPtr<USoundConcurrency> SoundConcurrency;

	/** Colour of this material's debris chunks. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Feedback")
	FLinearColor DebrisColor = FLinearColor(0.8f, 0.79f, 0.76f, 1.f);

	/** Dust tint and opacity; alpha 0 = no dust (glass, metal). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Feedback")
	FLinearColor DustColor = FLinearColor(0.85f, 0.82f, 0.75f, 0.35f);

	/** Decoration along the edges a cut makes (Siege's broken-edge pieces: torn paper, splinters, shards). Never on the
	 *  panel's own outline or its doors and windows. Cosmetic: no collision, no shadow, not hashed or replicated. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Edges")
	TObjectPtr<UStaticMesh> EdgeMesh;

	/** Drawn on the edge pieces. Empty: the rim material. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Edges")
	TObjectPtr<UMaterialInterface> EdgeMaterial;

	/** One piece about every this many cm of cut edge (alternating faces at random). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Edges", meta = (ClampMin = "1.0", Units = "cm"))
	float EdgeSpacingCm = 6.f;

	/** The edge mesh's scale: X points into the hole, Y along the edge, Z out of the face (the 1 m cube: 0.03 = 3 cm). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Edges")
	FVector EdgeScale = FVector(0.03, 0.02, 0.003);

	/** Each piece is scaled by a random factor in this range. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Edges")
	FVector2D EdgeScaleRange = FVector2D(0.6, 1.4);

	/** How far each piece bends out of the face, degrees (random in the range). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Edges")
	FVector2D EdgeTiltDegrees = FVector2D(10.0, 50.0);

	/** The meshes this material's debris chunks draw, used in turn (B8); empty: the engine cube. At most four. Scaled like
	 *  the 1 m cube (a mesh 100 cm across reads as ChunkScale x 100 cm). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Feedback")
	TArray<TObjectPtr<UStaticMesh>> ChunkMeshes;

	/** This material's own debris effect (B8); empty: Project Settings' (NS_Spall_Debris). It must declare the same user
	 *  parameters as NS_Spall_Debris (FSpallDebrisParams); validation says what it lacks. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Feedback")
	TObjectPtr<UNiagaraSystem> DebrisSystem;

	/** Debris chunks for each square metre that breaks off (SPEC-spall-debris; capped per piece). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Feedback", meta = (ClampMin = "0.0"))
	float ChunksPerSquareMetre = 40.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall", meta = (ClampMin = "0.0"))
	float SimplifyToleranceMm = 0.5f;

	/** Wallbangs (USpallGameplayLibrary::TracePenetration): the share of a bullet's damage left after it passes one intact
	 *  layer (or member) of this material; 1 loses nothing. A stimulus whose response here does not penetrate, or 0 here,
	 *  stops the bullet. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float PenetrationKeep = 0.8f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall", meta = (ClampMin = "16"))
	int32 MaxVerticesPerLayer = 4000;

	/** Remove complete cells touched by a cut. One grid repeats per UV tile on the sheet face. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Pattern")
	bool bCutAlongPattern = false;

	/** Number of units across and up one UV repeat. Each cell must span at least 1 cm. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Pattern", meta = (EditCondition = "bCutAlongPattern"))
	FIntPoint PatternCells = FIntPoint(4, 8);

	/** Move alternate rows by half a cell for running bond. Use an even number of rows. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Pattern", meta = (EditCondition = "bCutAlongPattern"))
	bool bStaggerRows = true;

	/** UV location of the grid origin relative to the bottom left. Positive V moves down the panel. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Pattern", meta = (EditCondition = "bCutAlongPattern"))
	FVector2D PatternOffsetUV = FVector2D::ZeroVector;

	bool HasValidPattern() const;

	/** Texture repeat, in cm. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall", meta = (ClampMin = "1.0"))
	float UVScaleCm = 100.f;

	/** The row for a stimulus: a built-in's own; a project stimulus's row, or its LikeBuiltIn row when it has none; an
	 *  unknown value's "nothing happens". Reads the stimulus list: game thread (a panel resolves its tables as it builds). */
	const FSpallResponse& Response(ESpallStimulus Stimulus) const;
	bool IsBreakableBy(ESpallStimulus Stimulus) const { return Response(Stimulus).Kind != ESpallResponseKind::None; }

	/** Fills every row with one response (handy for glass, metal and tests). */
	void SetAll(const FSpallResponse& Row);

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;
	virtual void PostLoad() override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
	/** Titles every row with its stimulus (Low ... HardBreach). */
	void NameRows();
#endif
	/** The same checks, usable at run time and in tests. Empty = valid. Includes every limit the details panel enforces,
	 *  since code and MCP tools can set values past them (tasks/optimization_plan.md B4). */
	TArray<FText> Problems() const;

	/** Settings that contradict each other or do nothing where they are (B4): reported as warnings, never invalid. */
	TArray<FText> Warnings() const;

	/** A built-in row's name in messages (Low ... HardBreach). */
	static FText RowName(int32 Index);
};
