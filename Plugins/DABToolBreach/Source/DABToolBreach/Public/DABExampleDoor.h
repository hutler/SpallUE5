#pragma once

#include "CoreMinimal.h"
#include "DABInsertionActor.h"
#include "GameFramework/Actor.h"

#include "DABExampleDoor.generated.h"

class UBoxComponent;
class UStaticMeshComponent;

/**
 * Reference door for DAB insertion presets: a leaf on a hinge that swings inward when a pawn walks into its
 * trigger. Shows the whole IDABInsertionActor contract; copy it, or build the same thing as a Blueprint.
 * Local frame (set by the wall): origin at the opening's bottom centre on the wall's centre plane, X out of
 * the Outer face, Y along the wall, Z up.
 */
UCLASS(meta = (DisplayName = "DAB Example Door"))
class DABTOOLBREACH_API ADABExampleDoor : public AActor, public IDABInsertionActor
{
	GENERATED_BODY()

public:
	ADABExampleDoor();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DAB Door")
	TObjectPtr<USceneComponent> Root;

	/** Sits on the hinge side; rotating it swings the leaf. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DAB Door")
	TObjectPtr<USceneComponent> Hinge;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DAB Door")
	TObjectPtr<UStaticMeshComponent> Leaf;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DAB Door")
	TObjectPtr<UBoxComponent> Trigger;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DAB Door", meta = (ClampMin = "0.5", Units = "cm"))
	float LeafThickness = 4.f;

	/** Gap between the leaf and the opening on the sides and top. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DAB Door", meta = (ClampMin = "0", Units = "cm"))
	float Clearance = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DAB Door", meta = (ClampMin = "0.05", Units = "s"))
	float SwingTime = 0.6f;

	/** Answer DAB_GetDesiredOpening with OwnSize: the door decides the hole when its preset asks it to. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DAB Door")
	bool bUseOwnSize = false;

	/** Width and height of the opening this door wants, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DAB Door", meta = (EditCondition = "bUseOwnSize"))
	FVector2D OwnSize = FVector2D(100.0, 220.0);

	/** What the wall told the door last. */
	UPROPERTY(VisibleAnywhere, Transient, BlueprintReadOnly, Category = "DAB Door")
	FDABOpeningInfo LastInfo;

	UFUNCTION(BlueprintCallable, Category = "DAB Door")
	void SetDoorOpen(bool bOpen);

	/** Hinge yaw when fully open: the leaf swings to the Inner side. */
	UFUNCTION(BlueprintPure, Category = "DAB Door")
	float GetOpenYaw() const;

	virtual void Tick(float DeltaSeconds) override;

	virtual void DAB_Configure_Implementation(const FDABOpeningInfo& Info) override;
	virtual bool DAB_GetDesiredOpening_Implementation(float& Width, float& Height) const override;

private:
	UFUNCTION()
	void OnTriggerBegin(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp,
		int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);

	UFUNCTION()
	void OnTriggerEnd(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32 OtherBodyIndex);

	float OpenAmount = 0.f;
	float TargetAmount = 0.f;
};
