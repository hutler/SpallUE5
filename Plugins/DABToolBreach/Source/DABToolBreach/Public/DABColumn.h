#pragma once

#include "CoreMinimal.h"
#include "DABGeometry.h"
#include "GameFramework/Actor.h"

#include "DABColumn.generated.h"

class UDynamicMeshComponent;
class UMaterialInterface;

/**
 * A pillar. The only DAB piece the user places: link pillars and walls appear between them.
 * Origin at the centre of its base (the bottom of the floor buffer), so it stands on what it is put on.
 * Only its yaw is used; keep pitch, roll and scale at their defaults and size it with Width/Length/Height.
 */
UCLASS(meta = (DisplayName = "DAB Column"))
class DABTOOLBREACH_API ADABColumn : public AActor
{
	GENERATED_BODY()

public:
	ADABColumn();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DAB Column")
	TObjectPtr<UDynamicMeshComponent> Mesh;

	/** Size along the pillar's local X, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Column", meta = (ClampMin = "1", Units = "cm"))
	float Width = 30.f;

	/** Size along the pillar's local Y, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Column", meta = (ClampMin = "1", Units = "cm"))
	float Length = 30.f;

	/** Interior height, floor to ceiling, cm. The buffers come on top of it. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Column", meta = (ClampMin = "1", Units = "cm"))
	float Height = 300.f;

	/** Room left under the interior floor, cm, for the floor between storeys (the "intersection buffer"). Nothing is generated in it; the walls cover it. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Column|Buffers", meta = (ClampMin = "0", Units = "cm"))
	float FloorBuffer = 10.f;

	/** Room left above the interior ceiling, cm, for the floor of the storey above. Nothing is generated in it; the walls cover it. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Column|Buffers", meta = (ClampMin = "0", Units = "cm"))
	float CeilingBuffer = 10.f;

	/**
	 * Pillars this one is linked to; one wall per link. Links are mirrored: adding a pillar here adds this
	 * one to its list, removing it here removes the wall and the other side's entry.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Column")
	TArray<TObjectPtr<ADABColumn>> LinkedColumns;

	/** Empty uses the project's default column material. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB Column")
	TObjectPtr<UMaterialInterface> Material;

	/** Problems with this pillar, refreshed on every rebuild. */
	UPROPERTY(VisibleAnywhere, Transient, Category = "DAB Column")
	TArray<FString> Warnings;

	/** Floor buffer + interior height + ceiling buffer. */
	float GetTotalHeight() const { return FloorBuffer + Height + CeilingBuffer; }

	/** World Z of the interior floor. */
	double GetFloorZ() const;

	FDABPillarFootprint GetFootprint() const;

	/** Rebuilds this pillar's own mesh and materials (not its walls). */
	void RebuildMesh();

	/** Copies sizes and buffers from the project settings. Called for newly spawned pillars only. */
	void ApplySettingsDefaults();

	virtual void OnConstruction(const FTransform& Transform) override;
	/**
	 * Never in a cooked game: a cook leaves out objects that load neither on a client nor on a server, so a cooked
	 * game shows only the baked static meshes (DABBake, editor module; the cook fails while one of a level's pillars
	 * or walls is not baked or changed since its bake). Not bIsEditorOnlyActor: that also hides the actor from every
	 * game view, so play-in-editor and Game View (G) would show an unbaked building as nothing.
	 */
	virtual bool NeedsLoadForClient() const override { return false; }
	virtual bool NeedsLoadForServer() const override { return false; }

	virtual void PostActorCreated() override;
	virtual void Destroyed() override;

#if WITH_EDITOR
	/** Also runs after every undo and redo (with no property), which is how meshes follow an undo. */
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditMove(bool bFinished) override;
#endif
};
