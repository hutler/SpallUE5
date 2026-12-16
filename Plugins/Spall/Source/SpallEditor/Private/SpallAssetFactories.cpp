#include "SpallAssetFactories.h"

#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/App.h"
#include "SpallAuthoring.h"
#include "SpallCutter.h"
#include "SpallMaterial.h"
#include "SpallPanelPreset.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SpallAssetFactories)

#define LOCTEXT_NAMESPACE "SpallAssetFactories"

namespace
{
	/** "PM_Spall_Drywall" -> "Drywall": the shipped assets' names without their prefix. */
	FText TemplateLabel(const UObject* Template)
	{
		FString Name = Template->GetName();
		for (const TCHAR* Prefix : {TEXT("PM_Spall_"), TEXT("DA_Spall_"), TEXT("SC_Spall_")})
		{
			if (Name.StartsWith(Prefix)) { Name.RightChopInline(FCString::Strlen(Prefix)); break; }
		}
		return FText::FromString(Name);
	}

	bool IsUnattended() { return FApp::IsUnattended() || GIsAutomationTesting || !FSlateApplication::IsInitialized(); }
}

TSharedRef<SWidget> SpallTemplatePicker::Body(const FText& Prompt, const TArray<UObject*>& Templates, const FText& NoneLabel, TSharedRef<UObject*> Choice)
{
	TSharedRef<SVerticalBox> List = SNew(SVerticalBox);
	auto AddEntry = [&List, Choice](UObject* Value, const FText& Label)
	{
		// B10: each template's description under its name.
		const FText Description = SpallAuthoring::DescriptionOf(Value);
		List->AddSlot().AutoHeight().Padding(2.f)
		[
			SNew(SCheckBox)
			.Style(FAppStyle::Get(), "RadioButton")
			.IsChecked_Lambda([Choice, Value]() { return *Choice == Value ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([Choice, Value](ECheckBoxState) { *Choice = Value; })
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock).Text(Label)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f, 0.f, 4.f)
				[
					SNew(STextBlock)
					.Text(Description)
					.AutoWrapText(true)
					.WrapTextAt(460.f)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Visibility(Description.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
				]
			]
		];
	};
	for (UObject* Template : Templates) { AddEntry(Template, TemplateLabel(Template)); }
	if (!NoneLabel.IsEmpty()) { AddEntry(nullptr, NoneLabel); }
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 8.f)
		[
			SNew(STextBlock).Text(Prompt)
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			List
		];
}

namespace
{
	/** A modal list of Templates (plus a "none" entry when NoneLabel is not empty). False when cancelled. */
	bool PickTemplate(const FText& Title, const FText& Prompt, const TArray<UObject*>& Templates, const FText& NoneLabel,
		UObject*& InOutChoice)
	{
		const TSharedRef<UObject*> Choice = MakeShared<UObject*>(InOutChoice);
		bool bAccepted = false;
		TSharedRef<SWindow> Window = SNew(SWindow)
			.Title(Title)
			.SizingRule(ESizingRule::Autosized)
			.SupportsMinimize(false)
			.SupportsMaximize(false);
		// The window is modal: bAccepted outlives the button lambdas below.
		Window->SetContent(
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.Padding(12.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SpallTemplatePicker::Body(Prompt, Templates, NoneLabel, Choice)
				]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(0.f, 12.f, 0.f, 0.f)
				[
					SNew(SUniformGridPanel).SlotPadding(4.f)
					+ SUniformGridPanel::Slot(0, 0)
					[
						SNew(SButton)
						.Text(LOCTEXT("Create", "Create"))
						.OnClicked_Lambda([&bAccepted, Window]() { bAccepted = true; Window->RequestDestroyWindow(); return FReply::Handled(); })
					]
					+ SUniformGridPanel::Slot(1, 0)
					[
						SNew(SButton)
						.Text(LOCTEXT("Cancel", "Cancel"))
						.OnClicked_Lambda([Window]() { Window->RequestDestroyWindow(); return FReply::Handled(); })
					]
				]
			]);
		GEditor->EditorAddModalWindow(Window);
		if (bAccepted) { InOutChoice = *Choice; }
		return bAccepted;
	}

	template <class T>
	TArray<UObject*> AsObjects(const TArray<T*>& In)
	{
		TArray<UObject*> Out;
		for (T* Item : In) { Out.Add(Item); }
		return Out;
	}
}

USpallMaterialFactory::USpallMaterialFactory()
{
	SupportedClass = USpallMaterial::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

bool USpallMaterialFactory::ConfigureProperties()
{
	if (IsUnattended()) { return true; }
	const TArray<USpallMaterial*> Templates = SpallAuthoring::MaterialTemplates();
	UObject* Choice = Template ? Template.Get() : (Templates.Num() > 0 ? Templates[0] : nullptr);
	if (!PickTemplate(LOCTEXT("PickMaterialTitle", "New Spall Material"),
		LOCTEXT("PickMaterialPrompt", "Start from one of the shipped materials (its responses, looks, sounds and edge pieces are copied):"),
		AsObjects(Templates), LOCTEXT("PickMaterialNone", "Defaults (drywall-like rows, no looks)"), Choice))
	{
		return false;
	}
	Template = Cast<USpallMaterial>(Choice);
	return true;
}

UObject* USpallMaterialFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context,
	FFeedbackContext* Warn)
{
	return SpallAuthoring::NewMaterial(InParent, Name, Flags, Template);
}

FText USpallMaterialFactory::GetDisplayName() const { return LOCTEXT("MaterialName", "Spall Material"); }

FText USpallMaterialFactory::GetToolTip() const
{
	return LOCTEXT("MaterialTip", "How a surface breaks under each stimulus, how its holes look and sound. Starts from a shipped material.");
}

USpallPanelPresetFactory::USpallPanelPresetFactory()
{
	SupportedClass = USpallPanelPreset::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

bool USpallPanelPresetFactory::ConfigureProperties()
{
	const TArray<USpallPanelPreset*> Templates = SpallAuthoring::PresetTemplates();
	if (!Template)
	{
		for (USpallPanelPreset* Candidate : Templates) { if (Candidate->GetName() == TEXT("DA_Spall_StudWall")) { Template = Candidate; } }
	}
	if (IsUnattended()) { return true; }
	UObject* Choice = Template.Get();
	if (!PickTemplate(LOCTEXT("PickPresetTitle", "New Spall Panel Preset"),
		LOCTEXT("PickPresetPrompt", "Start from one of the shipped layer stacks (its layers, materials and members are copied):"),
		AsObjects(Templates), LOCTEXT("PickPresetNone", "Empty (no layers)"), Choice))
	{
		return false;
	}
	Template = Cast<USpallPanelPreset>(Choice);
	return true;
}

UObject* USpallPanelPresetFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context,
	FFeedbackContext* Warn)
{
	return SpallAuthoring::NewPreset(InParent, Name, Flags, Template);
}

FText USpallPanelPresetFactory::GetDisplayName() const { return LOCTEXT("PresetName", "Spall Panel Preset"); }

FText USpallPanelPresetFactory::GetToolTip() const
{
	return LOCTEXT("PresetTip", "A panel's layer stack, front to back: sheets and supports with their materials. Starts from a shipped preset.");
}

USpallCutterFactory::USpallCutterFactory()
{
	SupportedClass = USpallCutter::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

bool USpallCutterFactory::ConfigureProperties()
{
	if (IsUnattended()) { return true; }
	UObject* Choice = Template.Get();
	if (!PickTemplate(LOCTEXT("PickCutterTitle", "New Spall Cutter"),
		LOCTEXT("PickCutterPrompt", "Start from one of the built-in hole shapes (its outline is copied):"),
		AsObjects(SpallAuthoring::CutterTemplates()), LOCTEXT("PickCutterNone", "Square (the built-in Rect)"), Choice))
	{
		return false;
	}
	Template = Cast<USpallCutter>(Choice);
	return true;
}

UObject* USpallCutterFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context,
	FFeedbackContext* Warn)
{
	return SpallAuthoring::NewCutter(InParent, Name, Flags, Template);
}

FText USpallCutterFactory::GetDisplayName() const { return LOCTEXT("CutterName", "Spall Cutter"); }

FText USpallCutterFactory::GetToolTip() const
{
	return LOCTEXT("CutterTip", "A custom hole shape: an outline of whole-number points that a material row with the Custom shape cuts. Starts from a built-in shape.");
}

#undef LOCTEXT_NAMESPACE
