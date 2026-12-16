#include "DABInsertionPresetAsset.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "DABToolSettings.h"

FName UDABInsertionPresetAsset::GetPresetName() const
{
	return Preset.Name.IsNone() ? GetFName() : Preset.Name;
}

namespace DABPresets
{
	TArray<FDABInsertionPreset> GetAll()
	{
		TArray<FDABInsertionPreset> All;
		auto AddUnique = [&All](const FDABInsertionPreset& Preset)
		{
			if (!Preset.Name.IsNone() && !All.ContainsByPredicate([&Preset](const FDABInsertionPreset& P) { return P.Name == Preset.Name; }))
			{
				All.Add(Preset);
			}
		};

		for (const FDABInsertionPreset& Row : UDABToolSettings::Get()->InsertionPresets)
		{
			AddUnique(Row);
		}

		if (IAssetRegistry* Registry = IAssetRegistry::Get())
		{
			TArray<FAssetData> Assets;
			Registry->GetAssetsByClass(UDABInsertionPresetAsset::StaticClass()->GetClassPathName(), Assets, true);
			Assets.Sort([](const FAssetData& L, const FAssetData& R) { return L.PackageName.LexicalLess(R.PackageName); });
			for (const FAssetData& Data : Assets)
			{
				if (const UDABInsertionPresetAsset* Asset = Cast<UDABInsertionPresetAsset>(Data.GetAsset()))
				{
					FDABInsertionPreset Preset = Asset->Preset;
					Preset.Name = Asset->GetPresetName();
					AddUnique(Preset);
				}
			}
		}
		return All;
	}

	TArray<FName> GetNames()
	{
		TArray<FName> Names;
		for (const FDABInsertionPreset& Preset : GetAll())
		{
			Names.Add(Preset.Name);
		}
		return Names;
	}

	bool Find(FName Name, FDABInsertionPreset& OutPreset)
	{
		if (Name.IsNone())
		{
			return false;
		}
		if (const FDABInsertionPreset* Row = UDABToolSettings::Get()->FindInsertionPreset(Name))
		{
			OutPreset = *Row;
			return true;
		}
		for (const FDABInsertionPreset& Preset : GetAll())
		{
			if (Preset.Name == Name)
			{
				OutPreset = Preset;
				return true;
			}
		}
		return false;
	}
}
