#pragma once

#include "CoreMinimal.h"
#include "DABTypes.h"
#include "Engine/DataAsset.h"

#include "DABInsertionPresetAsset.generated.h"

class UTexture2D;

/**
 * A door or window preset kept as an asset, next to the project's own door Blueprints. Create one with
 * Content Browser > Miscellaneous > Data Asset > DAB Insertion Preset. Walls list these beside the
 * built-in presets of Project Settings > Plugins > DAB Tool (built-ins win on a name clash).
 */
UCLASS(BlueprintType, meta = (DisplayName = "DAB Insertion Preset"))
class DABTOOLBREACH_API UDABInsertionPresetAsset : public UDataAsset
{
	GENERATED_BODY()

public:
	/** The preset. An empty Name means the asset's own name is used. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB")
	FDABInsertionPreset Preset;

	/** Picture for the builder panel's preset tiles. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "DAB")
	TSoftObjectPtr<UTexture2D> Thumbnail;

	FName GetPresetName() const;
};

/** Every insertion preset in one place: the settings' rows first, then preset assets. */
namespace DABPresets
{
	/** All presets, settings rows then assets, one per name (the first one with a name wins). */
	DABTOOLBREACH_API TArray<FDABInsertionPreset> GetAll();

	DABTOOLBREACH_API TArray<FName> GetNames();

	/** False when no preset has this name. */
	DABTOOLBREACH_API bool Find(FName Name, FDABInsertionPreset& OutPreset);
}
