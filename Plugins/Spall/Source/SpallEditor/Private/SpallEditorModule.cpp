#include "SpallLog.h"
#include "Editor/UnrealEdEngine.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Misc/App.h"
#include "SpallAuthoring.h"
#include "UObject/ObjectSaveContext.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "SpallPanel.h"
#include "SpallPanelVisualizer.h"
#include "UnrealEdGlobals.h"

class FSpallEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// The visualizer needs the editor engine; this module can load before it exists.
		if (GUnrealEd) { RegisterVisualizer(); }
		else { PostEngineInit = FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FSpallEditorModule::RegisterVisualizer); }
		// B10: the plugin's content is the starter library; saving one of its assets by hand warns (make_content.py, a
		// commandlet, writes it without a word).
		PackageSaved = UPackage::PackageSavedWithContextEvent.AddLambda([](const FString&, UPackage* Package, FObjectPostSaveContext)
		{
			if (!Package || IsRunningCommandlet() || GIsAutomationTesting || !SpallAuthoring::IsLibraryPackage(Package->GetName())) { return; }
			const FText Warning = SpallAuthoring::LibrarySaveWarning(Package->GetName());
			UE_LOG(LogSpall, Warning, TEXT("%s"), *Warning.ToString());
			if (FSlateApplication::IsInitialized())
			{
				FNotificationInfo Info(Warning);
				Info.ExpireDuration = 8.f;
				Info.bUseLargeFont = false;
				FSlateNotificationManager::Get().AddNotification(Info);
			}
		});
		UE_LOG(LogSpall, Log, TEXT("Spall editor module started"));
	}

	virtual void ShutdownModule() override
	{
		FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInit);
		UPackage::PackageSavedWithContextEvent.Remove(PackageSaved);
		if (GUnrealEd && bRegistered)
		{
			for (UClass* Class : SheetClasses()) { GUnrealEd->UnregisterComponentVisualizer(Class->GetFName()); }
		}
	}

private:
	void RegisterVisualizer()
	{
		if (!GUnrealEd || bRegistered) { return; }
		const TSharedPtr<FComponentVisualizer> Visualizer = MakeShared<FSpallPanelVisualizer>();
		for (UClass* Class : SheetClasses()) { GUnrealEd->RegisterComponentVisualizer(Class->GetFName(), Visualizer); }
		Visualizer->OnRegister();
		bRegistered = true;
	}

	/** Everything that can draw a sheet (O2): an untouched wall has only its box, a changed one instances and meshes. */
	static TArray<UClass*> SheetClasses()
	{
		return {USpallLayerComponent::StaticClass(), USpallSheetBox::StaticClass(), USpallTileInstances::StaticClass()};
	}

	FDelegateHandle PostEngineInit;
	FDelegateHandle PackageSaved;
	bool bRegistered = false;
};

IMPLEMENT_MODULE(FSpallEditorModule, SpallEditor)
