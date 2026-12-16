#pragma once

// How the Content Browser shows Spall materials, panel presets and cutters (tasks/optimization_plan.md B1, B3): a Spall category
// (which also puts the factories under Spall in the create menu), a colour each, and "Duplicate as new" on their context
// menus, which copies an asset - a shipped one, typically - into the project (SpallAuthoring::DuplicateAsNew).

#include "CoreMinimal.h"
#include "AssetDefinitionDefault.h"
#include "SpallAssetDefinitions.generated.h"

UCLASS()
class UAssetDefinition_SpallMaterial : public UAssetDefinitionDefault
{
	GENERATED_BODY()

public:
	virtual FText GetAssetDisplayName() const override;
	virtual FLinearColor GetAssetColor() const override;
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
};

UCLASS()
class UAssetDefinition_SpallPanelPreset : public UAssetDefinitionDefault
{
	GENERATED_BODY()

public:
	virtual FText GetAssetDisplayName() const override;
	virtual FLinearColor GetAssetColor() const override;
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
};

UCLASS()
class UAssetDefinition_SpallCutter : public UAssetDefinitionDefault
{
	GENERATED_BODY()

public:
	virtual FText GetAssetDisplayName() const override;
	virtual FLinearColor GetAssetColor() const override;
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
};

namespace SpallAssetDefinitions
{
	/** The Content Browser category Spall's assets and factories live under. */
	const FAssetCategoryPath& Category();
}
