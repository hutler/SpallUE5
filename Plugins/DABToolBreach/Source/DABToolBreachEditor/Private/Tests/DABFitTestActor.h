// A test-only insertion actor for Actor Fit (DABInsertionTests.cpp): a door the plugin knows nothing about, with its
// pivot away from its bottom centre and a large hidden trigger that must not be measured.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "DABFitTestActor.generated.h"

class USphereComponent;
class UStaticMeshComponent;

/**
 * The engine's 100 cm cube scaled to 10 x 100 x 220 cm and moved to (30, 50, 120): measured in opening space it spans
 * X 25..35, Y 0..100, Z 10..230, so its bottom centre is (30, 50, 10), not the pivot. The trigger sphere (radius 300,
 * hidden in game like every shape component) would make it 600 cm wide if it were counted, and the editor-only helper
 * cube (300 cm, visible in the editor) 300 cm wide.
 */
UCLASS(NotPlaceable, HideDropdown, Transient)
class ADABFitTestActor : public AActor
{
	GENERATED_BODY()

public:
	ADABFitTestActor();

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Box;

	UPROPERTY()
	TObjectPtr<USphereComponent> Trigger;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Helper;
};
