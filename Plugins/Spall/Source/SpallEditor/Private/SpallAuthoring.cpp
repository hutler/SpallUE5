#include "SpallAuthoring.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "IAssetTools.h"
#include "SpallCutter.h"
#include "SpallMaterial.h"
#include "SpallPanelPreset.h"
#include "UObject/UObjectGlobals.h"

namespace
{
	template <class T>
	TArray<T*> ShippedAssets()
	{
		IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
		Registry.ScanPathsSynchronous({TEXT("/Spall")});
		FARFilter Filter;
		Filter.PackagePaths.Add(TEXT("/Spall"));
		Filter.bRecursivePaths = true;
		Filter.ClassPaths.Add(T::StaticClass()->GetClassPathName());
		Filter.bRecursiveClasses = true;
		TArray<FAssetData> Found;
		Registry.GetAssets(Filter, Found);
		Found.Sort([](const FAssetData& A, const FAssetData& B) { return A.AssetName.LexicalLess(B.AssetName); });
		TArray<T*> Out;
		for (const FAssetData& Data : Found)
		{
			if (T* Asset = Cast<T>(Data.GetAsset())) { Out.Add(Asset); }
		}
		return Out;
	}

	/** A copy of Template in Outer with only the factory's flags (none of the template's: it is a plugin asset). */
	template <class T>
	T* CopyOf(const T* Template, UObject* Outer, FName Name, EObjectFlags Flags)
	{
		T* Copy = CastChecked<T>(StaticDuplicateObject(Template, Outer, Name, RF_NoFlags));
		Copy->SetFlags(Flags);
		return Copy;
	}
}

TArray<USpallMaterial*> SpallAuthoring::MaterialTemplates() { return ShippedAssets<USpallMaterial>(); }
TArray<USpallPanelPreset*> SpallAuthoring::PresetTemplates() { return ShippedAssets<USpallPanelPreset>(); }
TArray<USpallCutter*> SpallAuthoring::CutterTemplates() { return ShippedAssets<USpallCutter>(); }

USpallMaterial* SpallAuthoring::NewMaterial(UObject* Outer, FName Name, EObjectFlags Flags, const USpallMaterial* Template)
{
	return Template ? CopyOf(Template, Outer, Name, Flags) : NewObject<USpallMaterial>(Outer, Name, Flags);
}

USpallPanelPreset* SpallAuthoring::NewPreset(UObject* Outer, FName Name, EObjectFlags Flags, const USpallPanelPreset* Template)
{
	return Template ? CopyOf(Template, Outer, Name, Flags) : NewObject<USpallPanelPreset>(Outer, Name, Flags);
}

USpallCutter* SpallAuthoring::NewCutter(UObject* Outer, FName Name, EObjectFlags Flags, const USpallCutter* Template)
{
	return Template ? CopyOf(Template, Outer, Name, Flags) : NewObject<USpallCutter>(Outer, Name, Flags);
}

FText SpallAuthoring::DescriptionOf(const UObject* Asset)
{
	if (const USpallMaterial* M = Cast<USpallMaterial>(Asset)) { return FText::FromString(M->Description); }
	if (const USpallPanelPreset* P = Cast<USpallPanelPreset>(Asset)) { return FText::FromString(P->Description); }
	if (const USpallCutter* C = Cast<USpallCutter>(Asset)) { return FText::FromString(C->Description); }
	return FText::GetEmpty();
}

bool SpallAuthoring::IsLibraryPackage(const FString& PackageName)
{
	return PackageName.StartsWith(TEXT("/Spall/"));
}

FText SpallAuthoring::LibrarySaveWarning(const FString& PackageName)
{
	return FText::Format(NSLOCTEXT("SpallAuthoring", "LibrarySave",
		"{0} is in Spall's starter library, which a plugin update replaces. Copy it instead (right-click > Duplicate as new, or create a Spall asset and pick it as the template) and change the copy."),
		FText::FromString(PackageName));
}

FString SpallAuthoring::DefaultFolderFor(const UObject* Asset)
{
	return Asset && Asset->IsA<USpallPanelPreset>() ? TEXT("/Game/Spall/Presets") : TEXT("/Game/Spall/Materials");
}

UObject* SpallAuthoring::DuplicateAsNew(UObject* Source, const FString& Folder)
{
	if (!Source || Folder.IsEmpty() || Folder == TEXT("/Spall") || Folder.StartsWith(TEXT("/Spall/"))) { return nullptr; }
	IAssetTools& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
	FString PackageName, AssetName;
	Tools.CreateUniqueAssetName(Folder / Source->GetName(), TEXT("_Copy"), PackageName, AssetName);
	return Tools.DuplicateAsset(AssetName, Folder, Source);
}
