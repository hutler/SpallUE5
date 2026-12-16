// Spall.Editor.Authoring.* and Spall.Editor.FactoriesMakeValidAssets: making new content from the shipped library
// (tasks/optimization_plan.md B1) - the templates, the factories that copy them, the Spall category they sit under, and
// Duplicate as new.

#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetDefinitionRegistry.h"
#include "AssetToolsModule.h"
#include "IAssetTools.h"
#include "Misc/DataValidation.h"
#include "Misc/FileHelper.h"
#include "SpallGeometry.h"
#include "SpallAssetDefinitions.h"
#include "SpallAssetFactories.h"
#include "SpallAuthoring.h"
#include "SpallCutter.h"
#include "SpallMaterial.h"
#include "SpallPanelPreset.h"

namespace SpallAuthoringTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	template <class T>
	TArray<FString> Names(const TArray<T*>& Assets)
	{
		TArray<FString> Out;
		for (const T* A : Assets) { Out.Add(A->GetName()); }
		return Out;
	}

	bool SameRows(const USpallMaterial& A, const USpallMaterial& B)
	{
		if (A.Responses.Num() != B.Responses.Num()) { return false; }
		for (int32 i = 0; i < A.Responses.Num(); ++i)
		{
			if (!FSpallResponse::StaticStruct()->CompareScriptStruct(&A.Responses[i], &B.Responses[i], PPF_None)) { return false; }
		}
		return true;
	}

	bool SameLayers(const USpallPanelPreset& A, const USpallPanelPreset& B)
	{
		if (A.Layers.Num() != B.Layers.Num()) { return false; }
		for (int32 i = 0; i < A.Layers.Num(); ++i)
		{
			if (!FSpallLayerDef::StaticStruct()->CompareScriptStruct(&A.Layers[i], &B.Layers[i], PPF_None)) { return false; }
		}
		return true;
	}

	EDataValidationResult Validate(const UObject& Asset)
	{
		FDataValidationContext Context;
		return Asset.IsDataValid(Context);
	}

	/** A package nothing saves, as the Content Browser would make one for a new asset. */
	UPackage* ScratchPackage(const FString& Name)
	{
		return CreatePackage(*FString::Printf(TEXT("/Temp/SpallAuthoringTest/%s"), *Name));
	}

	/** Leaves nothing behind for an unattended editor to ask about. */
	void Discard(UObject* Asset)
	{
		if (!Asset) { return; }
		Asset->ClearFlags(RF_Standalone | RF_Public);
		Asset->GetPackage()->SetDirtyFlag(false);
		Asset->MarkAsGarbage();
	}

	constexpr EObjectFlags NewAssetFlags = RF_Public | RF_Standalone | RF_Transactional;
}

namespace SAT = SpallAuthoringTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallAuthoringTemplates, "Spall.Editor.Authoring.TemplatesAreTheShippedLibrary", SAT::Flags)
bool FSpallAuthoringTemplates::RunTest(const FString&)
{
	const TArray<FString> Materials = SAT::Names(SpallAuthoring::MaterialTemplates());
	TestEqual(TEXT("the five shipped materials, by name"), FString::Join(Materials, TEXT(",")),
		FString(TEXT("PM_Spall_Drywall,PM_Spall_Glass,PM_Spall_Metal,PM_Spall_Plank,PM_Spall_Plywood")));
	const TArray<FString> Presets = SAT::Names(SpallAuthoring::PresetTemplates());
	TestEqual(TEXT("the eight shipped presets, by name"), FString::Join(Presets, TEXT(",")),
		FString(TEXT("DA_Spall_DABWall20,DA_Spall_Floor,DA_Spall_Glass,DA_Spall_Metal,DA_Spall_Plank,DA_Spall_Plywood,DA_Spall_SemiFloor,DA_Spall_StudWall")));
	for (const USpallMaterial* M : SpallAuthoring::MaterialTemplates())
	{
		TestTrue(*FString::Printf(TEXT("%s lives in the plugin's content"), *M->GetName()), M->GetPathName().StartsWith(TEXT("/Spall/")));
	}
	// B10: the built-in hole shapes as cutters, and every template documented and usable.
	const TArray<FString> Cutters = SAT::Names(SpallAuthoring::CutterTemplates());
	TestEqual(TEXT("the three built-in shapes as cutters, by name"), FString::Join(Cutters, TEXT(",")),
		FString(TEXT("SC_Spall_Ellipse,SC_Spall_Rect,SC_Spall_Splinter")));
	TArray<UObject*> All;
	for (USpallMaterial* M : SpallAuthoring::MaterialTemplates()) { All.Add(M); }
	for (USpallPanelPreset* P : SpallAuthoring::PresetTemplates()) { All.Add(P); }
	for (USpallCutter* C : SpallAuthoring::CutterTemplates()) { All.Add(C); }
	for (const UObject* Asset : All)
	{
		TestTrue(*FString::Printf(TEXT("%s has a description"), *Asset->GetName()), SpallAuthoring::DescriptionOf(Asset).ToString().Len() > 40);
		TestTrue(*FString::Printf(TEXT("%s is valid"), *Asset->GetName()), SAT::Validate(*Asset) != EDataValidationResult::Invalid);
	}
	for (USpallCutter* C : SpallAuthoring::CutterTemplates())
	{
		if (C->GetName() == TEXT("SC_Spall_Rect"))
		{
			// The square cuts exactly the built-in Rect, turned and stretched alike.
			Spall::Geo::FCutRequest Q;
			Q.Pos = Spall::Geo::FPoint{5000, 3000};
			Q.Size = 1500;
			Q.Aspect16 = 40;
			Q.Dir = 37;
			Q.Shape = Spall::Geo::ECutterShape::Rect;
			const Spall::Geo::FPolygon Built = Spall::Geo::MakeCutter(Q);
			Q.Shape = Spall::Geo::ECutterShape::Custom;
			Q.Custom = C->GetOutline();
			TestTrue(TEXT("SC_Spall_Rect cuts exactly what Rect cuts"), Q.Custom.IsValid() && Spall::Geo::MakeCutter(Q).Outer.Pts == Built.Outer.Pts);
		}
		else if (C->GetName() == TEXT("SC_Spall_Ellipse"))
		{
			TestTrue(TEXT("SC_Spall_Ellipse: 32 points, torn by the row's jaggedness"), C->Points.Num() == 32 && C->bJagged);
		}
		else
		{
			TestTrue(TEXT("SC_Spall_Splinter: 10 points, a fixed outline"), C->Points.Num() == 10 && !C->bJagged);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallFactoriesMakeValidAssets, "Spall.Editor.FactoriesMakeValidAssets", SAT::Flags)
bool FSpallFactoriesMakeValidAssets::RunTest(const FString&)
{
	// Every material template, and the class defaults: a copy in the new package, equal row for row and look for look,
	// independent of its template, and valid.
	TArray<USpallMaterial*> MaterialTemplates = SpallAuthoring::MaterialTemplates();
	MaterialTemplates.Add(nullptr);
	for (USpallMaterial* Template : MaterialTemplates)
	{
		const FString Label = Template ? Template->GetName() : TEXT("defaults");
		USpallMaterialFactory* Factory = NewObject<USpallMaterialFactory>();
		Factory->Template = Template;
		UPackage* Package = SAT::ScratchPackage(TEXT("M_") + Label);
		USpallMaterial* Made = Cast<USpallMaterial>(Factory->FactoryCreateNew(USpallMaterial::StaticClass(), Package, FName(TEXT("New_") + Label),
			SAT::NewAssetFlags, nullptr, GWarn));
		if (!TestNotNull(*FString::Printf(TEXT("%s: a Spall material"), *Label), Made)) { continue; }
		TestTrue(*FString::Printf(TEXT("%s: made in the new package"), *Label), Made->GetOuter() == Package);
		TestTrue(*FString::Printf(TEXT("%s: carries the factory's flags"), *Label), Made->HasAllFlags(SAT::NewAssetFlags));
		const USpallMaterial& Source = Template ? *Template : *GetDefault<USpallMaterial>();
		TestTrue(*FString::Printf(TEXT("%s: a new object, not the template"), *Label), Made != &Source);
		TestTrue(*FString::Printf(TEXT("%s: every response row as the template's"), *Label), SAT::SameRows(*Made, Source));
		TestTrue(*FString::Printf(TEXT("%s: rim, edge pieces and sounds as the template's"), *Label),
			Made->RimMaterial == Source.RimMaterial && Made->EdgeMesh == Source.EdgeMesh && Made->EdgeMaterial == Source.EdgeMaterial
			&& Made->HitSounds == Source.HitSounds && Made->BreakSounds == Source.BreakSounds);
		TestTrue(*FString::Printf(TEXT("%s: valid"), *Label), SAT::Validate(*Made) != EDataValidationResult::Invalid);
		TestTrue(*FString::Printf(TEXT("%s: the template's description (B10)"), *Label), Made->Description == Source.Description);
		if (Template && Made->Responses.Num() > 0)
		{
			const float Before = Template->Responses[0].MaxSizeCm;
			Made->Responses[0].MaxSizeCm = Before + 7.f;
			TestEqual(*FString::Printf(TEXT("%s: changing the copy leaves the template"), *Label), Template->Responses[0].MaxSizeCm, Before);
		}
		SAT::Discard(Made);
	}

	// Every preset template, and the empty stack.
	TArray<USpallPanelPreset*> PresetTemplates = SpallAuthoring::PresetTemplates();
	PresetTemplates.Add(nullptr);
	for (USpallPanelPreset* Template : PresetTemplates)
	{
		const FString Label = Template ? Template->GetName() : TEXT("empty");
		USpallPanelPresetFactory* Factory = NewObject<USpallPanelPresetFactory>();
		Factory->Template = Template;
		UPackage* Package = SAT::ScratchPackage(TEXT("P_") + Label);
		USpallPanelPreset* Made = Cast<USpallPanelPreset>(Factory->FactoryCreateNew(USpallPanelPreset::StaticClass(), Package,
			FName(TEXT("New_") + Label), SAT::NewAssetFlags, nullptr, GWarn));
		if (!TestNotNull(*FString::Printf(TEXT("%s: a panel preset"), *Label), Made)) { continue; }
		TestTrue(*FString::Printf(TEXT("%s: made in the new package"), *Label), Made->GetOuter() == Package);
		if (Template)
		{
			TestTrue(*FString::Printf(TEXT("%s: a new object, not the template"), *Label), Made != Template);
			TestTrue(*FString::Printf(TEXT("%s: the template's layers, one for one"), *Label), SAT::SameLayers(*Made, *Template));
			TestTrue(*FString::Printf(TEXT("%s: has layers"), *Label), Made->Layers.Num() > 0);
			TestTrue(*FString::Printf(TEXT("%s: the template's description (B10)"), *Label), Made->Description == Template->Description);
		}
		else
		{
			TestEqual(TEXT("empty: no layers"), Made->Layers.Num(), 0);
		}
		TestTrue(*FString::Printf(TEXT("%s: valid"), *Label), SAT::Validate(*Made) != EDataValidationResult::Invalid);
		SAT::Discard(Made);
	}

	// A new cutter (B3): the square, usable, in the new package.
	{
		USpallCutterFactory* Factory = NewObject<USpallCutterFactory>();
		UPackage* Package = SAT::ScratchPackage(TEXT("C_square"));
		USpallCutter* Made = Cast<USpallCutter>(Factory->FactoryCreateNew(USpallCutter::StaticClass(), Package, FName(TEXT("New_Cutter")),
			SAT::NewAssetFlags, nullptr, GWarn));
		if (TestNotNull(TEXT("a Spall cutter"), Made))
		{
			TestTrue(TEXT("cutter: made in the new package"), Made->GetOuter() == Package);
			TestTrue(TEXT("cutter: the square"), Made->Points == TArray<FIntPoint>({{1000, -1000}, {1000, 1000}, {-1000, 1000}, {-1000, -1000}}));
			TestEqual(TEXT("cutter: usable"), Made->Problems().Num(), 0);
			TestTrue(TEXT("cutter: valid"), SAT::Validate(*Made) != EDataValidationResult::Invalid);
			Made->Points = {{-1000, -1000}, {1000, 1000}, {1000, -500}, {-1000, 1000}};
			TestTrue(TEXT("cutter: a bow tie fails validation"), SAT::Validate(*Made) == EDataValidationResult::Invalid);
			SAT::Discard(Made);
		}
	}

	// B10: every cutter template, copied outline and all, independent of its template.
	for (USpallCutter* Template : SpallAuthoring::CutterTemplates())
	{
		const FString Label = Template->GetName();
		USpallCutterFactory* Factory = NewObject<USpallCutterFactory>();
		Factory->Template = Template;
		UPackage* Package = SAT::ScratchPackage(TEXT("C_") + Label);
		USpallCutter* Made = Cast<USpallCutter>(Factory->FactoryCreateNew(USpallCutter::StaticClass(), Package, FName(TEXT("New_") + Label),
			SAT::NewAssetFlags, nullptr, GWarn));
		if (!TestNotNull(*FString::Printf(TEXT("%s: a Spall cutter"), *Label), Made)) { continue; }
		TestTrue(*FString::Printf(TEXT("%s: a new object in the new package"), *Label), Made != Template && Made->GetOuter() == Package);
		TestTrue(*FString::Printf(TEXT("%s: the template's outline, jaggedness and description"), *Label),
			Made->Points == Template->Points && Made->bJagged == Template->bJagged && Made->Description == Template->Description);
		TestTrue(*FString::Printf(TEXT("%s: valid"), *Label), SAT::Validate(*Made) != EDataValidationResult::Invalid);
		const TArray<FIntPoint> Before = Template->Points;
		Made->Points[0].X -= 7;
		TestTrue(*FString::Printf(TEXT("%s: changing the copy leaves the template"), *Label), Template->Points == Before);
		SAT::Discard(Made);
	}
	USpallCutterFactory* CutterFactory = NewObject<USpallCutterFactory>();
	TestTrue(TEXT("unattended: the cutter factory goes ahead"), CutterFactory->ConfigureProperties());
	TestNull(TEXT("... with the square"), CutterFactory->Template.Get());

	// Unattended, the preset factory starts from the stud wall; the material factory keeps what it was given.
	USpallPanelPresetFactory* Presets = NewObject<USpallPanelPresetFactory>();
	TestTrue(TEXT("unattended: the preset factory goes ahead"), Presets->ConfigureProperties());
	TestTrue(TEXT("... from the stud wall"), Presets->Template && Presets->Template->GetName() == TEXT("DA_Spall_StudWall"));
	USpallMaterialFactory* Materials = NewObject<USpallMaterialFactory>();
	TestTrue(TEXT("unattended: the material factory goes ahead"), Materials->ConfigureProperties());
	TestNull(TEXT("... with the class defaults"), Materials->Template.Get());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallAuthoringCategory, "Spall.Editor.Authoring.SpallCategoryHoldsTheFactories", SAT::Flags)
bool FSpallAuthoringCategory::RunTest(const FString&)
{
	const UAssetDefinitionRegistry* Registry = UAssetDefinitionRegistry::Get();
	if (!TestNotNull(TEXT("the asset definition registry"), Registry)) { return false; }
	const UAssetDefinition* MaterialDef = Registry->GetAssetDefinitionForClass(USpallMaterial::StaticClass());
	const UAssetDefinition* PresetDef = Registry->GetAssetDefinitionForClass(USpallPanelPreset::StaticClass());
	const UAssetDefinition* CutterDef = Registry->GetAssetDefinitionForClass(USpallCutter::StaticClass());
	TestTrue(TEXT("Spall materials are shown by Spall's definition"), MaterialDef && MaterialDef->IsA<UAssetDefinition_SpallMaterial>());
	TestTrue(TEXT("panel presets are shown by Spall's definition"), PresetDef && PresetDef->IsA<UAssetDefinition_SpallPanelPreset>());
	TestTrue(TEXT("cutters are shown by Spall's definition"), CutterDef && CutterDef->IsA<UAssetDefinition_SpallCutter>());
	const FName Spall = SpallAssetDefinitions::Category().GetCategory();
	for (const UAssetDefinition* Def : {MaterialDef, PresetDef, CutterDef})
	{
		if (!Def) { continue; }
		TestTrue(*FString::Printf(TEXT("%s: in the Spall category"), *Def->GetAssetDisplayName().ToString()),
			Def->GetAssetCategories().Num() == 1 && Def->GetAssetCategories()[0].GetCategory() == Spall);
	}
	// The create menu: each factory's categories include the Spall category (registered from the definitions).
	IAssetTools& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
	const uint32 MaterialBits = GetDefault<USpallMaterialFactory>()->GetMenuCategories();
	const uint32 PresetBits = GetDefault<USpallPanelPresetFactory>()->GetMenuCategories();
	const EAssetTypeCategories::Type SpallBit = Tools.FindAdvancedAssetCategory(Spall);
	TestTrue(TEXT("a Spall category exists in the create menu"), SpallBit != EAssetTypeCategories::Misc);
	TestTrue(TEXT("Spall Material is under it"), (MaterialBits & SpallBit) != 0);
	TestTrue(TEXT("Spall Panel Preset is under it"), (PresetBits & SpallBit) != 0);
	TestTrue(TEXT("Spall Cutter is under it"), (GetDefault<USpallCutterFactory>()->GetMenuCategories() & SpallBit) != 0);
	TestEqual(TEXT("the cutter factory's name"), GetDefault<USpallCutterFactory>()->GetDisplayName().ToString(), FString(TEXT("Spall Cutter")));
	TestEqual(TEXT("the material factory's name"), GetDefault<USpallMaterialFactory>()->GetDisplayName().ToString(), FString(TEXT("Spall Material")));
	TestEqual(TEXT("the preset factory's name"), GetDefault<USpallPanelPresetFactory>()->GetDisplayName().ToString(), FString(TEXT("Spall Panel Preset")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallAuthoringDuplicateAsNew, "Spall.Editor.Authoring.DuplicateAsNewCopiesIntoTheProject", SAT::Flags)
bool FSpallAuthoringDuplicateAsNew::RunTest(const FString&)
{
	USpallMaterial* Drywall = nullptr;
	for (USpallMaterial* M : SpallAuthoring::MaterialTemplates()) { if (M->GetName() == TEXT("PM_Spall_Drywall")) { Drywall = M; } }
	USpallPanelPreset* StudWall = nullptr;
	for (USpallPanelPreset* P : SpallAuthoring::PresetTemplates()) { if (P->GetName() == TEXT("DA_Spall_StudWall")) { StudWall = P; } }
	if (!TestNotNull(TEXT("the shipped drywall"), Drywall) || !TestNotNull(TEXT("the shipped stud wall"), StudWall)) { return false; }

	TestEqual(TEXT("materials go to /Game/Spall/Materials"), SpallAuthoring::DefaultFolderFor(Drywall), FString(TEXT("/Game/Spall/Materials")));
	TestEqual(TEXT("presets go to /Game/Spall/Presets"), SpallAuthoring::DefaultFolderFor(StudWall), FString(TEXT("/Game/Spall/Presets")));
	TestNull(TEXT("never into the plugin's own content"), SpallAuthoring::DuplicateAsNew(Drywall, TEXT("/Spall/Materials")));
	TestNull(TEXT("... nor its root"), SpallAuthoring::DuplicateAsNew(Drywall, TEXT("/Spall")));

	const FString Folder = TEXT("/Game/SpallAuthoringTest");
	const bool bDrywallDirty = Drywall->GetPackage()->IsDirty();
	USpallMaterial* Copy = Cast<USpallMaterial>(SpallAuthoring::DuplicateAsNew(Drywall, Folder));
	if (TestNotNull(TEXT("a copy of the drywall"), Copy))
	{
		TestTrue(TEXT("in the given project folder"), Copy->GetPathName().StartsWith(Folder + TEXT("/")));
		TestTrue(TEXT("named after the original, _Copy"), Copy->GetName().StartsWith(TEXT("PM_Spall_Drywall_Copy")));
		TestTrue(TEXT("a new object"), Copy != Drywall);
		TestTrue(TEXT("with the original's rows"), SAT::SameRows(*Copy, *Drywall));
		const float Before = Drywall->Responses[1].MaxSizeCm;
		Copy->Responses[1].MaxSizeCm = Before + 3.f;
		TestEqual(TEXT("changing the copy leaves the original"), Drywall->Responses[1].MaxSizeCm, Before);
		TestEqual(TEXT("the original's package is not touched"), Drywall->GetPackage()->IsDirty(), bDrywallDirty);
		USpallMaterial* Second = Cast<USpallMaterial>(SpallAuthoring::DuplicateAsNew(Drywall, Folder));
		TestTrue(TEXT("a second copy gets its own name"), Second && Second->GetName() != Copy->GetName());
		SAT::Discard(Second);
		SAT::Discard(Copy);
	}
	USpallPanelPreset* PresetCopy = Cast<USpallPanelPreset>(SpallAuthoring::DuplicateAsNew(StudWall, Folder));
	if (TestNotNull(TEXT("a copy of the stud wall"), PresetCopy))
	{
		TestTrue(TEXT("a new preset"), PresetCopy != StudWall);
		TestTrue(TEXT("with the stud wall's layers"), SAT::SameLayers(*PresetCopy, *StudWall));
		SAT::Discard(PresetCopy);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallAuthoringLibraryPage, "Spall.Editor.Authoring.LibraryPageIsInStep", SAT::Flags)
bool FSpallAuthoringLibraryPage::RunTest(const FString&)
{
	// B10: Plugins/Spall/Docs/StarterLibrary.md is what the shipped assets make now (make_content.py writes it with
	// Spall.Library.WriteDoc); an asset changed without writing the page again fails here.
	const FString Path = SpallAuthoring::StarterLibraryPath();
	FString OnDisk;
	if (!TestTrue(*FString::Printf(TEXT("the page exists: %s"), *Path), FFileHelper::LoadFileToString(OnDisk, *Path))) { return false; }
	const FString Made = SpallAuthoring::StarterLibraryMarkdown();
	OnDisk.ReplaceInline(TEXT("\r\n"), TEXT("\n"));
	int32 FirstDiff = 0;
	while (FirstDiff < Made.Len() && FirstDiff < OnDisk.Len() && Made[FirstDiff] == OnDisk[FirstDiff]) { ++FirstDiff; }
	TestTrue(*FString::Printf(TEXT("the page is what the assets make (first difference at character %d: \"%s\"); run Tools/make_content.ps1"),
		FirstDiff, *Made.Mid(FMath::Max(0, FirstDiff - 30), 60).Replace(TEXT("\n"), TEXT("|"))), Made == OnDisk);
	TArray<UObject*> All;
	for (USpallMaterial* M : SpallAuthoring::MaterialTemplates()) { All.Add(M); }
	for (USpallPanelPreset* P : SpallAuthoring::PresetTemplates()) { All.Add(P); }
	for (USpallCutter* C : SpallAuthoring::CutterTemplates()) { All.Add(C); }
	TestEqual(TEXT("16 templates"), All.Num(), 16);
	for (const UObject* Asset : All)
	{
		TestTrue(*FString::Printf(TEXT("the page names %s"), *Asset->GetName()), Made.Contains(FString::Printf(TEXT("`%s`"), *Asset->GetOutermost()->GetName())));
		TestTrue(*FString::Printf(TEXT("the page carries %s's description"), *Asset->GetName()), Made.Contains(SpallAuthoring::DescriptionOf(Asset).ToString()));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallAuthoringLibraryRule, "Spall.Editor.Authoring.LibraryIsReadOnlyByConvention", SAT::Flags)
bool FSpallAuthoringLibraryRule::RunTest(const FString&)
{
	// B10: /Spall is the library; saving one of its assets by hand warns how to copy it instead.
	TestTrue(TEXT("a shipped material is library"), SpallAuthoring::IsLibraryPackage(TEXT("/Spall/Materials/PM_Spall_Drywall")));
	TestTrue(TEXT("a shipped cutter is library"), SpallAuthoring::IsLibraryPackage(TEXT("/Spall/Cutters/SC_Spall_Rect")));
	TestFalse(TEXT("a project copy is not"), SpallAuthoring::IsLibraryPackage(TEXT("/Game/Spall/Materials/PM_Spall_Drywall_Copy")));
	TestFalse(TEXT("another plugin whose name starts the same is not"), SpallAuthoring::IsLibraryPackage(TEXT("/SpallExtras/Materials/PM_Thing")));
	const FString Warning = SpallAuthoring::LibrarySaveWarning(TEXT("/Spall/Materials/PM_Spall_Drywall")).ToString();
	TestTrue(TEXT("the warning names the asset and says how to copy it"), Warning.Contains(TEXT("/Spall/Materials/PM_Spall_Drywall")) && Warning.Contains(TEXT("Duplicate as new")));
	TestEqual(TEXT("Duplicate as new puts a material copy under /Game"), SpallAuthoring::DefaultFolderFor(LoadObject<USpallMaterial>(nullptr, TEXT("/Spall/Materials/PM_Spall_Drywall.PM_Spall_Drywall"))), FString(TEXT("/Game/Spall/Materials")));
	return true;
}

#endif
