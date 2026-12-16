#include "SpallAssetDefinitions.h"

#include "ContentBrowserMenuContexts.h"
#include "Editor.h"
#include "Misc/DelayedAutoRegister.h"
#include "Styling/AppStyle.h"
#include "SpallAuthoring.h"
#include "SpallCutter.h"
#include "SpallMaterial.h"
#include "SpallPanelPreset.h"
#include "ToolMenus.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SpallAssetDefinitions)

#define LOCTEXT_NAMESPACE "SpallAssetDefinitions"

const FAssetCategoryPath& SpallAssetDefinitions::Category()
{
	static const FAssetCategoryPath Spall(LOCTEXT("SpallCategory", "Spall"));
	return Spall;
}

FText UAssetDefinition_SpallMaterial::GetAssetDisplayName() const { return LOCTEXT("SpallMaterial", "Spall Material"); }
FLinearColor UAssetDefinition_SpallMaterial::GetAssetColor() const { return FColor(214, 120, 60); }
TSoftClassPtr<UObject> UAssetDefinition_SpallMaterial::GetAssetClass() const { return USpallMaterial::StaticClass(); }

TConstArrayView<FAssetCategoryPath> UAssetDefinition_SpallMaterial::GetAssetCategories() const
{
	static const FAssetCategoryPath Categories[] = {SpallAssetDefinitions::Category()};
	return Categories;
}

FText UAssetDefinition_SpallPanelPreset::GetAssetDisplayName() const { return LOCTEXT("SpallPanelPreset", "Spall Panel Preset"); }
FLinearColor UAssetDefinition_SpallPanelPreset::GetAssetColor() const { return FColor(176, 150, 96); }
TSoftClassPtr<UObject> UAssetDefinition_SpallPanelPreset::GetAssetClass() const { return USpallPanelPreset::StaticClass(); }

TConstArrayView<FAssetCategoryPath> UAssetDefinition_SpallPanelPreset::GetAssetCategories() const
{
	static const FAssetCategoryPath Categories[] = {SpallAssetDefinitions::Category()};
	return Categories;
}

FText UAssetDefinition_SpallCutter::GetAssetDisplayName() const { return LOCTEXT("SpallCutter", "Spall Cutter"); }
FLinearColor UAssetDefinition_SpallCutter::GetAssetColor() const { return FColor(150, 96, 70); }
TSoftClassPtr<UObject> UAssetDefinition_SpallCutter::GetAssetClass() const { return USpallCutter::StaticClass(); }

TConstArrayView<FAssetCategoryPath> UAssetDefinition_SpallCutter::GetAssetCategories() const
{
	static const FAssetCategoryPath Categories[] = {SpallAssetDefinitions::Category()};
	return Categories;
}

namespace MenuExtension_Spall
{
	void DuplicateAsNew(const FToolMenuContext& InContext)
	{
		const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext);
		if (!Context) { return; }
		TArray<UObject*> Made;
		for (UObject* Source : Context->LoadSelectedObjects<UObject>())
		{
			if (!Source->IsA<USpallMaterial>() && !Source->IsA<USpallPanelPreset>()) { continue; }
			if (UObject* Copy = SpallAuthoring::DuplicateAsNew(Source, SpallAuthoring::DefaultFolderFor(Source))) { Made.Add(Copy); }
		}
		if (Made.Num() > 0 && GEditor) { GEditor->SyncBrowserToObjects(Made); }
	}

	void AddEntry(UClass* AssetClass, const FText& Label)
	{
		UToolMenu* Menu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(AssetClass);
		FToolMenuSection& Section = Menu->FindOrAddSection("GetAssetActions");
		FToolUIAction Action;
		Action.ExecuteAction = FToolMenuExecuteAction::CreateStatic(&DuplicateAsNew);
		Section.AddMenuEntry("SpallDuplicateAsNew", Label,
			LOCTEXT("DuplicateAsNewTip", "Copies the selected assets into the project (/Game/Spall/...) as new, unlinked assets, ready to change: the shipped ones stay as they are."),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Duplicate"), Action);
	}

	static FDelayedAutoRegisterHelper DelayedAutoRegister(EDelayedRegisterRunPhase::EndOfEngineInit, []
	{
		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateLambda([]()
		{
			FToolMenuOwnerScoped OwnerScoped(UE_MODULE_NAME);
			AddEntry(USpallMaterial::StaticClass(), LOCTEXT("DuplicateMaterial", "Duplicate as new Spall material"));
			AddEntry(USpallPanelPreset::StaticClass(), LOCTEXT("DuplicatePreset", "Duplicate as new Spall panel preset"));
		}));
	});
}

#undef LOCTEXT_NAMESPACE
