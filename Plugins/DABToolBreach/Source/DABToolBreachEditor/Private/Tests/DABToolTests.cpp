// M0 automation tests. Run headless with Tools/test.ps1 (filter "DABTool").
// Every test asserts exact values: a default that drifts, a page that is not registered, or a mesh
// that is a millimetre off must fail, not "look about right".

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DABExampleDoor.h"
#include "DABExampleWindow.h"
#include "DABGeometry.h"
#include "DABToolSettings.h"

#include "GeometryScript/MeshMaterialFunctions.h"
#include "GeometryScript/MeshPolygroupFunctions.h"
#include "GeometryScript/MeshQueryFunctions.h"
#include "ISettingsCategory.h"
#include "ISettingsContainer.h"
#include "ISettingsModule.h"
#include "ISettingsSection.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "UDynamicMesh.h"

namespace DABTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
}

// The shipped defaults the plan fixes: pillar 30 x 30 x 300, wall 20, buffer 10, the thickness chips,
// the insertion presets. Reads the settings CDO, which includes DefaultGame.ini: the host project
// deliberately carries no overrides, so a value set there by hand fails this test on purpose.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABSettingsShippedDefaults, "DABTool.Settings.ShippedDefaults", DABTest::Flags)
bool FDABSettingsShippedDefaults::RunTest(const FString& Parameters)
{
	const UDABToolSettings* Settings = UDABToolSettings::Get();
	if (!TestNotNull(TEXT("settings CDO"), Settings))
	{
		return false;
	}

	TestEqual(TEXT("DefaultWallThickness"), Settings->DefaultWallThickness, 20.f);
	TestEqual(TEXT("DefaultColumnWidth"), Settings->DefaultColumnWidth, 30.f);
	TestEqual(TEXT("DefaultColumnLength"), Settings->DefaultColumnLength, 30.f);
	TestEqual(TEXT("DefaultColumnHeight (interior)"), Settings->DefaultColumnHeight, 300.f);
	TestEqual(TEXT("DefaultFloorBuffer"), Settings->DefaultFloorBuffer, 10.f);
	TestEqual(TEXT("DefaultCeilingBuffer"), Settings->DefaultCeilingBuffer, 10.f);
	TestEqual(TEXT("UVTileSize"), Settings->UVTileSize, 100.f);
	if (TestEqual(TEXT("two room volume sets"), Settings->RoomVolumeSets.Num(), 2))
	{
		auto Paths = [](const FDABRoomVolumeSet& Set)
		{
			TArray<FString> Out;
			for (const TSoftClassPtr<AVolume>& Class : Set.Classes)
			{
				Out.Add(Class.ToSoftObjectPath().ToString());
			}
			return FString::Join(Out, TEXT(" "));
		};
		TestEqual(TEXT("set 1 name"), Settings->RoomVolumeSets[0].Name, FName(TEXT("Trigger")));
		TestEqual(TEXT("set 1 classes"), Paths(Settings->RoomVolumeSets[0]), FString(TEXT("/Script/Engine.TriggerVolume")));
		TestEqual(TEXT("set 2 name"), Settings->RoomVolumeSets[1].Name, FName(TEXT("Interior")));
		TestEqual(TEXT("set 2 classes"), Paths(Settings->RoomVolumeSets[1]), FString(TEXT("/Script/Engine.TriggerVolume /Script/Engine.AudioVolume /Script/Engine.PostProcessVolume")));
	}

	const FSoftObjectPath Neutral(UDABToolSettings::DefaultMaterialPath);
	const TPair<const TCHAR*, const TSoftObjectPtr<UMaterialInterface>*> Slots[] = {
		{ TEXT("ColumnMaterial"), &Settings->ColumnMaterial },
		{ TEXT("WallOuterMaterial"), &Settings->WallOuterMaterial },
		{ TEXT("WallInnerMaterial"), &Settings->WallInnerMaterial },
		{ TEXT("WallEdgeMaterial"), &Settings->WallEdgeMaterial },
		{ TEXT("RevealMaterial"), &Settings->RevealMaterial },
		{ TEXT("FrameMaterial"), &Settings->FrameMaterial },
	};
	for (const auto& Slot : Slots)
	{
		const FSoftObjectPath Actual = Slot.Value->ToSoftObjectPath();
		TestTrue(FString::Printf(TEXT("%s is M_DAB_Default (got '%s')"), Slot.Key, *Actual.ToString()), Actual == Neutral);
	}

	const TArray<float> ExpectedThicknesses = { 10.f, 15.f, 20.f, 25.f, 30.f, 40.f };
	if (TestEqual(TEXT("WallThicknessPresets count"), Settings->WallThicknessPresets.Num(), ExpectedThicknesses.Num()))
	{
		for (int32 Index = 0; Index < ExpectedThicknesses.Num(); ++Index)
		{
			TestEqual(FString::Printf(TEXT("WallThicknessPresets[%d]"), Index), Settings->WallThicknessPresets[Index], ExpectedThicknesses[Index]);
		}
	}
	TestTrue(TEXT("the default thickness is one of the chips"), Settings->WallThicknessPresets.Contains(Settings->DefaultWallThickness));

	struct FExpectedInsertion
	{
		const TCHAR* Name;
		EDABInsertionKind Kind;
		float Width;
		float Height;
		float Sill;
		UClass* Actor;
	};
	const FExpectedInsertion ExpectedInsertions[] = {
		{ TEXT("Door"), EDABInsertionKind::Door, 90.f, 210.f, 0.f, nullptr },
		{ TEXT("Door (example actor)"), EDABInsertionKind::Door, 90.f, 210.f, 0.f, ADABExampleDoor::StaticClass() },
		{ TEXT("Double door"), EDABInsertionKind::Door, 180.f, 210.f, 0.f, nullptr },
		{ TEXT("Garage door"), EDABInsertionKind::Door, 240.f, 220.f, 0.f, nullptr },
		{ TEXT("Window"), EDABInsertionKind::Window, 120.f, 120.f, 90.f, nullptr },
		{ TEXT("Window (example actor)"), EDABInsertionKind::Window, 120.f, 120.f, 90.f, ADABExampleWindow::StaticClass() },
	};
	TestEqual(TEXT("InsertionPresets count"), Settings->InsertionPresets.Num(), int32(UE_ARRAY_COUNT(ExpectedInsertions)));
	for (const FExpectedInsertion& Expected : ExpectedInsertions)
	{
		const FDABInsertionPreset* Preset = Settings->FindInsertionPreset(FName(Expected.Name));
		if (!TestNotNull(FString::Printf(TEXT("preset '%s' exists"), Expected.Name), Preset))
		{
			continue;
		}
		TestTrue(FString::Printf(TEXT("'%s' kind"), Expected.Name), Preset->Kind == Expected.Kind);
		TestEqual(FString::Printf(TEXT("'%s' width"), Expected.Name), Preset->Width, Expected.Width);
		TestEqual(FString::Printf(TEXT("'%s' height"), Expected.Name), Preset->Height, Expected.Height);
		TestEqual(FString::Printf(TEXT("'%s' sill"), Expected.Name), Preset->DefaultSill, Expected.Sill);
		TestTrue(FString::Printf(TEXT("'%s' frame is procedural"), Expected.Name), Preset->FrameMode == EDABFrameMode::Procedural);
		TestEqual(FString::Printf(TEXT("'%s' frame width"), Expected.Name), Preset->FrameWidth, 5.f);
		TestEqual(FString::Printf(TEXT("'%s' frame extra depth"), Expected.Name), Preset->FrameExtraDepth, 2.f);
		if (Expected.Actor)
		{
			TestTrue(FString::Printf(TEXT("'%s' spawns %s"), Expected.Name, *Expected.Actor->GetName()), Preset->ActorClass.LoadSynchronous() == Expected.Actor);
		}
		else
		{
			TestTrue(FString::Printf(TEXT("'%s' spawns no actor"), Expected.Name), Preset->ActorClass.IsNull());
		}
		TestTrue(FString::Printf(TEXT("'%s' faces outside"), Expected.Name), Preset->bFaceOutside);
	}
	TestNotNull(TEXT("preset lookup ignores case"), Settings->FindInsertionPreset(FName(TEXT("wINDOW"))));
	TestNull(TEXT("an unknown preset is null"), Settings->FindInsertionPreset(FName(TEXT("Porthole"))));

	if (TestEqual(TEXT("WallStyles count"), Settings->WallStyles.Num(), 1))
	{
		TestEqual(TEXT("default style name"), Settings->WallStyles[0].Name, FName(TEXT("Default 20 cm")));
		TestEqual(TEXT("default style thickness"), Settings->WallStyles[0].Thickness, 20.f);
	}

	TestEqual(TEXT("BakeFolder"), Settings->BakeFolder.Path, FString(TEXT("/Game/DAB/Baked")));
	TestTrue(TEXT("walls bake complex-as-simple"), Settings->WallCollision == EDABCollisionMode::ComplexAsSimple);
	TestTrue(TEXT("columns bake a box"), Settings->ColumnCollision == EDABCollisionMode::SimpleBox);
	TestFalse(TEXT("Nanite off"), Settings->bBakeNanite);
	TestTrue(TEXT("lightmap UVs on"), Settings->bBakeLightmapUVs);
	return true;
}

// The page the user opens: Project Settings > Plugins > DAB Tool, editing the settings CDO.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABSettingsPageRegistered, "DABTool.Settings.ProjectSettingsPageIsRegistered", DABTest::Flags)
bool FDABSettingsPageRegistered::RunTest(const FString& Parameters)
{
	ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>(TEXT("Settings"));
	if (!TestNotNull(TEXT("Settings module loaded"), SettingsModule))
	{
		return false;
	}
	const TSharedPtr<ISettingsContainer> Project = SettingsModule->GetContainer(TEXT("Project"));
	if (!TestTrue(TEXT("Project container"), Project.IsValid()))
	{
		return false;
	}
	const TSharedPtr<ISettingsCategory> Plugins = Project->GetCategory(TEXT("Plugins"));
	if (!TestTrue(TEXT("Plugins category"), Plugins.IsValid()))
	{
		return false;
	}
	const TSharedPtr<ISettingsSection> Section = Plugins->GetSection(TEXT("DABToolBreach"));
	if (!TestTrue(TEXT("DABTool section"), Section.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("section display name"), Section->GetDisplayName().ToString(), FString(TEXT("DAB Tool")));
	TestTrue(TEXT("section edits the settings CDO"), Section->GetSettingsObject().Get() == GetMutableDefault<UDABToolSettings>());
	// A defaultconfig class saves straight into the project's Default ini (the engine hides "Set as
	// Default" for it, so CanSaveDefaults() is false by design). Check the save and the file it writes.
	TestTrue(TEXT("section can save"), Section->CanSave());
	const FString ConfigFile = FPaths::ConvertRelativePathToFull(GetDefault<UDABToolSettings>()->GetDefaultConfigFilename());
	const FString Expected = FPaths::ConvertRelativePathToFull(FPaths::ProjectConfigDir() / TEXT("DefaultGame.ini"));
	TestTrue(FString::Printf(TEXT("saves to %s (got %s)"), *Expected, *ConfigFile), FPaths::IsSamePath(ConfigFile, Expected));
	return true;
}

// The runtime module's link to Geometry Script, and the first piece of M1: a pillar is an exact box,
// and rebuilding replaces the mesh instead of appending to it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABGeometryColumnBox, "DABTool.Geometry.ColumnIsAnExactBox", DABTest::Flags)
bool FDABGeometryColumnBox::RunTest(const FString& Parameters)
{
	UDynamicMesh* Mesh = NewObject<UDynamicMesh>();

	DABGeometry::BuildColumn(*Mesh, 30.f, 30.f, 300.f);
	TestEqual(TEXT("30x30x300 triangles"), Mesh->GetTriangleCount(), 12);
	const FBox Box = UGeometryScriptLibrary_MeshQueryFunctions::GetMeshBoundingBox(Mesh);
	TestEqual(TEXT("30x30x300 min"), Box.Min, FVector(-15.0, -15.0, 0.0), 1e-4f);
	TestEqual(TEXT("30x30x300 max"), Box.Max, FVector(15.0, 15.0, 300.0), 1e-4f);

	float Area = 0.f;
	float Volume = 0.f;
	UGeometryScriptLibrary_MeshQueryFunctions::GetMeshVolumeArea(Mesh, Area, Volume);
	TestEqual(TEXT("30x30x300 volume"), Volume, 270000.f, 0.5f);
	TestEqual(TEXT("30x30x300 area"), Area, 37800.f, 0.05f);

	FGeometryScriptIndexList Groups;
	UGeometryScriptLibrary_MeshPolygroupFunctions::GetPolygroupIDsInMesh(Mesh, FGeometryScriptGroupLayer(), Groups);
	TestEqual(TEXT("one polygroup per face"), Groups.List.IsValid() ? Groups.List->Num() : -1, 6);

	FGeometryScriptIndexList MaterialIDs;
	bool bHasMaterialIDs = false;
	UGeometryScriptLibrary_MeshMaterialFunctions::GetAllTriangleMaterialIDs(Mesh, MaterialIDs, bHasMaterialIDs);
	TestTrue(TEXT("mesh has material IDs"), bHasMaterialIDs);
	if (TestTrue(TEXT("material ID list"), MaterialIDs.List.IsValid()))
	{
		const int32 NotSlotZero = MaterialIDs.List->FilterByPredicate([](int ID) { return ID != 0; }).Num();
		TestEqual(TEXT("triangles not on slot 0"), NotSlotZero, 0);
	}

	DABGeometry::BuildColumn(*Mesh, 40.f, 20.f, 100.f);
	TestEqual(TEXT("rebuild replaces: triangles"), Mesh->GetTriangleCount(), 12);
	const FBox Rebuilt = UGeometryScriptLibrary_MeshQueryFunctions::GetMeshBoundingBox(Mesh);
	TestEqual(TEXT("40x20x100 min"), Rebuilt.Min, FVector(-20.0, -10.0, 0.0), 1e-4f);
	TestEqual(TEXT("40x20x100 max"), Rebuilt.Max, FVector(20.0, 10.0, 100.0), 1e-4f);
	return true;
}

// Keeps the runner honest. Passes normally; with -DABExpectFail on the command line it fails, and
// Tools/test.ps1 -VerifyRunner checks that the run then reports exactly one failure and exits 1.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABRunnerFailureIsReported, "DABTool.Runner.FailureIsReported", DABTest::Flags)
bool FDABRunnerFailureIsReported::RunTest(const FString& Parameters)
{
	if (FParse::Param(FCommandLine::Get(), TEXT("DABExpectFail")))
	{
		AddError(TEXT("Deliberate failure requested by -DABExpectFail (runner self-check)."));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
