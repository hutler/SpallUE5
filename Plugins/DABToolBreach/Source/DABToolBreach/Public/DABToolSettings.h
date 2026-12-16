#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Engine/EngineTypes.h"
#include "DABTypes.h"

#include "DABToolSettings.generated.h"

class AVolume;
class UMaterialInterface;

/** A named set of volume classes: a room gets one volume of each (Project Settings > Plugins > DAB Tool). */
USTRUCT(BlueprintType)
struct DABTOOLBREACH_API FDABRoomVolumeSet
{
	GENERATED_BODY()

	/** Shown in the DAB Builder panel's set list. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Room volumes")
	FName Name;

	/** One volume of each class is made for a room; a room that has one of a class keeps it. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Room volumes")
	TArray<TSoftClassPtr<AVolume>> Classes;
};

/**
 * Project-wide defaults and presets for DAB Tool: Project Settings > Plugins > DAB Tool.
 * Stored in the project's DefaultGame.ini under [/Script/DABToolBreach.DABToolSettings], so they ship with
 * the project and are readable at runtime. All lengths in centimetres.
 */
UCLASS(config = Game, defaultconfig, meta = (DisplayName = "DAB Tool"))
class DABTOOLBREACH_API UDABToolSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UDABToolSettings(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	static const UDABToolSettings* Get() { return GetDefault<UDABToolSettings>(); }

	/** The insertion preset with this name, or null. Names are compared case-insensitively. */
	const FDABInsertionPreset* FindInsertionPreset(FName PresetName) const;

	/** The wall style with this name, or null. */
	const FDABWallStyle* FindWallStyle(FName StyleName) const;

	/** Object path of the neutral grey material the plugin ships. */
	static const TCHAR* DefaultMaterialPath;

	/**
	 * Loads a material slot: the given one, else the plugin's M_DAB_Default, else the engine's default
	 * surface material. Never null, so a missing asset shows grey instead of breaking generation.
	 */
	static UMaterialInterface* ResolveMaterial(const TSoftObjectPtr<UMaterialInterface>& Material);

#if WITH_EDITOR
	virtual FText GetSectionText() const override;
	virtual FText GetSectionDescription() const override;
#endif

	// ---- Walls ----

	/** Thickness a new wall gets, cm. */
	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Walls", meta = (ClampMin = "1", Units = "cm"))
	float DefaultWallThickness = 20.f;

	/** The thicknesses offered as one-click chips in the panel and the wall's details, cm. */
	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Walls")
	TArray<float> WallThicknessPresets;

	// ---- Columns ----

	/** Pillar size along its local X, cm. */
	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Columns", meta = (ClampMin = "1", Units = "cm"))
	float DefaultColumnWidth = 30.f;

	/** Pillar size along its local Y, cm. */
	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Columns", meta = (ClampMin = "1", Units = "cm"))
	float DefaultColumnLength = 30.f;

	/** Pillar interior height, floor to ceiling, cm. The buffers come on top of it. */
	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Columns", meta = (ClampMin = "1", Units = "cm"))
	float DefaultColumnHeight = 300.f;

	/**
	 * Room left under the interior floor, cm (the "intersection buffer"), for the floor between storeys. A storey
	 * stacked on another leaves ceiling buffer + floor buffer between them. Nothing is generated in it.
	 */
	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Columns", meta = (ClampMin = "0", Units = "cm"))
	float DefaultFloorBuffer = 10.f;

	/** Room left above the interior ceiling, cm (the "intersection buffer"). Nothing is generated in it. */
	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Columns", meta = (ClampMin = "0", Units = "cm"))
	float DefaultCeilingBuffer = 10.f;

	// ---- Materials (empty = the plugin's neutral default, M_DAB_Default) ----

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Materials")
	TSoftObjectPtr<UMaterialInterface> ColumnMaterial;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Materials")
	TSoftObjectPtr<UMaterialInterface> WallOuterMaterial;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Materials")
	TSoftObjectPtr<UMaterialInterface> WallInnerMaterial;

	/** Wall ends, top and bottom. */
	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Materials")
	TSoftObjectPtr<UMaterialInterface> WallEdgeMaterial;

	/** The faces an opening cuts into the wall. */
	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Materials")
	TSoftObjectPtr<UMaterialInterface> RevealMaterial;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Materials")
	TSoftObjectPtr<UMaterialInterface> FrameMaterial;

	/** World-space size one UV unit covers on every generated face, cm. */
	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Materials", meta = (ClampMin = "1", Units = "cm"))
	float UVTileSize = 100.f;

	// ---- Presets ----

	/** Doors, windows and other openings. Projects can add more as DAB insertion preset assets. */
	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Presets", meta = (TitleProperty = "Name"))
	TArray<FDABInsertionPreset> InsertionPresets;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Presets", meta = (TitleProperty = "Name"))
	TArray<FDABWallStyle> WallStyles;

	// ---- Bake ----

	/** Content folder baked static meshes are written to. */
	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Bake", meta = (ContentDir))
	FDirectoryPath BakeFolder;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Bake")
	EDABCollisionMode WallCollision = EDABCollisionMode::ComplexAsSimple;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Bake")
	EDABCollisionMode ColumnCollision = EDABCollisionMode::SimpleBox;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Bake")
	bool bBakeNanite = false;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Bake")
	bool bBakeLightmapUVs = true;

	/**
	 * Named sets of volume classes for rooms. The DAB Builder panel picks one (per user), and the Volume tool and the
	 * panel's buttons make one volume of each class in it for a room. Avoid Blocking volumes: they block the player.
	 */
	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Room volumes", meta = (TitleProperty = "Name"))
	TArray<FDABRoomVolumeSet> RoomVolumeSets;

	/** The room volume set with this name, or null. */
	const FDABRoomVolumeSet* FindRoomVolumeSet(FName SetName) const;
};
