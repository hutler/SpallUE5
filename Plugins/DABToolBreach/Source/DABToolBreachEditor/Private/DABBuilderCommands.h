#pragma once

#include "CoreMinimal.h"
#include "Framework/Commands/Commands.h"

/**
 * DAB Builder commands: the palette's tool buttons and actions, with their default hotkeys. Rebindable in
 * Editor Preferences > Keyboard Shortcuts > DAB Builder. W, R and F stay the level editor's (move, scale, focus),
 * so the window tool is N and the actions take Shift.
 */
class FDABBuilderCommands : public TCommands<FDABBuilderCommands>
{
public:
	FDABBuilderCommands();

	virtual void RegisterCommands() override;

	/** Palette name -> buttons, for UEdMode::GetModeCommands. */
	static TMap<FName, TArray<TSharedPtr<FUICommandInfo>>> GetCommandMap();

	static const FName PaletteName;

	TSharedPtr<FUICommandInfo> Select;
	TSharedPtr<FUICommandInfo> Column;
	TSharedPtr<FUICommandInfo> Chain;
	TSharedPtr<FUICommandInfo> Link;
	TSharedPtr<FUICommandInfo> Unlink;
	TSharedPtr<FUICommandInfo> Door;
	TSharedPtr<FUICommandInfo> Window;
	TSharedPtr<FUICommandInfo> RoomVolume;
	TSharedPtr<FUICommandInfo> InsertPillar;
	TSharedPtr<FUICommandInfo> Flip;
	TSharedPtr<FUICommandInfo> Regenerate;
	TSharedPtr<FUICommandInfo> Bake;
};
