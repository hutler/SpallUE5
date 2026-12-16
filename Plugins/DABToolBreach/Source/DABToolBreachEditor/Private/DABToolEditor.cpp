#include "DABToolEditor.h"

#include "DABBake.h"
#include "DABBreachToolset.h"
#include "DABBuildActions.h"
#include "DABBuilderCommands.h"
#include "DABBuilderMode.h"
#include "DABBuilderSubsystem.h"
#include "DABRoomVolumes.h"
#include "DABToolStyle.h"
#include "DABWall.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "DABWallDetails.h"
#include "EditorModeManager.h"
#include "Engine/Engine.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "ToolMenus.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "DABToolEditor"

void FDABToolEditorModule::StartupModule()
{
	auto RegisterToolset = []() { UToolsetRegistry::RegisterToolsetClass(UDABBreachToolset::StaticClass()); };
	if (GEditor && GIsRunning) { RegisterToolset(); }
	else { ToolsetHandle = FCoreDelegates::GetOnPostEngineInit().AddLambda(RegisterToolset); }
	FDABToolStyle::Initialize();
	FDABBuilderCommands::Register();

	FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
	PropertyEditor.RegisterCustomClassLayout(ADABWall::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FDABWallDetails::MakeInstance));
	PropertyEditor.NotifyCustomizationModuleChanged();

	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FDABToolEditorModule::RegisterMenus));

	// A cooked game shows only baked meshes: cooking a level with an unbaked or changed pillar or wall fails.
	CookCheckHandle = FCoreUObjectDelegates::OnObjectPreSave.AddStatic(&DABBake::CheckLevelBeforeCook);

	RoomsSyncedHandle = UDABBuilderSubsystem::OnRoomsSynced.AddLambda([](UDABBuilderSubsystem* Builder)
	{
		DABRoomVolumes::Refresh(Builder ? Builder->GetWorld() : nullptr);
	});

	SettingsChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddStatic(&DABBuildActions::HandleSettingsChanged);

	auto ListenForDeletes = [this]()
	{
		ActorDeletedHandle = GEngine->OnLevelActorDeleted().AddStatic(&DABBuildActions::HandleDeletedActor);
	};
	if (GEngine)
	{
		ListenForDeletes();
	}
	else
	{
		PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddLambda(ListenForDeletes);
	}
}

void FDABToolEditorModule::ShutdownModule()
{
	FCoreDelegates::GetOnPostEngineInit().Remove(ToolsetHandle);
	if (UObjectInitialized() && UToolsetRegistry::IsAvailable()) { UToolsetRegistry::UnregisterToolsetClass(UDABBreachToolset::StaticClass()); }
	FCoreUObjectDelegates::OnObjectPreSave.Remove(CookCheckHandle);
	UDABBuilderSubsystem::OnRoomsSynced.Remove(RoomsSyncedHandle);
	FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(SettingsChangedHandle);
	if (GEngine)
	{
		GEngine->OnLevelActorDeleted().Remove(ActorDeletedHandle);
	}
	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);

	if (FPropertyEditorModule* PropertyEditor = FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
	{
		PropertyEditor->UnregisterCustomClassLayout(ADABWall::StaticClass()->GetFName());
		PropertyEditor->NotifyCustomizationModuleChanged();
	}

	FDABBuilderCommands::Unregister();
	FDABToolStyle::Shutdown();
}

void FDABToolEditorModule::RegisterMenus()
{
	FToolMenuOwnerScoped OwnerScoped(this);
	UToolMenu* Toolbar = UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.LevelEditorToolBar.User"));
	FToolMenuSection& Section = Toolbar->FindOrAddSection(TEXT("DABTool"));
	Section.AddEntry(FToolMenuEntry::InitToolBarButton(
		TEXT("DABBuilder"),
		FUIAction(FExecuteAction::CreateLambda([]() { GLevelEditorModeTools().ActivateMode(UDABBuilderMode::ModeId); })),
		LOCTEXT("ToolbarLabel", "DAB Builder"),
		LOCTEXT("ToolbarTip", "Open the DAB Builder mode: pillars, walls, doors and windows."),
		FSlateIcon(FDABToolStyle::GetStyleSetName(), TEXT("DABTool.Mode"))));
}

IMPLEMENT_MODULE(FDABToolEditorModule, DABToolBreachEditor)

#undef LOCTEXT_NAMESPACE
