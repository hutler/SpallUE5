#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

class FDABToolEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	/** The DAB Builder button on the level editor toolbar. */
	void RegisterMenus();

	/** DABBake::CheckLevelBeforeCook on every save; it acts only while a level is cooked. */
	FDelegateHandle CookCheckHandle;

	/** Room volumes follow their rooms after every room sync. */
	FDelegateHandle RoomsSyncedHandle;

	/** A door or window actor deleted by hand removes the opening from its wall. */
	FDelegateHandle ActorDeletedHandle;

	/** Walls follow edits to the project's presets and settings. */
	FDelegateHandle SettingsChangedHandle;
	FDelegateHandle PostEngineInitHandle;
	/** UDABBreachToolset registers once the editor is up: the Toolset Registry's subsystem does not exist before. */
	FDelegateHandle ToolsetHandle;
};
