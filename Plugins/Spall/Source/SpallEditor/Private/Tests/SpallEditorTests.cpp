// Spall.Editor.*: authoring in the editor (SPEC-spall-editor), in a fresh editor map. Previews and undo, placement
// defaults, scale handles as size, the visualizer's lines, map check, the response rows' titles, and the render material
// rules (B5: materials drawn as instances must allow it).

#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/IAssetRegistry.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/DataValidation.h"
#include "SpallMaterial.h"
#include "SpallMaterialRules.h"
#include "SpallPanel.h"
#include "SpallPanelPreset.h"
#include "SpallPanelVisualizer.h"
#include "SpallSettings.h"
#include "Tests/AutomationEditorCommon.h"

namespace SpallEditorTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** A panel placed the way the editor places one: spawned in an editor world, no preset given. */
	ASpallPanel* Place(UWorld* World, const FVector& At = FVector::ZeroVector)
	{
		return World->SpawnActor<ASpallPanel>(ASpallPanel::StaticClass(), FTransform(At));
	}

	struct FLines
	{
		int32 Total = 0;
		TMap<FLinearColor, int32> ByColor;
		TArray<TPair<FVector, FVector>> Free;   // where the free edges were drawn
		int32 Count(const FLinearColor& C) const { const int32* N = ByColor.Find(C); return N ? *N : 0; }
	};

	FLines Lines(const ASpallPanel& Panel)
	{
		FLines Out;
		SpallPanelDraw::Draw(Panel, [&Out](const FVector& A, const FVector& B, const FLinearColor& C)
		{
			++Out.Total;
			++Out.ByColor.FindOrAdd(C);
			if (C == SpallPanelDraw::Free) { Out.Free.Add({A, B}); }
		});
		return Out;
	}
}

using namespace SpallEditorTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallEditorPreviewHitCutsAndUndoRestores, "Spall.Editor.PreviewHitCutsAndUndoRestores", Flags)
bool FSpallEditorPreviewHitCutsAndUndoRestores::RunTest(const FString&)
{
	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	ASpallPanel* Panel = World ? Place(World) : nullptr;
	if (!TestNotNull(TEXT("a panel placed in an editor map"), Panel) || !TestNotNull(TEXT("with a preset"), Panel->Preset.Get())) { return false; }
	const uint64 Pristine = Panel->GetStateHash();
	Panel->PreviewHit();
	const uint64 Hit = Panel->GetStateHash();
	TestNotEqual(TEXT("Preview hit cuts the panel"), Hit, Pristine);
	TestTrue(TEXT("open at the centre"), Panel->IsOpenAt(FIntPoint(300, 300)));
	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo brings the panel back to new"), Panel->GetStateHash(), Pristine);
	TestEqual(TEXT("and forgets the preview"), Panel->EditorPreviewEvents.Num(), 0);
	TestTrue(TEXT("redo"), GEditor->RedoTransaction());
	TestEqual(TEXT("redo cuts it again, the same way"), Panel->GetStateHash(), Hit);
	Panel->PreviewBlast();
	TestTrue(TEXT("Preview blast opens it wide"), Panel->IsOpenAt(FIntPoint(300, 200)));
	Panel->ResetPreview();
	TestEqual(TEXT("Reset brings it back to new"), Panel->GetStateHash(), Pristine);
	TestTrue(TEXT("the info line names the id"), Panel->Info.Contains(FString::Printf(TEXT("id %d"), Panel->PanelId)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallEditorPlacementDefaults, "Spall.Editor.PlacementDefaultsAreTheStudWall", Flags)
bool FSpallEditorPlacementDefaults::RunTest(const FString&)
{
	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	ASpallPanel* Panel = World ? Place(World) : nullptr;
	if (!TestNotNull(TEXT("placed"), Panel)) { return false; }
	TestTrue(TEXT("the settings' default preset"), Panel->Preset.Get() == GetDefault<USpallSettings>()->DefaultPreset.LoadSynchronous());
	TestEqual(TEXT("which is the stud wall"), Panel->Preset ? Panel->Preset->GetName() : FString(), FString(TEXT("DA_Spall_StudWall")));
	TestEqual(TEXT("300 wide"), Panel->WidthCm, 300.f);
	TestEqual(TEXT("300 high"), Panel->HeightCm, 300.f);
	TestTrue(TEXT("every edge held"), Panel->Anchors.bMinU && Panel->Anchors.bMaxU && Panel->Anchors.bMinV && Panel->Anchors.bMaxV);
	TestEqual(TEXT("two sheets built"), Panel->NumSheetLayers(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallEditorScaleHandleBecomesExtent, "Spall.Editor.ScaleHandleBecomesExtent", Flags)
bool FSpallEditorScaleHandleBecomesExtent::RunTest(const FString&)
{
	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	ASpallPanel* Panel = World ? Place(World) : nullptr;
	if (!TestNotNull(TEXT("placed"), Panel)) { return false; }
	Panel->SetActorScale3D(FVector(2.0, 1.0, 1.5));  // a scale handle dragged...
	Panel->PostEditMove(true);                        // ...and let go
	TestEqual(TEXT("width 600"), Panel->WidthCm, 600.f);
	TestEqual(TEXT("height 450"), Panel->HeightCm, 450.f);
	TestTrue(TEXT("scale back to 1"), Panel->GetActorScale3D().Equals(FVector::OneVector));
	TestEqual(TEXT("rebuilt at the new size: 600 x 450 cm of sheet"), Spall::Geo::Area(Panel->GetSheetPristine(0)), int64(60000) * 45000);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallEditorVisualizerDrawsStackAndMembers, "Spall.Editor.VisualizerDrawsStackAndMembers", Flags)
bool FSpallEditorVisualizerDrawsStackAndMembers::RunTest(const FString&)
{
	// The stud wall: 3 layer outlines (12 lines), 7 studs (28), 4 edges; a half wall's top and right edge free.
	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	ASpallPanel* Panel = World ? Place(World) : nullptr;
	if (!TestNotNull(TEXT("placed"), Panel)) { return false; }
	Panel->Anchors.bMaxV = false;
	Panel->Anchors.bMaxU = false;
	FLines L = Lines(*Panel);
	TestEqual(TEXT("12 + 28 + 4 lines"), L.Total, 44);
	TestEqual(TEXT("drywall and studs are cut by a Medium hit: 12 green outline lines"), L.Count(SpallPanelDraw::Breakable), 12);
	TestEqual(TEXT("7 studs, 4 lines each"), L.Count(SpallPanelDraw::Member), 28);
	TestEqual(TEXT("2 held edges"), L.Count(SpallPanelDraw::Held), 2);
	TestEqual(TEXT("2 free edges"), L.Count(SpallPanelDraw::Free), 2);
	// The panel sits at the origin unturned: u along x, v along z. The free ones are the top (z 300) and the right (x 300).
	int32 Top = 0, Right = 0;
	for (const TPair<FVector, FVector>& E : L.Free)
	{
		Top += FMath::IsNearlyEqual(E.Key.Z, 300.0) && FMath::IsNearlyEqual(E.Value.Z, 300.0) ? 1 : 0;
		Right += FMath::IsNearlyEqual(E.Key.X, 300.0) && FMath::IsNearlyEqual(E.Value.X, 300.0) ? 1 : 0;
	}
	TestEqual(TEXT("the top edge is drawn free"), Top, 1);
	TestEqual(TEXT("the right edge is drawn free"), Right, 1);
	// Break stud 3: its strip turns and is crossed out.
	FSpallEvent E;
	E.PanelId = Panel->PanelId;
	E.Type = ESpallEventType::Radial;
	E.Stimulus = ESpallStimulus::HardBreach;
	E.Pos = FIntPoint(300, 300);
	E.Size = 10;
	E.SupportBreakMask = 1 << 3;
	Panel->ApplyConfirmed(E);
	Panel->WaitForWork();
	L = Lines(*Panel);
	TestTrue(TEXT("stud 3 broke"), Panel->IsMemberBroken(3));
	TestEqual(TEXT("its 4 lines and a cross in the broken colour"), L.Count(SpallPanelDraw::Broken), 6);
	TestEqual(TEXT("the other studs as they were"), L.Count(SpallPanelDraw::Member), 24);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallEditorMapCheckFindsPlantedErrors, "Spall.Editor.MapCheckFindsPlantedErrors", Flags)
bool FSpallEditorMapCheckFindsPlantedErrors::RunTest(const FString&)
{
	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	if (!TestNotNull(TEXT("a new map"), World)) { return false; }
	auto Count = [](const ASpallPanel* P, bool bErrors)
	{
		int32 N = 0;
		for (const ASpallPanel::FProblem& X : P->FindProblems()) { N += X.bError == bErrors ? 1 : 0; }
		return N;
	};
	ASpallPanel* Clean = Place(World);
	TestEqual(TEXT("a clean panel: no errors"), Count(Clean, true), 0);
	TestEqual(TEXT("a clean panel: no warnings"), Count(Clean, false), 0);

	ASpallPanel* Twin = Place(World, FVector(0.0, 1000.0, 0.0));
	const int32 OwnId = Twin->PanelId;
	Twin->PanelId = Clean->PanelId;
	TestEqual(TEXT("a shared id: 1 error"), Count(Clean, true), 1);
	Twin->PanelId = OwnId;

	// A preset whose studs come every 10 cm: 28 members, more than an event's 16-bit mask.
	USpallPanelPreset* Dense = DuplicateObject<USpallPanelPreset>(Clean->Preset, GetTransientPackage());
	Dense->Layers[1].Layout.SpacingCm = 10.f;
	ASpallPanel* Crowded = Place(World, FVector(0.0, 2000.0, 0.0));
	Crowded->Preset = Dense;
	Crowded->Rebuild();
	TestEqual(TEXT("28 members: 1 error"), Count(Crowded, true), 1);

	// A sheet drawn with a material whose physical material is some other Spall material.
	USpallPanelPreset* Wrong = DuplicateObject<USpallPanelPreset>(Clean->Preset, GetTransientPackage());
	UMaterial* Look = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	Look->PhysMaterial = NewObject<USpallMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	Look->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);  // only the physical material is wrong (B5 has its own test)
	Wrong->Layers[0].RenderMaterial = Look;
	ASpallPanel* Mismatched = Place(World, FVector(0.0, 3000.0, 0.0));
	Mismatched->Preset = Wrong;
	Mismatched->Rebuild();
	TestEqual(TEXT("a render material asking the wrong material: 1 warning"), Count(Mismatched, false), 1);
	TestEqual(TEXT("and no error"), Count(Mismatched, true), 0);

	ASpallPanel* Scaled = Place(World, FVector(0.0, 4000.0, 0.0));
	Scaled->SetActorScale3D(FVector(2.0));
	TestEqual(TEXT("a scaled panel: 1 warning"), Count(Scaled, false), 1);

	// B4: a layer material's own problems and warnings, once per material (the stud wall's two sheets share one).
	USpallPanelPreset* Flawed = DuplicateObject<USpallPanelPreset>(Clean->Preset, GetTransientPackage());
	USpallMaterial* Bad = DuplicateObject<USpallMaterial>(Flawed->Layers[0].Material, GetTransientPackage());
	Bad->UVScaleCm = 0.f;
	Bad->Responses[int32(ESpallStimulus::Melee)].Kind = ESpallResponseKind::None;
	Bad->Responses[int32(ESpallStimulus::Melee)].bPenetrates = true;
	Flawed->Layers[0].Material = Bad;
	Flawed->Layers[2].Material = Bad;
	ASpallPanel* WithBadMaterial = Place(World, FVector(0.0, 5000.0, 0.0));
	WithBadMaterial->Preset = Flawed;
	WithBadMaterial->Rebuild();
	int32 UVErrors = 0, WallbangWarnings = 0;
	for (const ASpallPanel::FProblem& X : WithBadMaterial->FindProblems())
	{
		UVErrors += X.bError && X.Text.ToString().Contains(TEXT("UVScaleCm 0")) && X.Text.ToString().StartsWith(TEXT("Material ")) ? 1 : 0;
		WallbangWarnings += !X.bError && X.Text.ToString().Contains(TEXT("wallbangs go through")) ? 1 : 0;
	}
	TestEqual(TEXT("the material's UV scale: one error, named by the material"), UVErrors, 1);
	TestEqual(TEXT("its None row that penetrates: one warning"), WallbangWarnings, 1);

	// B7: the preset's own problems, named by the preset (a sheet with no render material).
	USpallPanelPreset* Unlooked = DuplicateObject<USpallPanelPreset>(Clean->Preset, GetTransientPackage());
	Unlooked->Layers[2].RenderMaterial = nullptr;
	ASpallPanel* WithBadPreset = Place(World, FVector(0.0, 6000.0, 0.0));
	WithBadPreset->Preset = Unlooked;
	WithBadPreset->Rebuild();
	int32 PresetErrors = 0;
	for (const ASpallPanel::FProblem& X : WithBadPreset->FindProblems())
	{
		PresetErrors += X.bError && X.Text.ToString().StartsWith(TEXT("Preset ")) && X.Text.ToString().Contains(TEXT("Layer 2 (sheet) has no render material")) ? 1 : 0;
	}
	TestEqual(TEXT("the preset's missing look: one error, named by the preset"), PresetErrors, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallEditorResponseRowsAreNamed, "Spall.Editor.ResponseRowsAreNamed", Flags)
bool FSpallEditorResponseRowsAreNamed::RunTest(const FString&)
{
	// The details panel titles each response row by its stimulus instead of "Index [0]".
	const FProperty* Rows = USpallMaterial::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(USpallMaterial, Responses));
	TestEqual(TEXT("rows titled by their Stimulus field"), Rows ? Rows->GetMetaData(TEXT("TitleProperty")) : FString(), FString(TEXT("Stimulus")));
	const TCHAR* Want[] = {TEXT("Low"), TEXT("Medium"), TEXT("High"), TEXT("Full"), TEXT("Melee"), TEXT("ExplosionSmall"), TEXT("ExplosionLarge"), TEXT("HardBreach")};
	const USpallMaterial* Drywall = LoadObject<USpallMaterial>(nullptr, TEXT("/Spall/Materials/PM_Spall_Drywall.PM_Spall_Drywall"));
	USpallMaterial* Fresh = NewObject<USpallMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	FSpallResponse Glass;
	Glass.Kind = ESpallResponseKind::Shatter;
	Fresh->SetAll(Glass);
	for (const USpallMaterial* M : {Drywall, (const USpallMaterial*)Fresh})
	{
		if (!TestNotNull(TEXT("material"), M) || !TestEqual(TEXT("eight rows"), M->Responses.Num(), 8)) { continue; }
		for (int32 i = 0; i < 8; ++i)
		{
			TestEqual(*FString::Printf(TEXT("%s row %d"), *M->GetName(), i), M->Responses[i].Stimulus.ToString(), FString(Want[i]));
		}
	}
	return true;
}

namespace SpallEditorTest
{
	/** A surface material that does not allow instancing: a fresh UMaterial's usage flags are all off. */
	UMaterial* Unflagged(const TCHAR* Name, UObject* Outer = GetTransientPackage())
	{
		return NewObject<UMaterial>(Outer, Name, RF_Transient);
	}

	bool Has(const TArray<FSpallInstancedMaterial>& List, const UMaterialInterface* M, ESpallInstancedPart Part, int32 Layer)
	{
		return List.ContainsByPredicate([&](const FSpallInstancedMaterial& E) { return E.Material == M && E.Part == Part && E.LayerIndex == Layer; });
	}

	/** Messages carrying a one-click Fix. */
	int32 Fixes(const FDataValidationContext& Context)
	{
		int32 N = 0;
		for (const FDataValidationContext::FIssue& Issue : Context.GetIssues())
		{
			if (!Issue.TokenizedMessage.IsValid()) { continue; }
			for (const TSharedRef<IMessageToken>& Token : Issue.TokenizedMessage->GetMessageTokens()) { N += Token->GetType() == EMessageToken::Action ? 1 : 0; }
		}
		return N;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallEditorInstancedUsageIsCheckedAndFixed, "Spall.Editor.InstancedUsageIsCheckedAndFixed", Flags)
bool FSpallEditorInstancedUsageIsCheckedAndFixed::RunTest(const FString&)
{
	// B5: every material a panel draws as instances must allow it, or a cooked game draws it with the default material
	// (the editor viewport sets a missing flag by itself, so nothing else would show it). Planted on the stud wall's front
	// sheet and studs: a face drawn through an instance of an unflagged material, a rim, an edge look and a member
	// material without the flag; the back sheet keeps the shipped looks, which have it.
	const USpallPanelPreset* Stud = LoadObject<USpallPanelPreset>(nullptr, TEXT("/Spall/Presets/DA_Spall_StudWall.DA_Spall_StudWall"));
	if (!TestNotNull(TEXT("the stud wall preset"), Stud) || !TestEqual(TEXT("sheet, studs, sheet"), Stud->Layers.Num(), 3)) { return false; }
	UMaterial* FaceBase = Unflagged(TEXT("M_PlantedFace"));
	UMaterialInstanceConstant* Face = NewObject<UMaterialInstanceConstant>(GetTransientPackage(), TEXT("MI_PlantedFace"), RF_Transient);
	Face->SetParentEditorOnly(FaceBase);
	Face->PostEditChange();
	UMaterial* Rim = Unflagged(TEXT("M_PlantedRim"));
	UMaterial* Edge = Unflagged(TEXT("M_PlantedEdge"));
	UMaterial* Member = Unflagged(TEXT("M_PlantedMember"));
	USpallMaterial* Look = DuplicateObject<USpallMaterial>(Stud->Layers[0].Material, GetTransientPackage());
	Look->RimMaterial = Rim;
	Look->EdgeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Look->EdgeMaterial = Edge;
	USpallPanelPreset* Preset = DuplicateObject<USpallPanelPreset>(Stud, GetTransientPackage());
	Preset->Layers[0].RenderMaterial = Face;
	Preset->Layers[0].Material = Look;
	Preset->Layers[1].RenderMaterial = Member;

	const TArray<FSpallInstancedMaterial> Missing = SpallMaterialRules::MissingInstancedUsage(*Preset);
	TestEqual(TEXT("four materials miss the flag, and nothing else does"), Missing.Num(), 4);
	TestTrue(TEXT("the face, an instance of an unflagged material"), Has(Missing, Face, ESpallInstancedPart::TileFaces, 0));
	TestTrue(TEXT("the rim"), Has(Missing, Rim, ESpallInstancedPart::TileRims, 0));
	TestTrue(TEXT("the edge pieces"), Has(Missing, Edge, ESpallInstancedPart::EdgePieces, 0));
	TestTrue(TEXT("the members"), Has(Missing, Member, ESpallInstancedPart::Members, 1));
	TestTrue(TEXT("each can be fixed"), !Missing.ContainsByPredicate([](const FSpallInstancedMaterial& E) { return !E.bCanFix; }));
	const FString Message = SpallMaterialRules::Describe(Face, Missing.FilterByPredicate([Face](const FSpallInstancedMaterial& E) { return E.Material == Face; })).ToString();
	TestTrue(*FString::Printf(TEXT("the message names the material and where it is drawn: %s"), *Message),
		Message.Contains(TEXT("MI_PlantedFace")) && Message.Contains(TEXT("untouched tiles' faces (layer 0)")));

	// Asset validation: the preset (all four) and the Spall material (its own rim and edge looks), each with a Fix.
	FDataValidationContext PresetCheck, LookCheck;
	TestEqual(TEXT("the preset fails validation"), Preset->IsDataValid(PresetCheck), EDataValidationResult::Invalid);
	TestEqual(TEXT("... one error a material"), PresetCheck.GetNumErrors(), 4u);
	TestEqual(TEXT("... each with a Fix"), Fixes(PresetCheck), 4);
	TestEqual(TEXT("the Spall material fails validation"), Look->IsDataValid(LookCheck), EDataValidationResult::Invalid);
	TestEqual(TEXT("... for its rim and its edge look"), LookCheck.GetNumErrors(), 2u);

	// Map check: one error with a Fix a material.
	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	ASpallPanel* Panel = World ? Place(World) : nullptr;
	if (!TestNotNull(TEXT("a panel in an editor map"), Panel)) { return false; }
	Panel->Preset = Preset;
	Panel->Rebuild();
	auto Fixable = [](const ASpallPanel* P)
	{
		int32 N = 0;
		for (const ASpallPanel::FProblem& X : P->FindProblems()) { N += X.bError && X.FixUsage.IsValid() ? 1 : 0; }
		return N;
	};
	TestEqual(TEXT("map check: four errors with a Fix"), Fixable(Panel), 4);

	// Engine content is never changed: a material in an /Engine/ package (in memory only, never saved) is refused.
	UMaterial* EngineLook = Unflagged(TEXT("M_SpallB5EngineLook"), CreatePackage(TEXT("/Engine/SpallB5Test")));
	FText Why;
	TestFalse(TEXT("an engine material is not fixed"), SpallMaterialRules::FixInstancedUsage(EngineLook, &Why));
	TestTrue(*FString::Printf(TEXT("... and the reason says so: %s"), *Why.ToString()), Why.ToString().Contains(TEXT("engine content")));
	TestFalse(TEXT("... and it stays unflagged"), SpallMaterialRules::AllowsInstanced(EngineLook));
	// Reported as data that says so, and offered without a Fix: on the studs of another copy of the wall.
	USpallPanelPreset* EnginePreset = DuplicateObject<USpallPanelPreset>(Stud, GetTransientPackage());
	EnginePreset->Layers[1].RenderMaterial = EngineLook;
	const TArray<FSpallInstancedMaterial> EngineMissing = SpallMaterialRules::MissingInstancedUsage(*EnginePreset);
	TestTrue(TEXT("the engine material is reported once, as not fixable"),
		EngineMissing.Num() == 1 && EngineMissing[0].Material == EngineLook && !EngineMissing[0].bCanFix);
	FDataValidationContext EngineCheck;
	EnginePreset->IsDataValid(EngineCheck);
	TestEqual(TEXT("... an error"), EngineCheck.GetNumErrors(), 1u);
	TestEqual(TEXT("... without a Fix"), Fixes(EngineCheck), 0);
	TestTrue(TEXT("... telling to use a copy"), SpallMaterialRules::Describe(EngineLook, EngineMissing).ToString().Contains(TEXT("give the layer a copy")));

	// The Fix: each material allows instancing after it, and nothing is reported any more.
	for (UMaterialInterface* M : TArray<UMaterialInterface*>{Face, Rim, Edge, Member})
	{
		FText Reason;
		const bool bFixed = SpallMaterialRules::FixInstancedUsage(M, &Reason);
		TestTrue(*FString::Printf(TEXT("%s fixed (%s)"), *M->GetName(), *Reason.ToString()), bFixed && SpallMaterialRules::AllowsInstanced(M));
	}
	// The instance took the flag itself (the engine's own fix, an instance's usage override): its parent, which other
	// instances may share, is left alone.
	TestFalse(TEXT("the instance carries the flag; its parent is untouched"), SpallMaterialRules::AllowsInstanced(FaceBase));
	TestEqual(TEXT("fixed: nothing missing"), SpallMaterialRules::MissingInstancedUsage(*Preset).Num(), 0);
	TestEqual(TEXT("fixed: map check has no such error"), Fixable(Panel), 0);
	FDataValidationContext After;
	Preset->IsDataValid(After);
	TestEqual(TEXT("fixed: the preset validates"), After.GetNumErrors(), 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallEditorShippedLooksAllowInstancing, "Spall.Editor.ShippedLooksAllowInstancing", Flags)
bool FSpallEditorShippedLooksAllowInstancing::RunTest(const FString&)
{
	// Every preset and Spall material that ships (/Spall) or that the host project's levels use (/Game) draws only
	// materials that allow instancing: the cooked demo must not draw a default material anywhere.
	IAssetRegistry& Registry = IAssetRegistry::GetChecked();
	Registry.WaitForCompletion();
	FARFilter Filter;
	Filter.PackagePaths = {TEXT("/Spall"), TEXT("/Game")};
	Filter.bRecursivePaths = true;
	Filter.ClassPaths = {USpallPanelPreset::StaticClass()->GetClassPathName(), USpallMaterial::StaticClass()->GetClassPathName()};
	Filter.bRecursiveClasses = true;
	TArray<FAssetData> Assets;
	Registry.GetAssets(Filter, Assets);
	int32 Presets = 0, Materials = 0;
	for (const FAssetData& Asset : Assets)
	{
		const UObject* Object = Asset.GetAsset();
		TArray<FSpallInstancedMaterial> Missing;
		if (const USpallPanelPreset* Preset = Cast<USpallPanelPreset>(Object)) { ++Presets; Missing = SpallMaterialRules::MissingInstancedUsage(*Preset); }
		else if (const USpallMaterial* Material = Cast<USpallMaterial>(Object)) { ++Materials; Missing = SpallMaterialRules::MissingInstancedUsage(*Material); }
		for (const TPair<UMaterialInterface*, TArray<FSpallInstancedMaterial>>& G : SpallMaterialRules::GroupByMaterial(Missing))
		{
			AddError(FString::Printf(TEXT("%s: %s"), *Asset.GetObjectPathString(), *SpallMaterialRules::Describe(G.Key, G.Value).ToString()));
		}
	}
	TestTrue(*FString::Printf(TEXT("the shipped presets were found (%d)"), Presets), Presets >= 8);
	TestTrue(*FString::Printf(TEXT("the shipped Spall materials were found (%d)"), Materials), Materials >= 5);
	return true;
}

#endif
