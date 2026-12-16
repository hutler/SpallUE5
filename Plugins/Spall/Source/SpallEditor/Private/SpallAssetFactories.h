#pragma once

// "Spall Material" and "Spall Panel Preset" in the Content Browser's create menu (tasks/optimization_plan.md B1), under
// the Spall category their asset definitions name. A new asset starts from one of the plugin's own: the factory asks
// which (a modal list; unattended runs keep Template as set), then copies it (SpallAuthoring). "Spall Cutter" (B3) does
// the same since B10, from the built-in shapes as cutters; without one it is a square, the built-in Rect.

#include "CoreMinimal.h"
#include "Factories/Factory.h"
#include "SpallAssetFactories.generated.h"

class SWidget;
class USpallCutter;
class USpallMaterial;
class USpallPanelPreset;

namespace SpallTemplatePicker
{
	/** The picker's content: the prompt and one radio entry per template (its name, its description under it), plus a
	 *  "none" entry when NoneLabel is not empty. Choice holds the entry picked (null: none). The factories show it in a
	 *  modal window with Create and Cancel; the manual's screenshot test draws it alone (B12). */
	TSharedRef<SWidget> Body(const FText& Prompt, const TArray<UObject*>& Templates, const FText& NoneLabel, TSharedRef<UObject*> Choice);
}

UCLASS(HideCategories = Object)
class USpallMaterialFactory : public UFactory
{
	GENERATED_BODY()

public:
	USpallMaterialFactory();

	/** The material the new one copies; none: the class defaults. Set by the picker, or by a caller. */
	UPROPERTY(EditAnywhere, Category = "Spall")
	TObjectPtr<USpallMaterial> Template;

	virtual bool ConfigureProperties() override;
	virtual UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context,
		FFeedbackContext* Warn) override;
	virtual FText GetDisplayName() const override;
	virtual FText GetToolTip() const override;
	virtual FString GetDefaultNewAssetName() const override { return TEXT("PM_NewSpallMaterial"); }
};

UCLASS(HideCategories = Object)
class USpallPanelPresetFactory : public UFactory
{
	GENERATED_BODY()

public:
	USpallPanelPresetFactory();

	/** The preset whose layer stack the new one copies; none: an empty stack. Unattended runs default to the stud wall. */
	UPROPERTY(EditAnywhere, Category = "Spall")
	TObjectPtr<USpallPanelPreset> Template;

	virtual bool ConfigureProperties() override;
	virtual UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context,
		FFeedbackContext* Warn) override;
	virtual FText GetDisplayName() const override;
	virtual FText GetToolTip() const override;
	virtual FString GetDefaultNewAssetName() const override { return TEXT("DA_NewSpallPreset"); }
};

UCLASS(HideCategories = Object)
class USpallCutterFactory : public UFactory
{
	GENERATED_BODY()

public:
	USpallCutterFactory();

	/** The cutter whose outline the new one copies; none: the square. */
	UPROPERTY(EditAnywhere, Category = "Spall")
	TObjectPtr<USpallCutter> Template;

	virtual bool ConfigureProperties() override;
	virtual UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context,
		FFeedbackContext* Warn) override;
	virtual FText GetDisplayName() const override;
	virtual FText GetToolTip() const override;
	virtual FString GetDefaultNewAssetName() const override { return TEXT("SC_NewSpallCutter"); }
};
