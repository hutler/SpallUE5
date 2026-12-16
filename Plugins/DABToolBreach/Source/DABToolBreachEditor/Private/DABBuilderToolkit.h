#pragma once

#include "CoreMinimal.h"
#include "Toolkits/BaseToolkit.h"

class SDABBuilderPanel;

/** The DAB Builder mode's UI: the "Build" palette (from the commands) above the builder panel. */
class FDABBuilderToolkit : public FModeToolkit
{
public:
	virtual void Init(const TSharedPtr<IToolkitHost>& InitToolkitHost, TWeakObjectPtr<UEdMode> InOwningMode) override;
	virtual void GetToolPaletteNames(TArray<FName>& PaletteNames) const override;
	virtual FText GetToolPaletteDisplayName(FName Palette) const override;
	virtual FName GetToolkitFName() const override;
	virtual FText GetBaseToolkitName() const override;
	virtual TSharedPtr<SWidget> GetInlineContent() const override;

private:
	TSharedPtr<SDABBuilderPanel> Panel;
};
