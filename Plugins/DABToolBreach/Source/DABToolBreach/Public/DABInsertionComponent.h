#pragma once

#include "CoreMinimal.h"
#include "Components/BoxComponent.h"

#include "DABInsertionComponent.generated.h"

/**
 * The wire box around a wall's door or window. Select it (in the wall's component list or by clicking its
 * outline) and drag it with the normal move gizmo: the wall turns the move into its horizontal and vertical
 * offsets, clamps them, and snaps the handle back onto the wall. Editor-only; never collides.
 */
UCLASS(ClassGroup = DAB, meta = (DisplayName = "DAB Insertion Handle"))
class DABTOOLBREACH_API UDABInsertionComponent : public UBoxComponent
{
	GENERATED_BODY()

public:
	UDABInsertionComponent();

#if WITH_EDITOR
	virtual void PostEditComponentMove(bool bFinished) override;
#endif
};
