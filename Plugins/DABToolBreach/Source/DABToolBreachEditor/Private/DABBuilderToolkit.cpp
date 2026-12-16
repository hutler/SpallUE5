#include "DABBuilderToolkit.h"

#include "DABBuilderCommands.h"
#include "IDetailsView.h"
#include "SDABBuilderPanel.h"

#define LOCTEXT_NAMESPACE "DABBuilderToolkit"

void FDABBuilderToolkit::Init(const TSharedPtr<IToolkitHost>& InitToolkitHost, TWeakObjectPtr<UEdMode> InOwningMode)
{
	FModeToolkit::Init(InitToolkitHost, InOwningMode);
	// DetailsView (made by FModeToolkit::Init) shows the active tool's settings; the panel embeds it.
	Panel = SNew(SDABBuilderPanel).ToolDetails(DetailsView);
}

void FDABBuilderToolkit::GetToolPaletteNames(TArray<FName>& PaletteNames) const
{
	PaletteNames.Add(FDABBuilderCommands::PaletteName);
}

FText FDABBuilderToolkit::GetToolPaletteDisplayName(FName Palette) const
{
	return LOCTEXT("BuildPalette", "Build");
}

FName FDABBuilderToolkit::GetToolkitFName() const
{
	return FName(TEXT("DABBuilderMode"));
}

FText FDABBuilderToolkit::GetBaseToolkitName() const
{
	return LOCTEXT("DisplayName", "DAB Builder");
}

TSharedPtr<SWidget> FDABBuilderToolkit::GetInlineContent() const
{
	return Panel;
}

#undef LOCTEXT_NAMESPACE
