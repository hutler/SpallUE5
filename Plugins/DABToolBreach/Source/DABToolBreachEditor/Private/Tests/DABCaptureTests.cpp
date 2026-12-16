// Renders the DAB Builder's palette and panel offscreen to Saved/DABPreview/builder_panel.png, so the UI can be
// looked at without opening an editor window. Needs a real RHI: run with Tools/test.ps1 -Render (which uses
// -RenderOffscreen instead of -nullrhi). Its name starts "DABCapture", so the normal "DABTool" run skips it.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DABBuildActions.h"
#include "DABBuilderCommands.h"
#include "DABBuilderSubsystem.h"
#include "DABColumn.h"
#include "DABRoomVolumes.h"
#include "DABWall.h"
#include "Editor.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "SDABBuilderPanel.h"
#include "Slate/WidgetRenderer.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "DABToolStyle.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Images/SImage.h"
#include "Tests/AutomationCommon.h"
#include "Tests/AutomationEditorCommon.h"
#include "TextureResource.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"

namespace DABCapture
{
	/** What the capture keeps alive across the engine frames it draws in. */
	struct FState
	{
		TSharedPtr<SWidget> Panel;
		TSharedPtr<SWidget> Icon;
		TStrongObjectPtr<UTextureRenderTarget2D> PanelTarget;
		TStrongObjectPtr<UTextureRenderTarget2D> IconTarget;
		TSharedPtr<FWidgetRenderer> Renderer;
		int32 FramesLeft = 8;
	};

	const FIntPoint PanelSize(460, 860);
	const FIntPoint IconSize(40, 40);

	UTextureRenderTarget2D* MakeTarget(FIntPoint Size)
	{
		UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>();
		Target->RenderTargetFormat = RTF_RGBA8;
		Target->ClearColor = FLinearColor::Black;
		Target->InitAutoFormat(Size.X, Size.Y);
		Target->UpdateResourceImmediate(true);
		return Target;
	}

	bool ReadBack(FAutomationTestBase& Test, UTextureRenderTarget2D* Target, FIntPoint Size, TArray<FColor>& OutPixels)
	{
		if (!Test.TestTrue(TEXT("read the render target"), Target->GameThread_GetRenderTargetResource()->ReadPixels(OutPixels))
			|| !Test.TestEqual(TEXT("pixel count"), OutPixels.Num(), Size.X * Size.Y))
		{
			return false;
		}
		for (FColor& Pixel : OutPixels)
		{
			Pixel.A = 255;
		}
		return true;
	}

	void Step(const TCHAR* Name)
	{
		// A run with a real RHI can end in a fail-fast exit that leaves no crash report and loses the buffered log,
		// so each step is logged and flushed: the last "DABCapture step" line in the log names the step that died.
		UE_LOG(LogTemp, Display, TEXT("DABCapture step: %s"), Name);
		GLog->Flush();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABCapturePanel, "DABCapture.BuilderPanel", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FDABCapturePanel::RunTest(const FString& Parameters)
{
	using namespace DABCapture;
	if (!FApp::CanEverRender() || !FSlateApplication::IsInitialized())
	{
		AddError(TEXT("The panel capture needs a real RHI and Slate: run Tools/test.ps1 -Render."));
		return false;
	}

	// The panel as a new user sees it: room volumes on, whatever this user switched (bug 47). Their value goes back in
	// the last latent command: the panel is drawn after this function returns.
	bool bVolumesWereOn = true;
	GConfig->GetBool(TEXT("DABTool.RoomVolumes"), TEXT("Enabled"), bVolumesWereOn, GEditorPerProjectIni);
	GConfig->SetBool(TEXT("DABTool.RoomVolumes"), TEXT("Enabled"), true, GEditorPerProjectIni);

	// A small level for the panel to describe: a room with the example door and a window, and a wall too thick
	// for its pillars (so the warnings list has something in it).
	Step(TEXT("level"));
	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	auto Column = [World](double X, double Y) { return World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FVector(X, Y, 0.0))); };
	const TArray<ADABColumn*> Room = { Column(0, 0), Column(500, 0), Column(500, 400), Column(0, 400) };
	DABBuildActions::LinkInOrder(World, { Room[0], Room[1], Room[2], Room[3], Room[0] });
	Builder->FindWall(Room[0], Room[1])->SetInsertionPreset(TEXT("Door (example actor)"));
	Builder->FindWall(Room[1], Room[2])->SetInsertionPreset(TEXT("Window"));
	ADABColumn* T1 = Column(900, 0);
	ADABColumn* T2 = Column(1400, 0);
	Builder->Link(T1, T2);
	DABBuildActions::SetWallThickness({ Builder->FindWall(T1, T2) }, 40.f);

	// The palette exactly as the mode toolkit builds it (uniform toolbar, "PaletteToolBar" style), Column active.
	Step(TEXT("widgets"));
	const FDABBuilderCommands& Commands = FDABBuilderCommands::Get();
	const TSharedRef<FUICommandList> List = MakeShared<FUICommandList>();
	FUniformToolBarBuilder Palette(List, FMultiBoxCustomization::None);
	Palette.SetStyle(&FAppStyle::Get(), TEXT("PaletteToolBar"));
	// GetCommandMap returns the map by value: hold it in a local. A range-for over GetCommandMap()[Name] iterates an
	// array inside a temporary that is destroyed before the first iteration (C++20 extends only the outer temporary).
	const TMap<FName, TArray<TSharedPtr<FUICommandInfo>>> CommandMap = FDABBuilderCommands::GetCommandMap();
	for (const TSharedPtr<FUICommandInfo>& Command : CommandMap.FindChecked(FDABBuilderCommands::PaletteName))
	{
		const bool bActive = Command == Commands.Column;
		List->MapAction(Command, FExecuteAction::CreateLambda([]() {}), FCanExecuteAction::CreateLambda([]() { return true; }),
			FIsActionChecked::CreateLambda([bActive]() { return bActive; }));
		Palette.AddToolBarButton(Command);
	}
	const TSharedRef<SDABBuilderPanel> BuilderPanel = SNew(SDABBuilderPanel).World(World);
	BuilderPanel->RefreshNow();

	const TSharedRef<FState> State = MakeShared<FState>();
	State->Panel = SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Panel")))
		.Padding(4.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)[ Palette.MakeWidget() ]
			+ SVerticalBox::Slot().FillHeight(1.f)[ BuilderPanel ]
		];
	// One icon alone, 40 px on black, to check that icons are drawn as their shapes.
	State->Icon = SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox")))
		.BorderBackgroundColor(FLinearColor::Black)
		.Padding(0.f)
		[
			SNew(SImage).Image(FDABToolStyle::Get().GetBrush(TEXT("DABTool.Column.Large")))
		];
	State->PanelTarget.Reset(MakeTarget(PanelSize));
	State->IconTarget.Reset(MakeTarget(IconSize));
	State->Renderer = MakeShared<FWidgetRenderer>(true, true);

	// Slate rasterises SVG icons into its atlas only while it draws the editor windows, once a frame; the widget
	// renderer fills the font cache but not that atlas. Drawn several times inside one frame, every icon comes out
	// a blank white square. So the capture draws once a frame for a few frames: the first draw asks for the icons,
	// the frame between draws rasterises them, and the later draws use them.
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([State]()
	{
		Step(TEXT("draw"));
		State->Renderer->DrawWidget(State->PanelTarget.Get(), State->Panel.ToSharedRef(), FVector2D(PanelSize), 0.016f);
		State->Renderer->DrawWidget(State->IconTarget.Get(), State->Icon.ToSharedRef(), FVector2D(IconSize), 0.016f);
		return --State->FramesLeft <= 0;
	}));

	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]()
	{
		Step(TEXT("read back"));
		FlushRenderingCommands();
		TestTrue(TEXT("drawn with room volumes switched on"), DABRoomVolumes::IsEnabled());

		// The Column icon (Resources/Icons/Column.svg, 20 units drawn at 40 px): a bar across the top at y = 3, an
		// outlined pillar from x 7 to 13 and y 4 to 16 with nothing inside it. A blank square lights every pixel.
		TArray<FColor> Icon;
		if (ReadBack(*this, State->IconTarget.Get(), IconSize, Icon))
		{
			auto At = [&Icon](int32 X, int32 Y) { return Icon[Y * IconSize.X + X]; };
			int32 Lit = 0;
			for (const FColor& Pixel : Icon)
			{
				Lit += Pixel.R > 128 ? 1 : 0;
			}
			TestTrue(FString::Printf(TEXT("the top bar of the Column icon is drawn (R %d)"), At(20, 6).R), At(20, 6).R > 160);
			TestTrue(FString::Printf(TEXT("the inside of the pillar outline is empty (R %d)"), At(20, 20).R), At(20, 20).R < 64);
			TestTrue(FString::Printf(TEXT("strokes, not a filled square: %d of %d pixels lit"), Lit, Icon.Num()), Lit > Icon.Num() / 10 && Lit < Icon.Num() / 2);
		}

		TArray<FColor> Pixels;
		if (!ReadBack(*this, State->PanelTarget.Get(), PanelSize, Pixels))
		{
			return true;
		}
		TSet<uint32> Colours;
		for (const FColor& Pixel : Pixels)
		{
			Colours.Add(Pixel.ToPackedARGB());
		}
		TestTrue(FString::Printf(TEXT("the picture has content (%d distinct colours)"), Colours.Num()), Colours.Num() > 64);

		TArray64<uint8> Png;
		FImageUtils::PNGCompressImageArray(PanelSize.X, PanelSize.Y, Pixels, Png);
		const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("DABPreview/builder_panel.png"));
		TestTrue(TEXT("PNG written"), FFileHelper::SaveArrayToFile(Png, *Path));
		AddInfo(FString::Printf(TEXT("DAB builder panel captured to %s"), *Path));
		return true;
	}));

	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([bVolumesWereOn]()
	{
		GConfig->SetBool(TEXT("DABTool.RoomVolumes"), TEXT("Enabled"), bVolumesWereOn, GEditorPerProjectIni);
		GConfig->Flush(false, GEditorPerProjectIni);
		return true;
	}));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
