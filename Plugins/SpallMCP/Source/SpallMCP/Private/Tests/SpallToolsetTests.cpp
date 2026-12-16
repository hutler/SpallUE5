// Spall.MCP.*: Spall's toolset and agent skill (tasks/optimization_plan.md B6). Every tool's success path and every
// condition that raises, the registry seeing the toolset, the skill listed with every tool named, and one end-to-end
// path through the tools only.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Ticker.h"
#include "Editor.h"
#include "Materials/Material.h"
#include "Misc/DataValidation.h"
#include "Misc/Guid.h"
#include "SpallContentSkill.h"
#include "SpallCutter.h"
#include "SpallGeometry.h"
#include "SpallMaterial.h"
#include "SpallPanel.h"
#include "SpallPanelPreset.h"
#include "SpallSettings.h"
#include "SpallStimuli.h"
#include "SpallToolset.h"
#include "Tests/AutomationEditorCommon.h"
#include "ToolsetRegistry/ToolCallAsyncResultString.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace SpallToolsetTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** A fresh asset path nothing saves. */
	FString NewPath(const TCHAR* Name)
	{
		return FString::Printf(TEXT("/Temp/SpallToolsetTest/%s_%s"), Name, *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	}

	/** Leaves nothing behind for an unattended editor to ask about. */
	void Discard(UObject* Asset)
	{
		if (!Asset) { return; }
		Asset->ClearFlags(RF_Standalone | RF_Public);
		Asset->GetPackage()->SetDirtyFlag(false);
		Asset->MarkAsGarbage();
	}

	USpallMaterial* Shipped(const TCHAR* Name)
	{
		return LoadObject<USpallMaterial>(nullptr, *FString::Printf(TEXT("/Spall/Materials/PM_Spall_%s.PM_Spall_%s"), Name, Name));
	}

	USpallPanelPreset* StudWall()
	{
		return LoadObject<USpallPanelPreset>(nullptr, TEXT("/Spall/Presets/DA_Spall_StudWall.DA_Spall_StudWall"));
	}

	bool SameRow(const FSpallResponse& A, const FSpallResponse& B)
	{
		return FSpallResponse::StaticStruct()->CompareScriptStruct(&A, &B, PPF_None);
	}

	/** The names of every AICallable function of a toolset class. */
	TArray<FString> ToolNames(const UClass* Toolset)
	{
		TArray<FString> Out;
		for (TFieldIterator<UFunction> It(Toolset, EFieldIteratorFlags::ExcludeSuper); It; ++It)
		{
			if (It->HasMetaData(TEXT("AICallable"))) { Out.Add(It->GetName()); }
		}
		Out.Sort();
		return Out;
	}

	const TArray<FIntPoint> Triangle = {{1000, 0}, {-1000, 1000}, {-1000, -1000}};
	const TArray<FIntPoint> BowTie = {{-1000, -1000}, {1000, 1000}, {1000, -500}, {-1000, 1000}};
}

using namespace SpallToolsetTest;

BEGIN_DEFINE_SPEC(FSpallToolsetSpec, "Spall.MCP.Toolset", SpallToolsetTest::Flags)
	TArray<UObject*> Made;
	TArray<FSpallStimulusDef> OldStimuli;
	TUniquePtr<UE::ToolsetRegistry::FToolCallExceptionHandler> Handler;

	/** Runs F the way the registry calls a tool and returns what it raised ("" = nothing). */
	FString Raised(TFunction<void()>&& F)
	{
		UE::ToolsetRegistry::FToolCallExceptionHandler Local;
		Local.CaptureErrorsIn(MoveTemp(F));
		return Local.GetException();
	}

	/** Runs F and checks it raised a message containing Want. */
	void ExpectRaise(const TCHAR* What, const TCHAR* Want, TFunction<void()>&& F)
	{
		const FString Message = Raised(MoveTemp(F));
		TestTrue(*FString::Printf(TEXT("%s raises \"%s\" (raised: \"%s\")"), What, Want, *Message), Message.Contains(Want));
	}

	/** Runs F and checks it raised nothing. */
	void ExpectFine(const TCHAR* What, TFunction<void()>&& F)
	{
		const FString Message = Raised(MoveTemp(F));
		TestTrue(*FString::Printf(TEXT("%s raises nothing (raised: \"%s\")"), What, *Message), Message.IsEmpty());
	}

	template <class T> T* Keep(T* Asset) { if (Asset) { Made.Add(Asset); } return Asset; }
END_DEFINE_SPEC(FSpallToolsetSpec)

void FSpallToolsetSpec::Define()
{
	BeforeEach([this]()
	{
		OldStimuli = GetDefault<USpallSettings>()->ProjectStimuli;
		SpallToolset::bWriteStimulusConfig = false;
	});

	AfterEach([this]()
	{
		for (UObject* Asset : Made) { Discard(Asset); }
		Made.Reset();
		GetMutableDefault<USpallSettings>()->ProjectStimuli = OldStimuli;
		SpallToolset::bWriteStimulusConfig = true;
	});

	// ---- Materials -------------------------------------------------------------------------------------------------

	Describe(TEXT("ListMaterials"), [this]()
	{
		It(TEXT("returns the shipped five and a new one, sorted by path"), [this]()
		{
			USpallMaterial* Mine = Keep(USpallToolset::CreateMaterial(NewPath(TEXT("PM_Listed")), nullptr));
			if (!TestNotNull(TEXT("made: Mine"), Mine)) { return; }
			TArray<USpallMaterial*> All;
			ExpectFine(TEXT("ListMaterials"), [&All]() { All = USpallToolset::ListMaterials(); });
			for (const TCHAR* Name : {TEXT("Drywall"), TEXT("Plank"), TEXT("Plywood"), TEXT("Glass"), TEXT("Metal")})
			{
				TestTrue(*FString::Printf(TEXT("PM_Spall_%s listed"), Name), All.Contains(Shipped(Name)));
			}
			TestTrue(TEXT("the new material listed"), All.Contains(Mine));
			bool bSorted = true;
			for (int32 i = 1; i < All.Num(); ++i) { bSorted &= All[i - 1]->GetPathName() <= All[i]->GetPathName(); }
			TestTrue(TEXT("sorted by path"), bSorted);
		});
	});

	Describe(TEXT("ListTemplates"), [this]()
	{
		It(TEXT("returns the starter library: five materials, eight presets, three cutters, each described"), [this]()
		{
			TArray<FSpallTemplateInfo> All;
			ExpectFine(TEXT("ListTemplates"), [&All]() { All = USpallToolset::ListTemplates(); });
			TArray<FString> Kinds;
			for (const FSpallTemplateInfo& T : All)
			{
				Kinds.Add(T.Kind);
				TestTrue(*FString::Printf(TEXT("%s is the plugin's own"), *GetNameSafe(T.Asset)), T.Asset && T.Asset->GetPathName().StartsWith(TEXT("/Spall/")));
				TestTrue(*FString::Printf(TEXT("%s is described"), *GetNameSafe(T.Asset)), T.Description.Len() > 40);
			}
			TestEqual(TEXT("materials, then presets, then cutters"), FString::Join(Kinds, TEXT(",")),
				FString(TEXT("Material,Material,Material,Material,Material,Preset,Preset,Preset,Preset,Preset,Preset,Preset,Preset,Cutter,Cutter,Cutter")));
			TestTrue(TEXT("the drywall among them"), All.ContainsByPredicate([this](const FSpallTemplateInfo& T) { return T.Asset == Shipped(TEXT("Drywall")); }));
		});
	});

	Describe(TEXT("CreateMaterial"), [this]()
	{
		It(TEXT("copies the template into a new package"), [this]()
		{
			const FString Path = NewPath(TEXT("PM_FromPlank"));
			USpallMaterial* Plank = Shipped(TEXT("Plank"));
			USpallMaterial* Made1 = nullptr;
			ExpectFine(TEXT("CreateMaterial"), [&]() { Made1 = Keep(USpallToolset::CreateMaterial(Path, Plank)); });
			if (!TestNotNull(TEXT("a material"), Made1)) { return; }
			TestEqual(TEXT("in the asked package"), Made1->GetPackage()->GetName(), Path);
			TestTrue(TEXT("a new object"), Made1 != Plank);
			bool bRows = Made1->Responses.Num() == Plank->Responses.Num();
			for (int32 i = 0; bRows && i < Made1->Responses.Num(); ++i) { bRows &= SameRow(Made1->Responses[i], Plank->Responses[i]); }
			TestTrue(TEXT("every row as the template's"), bRows);
			TestTrue(TEXT("public and standalone (an asset)"), Made1->HasAllFlags(RF_Public | RF_Standalone));
		});
		It(TEXT("without a template takes the class defaults"), [this]()
		{
			USpallMaterial* Made1 = Keep(USpallToolset::CreateMaterial(NewPath(TEXT("PM_Default")), nullptr));
			if (!TestNotNull(TEXT("made: Made1"), Made1)) { return; }
			if (!TestNotNull(TEXT("a material"), Made1)) { return; }
			const USpallMaterial* Defaults = GetDefault<USpallMaterial>();
			TestTrue(TEXT("the defaults' Low row"), SameRow(Made1->Responses[0], Defaults->Responses[0]));
		});
		It(TEXT("raises for a path that is not a long package name"), [this]()
		{
			ExpectRaise(TEXT("a bare name"), TEXT("is not a valid asset path"), []() { USpallToolset::CreateMaterial(TEXT("PM_NoRoot"), nullptr); });
		});
		It(TEXT("raises for engine and script roots"), [this]()
		{
			ExpectRaise(TEXT("/Engine/..."), TEXT("takes no new project assets"), []() { USpallToolset::CreateMaterial(TEXT("/Engine/PM_Mine"), nullptr); });
		});
		It(TEXT("raises for the plugin's own content"), [this]()
		{
			ExpectRaise(TEXT("/Spall/..."), TEXT("plugin's own content"), []() { USpallToolset::CreateMaterial(TEXT("/Spall/Materials/PM_Mine"), nullptr); });
		});
		It(TEXT("raises for an existing asset"), [this]()
		{
			const FString Path = NewPath(TEXT("PM_Twice"));
			Keep(USpallToolset::CreateMaterial(Path, nullptr));
			ExpectRaise(TEXT("a path just used"), TEXT("already exists"), [&Path]() { USpallToolset::CreateMaterial(Path, nullptr); });
		});
	});

	Describe(TEXT("GetResponse"), [this]()
	{
		It(TEXT("returns a built-in row, and a project stimulus's own row or its LikeBuiltIn row"), [this]()
		{
			USpallMaterial* M = Keep(USpallToolset::CreateMaterial(NewPath(TEXT("PM_Get")), Shipped(TEXT("Drywall"))));
			if (!TestNotNull(TEXT("made: M"), M)) { return; }
			FSpallResponse Low;
			ExpectFine(TEXT("GetResponse Low"), [&]() { Low = USpallToolset::GetResponse(M, TEXT("Low")); });
			TestTrue(TEXT("Low's row"), SameRow(Low, M->Responses[int32(ESpallStimulus::Low)]));
			USpallToolset::AddStimulus(TEXT("Slug"), TEXT("High"), true);
			TestTrue(TEXT("no row of its own: High's"), SameRow(USpallToolset::GetResponse(M, TEXT("Slug")), M->Responses[int32(ESpallStimulus::High)]));
			FSpallResponse Own = M->Responses[0];
			Own.MaxSizeCm = 33.f;
			USpallToolset::SetResponse(M, TEXT("Slug"), Own);
			TestEqual(TEXT("its own row"), USpallToolset::GetResponse(M, TEXT("Slug")).MaxSizeCm, 33.f);
		});
		It(TEXT("raises for a null material"), [this]()
		{
			ExpectRaise(TEXT("null"), TEXT("Material is null"), []() { USpallToolset::GetResponse(nullptr, TEXT("Low")); });
		});
		It(TEXT("raises for an unknown stimulus"), [this]()
		{
			ExpectRaise(TEXT("Shell"), TEXT("Unknown stimulus 'Shell'"), [this]() { USpallToolset::GetResponse(Shipped(TEXT("Drywall")), TEXT("Shell")); });
		});
	});

	Describe(TEXT("SetResponse"), [this]()
	{
		It(TEXT("replaces a built-in row, named, as one undo step"), [this]()
		{
			USpallMaterial* M = Keep(USpallToolset::CreateMaterial(NewPath(TEXT("PM_Set")), Shipped(TEXT("Drywall"))));
			if (!TestNotNull(TEXT("made: M"), M)) { return; }
			const FSpallResponse Before = M->Responses[int32(ESpallStimulus::Full)];
			FSpallResponse Row = Before;
			Row.MaxSizeCm = 44.f;
			Row.Shape = ESpallCutterShape::Rect;
			Row.Stimulus = NAME_None;  // as a row from JSON comes: untitled
			ExpectFine(TEXT("SetResponse Full"), [&]() { USpallToolset::SetResponse(M, TEXT("Full"), Row); });
			TestEqual(TEXT("the new size"), M->Responses[int32(ESpallStimulus::Full)].MaxSizeCm, 44.f);
			TestEqual(TEXT("the row still titled Full"), M->Responses[int32(ESpallStimulus::Full)].Stimulus, FName(TEXT("Full")));
			TestTrue(TEXT("undo"), GEditor->UndoTransaction());
			TestTrue(TEXT("undone: the old row"), SameRow(M->Responses[int32(ESpallStimulus::Full)], Before));
		});
		It(TEXT("adds a project stimulus's row once, then replaces it"), [this]()
		{
			USpallMaterial* M = Keep(USpallToolset::CreateMaterial(NewPath(TEXT("PM_SetProject")), nullptr));
			if (!TestNotNull(TEXT("made: M"), M)) { return; }
			USpallToolset::AddStimulus(TEXT("Torch"), TEXT("Melee"), false);
			FSpallResponse Row;
			Row.MaxSizeCm = 7.f;
			USpallToolset::SetResponse(M, TEXT("Torch"), Row);
			Row.MaxSizeCm = 8.f;
			USpallToolset::SetResponse(M, TEXT("Torch"), Row);
			TestEqual(TEXT("one project row"), M->ProjectResponses.Num(), 1);
			TestTrue(TEXT("for Torch, the second size"), M->ProjectResponses.Num() == 1 && M->ProjectResponses[0].Stimulus == FName(TEXT("Torch")) && M->ProjectResponses[0].Response.MaxSizeCm == 8.f);
		});
		It(TEXT("raises for a null material"), [this]()
		{
			ExpectRaise(TEXT("null"), TEXT("Material is null"), []() { USpallToolset::SetResponse(nullptr, TEXT("Low"), FSpallResponse()); });
		});
		It(TEXT("raises for an unknown stimulus"), [this]()
		{
			USpallMaterial* M = Keep(USpallToolset::CreateMaterial(NewPath(TEXT("PM_SetUnknown")), nullptr));
			if (!TestNotNull(TEXT("made: M"), M)) { return; }
			ExpectRaise(TEXT("Shell"), TEXT("Unknown stimulus"), [M]() { USpallToolset::SetResponse(M, TEXT("Shell"), FSpallResponse()); });
		});
	});

	Describe(TEXT("ClearResponse"), [this]()
	{
		It(TEXT("removes a project row, so the LikeBuiltIn row answers"), [this]()
		{
			USpallMaterial* M = Keep(USpallToolset::CreateMaterial(NewPath(TEXT("PM_Clear")), Shipped(TEXT("Drywall"))));
			if (!TestNotNull(TEXT("made: M"), M)) { return; }
			USpallToolset::AddStimulus(TEXT("Slug"), TEXT("High"), true);
			FSpallResponse Row = M->Responses[0];
			Row.MaxSizeCm = 50.f;
			USpallToolset::SetResponse(M, TEXT("Slug"), Row);
			ExpectFine(TEXT("ClearResponse"), [M]() { USpallToolset::ClearResponse(M, TEXT("Slug")); });
			TestEqual(TEXT("no project rows"), M->ProjectResponses.Num(), 0);
			TestTrue(TEXT("High's row answers"), SameRow(USpallToolset::GetResponse(M, TEXT("Slug")), M->Responses[int32(ESpallStimulus::High)]));
		});
		It(TEXT("raises for a built-in stimulus"), [this]()
		{
			ExpectRaise(TEXT("Low"), TEXT("is a built-in stimulus"), [this]() { USpallToolset::ClearResponse(Shipped(TEXT("Drywall")), TEXT("Low")); });
		});
		It(TEXT("raises when the material has no row of its own"), [this]()
		{
			USpallToolset::AddStimulus(TEXT("Slug"), TEXT("High"), true);
			ExpectRaise(TEXT("no row"), TEXT("has no row of its own"), [this]() { USpallToolset::ClearResponse(Shipped(TEXT("Drywall")), TEXT("Slug")); });
		});
		It(TEXT("raises for a null material or an unknown stimulus"), [this]()
		{
			ExpectRaise(TEXT("null"), TEXT("Material is null"), []() { USpallToolset::ClearResponse(nullptr, TEXT("Slug")); });
			ExpectRaise(TEXT("Shell"), TEXT("Unknown stimulus"), [this]() { USpallToolset::ClearResponse(Shipped(TEXT("Drywall")), TEXT("Shell")); });
		});
	});

	Describe(TEXT("GetCutOutline"), [this]()
	{
		It(TEXT("returns the row's ellipse at the hit's size"), [this]()
		{
			// The class defaults: Low is a clean ellipse of 1 to 2 cm.
			USpallMaterial* M = Keep(USpallToolset::CreateMaterial(NewPath(TEXT("PM_Outline")), nullptr));
			if (!TestNotNull(TEXT("made: M"), M)) { return; }
			TArray<FVector2D> Big, Small;
			ExpectFine(TEXT("GetCutOutline"), [&]() { Big = USpallToolset::GetCutOutline(M, TEXT("Low"), 255, 0); Small = USpallToolset::GetCutOutline(M, TEXT("Low"), 0, 0); });
			TestEqual(TEXT("2 cm: clamp(8 + 200/200) = 9 points"), Big.Num(), 9);
			TestEqual(TEXT("1 cm: 8 points"), Small.Num(), 8);
			int32 Off = 0;
			for (const FVector2D& P : Big) { Off += FMath::Abs(P.Size() - 2.0) <= 0.02 ? 0 : 1; }
			TestEqual(TEXT("every point 2 cm from the hit"), Off, 0);
		});
		It(TEXT("returns a custom cutter's points scaled and turned"), [this]()
		{
			USpallMaterial* M = Keep(USpallToolset::CreateMaterial(NewPath(TEXT("PM_OutlineCustom")), nullptr));
			if (!TestNotNull(TEXT("made: M"), M)) { return; }
			USpallCutter* Tri = Keep(USpallToolset::CreateCutter(NewPath(TEXT("SC_Tri")), Triangle, false));
			if (!TestNotNull(TEXT("made: Tri"), Tri)) { return; }
			FSpallResponse Row = M->Responses[0];
			Row.Shape = ESpallCutterShape::Custom;
			Row.Cutter = Tri;
			Row.MinSizeCm = Row.MaxSizeCm = 10.f;
			Row.Aspect = 1.f;
			Row.Jaggedness = 0.f;
			USpallToolset::SetResponse(M, TEXT("Low"), Row);
			const TArray<FVector2D> Pts = USpallToolset::GetCutOutline(M, TEXT("Low"), 255, 64);
			TestTrue(TEXT("a quarter turn: (0, 10) (-10, -10) (10, -10) cm"), Pts.Num() == 3 && Pts[0].Equals(FVector2D(0, 10), 1e-6) && Pts[1].Equals(FVector2D(-10, -10), 1e-6) && Pts[2].Equals(FVector2D(10, -10), 1e-6));
		});
		It(TEXT("raises for a row that does not cut"), [this]()
		{
			ExpectRaise(TEXT("glass Full (Shatter)"), TEXT("does not cut"), [this]() { USpallToolset::GetCutOutline(Shipped(TEXT("Glass")), TEXT("Full"), 128, 0); });
		});
		It(TEXT("raises for a size or direction outside 0-255"), [this]()
		{
			ExpectRaise(TEXT("HitSize 256"), TEXT("HitSize 256 is outside 0-255"), [this]() { USpallToolset::GetCutOutline(Shipped(TEXT("Drywall")), TEXT("Low"), 256, 0); });
			ExpectRaise(TEXT("Direction -1"), TEXT("Direction -1 is outside 0-255"), [this]() { USpallToolset::GetCutOutline(Shipped(TEXT("Drywall")), TEXT("Low"), 0, -1); });
		});
		It(TEXT("raises for a null material or an unknown stimulus"), [this]()
		{
			ExpectRaise(TEXT("null"), TEXT("Material is null"), []() { USpallToolset::GetCutOutline(nullptr, TEXT("Low"), 0, 0); });
			ExpectRaise(TEXT("Shell"), TEXT("Unknown stimulus"), [this]() { USpallToolset::GetCutOutline(Shipped(TEXT("Drywall")), TEXT("Shell"), 0, 0); });
		});
	});

	// ---- Presets ---------------------------------------------------------------------------------------------------

	Describe(TEXT("ListPresets"), [this]()
	{
		It(TEXT("returns the shipped presets and a new one"), [this]()
		{
			USpallPanelPreset* Mine = Keep(USpallToolset::CreatePreset(NewPath(TEXT("DA_Listed")), {}));
			if (!TestNotNull(TEXT("made: Mine"), Mine)) { return; }
			const TArray<USpallPanelPreset*> All = USpallToolset::ListPresets();
			TestTrue(TEXT("DA_Spall_StudWall listed"), All.Contains(StudWall()));
			TestTrue(TEXT("the new preset listed"), All.Contains(Mine));
		});
	});

	Describe(TEXT("CreatePreset / GetLayers / SetLayers"), [this]()
	{
		It(TEXT("store and return the layers"), [this]()
		{
			const TArray<FSpallLayerDef> Layers = StudWall()->Layers;
			USpallPanelPreset* P = nullptr;
			ExpectFine(TEXT("CreatePreset"), [&]() { P = Keep(USpallToolset::CreatePreset(NewPath(TEXT("DA_Copy")), Layers)); });
			if (!TestNotNull(TEXT("a preset"), P)) { return; }
			TestEqual(TEXT("three layers"), USpallToolset::GetLayers(P).Num(), 3);
			TestTrue(TEXT("the same middle layer"), FSpallLayerDef::StaticStruct()->CompareScriptStruct(&USpallToolset::GetLayers(P)[1], &Layers[1], PPF_None));
			const TArray<FSpallLayerDef> One = {Layers[0]};
			ExpectFine(TEXT("SetLayers"), [&]() { USpallToolset::SetLayers(P, One); });
			TestEqual(TEXT("one layer now"), P->Layers.Num(), 1);
			TestTrue(TEXT("undo"), GEditor->UndoTransaction());
			TestEqual(TEXT("undone: three again"), P->Layers.Num(), 3);
		});
		It(TEXT("raise for a null preset or a bad path"), [this]()
		{
			ExpectRaise(TEXT("GetLayers null"), TEXT("Preset is null"), []() { USpallToolset::GetLayers(nullptr); });
			ExpectRaise(TEXT("SetLayers null"), TEXT("Preset is null"), []() { USpallToolset::SetLayers(nullptr, {}); });
			ExpectRaise(TEXT("CreatePreset under /Spall"), TEXT("plugin's own content"), []() { USpallToolset::CreatePreset(TEXT("/Spall/Presets/DA_Mine"), {}); });
		});
	});

	// ---- Cutters ---------------------------------------------------------------------------------------------------

	Describe(TEXT("CreateCutter / ListCutters"), [this]()
	{
		It(TEXT("make a usable cutter and list it"), [this]()
		{
			USpallCutter* C = nullptr;
			ExpectFine(TEXT("CreateCutter"), [&]() { C = Keep(USpallToolset::CreateCutter(NewPath(TEXT("SC_Made")), Triangle, true)); });
			if (!TestNotNull(TEXT("a cutter"), C)) { return; }
			TestTrue(TEXT("its points"), C->Points == Triangle);
			TestTrue(TEXT("jagged"), C->bJagged);
			TestEqual(TEXT("usable"), C->Problems().Num(), 0);
			TestTrue(TEXT("listed"), USpallToolset::ListCutters().Contains(C));
		});
		It(TEXT("raises for an outline that is not usable, and makes nothing"), [this]()
		{
			const FString Path = NewPath(TEXT("SC_BowTie"));
			ExpectRaise(TEXT("a bow tie"), TEXT("crosses or touches itself"), [&Path]() { USpallToolset::CreateCutter(Path, BowTie, false); });
			TestNull(TEXT("no package made"), FindPackage(nullptr, *Path));
		});
		It(TEXT("raises for a bad path"), [this]()
		{
			ExpectRaise(TEXT("under /Spall"), TEXT("plugin's own content"), []() { USpallToolset::CreateCutter(TEXT("/Spall/SC_Mine"), Triangle, false); });
		});
	});

	// ---- Stimuli ---------------------------------------------------------------------------------------------------

	Describe(TEXT("ListStimuli"), [this]()
	{
		It(TEXT("returns the eight built-ins in value order"), [this]()
		{
			GetMutableDefault<USpallSettings>()->ProjectStimuli.Reset();
			const TArray<FSpallStimulusInfo> All = USpallToolset::ListStimuli();
			const TCHAR* Names[] = {TEXT("Low"), TEXT("Medium"), TEXT("High"), TEXT("Full"), TEXT("Melee"), TEXT("ExplosionSmall"), TEXT("ExplosionLarge"), TEXT("HardBreach")};
			if (!TestEqual(TEXT("eight"), All.Num(), 8)) { return; }
			for (int32 i = 0; i < 8; ++i)
			{
				TestTrue(*FString::Printf(TEXT("%d is %s, built in"), i, Names[i]), All[i].Name == Names[i] && All[i].Value == i && All[i].bBuiltIn);
			}
			TestTrue(TEXT("bullets may come from clients"), All[0].bClientMayReport && All[3].bClientMayReport);
			TestTrue(TEXT("melee, explosions and HardBreach only from the server"), !All[4].bClientMayReport && !All[5].bClientMayReport && !All[6].bClientMayReport && !All[7].bClientMayReport);
		});
	});

	Describe(TEXT("AddStimulus / RemoveStimulus"), [this]()
	{
		It(TEXT("append a stimulus and remove it, later values moving down"), [this]()
		{
			GetMutableDefault<USpallSettings>()->ProjectStimuli.Reset();
			FSpallStimulusInfo Slug;
			ExpectFine(TEXT("AddStimulus"), [&]() { Slug = USpallToolset::AddStimulus(TEXT("Slug"), TEXT("High"), true); });
			TestTrue(TEXT("Slug is 8, like High, from clients"), Slug.Name == TEXT("Slug") && Slug.Value == 8 && !Slug.bBuiltIn && Slug.LikeBuiltIn == TEXT("High") && Slug.bClientMayReport);
			const FSpallStimulusInfo Torch = USpallToolset::AddStimulus(TEXT("Torch"), TEXT("Melee"), false);
			TestTrue(TEXT("Torch is 9, server only"), Torch.Value == 9 && !Torch.bClientMayReport);
			TestEqual(TEXT("listed: ten"), USpallToolset::ListStimuli().Num(), 10);
			ExpectFine(TEXT("RemoveStimulus"), []() { USpallToolset::RemoveStimulus(TEXT("Slug")); });
			const TArray<FSpallStimulusInfo> After = USpallToolset::ListStimuli();
			TestTrue(TEXT("Torch moved down to 8"), After.Num() == 9 && After[8].Name == TEXT("Torch") && After[8].Value == 8);
		});
		It(TEXT("AddStimulus raises for a taken or empty name, a bad LikeBuiltIn, a full list"), [this]()
		{
			GetMutableDefault<USpallSettings>()->ProjectStimuli.Reset();
			USpallToolset::AddStimulus(TEXT("Slug"), TEXT("High"), true);
			ExpectRaise(TEXT("empty"), TEXT("needs a name"), []() { USpallToolset::AddStimulus(TEXT(""), TEXT("High"), true); });
			ExpectRaise(TEXT("a built-in's name"), TEXT("Low is already a stimulus"), []() { USpallToolset::AddStimulus(TEXT("Low"), TEXT("High"), true); });
			ExpectRaise(TEXT("a project name again"), TEXT("Slug is already a stimulus"), []() { USpallToolset::AddStimulus(TEXT("Slug"), TEXT("High"), true); });
			ExpectRaise(TEXT("like a project stimulus"), TEXT("is not a built-in stimulus"), []() { USpallToolset::AddStimulus(TEXT("Shell"), TEXT("Slug"), true); });
			ExpectRaise(TEXT("like nothing"), TEXT("is not a built-in stimulus"), []() { USpallToolset::AddStimulus(TEXT("Shell"), TEXT("Nope"), true); });
			for (int32 i = 1; i < SpallStimuli::MaxProject; ++i) { USpallToolset::AddStimulus(FString::Printf(TEXT("S%d"), i), TEXT("Low"), true); }
			TestEqual(TEXT("63 in the list"), GetDefault<USpallSettings>()->ProjectStimuli.Num(), SpallStimuli::MaxProject);
			ExpectRaise(TEXT("a 64th"), TEXT("the most the wire format can carry"), []() { USpallToolset::AddStimulus(TEXT("Extra"), TEXT("Low"), true); });
		});
		It(TEXT("RemoveStimulus raises for a built-in or unknown stimulus"), [this]()
		{
			ExpectRaise(TEXT("Low"), TEXT("cannot be removed"), []() { USpallToolset::RemoveStimulus(TEXT("Low")); });
			ExpectRaise(TEXT("Shell"), TEXT("Unknown stimulus"), []() { USpallToolset::RemoveStimulus(TEXT("Shell")); });
		});
	});

	// ---- Panels ----------------------------------------------------------------------------------------------------

	Describe(TEXT("Panels"), [this]()
	{
		BeforeEach([this]()
		{
			FAutomationEditorCommonUtils::CreateNewMap();
			GEditor->ResetTransaction(FText::FromString(TEXT("Spall toolset test")));
		});

		It(TEXT("PlacePanel places a panel with a fresh id, listed, and undo removes it"), [this]()
		{
			ASpallPanel* A = nullptr;
			ExpectFine(TEXT("PlacePanel"), [&]() { A = USpallToolset::PlacePanel(StudWall(), FTransform(FVector(100.0, 0.0, 0.0)), 250.f, 280.f); });
			if (!TestNotNull(TEXT("a panel"), A)) { return; }
			ASpallPanel* B = USpallToolset::PlacePanel(StudWall(), FTransform(FVector(0.0, 600.0, 0.0)), 300.f, 300.f);
			if (!TestNotNull(TEXT("made: B"), B)) { return; }
			TestTrue(TEXT("its size, preset and place"), A->WidthCm == 250.f && A->HeightCm == 280.f && A->Preset == StudWall() && A->GetActorLocation().Equals(FVector(100.0, 0.0, 0.0)));
			TestTrue(TEXT("ids set and distinct"), A->PanelId != 0 && B && B->PanelId != 0 && A->PanelId != B->PanelId);
			TestTrue(TEXT("both listed"), USpallToolset::ListPanels().Contains(A) && USpallToolset::ListPanels().Contains(B));
			TestTrue(TEXT("undo"), GEditor->UndoTransaction());
			TestFalse(TEXT("undone: the second one is gone"), USpallToolset::ListPanels().Contains(B));
		});
		It(TEXT("PlacePanel raises for a null preset or a size under 1 cm"), [this]()
		{
			ExpectRaise(TEXT("null preset"), TEXT("Preset is null"), []() { USpallToolset::PlacePanel(nullptr, FTransform::Identity, 300.f, 300.f); });
			ExpectRaise(TEXT("0 wide"), TEXT("at least 1 cm"), []() { USpallToolset::PlacePanel(StudWall(), FTransform::Identity, 0.f, 300.f); });
		});
		It(TEXT("Shoot cuts, changes the hash, and undo restores it"), [this]()
		{
			ASpallPanel* P = USpallToolset::PlacePanel(StudWall(), FTransform::Identity, 300.f, 300.f);
			if (!TestNotNull(TEXT("made: P"), P)) { return; }
			const FSpallPanelInfo Before = USpallToolset::GetPanelInfo(P);
			ExpectFine(TEXT("Shoot"), [P]() { USpallToolset::Shoot(P, TEXT("Full"), FVector2D(150.0, 150.0), 255, 0, false); });
			const FSpallPanelInfo After = USpallToolset::GetPanelInfo(P);
			TestNotEqual(TEXT("a new hash"), After.StateHash, Before.StateHash);
			TestTrue(TEXT("the front sheet lost material"), After.Sheets.Num() == 2 && After.Sheets[0].AreaCm2 < Before.Sheets[0].AreaCm2 - 50.0);
			TestEqual(TEXT("one preview event"), After.PreviewEvents, 1);
			const Spall::Geo::FLayerState& Front = P->GetSheetState(0);
			if (TestTrue(TEXT("one hole in the front sheet"), Front.Components.Num() == 1 && Front.Components[0].Holes.Num() == 1))
			{
				const Spall::Geo::FRect B = Spall::Geo::Bounds(Front.Components[0].Holes[0]);
				const FVector2D Centre(double(B.X0 + B.X1) / 200.0, double(B.Y0 + B.Y1) / 200.0);
				TestTrue(*FString::Printf(TEXT("the hole centred on (150, 150) cm (%.1f, %.1f)"), Centre.X, Centre.Y), Centre.Equals(FVector2D(150.0, 150.0), 2.0));
			}
			TestTrue(TEXT("undo"), GEditor->UndoTransaction());
			TestEqual(TEXT("undone: the old hash"), USpallToolset::GetPanelInfo(P).StateHash, Before.StateHash);
		});
		It(TEXT("Shoot from the back cuts the back sheet first"), [this]()
		{
			ASpallPanel* P = USpallToolset::PlacePanel(StudWall(), FTransform::Identity, 300.f, 300.f);
			if (!TestNotNull(TEXT("made: P"), P)) { return; }
			// On a stud's centre (from the preset's own layout): Low does not break studs, so the stud stops the hit after the
			// back sheet and before the front one.
			const FSpallSupportLayoutDef& Layout = StudWall()->Layers[1].Layout;
			const double U = Layout.FirstCenterCm + 3.0 * Layout.SpacingCm;
			TestTrue(TEXT("a stud there"), P->GetMemberAt(Spall::Geo::FPoint{Spall::Geo::FCoord(U * 100.0), 15000}) >= 0);
			USpallToolset::Shoot(P, TEXT("Low"), FVector2D(U, 150.0), 255, 0, true);
			const FSpallPanelInfo Info = USpallToolset::GetPanelInfo(P);
			TestTrue(TEXT("the back sheet has a hole"), Info.Sheets.Num() == 2 && Info.Sheets[1].Holes == 1 && Info.Sheets[1].AreaCm2 < Info.Sheets[1].PristineAreaCm2);
			TestTrue(*FString::Printf(TEXT("the stud stopped it: the front sheet untouched (front holes %d)"), Info.Sheets.Num() == 2 ? Info.Sheets[0].Holes : -1),
				Info.Sheets.Num() == 2 && Info.Sheets[0].Holes == 0 && Info.Sheets[0].AreaCm2 == Info.Sheets[0].PristineAreaCm2);
		});
		It(TEXT("Shoot raises for a null panel, an unknown stimulus, a point off the panel, a size outside 0-255"), [this]()
		{
			ASpallPanel* P = USpallToolset::PlacePanel(StudWall(), FTransform::Identity, 300.f, 300.f);
			if (!TestNotNull(TEXT("made: P"), P)) { return; }
			ExpectRaise(TEXT("null"), TEXT("Panel is null"), []() { USpallToolset::Shoot(nullptr, TEXT("Low"), FVector2D(1.0, 1.0), 0, 0, false); });
			ExpectRaise(TEXT("Shell"), TEXT("Unknown stimulus"), [P]() { USpallToolset::Shoot(P, TEXT("Shell"), FVector2D(1.0, 1.0), 0, 0, false); });
			ExpectRaise(TEXT("(301, 10)"), TEXT("is off the panel"), [P]() { USpallToolset::Shoot(P, TEXT("Low"), FVector2D(301.0, 10.0), 0, 0, false); });
			ExpectRaise(TEXT("HitSize 300"), TEXT("outside 0-255"), [P]() { USpallToolset::Shoot(P, TEXT("Low"), FVector2D(10.0, 10.0), 300, 0, false); });
			TestEqual(TEXT("nothing applied"), USpallToolset::GetPanelInfo(P).PreviewEvents, 0);
		});
		It(TEXT("Blast cuts and breaks members; ResetPanel takes it all back"), [this]()
		{
			ASpallPanel* P = USpallToolset::PlacePanel(StudWall(), FTransform::Identity, 300.f, 300.f);
			if (!TestNotNull(TEXT("made: P"), P)) { return; }
			const FString Pristine = USpallToolset::GetPanelInfo(P).StateHash;
			ExpectFine(TEXT("Blast"), [P]() { USpallToolset::Blast(P, FVector2D(150.0, 150.0), 50.f, 200.f, TEXT("ExplosionLarge")); });
			const FSpallPanelInfo After = USpallToolset::GetPanelInfo(P);
			TestNotEqual(TEXT("a new hash"), After.StateHash, Pristine);
			TestTrue(TEXT("studs broke"), After.BrokenMembers.Num() > 0);
			ExpectFine(TEXT("ResetPanel"), [P]() { USpallToolset::ResetPanel(P); });
			const FSpallPanelInfo Reset = USpallToolset::GetPanelInfo(P);
			TestTrue(TEXT("reset: pristine, no events, no broken studs"), Reset.StateHash == Pristine && Reset.PreviewEvents == 0 && Reset.BrokenMembers.Num() == 0);
		});
		It(TEXT("Blast raises for a null panel, an unknown stimulus, a radius of 0, a blast that does not reach"), [this]()
		{
			ASpallPanel* P = USpallToolset::PlacePanel(StudWall(), FTransform::Identity, 300.f, 300.f);
			if (!TestNotNull(TEXT("made: P"), P)) { return; }
			ExpectRaise(TEXT("null"), TEXT("Panel is null"), []() { USpallToolset::Blast(nullptr, FVector2D(1.0, 1.0), 0.f, 100.f, TEXT("ExplosionLarge")); });
			ExpectRaise(TEXT("Shell"), TEXT("Unknown stimulus"), [P]() { USpallToolset::Blast(P, FVector2D(1.0, 1.0), 0.f, 100.f, TEXT("Shell")); });
			ExpectRaise(TEXT("radius 0"), TEXT("radius above 0"), [P]() { USpallToolset::Blast(P, FVector2D(1.0, 1.0), 0.f, 0.f, TEXT("ExplosionLarge")); });
			ExpectRaise(TEXT("10 m away"), TEXT("does not reach the panel"), [P]() { USpallToolset::Blast(P, FVector2D(150.0, 150.0), 1000.f, 50.f, TEXT("ExplosionLarge")); });
		});
		It(TEXT("GetPanelInfo describes a stud wall; it and ResetPanel raise for a null panel"), [this]()
		{
			ASpallPanel* P = USpallToolset::PlacePanel(StudWall(), FTransform::Identity, 300.f, 300.f);
			if (!TestNotNull(TEXT("made: P"), P)) { return; }
			FSpallPanelInfo Info;
			ExpectFine(TEXT("GetPanelInfo"), [&]() { Info = USpallToolset::GetPanelInfo(P); });
			TestEqual(TEXT("its id"), Info.PanelId, P->PanelId);
			TestTrue(TEXT("its preset and size"), Info.Preset == StudWall() && Info.WidthCm == 300.f && Info.HeightCm == 300.f);
			TestEqual(TEXT("a 16-digit hash"), Info.StateHash.Len(), 16);
			if (TestEqual(TEXT("two sheets"), Info.Sheets.Num(), 2))
			{
				TestTrue(TEXT("layers 0 and 2"), Info.Sheets[0].LayerIndex == 0 && Info.Sheets[1].LayerIndex == 2);
				TestEqual(TEXT("untouched: 9 m2"), Info.Sheets[0].AreaCm2, 90000.0, 1e-6);
				TestTrue(TEXT("one piece, no holes, a drywall material"), Info.Sheets[0].Pieces == 1 && Info.Sheets[0].Holes == 0 && Info.Sheets[0].Material != nullptr);
			}
			TestEqual(TEXT("seven studs"), Info.NumMembers, 7);
			ExpectRaise(TEXT("GetPanelInfo null"), TEXT("Panel is null"), []() { USpallToolset::GetPanelInfo(nullptr); });
			ExpectRaise(TEXT("ResetPanel null"), TEXT("Panel is null"), []() { USpallToolset::ResetPanel(nullptr); });
		});
		It(TEXT("CheckPanels reports map check's problems and raises for a null entry"), [this]()
		{
			ASpallPanel* Clean = USpallToolset::PlacePanel(StudWall(), FTransform::Identity, 300.f, 300.f);
			if (!TestNotNull(TEXT("made: Clean"), Clean)) { return; }
			TestEqual(TEXT("a clean stud wall: nothing"), USpallToolset::CheckPanels({Clean}).Num(), 0);
			TArray<FSpallLayerDef> Two = StudWall()->Layers;
			const FSpallLayerDef SecondSupport = Two[1];  // not Two.Add(Two[1]): an element of the array being grown
			Two.Add(SecondSupport);
			USpallPanelPreset* Bad = Keep(USpallToolset::CreatePreset(NewPath(TEXT("DA_TwoSupports")), Two));
			if (!TestNotNull(TEXT("made: Bad"), Bad)) { return; }
			ASpallPanel* Wrong = USpallToolset::PlacePanel(Bad, FTransform(FVector(0.0, 600.0, 0.0)), 300.f, 300.f);
			if (!TestNotNull(TEXT("made: Wrong"), Wrong)) { return; }
			const TArray<FSpallIssue> Issues = USpallToolset::CheckPanels({Wrong});
			TestTrue(TEXT("two support layers: an error about the panel"), Issues.ContainsByPredicate([Wrong](const FSpallIssue& I) { return I.bError && I.Subject == Wrong && I.Message.Contains(TEXT("support layer")); }));
			ExpectRaise(TEXT("a null entry"), TEXT("Panels[1] is null"), [Clean]() { USpallToolset::CheckPanels({Clean, nullptr}); });
		});
	});

	// ---- Checks ----------------------------------------------------------------------------------------------------

	Describe(TEXT("CheckAssets / FixRenderMaterial"), [this]()
	{
		It(TEXT("report what validation reports, as data"), [this]()
		{
			TestEqual(TEXT("the shipped drywall: nothing"), USpallToolset::CheckAssets({Shipped(TEXT("Drywall"))}).Num(), 0);
			USpallMaterial* M = Keep(USpallToolset::CreateMaterial(NewPath(TEXT("PM_Flawed")), nullptr));
			if (!TestNotNull(TEXT("made: M"), M)) { return; }
			M->UVScaleCm = 0.f;
			M->Responses[int32(ESpallStimulus::Melee)].Kind = ESpallResponseKind::None;
			USpallCutter* C = Keep(USpallToolset::CreateCutter(NewPath(TEXT("SC_Good")), Triangle, false));
			if (!TestNotNull(TEXT("made: C"), C)) { return; }
			C->Points = BowTie;
			const TArray<FSpallIssue> Issues = USpallToolset::CheckAssets({M, C});
			TestTrue(TEXT("the UV scale: an error about the material"), Issues.ContainsByPredicate([M](const FSpallIssue& I) { return I.bError && I.Subject == M && I.Message.Contains(TEXT("UVScaleCm")); }));
			TestTrue(TEXT("the None row that penetrates: a warning"), Issues.ContainsByPredicate([M](const FSpallIssue& I) { return !I.bError && I.Subject == M && I.Message.Contains(TEXT("wallbangs")); }));
			TestTrue(TEXT("the bow tie: an error about the cutter"), Issues.ContainsByPredicate([C](const FSpallIssue& I) { return I.bError && I.Subject == C && I.Message.Contains(TEXT("crosses")); }));
			FDataValidationContext Context;
			M->IsDataValid(Context);
			const int32 ForMaterial = Issues.FilterByPredicate([M](const FSpallIssue& I) { return I.Subject == M; }).Num();
			TestEqual(TEXT("as many for the material as its validation has"), ForMaterial, int32(Context.GetNumErrors() + Context.GetNumWarnings()));
		});
		It(TEXT("name a fixable render material, and FixRenderMaterial fixes it"), [this]()
		{
			UMaterial* Look = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
			TArray<FSpallLayerDef> Layers = StudWall()->Layers;
			Look->PhysMaterial = Layers[0].Material;  // only the instancing flag is wrong (B7 would warn about a mismatch too)
			Layers[0].RenderMaterial = Look;
			USpallPanelPreset* P = Keep(USpallToolset::CreatePreset(NewPath(TEXT("DA_Unflagged")), Layers));
			if (!TestNotNull(TEXT("made: P"), P)) { return; }
			const TArray<FSpallIssue> Issues = USpallToolset::CheckAssets({P});
			TestTrue(TEXT("an error naming the material as fixable"), Issues.Num() == 1 && Issues[0].bError && Issues[0].FixableMaterial == Look);
			ExpectFine(TEXT("FixRenderMaterial"), [Look]() { USpallToolset::FixRenderMaterial(Look); });
			TestEqual(TEXT("fixed: nothing left"), USpallToolset::CheckAssets({P}).Num(), 0);
			// B7: the preset's own problems come through too.
			TArray<FSpallLayerDef> Unlooked = StudWall()->Layers;
			Unlooked[2].RenderMaterial = nullptr;
			USpallPanelPreset* Q = Keep(USpallToolset::CreatePreset(NewPath(TEXT("DA_Unlooked")), Unlooked));
			if (!TestNotNull(TEXT("made: Q"), Q)) { return; }
			const TArray<FSpallIssue> PresetIssues = USpallToolset::CheckAssets({Q});
			TestTrue(TEXT("a sheet without a look: the preset's error"), PresetIssues.ContainsByPredicate([Q](const FSpallIssue& I) { return I.bError && I.Subject == Q && I.Message.Contains(TEXT("no render material")); }));
		});
		It(TEXT("raise for a null entry, a null material, engine content"), [this]()
		{
			ExpectRaise(TEXT("CheckAssets null"), TEXT("Assets[0] is null"), []() { USpallToolset::CheckAssets({nullptr}); });
			ExpectRaise(TEXT("FixRenderMaterial null"), TEXT("Material is null"), []() { USpallToolset::FixRenderMaterial(nullptr); });
			// Engine content is never changed: an unflagged material in an /Engine/ package (in memory, never saved), as B5's test.
			UMaterial* EngineLook = NewObject<UMaterial>(CreatePackage(TEXT("/Engine/SpallMCPTest")), TEXT("M_SpallMCPEngineLook"), RF_Transient);
			ExpectRaise(TEXT("engine content"), TEXT("is engine content and cannot be changed"), [EngineLook]() { USpallToolset::FixRenderMaterial(EngineLook); });
			EngineLook->MarkAsGarbage();
		});
	});

	// ---- The registry and the skill --------------------------------------------------------------------------------

	Describe(TEXT("Registry"), [this]()
	{
		It(TEXT("has the toolset, with every tool in its schema"), [this]()
		{
			TestTrue(TEXT("registered"), UToolsetRegistry::IsToolsetClassRegistered(USpallToolset::StaticClass()));
			const FString Schema = UToolsetRegistry::GetToolsetJsonSchema(USpallToolset::StaticClass());
			const TArray<FString> Tools = ToolNames(USpallToolset::StaticClass());
			TestEqual(TEXT("25 tools"), Tools.Num(), 25);
			TArray<FString> Missing;
			for (const FString& Tool : Tools) { if (!Schema.Contains(Tool)) { Missing.Add(Tool); } }
			TestEqual(*FString::Printf(TEXT("every tool in the schema (missing: %s)"), *FString::Join(Missing, TEXT(", "))), Missing.Num(), 0);
		});
		LatentIt(TEXT("runs a tool from JSON as an MCP client would"), [this](const FDoneDelegate& Done)
		{
			UToolCallAsyncResultString* Result = UToolsetRegistry::ExecuteTool(TEXT("SpallMCP.SpallToolset"), TEXT("ListStimuli"), TEXT("{}"));
			if (!TestNotNull(TEXT("a result"), Result)) { Done.Execute(); return; }
			TStrongObjectPtr<UToolCallAsyncResultString> Held(Result);
			const double Start = FPlatformTime::Seconds();
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this, Held, Done, Start](float) -> bool
			{
				if (!Held->bIsComplete && FPlatformTime::Seconds() - Start < 10.0) { return true; }
				TestTrue(TEXT("complete"), Held->bIsComplete);
				TestEqual(TEXT("no error"), Held->Error, FString());
				TestTrue(*FString::Printf(TEXT("the JSON names HardBreach (%s)"), *Held->Value.Left(200)), Held->Value.Contains(TEXT("HardBreach")));
				Done.Execute();
				return false;
			}));
		});
	});

	Describe(TEXT("Skill"), [this]()
	{
		It(TEXT("gives the Docs file as its instructions, naming every tool"), [this]()
		{
			const FString Text = GetDefault<USpallContentSkill>()->GetDetails().Instructions;
			TestTrue(*FString::Printf(TEXT("from %s"), *USpallContentSkill::InstructionsPath()), Text.Contains(TEXT("Rules a working panel needs")));
			TestTrue(TEXT("its description names the toolset"), GetDefault<USpallContentSkill>()->Description.Contains(TEXT("SpallToolset")));
			TArray<FString> Missing;
			for (const FString& Tool : ToolNames(USpallToolset::StaticClass())) { if (!Text.Contains(FString::Printf(TEXT("`%s`"), *Tool))) { Missing.Add(Tool); } }
			TestEqual(*FString::Printf(TEXT("every tool named (missing: %s)"), *FString::Join(Missing, TEXT(", "))), Missing.Num(), 0);
		});
		LatentIt(TEXT("is listed by AgentSkillToolset, as an MCP client asks"), [this](const FDoneDelegate& Done)
		{
			UToolCallAsyncResultString* Result = UToolsetRegistry::ExecuteTool(TEXT("ToolsetRegistry.AgentSkillToolset"), TEXT("ListSkills"), TEXT("{}"));
			if (!TestNotNull(TEXT("a result"), Result)) { Done.Execute(); return; }
			TStrongObjectPtr<UToolCallAsyncResultString> Held(Result);
			const FString Path = USpallContentSkill::StaticClass()->GetPathName();
			const double Start = FPlatformTime::Seconds();
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this, Held, Done, Start, Path](float) -> bool
			{
				if (!Held->bIsComplete && FPlatformTime::Seconds() - Start < 10.0) { return true; }
				TestTrue(TEXT("complete"), Held->bIsComplete);
				TestEqual(TEXT("no error"), Held->Error, FString());
				TestTrue(*FString::Printf(TEXT("lists %s"), *Path), Held->Value.Contains(Path));
				Done.Execute();
				return false;
			}));
		});
	});

	// ---- End to end, through the tools only ------------------------------------------------------------------------

	Describe(TEXT("EndToEnd"), [this]()
	{
		It(TEXT("makes a material and a preset, places a panel, shoots it, reads it back, checks a bad preset"), [this]()
		{
			FAutomationEditorCommonUtils::CreateNewMap();
			GEditor->ResetTransaction(FText::FromString(TEXT("Spall toolset end to end")));
			const FString Before = Raised([this]()
			{
				USpallMaterial* Drywall = nullptr;
				for (USpallMaterial* M : USpallToolset::ListMaterials()) { if (M->GetName() == TEXT("PM_Spall_Drywall")) { Drywall = M; } }
				USpallMaterial* Mine = Keep(USpallToolset::CreateMaterial(NewPath(TEXT("PM_E2E")), Drywall));
				if (!TestNotNull(TEXT("made: Mine"), Mine)) { return; }
				FSpallResponse Low = USpallToolset::GetResponse(Mine, TEXT("Low"));
				Low.MinSizeCm = Low.MaxSizeCm = 12.f;
				Low.Jaggedness = 0.f;
				USpallToolset::SetResponse(Mine, TEXT("Low"), Low);
				USpallPanelPreset* Stud = nullptr;
				for (USpallPanelPreset* P : USpallToolset::ListPresets()) { if (P->GetName() == TEXT("DA_Spall_StudWall")) { Stud = P; } }
				TArray<FSpallLayerDef> Layers = USpallToolset::GetLayers(Stud);
				Layers[0].Material = Mine;
				USpallPanelPreset* Preset = Keep(USpallToolset::CreatePreset(NewPath(TEXT("DA_E2E")), Layers));
				if (!TestNotNull(TEXT("made: Preset"), Preset)) { return; }
				ASpallPanel* Panel = USpallToolset::PlacePanel(Preset, FTransform::Identity, 300.f, 300.f);
				if (!TestNotNull(TEXT("made: Panel"), Panel)) { return; }
				const FSpallPanelInfo Fresh = USpallToolset::GetPanelInfo(Panel);
				USpallToolset::Shoot(Panel, TEXT("Low"), FVector2D(150.0, 150.0), 128, 0, false);
				const FSpallPanelInfo Hit = USpallToolset::GetPanelInfo(Panel);
				TestNotEqual(TEXT("the hash changed"), Hit.StateHash, Fresh.StateHash);
				const double Lost = Fresh.Sheets[0].AreaCm2 - Hit.Sheets[0].AreaCm2;
				TestTrue(*FString::Printf(TEXT("the front sheet lost the new 12 cm row's hole (%.0f cm2, 400-460)"), Lost), Lost > 400.0 && Lost < 460.0);
				TArray<FSpallLayerDef> Two = Layers;
				Two.Add(Layers[1]);
				USpallPanelPreset* Bad = Keep(USpallToolset::CreatePreset(NewPath(TEXT("DA_E2EBad")), Two));
				if (!TestNotNull(TEXT("made: Bad"), Bad)) { return; }
				ASpallPanel* Wrong = USpallToolset::PlacePanel(Bad, FTransform(FVector(0.0, 600.0, 0.0)), 300.f, 300.f);
				if (!TestNotNull(TEXT("made: Wrong"), Wrong)) { return; }
				const TArray<FSpallIssue> Issues = USpallToolset::CheckPanels({Wrong});
				TestTrue(TEXT("the bad preset's panel: the two-support-layer error"), Issues.ContainsByPredicate([](const FSpallIssue& I) { return I.bError && I.Message.Contains(TEXT("support layer")); }));
			});
			TestEqual(TEXT("no tool raised"), Before, FString());
		});
	});
}

#endif
