#include "SDABBuilderPanel.h"

#include "DABBake.h"
#include "DABManual.h"

#include "DABInsertionPresetAsset.h"
#include "DABRoomVolumes.h"
#include "GameFramework/Volume.h"
#include "ISettingsModule.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "DABToolSettings.h"
#include "DABToolStyle.h"
#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SDABBuilderPanel"

void SDABBuilderPanel::Construct(const FArguments& InArgs)
{
	ExplicitWorld = InArgs._World;

	TSharedRef<SVerticalBox> Box = SNew(SVerticalBox)
		// Title.
		+ SVerticalBox::Slot().AutoHeight().Padding(8.f, 8.f, 8.f, 6.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 8.f, 0.f)
			[
				SNew(SImage).Image(FDABToolStyle::Get().GetBrush(TEXT("DABTool.Mode"))).DesiredSizeOverride(FVector2D(24.0, 24.0))
			]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(LOCTEXT("Title", "DAB Builder")).Font(FCoreStyle::GetDefaultFontStyle("Bold", 13))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ToolTipText(LOCTEXT("ManualTip", "Open the user manual (PDF; Russian when the editor's language is Russian)."))
				.OnClicked_Lambda([]() { DABManual::Open(); return FReply::Handled(); })
				[
					SNew(STextBlock).Text(LOCTEXT("Manual", "?")).Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
				]
			]
		]
		// Walls.
		+ SVerticalBox::Slot().AutoHeight()[ MakeHeader(LOCTEXT("Walls", "Walls (selected)")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(8.f, 2.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				MakeIconButton(TEXT("Flip"), LOCTEXT("Flip", "Flip sides"), LOCTEXT("FlipTip", "Swap Outer and Inner on the selected walls (Shift+F)."),
					[]() { DABBuildActions::FlipWalls(DABBuildActions::GetSelectedWalls()); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f, 0.f, 0.f)
			[
				MakeIconButton(TEXT("InsertPillar"), LOCTEXT("Insert", "Insert pillar"),
					LOCTEXT("InsertTip", "Put a pillar in the middle of each selected wall, which becomes two walls (Shift+I). A door or window in it is removed."),
					[this]() { DABBuildActions::InsertPillars(GetTargetWorld(), DABBuildActions::GetSelectedWalls()); })
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(8.f, 4.f, 8.f, 2.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 8.f, 0.f)
			[
				SNew(STextBlock).Text(LOCTEXT("Thickness", "Thickness (cm)"))
			]
			+ SHorizontalBox::Slot().FillWidth(1.f)[ MakeThicknessChips() ]
		]
		// Doors and windows.
		+ SVerticalBox::Slot().AutoHeight()[ MakeHeader(LOCTEXT("Openings", "Doors and windows (put into the selected walls)")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(8.f, 2.f)[ MakePresetTiles() ]
		// Bake.
		+ SVerticalBox::Slot().AutoHeight()[ MakeHeader(LOCTEXT("Bake", "Bake (static meshes with named material slots)")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(8.f, 2.f)
		[
			SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4.0, 4.0))
			+ SWrapBox::Slot()
			[
				MakeIconButton(TEXT("Bake"), LOCTEXT("BakeSelected", "Bake selected"),
					LOCTEXT("BakeSelectedTip", "Bake the selected pillars and walls (or the sources of selected baked meshes) and hide them (Shift+B). Baking again overwrites the same assets."),
					[]() { DABBake::Report(DABBake::Bake(DABBake::GetSelectedSources())); })
			]
			+ SWrapBox::Slot()
			[
				MakeIconButton(TEXT("Bake"), LOCTEXT("BakeAll", "Bake all"), LOCTEXT("BakeAllTip", "Bake every DAB pillar and wall in the level."),
					[this]() { DABBake::Report(DABBake::BakeAll(GetTargetWorld())); })
			]
			+ SWrapBox::Slot()
			[
				MakeIconButton(TEXT("Unbake"), LOCTEXT("Unbake", "Unbake selected"),
					LOCTEXT("UnbakeTip", "Delete the baked meshes of the selection and show its pillars and walls again. The assets stay."),
					[]() { DABBake::Unbake(DABBake::GetSelectedSources()); })
			]
		]
		// Room volumes.
		+ SVerticalBox::Slot().AutoHeight()[ MakeHeader(LOCTEXT("RoomVolumes", "Room volumes (along the wall centreline, pillar bottom to top)")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(8.f, 2.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.ToolTipText(LOCTEXT("VolumesOnTip", "Off: no room volumes are made and the existing ones stop following their rooms (they catch up when you switch back on). Kept for you only."))
				.IsChecked_Lambda([]() { return DABRoomVolumes::IsEnabled() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { DABRoomVolumes::SetEnabled(State == ECheckBoxState::Checked, GetTargetWorld()); })
				[
					SNew(STextBlock).Text(LOCTEXT("VolumesOn", "Generate room volumes"))
				]
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				MakeIconButton(TEXT("RoomVolume"), LOCTEXT("ClearVolumes", "Clear volumes"),
					LOCTEXT("ClearVolumesTip", "Delete every room volume in the level (one undo step)."),
					[this]() { DABRoomVolumes::ClearVolumes(GetTargetWorld()); })
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(8.f, 2.f)
		[
			SNew(SHorizontalBox)
			.IsEnabled_Lambda([]() { return DABRoomVolumes::IsEnabled(); })
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 8.f, 0.f)
			[
				SNew(STextBlock).Text(LOCTEXT("VolumeSet", "Set"))
			]
			+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0.f, 0.f, 6.f, 0.f)
			[
				MakeVolumeSetPicker()
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("EditSets", "Edit sets"))
				.ToolTipText(LOCTEXT("EditSetsTip", "Project Settings > Plugins > DAB Tool > Room volumes: add sets, and the volume classes in each."))
				.OnClicked_Lambda([]()
				{
					const UDABToolSettings* Settings = GetDefault<UDABToolSettings>();
					FModuleManager::LoadModuleChecked<ISettingsModule>(TEXT("Settings")).ShowViewer(Settings->GetContainerName(), Settings->GetCategoryName(), Settings->GetSectionName());
					return FReply::Handled();
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(8.f, 2.f)
		[
			SNew(STextBlock).AutoWrapText(true)
			.IsEnabled_Lambda([]() { return DABRoomVolumes::IsEnabled(); })
			.Text_Lambda([]()
			{
				TArray<FString> Names;
				for (const TSubclassOf<AVolume>& Class : DABRoomVolumes::GetActiveClasses())
				{
					Names.Add(Class->GetDisplayNameText().ToString());
				}
				return Names.Num() > 0
					? FText::Format(LOCTEXT("SetClasses", "Each room gets: {0}"), FText::FromString(FString::Join(Names, TEXT(", "))))
					: LOCTEXT("SetEmpty", "This set has no volume classes yet: Edit sets.");
			})
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(8.f, 4.f, 8.f, 2.f)
		[
			SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4.0, 4.0))
			.IsEnabled_Lambda([]() { return DABRoomVolumes::IsEnabled(); })
			+ SWrapBox::Slot()
			[
				MakeIconButton(TEXT("RoomVolume"), LOCTEXT("VolumesSelected", "Selected rooms"),
					LOCTEXT("VolumesSelectedTip", "The set's volumes for every room whose pillars (or walls) are all selected. A room keeps one volume of each class; volumes follow their pillars."),
					[this]() { DABRoomVolumes::MakeForSelection(GetTargetWorld(), DABRoomVolumes::GetActiveClasses()); })
			]
			+ SWrapBox::Slot()
			[
				MakeIconButton(TEXT("RoomVolume"), LOCTEXT("VolumesAll", "All rooms"),
					LOCTEXT("VolumesAllTip", "The set's volumes for every room in the level."),
					[this]() { DABRoomVolumes::MakeForAllRooms(GetTargetWorld(), DABRoomVolumes::GetActiveClasses()); })
			]
		];

	if (InArgs._ToolDetails.IsValid())
	{
		Box->AddSlot().AutoHeight().Padding(0.f, 6.f)[ InArgs._ToolDetails.ToSharedRef() ];
	}

	Box->AddSlot().AutoHeight()[ MakeHeader(LOCTEXT("Level", "Level")) ];
	// The rebuild acts on the whole level, not on the selection, so it sits with the level summary.
	Box->AddSlot().AutoHeight().Padding(8.f, 2.f)
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
		[
			SNew(STextBlock).Text(this, &SDABBuilderPanel::GetSummaryText).AutoWrapText(true)
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			MakeIconButton(TEXT("Regenerate"), LOCTEXT("Rebuild", "Rebuild"), LOCTEXT("RebuildTip", "Rebuild every DAB pillar, wall and room in the level (Shift+R)."),
				[this]() { DABBuildActions::RegenerateAll(GetTargetWorld()); })
		]
	];
	Box->AddSlot().AutoHeight()
	[
		SNew(SBox).Padding(0.f)
		[
			SNew(STextBlock).Text(this, &SDABBuilderPanel::GetWarningsHeader).Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
				.Margin(FMargin(8.f, 10.f, 8.f, 2.f))
		]
	];
	Box->AddSlot().FillHeight(1.f).Padding(8.f, 2.f, 8.f, 8.f)
	[
		SAssignNew(WarningList, SListView<TSharedPtr<FDABWarning>>)
		.ListItemsSource(&Warnings)
		.OnGenerateRow(this, &SDABBuilderPanel::MakeWarningRow)
		.OnMouseButtonClick(this, &SDABBuilderPanel::OnWarningClicked)
		.SelectionMode(ESelectionMode::Single)
	];

	ChildSlot[ Box ];
	RefreshNow();
	RegisterActiveTimer(0.5f, FWidgetActiveTimerDelegate::CreateSP(this, &SDABBuilderPanel::OnRefreshTimer));
}

UWorld* SDABBuilderPanel::GetTargetWorld() const
{
	if (ExplicitWorld.IsValid())
	{
		return ExplicitWorld.Get();
	}
	return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
}

void SDABBuilderPanel::RefreshNow()
{
	UWorld* World = GetTargetWorld();
	Summary = DABBuildActions::Summarize(World);
	Warnings.Reset();
	for (const FDABWarning& Warning : DABBuildActions::CollectWarnings(World))
	{
		Warnings.Add(MakeShared<FDABWarning>(Warning));
	}
	if (WarningList.IsValid())
	{
		WarningList->RequestListRefresh();
	}
}

EActiveTimerReturnType SDABBuilderPanel::OnRefreshTimer(double CurrentTime, float DeltaTime)
{
	RefreshNow();
	return EActiveTimerReturnType::Continue;
}

FText SDABBuilderPanel::GetSummaryText() const
{
	// "1 room", "2 rooms": the plural forms pick the word from the count.
	FText Text = GetPlainSummaryText();
	if (Summary.RoomVolumes > 0)
	{
		Text = FText::Format(LOCTEXT("SummaryVolumes", "{0}, {1} room {1}|plural(one=volume,other=volumes)"), Text, Summary.RoomVolumes);
	}
	if (Summary.OutOfDate > 0)
	{
		return FText::Format(LOCTEXT("SummaryOutOfDate", "{0}, {1} baked ({2} out of date)"), Text, Summary.Baked, Summary.OutOfDate);
	}
	if (Summary.Baked > 0)
	{
		return FText::Format(LOCTEXT("SummaryBaked", "{0}, {1} baked"), Text, Summary.Baked);
	}
	return Text;
}

FText SDABBuilderPanel::GetPlainSummaryText() const
{
	return FText::Format(LOCTEXT("Summary",
		"{0} {0}|plural(one=pillar,other=pillars), {1} {1}|plural(one=wall,other=walls), {2} {2}|plural(one=room,other=rooms), {3} {3}|plural(one=\"door or window\",other=\"doors and windows\")"),
		Summary.Columns, Summary.Walls, Summary.Rooms, Summary.Openings);
}

FText SDABBuilderPanel::GetWarningsHeader() const
{
	return Warnings.Num() == 0
		? LOCTEXT("NoWarnings", "Warnings: none")
		: FText::Format(LOCTEXT("SomeWarnings", "Warnings ({0}) - click one to select it"), FText::AsNumber(Warnings.Num()));
}

TSharedRef<ITableRow> SDABBuilderPanel::MakeWarningRow(TSharedPtr<FDABWarning> Item, const TSharedRef<STableViewBase>& Owner)
{
	return SNew(STableRow<TSharedPtr<FDABWarning>>, Owner)
		.Padding(FMargin(2.f, 3.f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(0.f, 1.f, 6.f, 0.f)
			[
				SNew(SImage).Image(FDABToolStyle::Get().GetBrush(TEXT("DABTool.Warning.Small"))).ColorAndOpacity(FLinearColor(1.0f, 0.75f, 0.2f))
			]
			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				SNew(STextBlock).Text(FText::FromString(Item->Message)).AutoWrapText(true)
			]
		];
}

void SDABBuilderPanel::OnWarningClicked(TSharedPtr<FDABWarning> Item)
{
	AActor* Actor = Item.IsValid() ? Item->Actor.Get() : nullptr;
	if (!Actor || !GEditor)
	{
		return;
	}
	GEditor->SelectNone(false, true);
	GEditor->SelectActor(Actor, true, true);
	GEditor->MoveViewportCamerasToActor(*Actor, false);
}

TSharedRef<SWidget> SDABBuilderPanel::MakeHeader(const FText& Text) const
{
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(8.f, 10.f, 8.f, 2.f)
		[
			SNew(STextBlock).Text(Text).Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(8.f, 0.f, 8.f, 2.f)
		[
			SNew(SSeparator).Thickness(1.f)
		];
}

void SDABBuilderPanel::RefreshVolumeSetOptions()
{
	VolumeSetOptions.Reset();
	for (const FName& Name : DABRoomVolumes::GetSetNames())
	{
		VolumeSetOptions.Add(MakeShared<FName>(Name));
	}
}

TSharedRef<SWidget> SDABBuilderPanel::MakeVolumeSetPicker()
{
	RefreshVolumeSetOptions();
	return SNew(SComboBox<TSharedPtr<FName>>)
		.OptionsSource(&VolumeSetOptions)
		.OnComboBoxOpening_Lambda([this]() { RefreshVolumeSetOptions(); })
		.OnGenerateWidget_Lambda([](TSharedPtr<FName> Name) { return SNew(STextBlock).Text(FText::FromName(*Name)); })
		.OnSelectionChanged_Lambda([](TSharedPtr<FName> Name, ESelectInfo::Type) { if (Name.IsValid()) { DABRoomVolumes::SetActiveSet(*Name); } })
		[
			SNew(STextBlock).Text_Lambda([]()
			{
				const FName Active = DABRoomVolumes::GetActiveSet();
				return Active.IsNone() ? LOCTEXT("NoSets", "(no sets: Trigger)") : FText::FromName(Active);
			})
		];
}

TSharedRef<SWidget> SDABBuilderPanel::MakeIconButton(FName Icon, const FText& Label, const FText& Tip, TFunction<void()> OnClick) const
{
	return SNew(SButton)
		.ToolTipText(Tip)
		.OnClicked_Lambda([OnClick]() { OnClick(); return FReply::Handled(); })
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
			[
				SNew(SImage).Image(FDABToolStyle::Get().GetBrush(*(TEXT("DABTool.") + Icon.ToString() + TEXT(".Small"))))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(Label)
			]
		];
}

TSharedRef<SWidget> SDABBuilderPanel::MakeThicknessChips() const
{
	TSharedRef<SWrapBox> Chips = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4.0, 4.0));
	const float Default = UDABToolSettings::Get()->DefaultWallThickness;
	for (const float Thickness : UDABToolSettings::Get()->WallThicknessPresets)
	{
		Chips->AddSlot()
		[
			SNew(SButton)
			.ToolTipText(FText::Format(LOCTEXT("ChipTip", "Make the selected walls {0} cm thick"), FText::AsNumber(Thickness)))
			.OnClicked_Lambda([Thickness]() { DABBuildActions::SetWallThickness(DABBuildActions::GetSelectedWalls(), Thickness); return FReply::Handled(); })
			[
				SNew(STextBlock).Text(FText::AsNumber(Thickness))
				.Font(FCoreStyle::GetDefaultFontStyle(FMath::IsNearlyEqual(Thickness, Default) ? "Bold" : "Regular", 9))
			]
		];
	}
	return Chips;
}

TSharedRef<SWidget> SDABBuilderPanel::MakePresetTiles() const
{
	TSharedRef<SWrapBox> Tiles = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4.0, 4.0));
	for (const FDABInsertionPreset& Preset : DABPresets::GetAll())
	{
		const FName Name = Preset.Name;
		const bool bActor = !Preset.ActorClass.IsNull();
		const FName Icon = Preset.Kind == EDABInsertionKind::Window ? TEXT("DABTool.Window.Small") : TEXT("DABTool.Door.Small");
		const FText Tip = bActor
			? FText::Format(LOCTEXT("TileTipActor", "Put '{0}' ({1} x {2} cm) into the selected walls. Spawns {3}."),
				FText::FromName(Name), FText::AsNumber(Preset.Width), FText::AsNumber(Preset.Height), FText::FromString(Preset.ActorClass.GetAssetName()))
			: FText::Format(LOCTEXT("TileTip", "Put '{0}' ({1} x {2} cm) into the selected walls."),
				FText::FromName(Name), FText::AsNumber(Preset.Width), FText::AsNumber(Preset.Height));
		Tiles->AddSlot()
		[
			SNew(SButton)
			.ToolTipText(Tip)
			.OnClicked_Lambda([Name]() { DABBuildActions::ApplyInsertionPreset(DABBuildActions::GetSelectedWalls(), Name); return FReply::Handled(); })
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
				[
					SNew(SImage).Image(FDABToolStyle::Get().GetBrush(Icon))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(FText::FromName(Name))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f, 0.f, 0.f)
				[
					SNew(STextBlock).Visibility(bActor ? EVisibility::Visible : EVisibility::Collapsed)
					.Text(LOCTEXT("ActorBadge", "actor")).Font(FCoreStyle::GetDefaultFontStyle("Italic", 8))
					.ColorAndOpacity(FLinearColor(0.35f, 0.85f, 0.55f))
				]
			]
		];
	}
	Tiles->AddSlot()
	[
		SNew(SButton)
		.ToolTipText(LOCTEXT("RemoveOpeningTip", "Remove the door or window from the selected walls (or from the wall of a selected door or window). Deleting a door or window actor does the same."))
		.OnClicked_Lambda([]() { DABBuildActions::RemoveInsertions(DABBuildActions::GetSelectedOpeningWalls()); return FReply::Handled(); })
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
			[
				SNew(SImage).Image(FDABToolStyle::Get().GetBrush(TEXT("DABTool.RemoveOpening.Small")))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(LOCTEXT("RemoveOpening", "Remove"))
			]
		]
	];
	return Tiles;
}

#undef LOCTEXT_NAMESPACE
