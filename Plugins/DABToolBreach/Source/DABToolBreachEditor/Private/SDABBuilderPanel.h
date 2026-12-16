#pragma once

#include "CoreMinimal.h"
#include "DABBuildActions.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class UWorld;

/**
 * The DAB Builder's panel under the tool palette: wall actions and thickness chips, door and window preset
 * tiles (they apply to the selected walls), the active tool's settings, a level summary and the warnings list
 * (click a line to select and frame its actor). Refreshes itself twice a second.
 */
class SDABBuilderPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SDABBuilderPanel) {}
		/** The mode toolkit's details view for the active tool's settings (optional). */
		SLATE_ARGUMENT(TSharedPtr<SWidget>, ToolDetails)
		/** The world to report on; the editor world when not set. */
		SLATE_ARGUMENT(TWeakObjectPtr<UWorld>, World)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Re-reads warnings and counts now (the timer does it twice a second). */
	void RefreshNow();

	int32 GetWarningCount() const { return Warnings.Num(); }
	FText GetSummaryText() const;
	/** The summary without the baked count. */
	FText GetPlainSummaryText() const;
	FText GetWarningsHeader() const;

private:
	UWorld* GetTargetWorld() const;
	EActiveTimerReturnType OnRefreshTimer(double CurrentTime, float DeltaTime);
	TSharedRef<ITableRow> MakeWarningRow(TSharedPtr<FDABWarning> Item, const TSharedRef<STableViewBase>& Owner);
	void OnWarningClicked(TSharedPtr<FDABWarning> Item);

	TSharedRef<SWidget> MakeHeader(const FText& Text) const;
	TSharedRef<SWidget> MakeIconButton(FName Icon, const FText& Label, const FText& Tip, TFunction<void()> OnClick) const;
	TSharedRef<SWidget> MakeThicknessChips() const;
	TSharedRef<SWidget> MakePresetTiles() const;

	TWeakObjectPtr<UWorld> ExplicitWorld;
	TArray<TSharedPtr<FDABWarning>> Warnings;

	/** The room volume set names for the set picker, refreshed whenever it opens. */
	TArray<TSharedPtr<FName>> VolumeSetOptions;
	void RefreshVolumeSetOptions();
	TSharedRef<SWidget> MakeVolumeSetPicker();
	TSharedPtr<SListView<TSharedPtr<FDABWarning>>> WarningList;
	FDABLevelSummary Summary;
};
