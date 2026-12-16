#pragma once

#include "CoreMinimal.h"
#include "DABInsertionActor.h"
#include "GameFramework/Actor.h"

#include "DABExampleWindow.generated.h"

class UStaticMeshComponent;

/**
 * Reference window for DAB insertion presets: a glass pane sized to the opening. The wall's procedural frame
 * (or a frame mesh) goes around it. Same local frame as ADABExampleDoor.
 */
UCLASS(meta = (DisplayName = "DAB Example Window"))
class DABTOOLBREACH_API ADABExampleWindow : public AActor, public IDABInsertionActor
{
	GENERATED_BODY()

public:
	ADABExampleWindow();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DAB Window")
	TObjectPtr<USceneComponent> Root;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DAB Window")
	TObjectPtr<UStaticMeshComponent> Pane;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DAB Window", meta = (ClampMin = "0.1", Units = "cm"))
	float PaneThickness = 1.f;

	/** Empty uses the plugin's M_DAB_Glass (or M_DAB_Default if that is missing). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DAB Window")
	TSoftObjectPtr<UMaterialInterface> GlassMaterial;

	UPROPERTY(VisibleAnywhere, Transient, BlueprintReadOnly, Category = "DAB Window")
	FDABOpeningInfo LastInfo;

	virtual void DAB_Configure_Implementation(const FDABOpeningInfo& Info) override;
};
