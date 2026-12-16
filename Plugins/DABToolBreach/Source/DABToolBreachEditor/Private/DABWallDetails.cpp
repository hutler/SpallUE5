#include "DABWallDetails.h"

#include "DABToolSettings.h"
#include "DABWall.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "PropertyHandle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "DABWallDetails"

TSharedRef<IDetailCustomization> FDABWallDetails::MakeInstance()
{
	return MakeShared<FDABWallDetails>();
}

void FDABWallDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(TEXT("DAB Wall"), FText::GetEmpty(), ECategoryPriority::Important);

	const TSharedRef<IPropertyHandle> Thickness = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(ADABWall, Thickness));
	Category.AddProperty(Thickness);

	const TSharedRef<SHorizontalBox> Buttons = SNew(SHorizontalBox);
	for (const float Preset : UDABToolSettings::Get()->WallThicknessPresets)
	{
		Buttons->AddSlot()
			.AutoWidth()
			.Padding(0.f, 0.f, 4.f, 0.f)
			[
				SNew(SButton)
				.Text(FText::Format(LOCTEXT("PresetLabel", "{0}"), FText::AsNumber(Preset)))
				.ToolTipText(FText::Format(LOCTEXT("PresetTip", "Set the wall thickness to {0} cm"), FText::AsNumber(Preset)))
				.OnClicked_Lambda([Thickness, Preset]()
				{
					Thickness->SetValue(Preset);
					return FReply::Handled();
				})
			];
	}

	Category.AddCustomRow(LOCTEXT("PresetsFilter", "Thickness presets"))
		.NameContent()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("PresetsName", "Thickness presets (cm)"))
			.Font(IDetailLayoutBuilder::GetDetailFont())
		]
		.ValueContent()
		.MinDesiredWidth(250.f)
		[
			Buttons
		];
}

#undef LOCTEXT_NAMESPACE
