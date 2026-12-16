#include "DABToolSettings.h"

#include "DABExampleDoor.h"
#include "DABExampleWindow.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"

#define LOCTEXT_NAMESPACE "DABToolSettings"

const TCHAR* UDABToolSettings::DefaultMaterialPath = TEXT("/DABToolBreach/M_DAB_Default.M_DAB_Default");

namespace
{
	FDABInsertionPreset MakeInsertion(const TCHAR* Name, EDABInsertionKind Kind, float Width, float Height, float Sill)
	{
		FDABInsertionPreset Preset;
		Preset.Name = FName(Name);
		Preset.Kind = Kind;
		Preset.Width = Width;
		Preset.Height = Height;
		Preset.DefaultSill = Sill;
		return Preset;
	}
}

UDABToolSettings::UDABToolSettings(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	CategoryName = TEXT("Plugins");
	SectionName = TEXT("DABToolBreach");

	WallThicknessPresets = { 10.f, 15.f, 20.f, 25.f, 30.f, 40.f };

	InsertionPresets.Add(MakeInsertion(TEXT("Door"), EDABInsertionKind::Door, 90.f, 210.f, 0.f));
	FDABInsertionPreset ExampleDoor = MakeInsertion(TEXT("Door (example actor)"), EDABInsertionKind::Door, 90.f, 210.f, 0.f);
	ExampleDoor.ActorClass = TSoftClassPtr<AActor>(ADABExampleDoor::StaticClass());
	InsertionPresets.Add(ExampleDoor);
	InsertionPresets.Add(MakeInsertion(TEXT("Double door"), EDABInsertionKind::Door, 180.f, 210.f, 0.f));
	InsertionPresets.Add(MakeInsertion(TEXT("Garage door"), EDABInsertionKind::Door, 240.f, 220.f, 0.f));
	InsertionPresets.Add(MakeInsertion(TEXT("Window"), EDABInsertionKind::Window, 120.f, 120.f, 90.f));
	FDABInsertionPreset ExampleWindow = MakeInsertion(TEXT("Window (example actor)"), EDABInsertionKind::Window, 120.f, 120.f, 90.f);
	ExampleWindow.ActorClass = TSoftClassPtr<AActor>(ADABExampleWindow::StaticClass());
	InsertionPresets.Add(ExampleWindow);

	FDABWallStyle DefaultStyle;
	DefaultStyle.Name = TEXT("Default 20 cm");
	DefaultStyle.Thickness = 20.f;
	WallStyles.Add(DefaultStyle);

	BakeFolder.Path = TEXT("/Game/DAB/Baked");

	// Engine classes by path: the runtime module needs no headers for them.
	auto VolumeClass = [](const TCHAR* Path) { return TSoftClassPtr<AVolume>(FSoftObjectPath(Path)); };
	FDABRoomVolumeSet Trigger;
	Trigger.Name = TEXT("Trigger");
	Trigger.Classes = { VolumeClass(TEXT("/Script/Engine.TriggerVolume")) };
	RoomVolumeSets.Add(Trigger);
	FDABRoomVolumeSet Interior;
	Interior.Name = TEXT("Interior");
	Interior.Classes = { VolumeClass(TEXT("/Script/Engine.TriggerVolume")), VolumeClass(TEXT("/Script/Engine.AudioVolume")), VolumeClass(TEXT("/Script/Engine.PostProcessVolume")) };
	RoomVolumeSets.Add(Interior);

	const TSoftObjectPtr<UMaterialInterface> Neutral{ FSoftObjectPath(DefaultMaterialPath) };
	for (TSoftObjectPtr<UMaterialInterface>* Slot : {
			 &ColumnMaterial, &WallOuterMaterial, &WallInnerMaterial, &WallEdgeMaterial, &RevealMaterial, &FrameMaterial })
	{
		*Slot = Neutral;
	}
}

UMaterialInterface* UDABToolSettings::ResolveMaterial(const TSoftObjectPtr<UMaterialInterface>& Material)
{
	if (!Material.IsNull())
	{
		if (UMaterialInterface* Loaded = Material.LoadSynchronous())
		{
			return Loaded;
		}
	}
	if (UMaterialInterface* Neutral = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(DefaultMaterialPath)).LoadSynchronous())
	{
		return Neutral;
	}
	return UMaterial::GetDefaultMaterial(MD_Surface);
}

const FDABInsertionPreset* UDABToolSettings::FindInsertionPreset(FName PresetName) const
{
	// FName comparison is already case-insensitive.
	return InsertionPresets.FindByPredicate([PresetName](const FDABInsertionPreset& Preset) { return Preset.Name == PresetName; });
}

const FDABWallStyle* UDABToolSettings::FindWallStyle(FName StyleName) const
{
	return WallStyles.FindByPredicate([StyleName](const FDABWallStyle& Style) { return Style.Name == StyleName; });
}

#if WITH_EDITOR
FText UDABToolSettings::GetSectionText() const
{
	return LOCTEXT("SectionText", "DAB Tool");
}

FText UDABToolSettings::GetSectionDescription() const
{
	return LOCTEXT("SectionDescription", "Defaults and presets for DAB Tool pillars, walls, doors and windows, and baking.");
}
#endif

const FDABRoomVolumeSet* UDABToolSettings::FindRoomVolumeSet(FName SetName) const
{
	return RoomVolumeSets.FindByPredicate([SetName](const FDABRoomVolumeSet& Set) { return Set.Name == SetName; });
}

#undef LOCTEXT_NAMESPACE
