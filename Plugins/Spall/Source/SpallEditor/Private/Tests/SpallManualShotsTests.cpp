// SpallCapture.ManualShots (tasks/optimization_plan.md B12): the editor UI the authoring manual shows, drawn offscreen
// to Saved/SpallManual/*.png (Tools/make_manual.py --refresh-shots copies them in), and the shipped cutters' outlines to
// Saved/SpallManual/cutters.json for its exact drawings. The widgets are the real ones: the template picker's body
// (SpallTemplatePicker::Body) and details views of the shipped assets, the project settings and a placed panel. Needs a
// real RHI and Slate: run Tools/test.ps1 -Render (its name starts SpallCapture, so the normal run skips it).

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "IDetailsView.h"
#include "ImageUtils.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "SpallAssetFactories.h"
#include "SpallAuthoring.h"
#include "SpallCutter.h"
#include "SpallMaterial.h"
#include "SpallPanel.h"
#include "SpallPanelPreset.h"
#include "SpallSettings.h"
#include "Styling/AppStyle.h"
#include "Tests/AutomationCommon.h"
#include "Tests/AutomationEditorCommon.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Layout/SBorder.h"

namespace SpallManualShots
{
	struct FShot
	{
		FString Name;
		FIntPoint Size;
		TSharedPtr<SWidget> Widget;
		TStrongObjectPtr<UTextureRenderTarget2D> Target;
	};

	struct FState
	{
		TArray<FShot> Shots;
		/** Details views whose every row is opened (arrays and structs) once their tree exists. */
		TArray<TSharedRef<IDetailsView>> Opened;
		TSharedPtr<FWidgetRenderer> Renderer;
		TWeakObjectPtr<ASpallPanel> Panel;
		int32 FramesLeft = 8;
	};

	UTextureRenderTarget2D* MakeTarget(FIntPoint Size)
	{
		UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>();
		Target->RenderTargetFormat = RTF_RGBA8;
		Target->ClearColor = FLinearColor::Black;
		Target->InitAutoFormat(Size.X, Size.Y);
		Target->UpdateResourceImmediate(true);
		return Target;
	}

	/** A details view of Object as the editor shows one, without the search box, the name area or the options. */
	TSharedRef<IDetailsView> Details(UObject* Object)
	{
		FPropertyEditorModule& Editor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
		FDetailsViewArgs Args;
		Args.bAllowSearch = false;
		Args.bHideSelectionTip = true;
		Args.bShowOptions = false;
		Args.bShowPropertyMatrixButton = false;
		Args.NameAreaSettings = FDetailsViewArgs::HideNameArea;
		const TSharedRef<IDetailsView> View = Editor.CreateDetailView(Args);
		View->SetObject(Object);
		return View;
	}

	/** Widget on the editor's panel colour, padded as a docked tab would be. */
	TSharedRef<SWidget> OnPanel(TSharedRef<SWidget> Widget, float Padding = 4.f)
	{
		return SNew(SBorder).BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Panel"))).Padding(Padding)[Widget];
	}

	/** Its details view, every row opened once the tree exists (State->Opened). */
	TSharedRef<SWidget> OpenedDetails(FState& State, UObject* Object)
	{
		const TSharedRef<IDetailsView> View = Details(Object);
		State.Opened.Add(View);
		return View;
	}

	FString OutDir() { return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("SpallManual")); }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallManualShots, "SpallCapture.ManualShots", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FSpallManualShots::RunTest(const FString& Parameters)
{
	using namespace SpallManualShots;
	if (!FApp::CanEverRender() || !FSlateApplication::IsInitialized())
	{
		AddError(TEXT("The manual's screenshots need a real RHI and Slate: run Tools/test.ps1 -Render."));
		return false;
	}
	USpallMaterial* Drywall = LoadObject<USpallMaterial>(nullptr, TEXT("/Spall/Materials/PM_Spall_Drywall.PM_Spall_Drywall"));
	USpallPanelPreset* StudWall = LoadObject<USpallPanelPreset>(nullptr, TEXT("/Spall/Presets/DA_Spall_StudWall.DA_Spall_StudWall"));
	USpallCutter* Rect = LoadObject<USpallCutter>(nullptr, TEXT("/Spall/Cutters/SC_Spall_Rect.SC_Spall_Rect"));
	if (!TestTrue(TEXT("the shipped drywall, stud wall and Rect cutter"), Drywall && StudWall && Rect)) { return false; }

	// The shipped cutters' outlines, for the manual's drawings.
	{
		TArray<FString> Entries;
		for (const USpallCutter* C : SpallAuthoring::CutterTemplates())
		{
			TArray<FString> Points;
			for (const FIntPoint& P : C->Points) { Points.Add(FString::Printf(TEXT("[%d, %d]"), P.X, P.Y)); }
			Entries.Add(FString::Printf(TEXT("\"%s\": {\"jagged\": %s, \"points\": [%s]}"), *C->GetName(), C->bJagged ? TEXT("true") : TEXT("false"),
				*FString::Join(Points, TEXT(", "))));
		}
		const FString Json = TEXT("{") + FString::Join(Entries, TEXT(",\n ")) + TEXT("}\n");
		TestTrue(TEXT("cutters.json written"), FFileHelper::SaveStringToFile(Json, *(OutDir() / TEXT("cutters.json"))));
	}

	// A panel placed in a new level, for its details.
	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	ASpallPanel* Panel = World ? World->SpawnActor<ASpallPanel>(ASpallPanel::StaticClass(), FTransform::Identity) : nullptr;
	if (!TestNotNull(TEXT("a placed panel"), Panel)) { return false; }
	Panel->Preset = StudWall;
	Panel->RerunConstructionScripts();

	const TSharedRef<FState> State = MakeShared<FState>();
	State->Panel = Panel;
	TArray<UObject*> Templates;
	for (USpallMaterial* M : SpallAuthoring::MaterialTemplates()) { Templates.Add(M); }
	const TSharedRef<UObject*> Choice = MakeShared<UObject*>(Drywall);
	auto Add = [&State](const TCHAR* Name, FIntPoint Size, TSharedRef<SWidget> Widget)
	{
		FShot& Shot = State->Shots.AddDefaulted_GetRef();
		Shot.Name = Name;
		Shot.Size = Size;
		Shot.Widget = Widget;
		Shot.Target.Reset(MakeTarget(Size));
	};
	Add(TEXT("shot_template_picker"), FIntPoint(760, 560), OnPanel(SpallTemplatePicker::Body(
		NSLOCTEXT("SpallAssetFactories", "PickMaterialPrompt", "Start from one of the shipped materials (its responses, looks, sounds and edge pieces are copied):"),
		Templates, NSLOCTEXT("SpallAssetFactories", "PickMaterialNone", "Defaults (drywall-like rows, no looks)"), Choice), 12.f));
	Add(TEXT("shot_material_details"), FIntPoint(620, 1250), OnPanel(Details(Drywall)));
	Add(TEXT("shot_preset_details"), FIntPoint(620, 1250), OnPanel(OpenedDetails(*State, StudWall)));
	Add(TEXT("shot_cutter_details"), FIntPoint(620, 520), OnPanel(OpenedDetails(*State, Rect)));
	Add(TEXT("shot_settings"), FIntPoint(620, 1250), OnPanel(Details(GetMutableDefault<USpallSettings>())));
	Add(TEXT("shot_panel_details"), FIntPoint(620, 900), OnPanel(Details(Panel)));
	State->Renderer = MakeShared<FWidgetRenderer>(true, true);

	// Icons and fonts reach Slate's atlases only between frames (DABTool's capture found blank icons when every draw
	// was in one frame): draw each widget once a frame for a few frames, then read back.
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([State]()
	{
		if (State->FramesLeft == 6) { for (const TSharedRef<IDetailsView>& View : State->Opened) { View->SetRootExpansionStates(true, true); } }
		for (FShot& Shot : State->Shots) { State->Renderer->DrawWidget(Shot.Target.Get(), Shot.Widget.ToSharedRef(), FVector2D(Shot.Size), 0.016f); }
		return --State->FramesLeft <= 0;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]()
	{
		FlushRenderingCommands();
		for (FShot& Shot : State->Shots)
		{
			TArray<FColor> Pixels;
			if (!TestTrue(*FString::Printf(TEXT("%s: read back"), *Shot.Name), Shot.Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels))
				|| !TestEqual(*FString::Printf(TEXT("%s: pixel count"), *Shot.Name), Pixels.Num(), Shot.Size.X * Shot.Size.Y))
			{
				continue;
			}
			TSet<uint32> Colours;
			for (FColor& P : Pixels) { P.A = 255; Colours.Add(P.ToPackedARGB()); }
			TestTrue(*FString::Printf(TEXT("%s has content (%d colours)"), *Shot.Name, Colours.Num()), Colours.Num() > 32);
			TArray64<uint8> Png;
			FImageUtils::PNGCompressImageArray(Shot.Size.X, Shot.Size.Y, Pixels, Png);
			const FString Path = OutDir() / (Shot.Name + TEXT(".png"));
			if (TestTrue(*FString::Printf(TEXT("%s written"), *Shot.Name), FFileHelper::SaveArrayToFile(Png, *Path))) { AddInfo(FString::Printf(TEXT("manual shot %s"), *Path)); }
		}
		if (ASpallPanel* P = State->Panel.Get()) { P->Destroy(); }
		return true;
	}));
	return true;
}

#endif
