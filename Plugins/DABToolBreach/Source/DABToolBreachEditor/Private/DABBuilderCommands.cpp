#include "DABBuilderCommands.h"

#include "DABToolStyle.h"

#define LOCTEXT_NAMESPACE "DABBuilderCommands"

const FName FDABBuilderCommands::PaletteName(TEXT("Build"));

FDABBuilderCommands::FDABBuilderCommands()
	: TCommands<FDABBuilderCommands>(TEXT("DABBuilder"), LOCTEXT("Context", "DAB Builder"), NAME_None, FDABToolStyle::GetStyleSetName())
{
}

void FDABBuilderCommands::RegisterCommands()
{
	UI_COMMAND(Select, "Select", "Select, move and delete as in the level editor: ends the active tool. Esc does the same while a tool is active.", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(Column, "Column", "Place pillars: click the ground or any surface facing up (grid snapping is honoured), or click a pillar to stack one of the same size on top.", EUserInterfaceActionType::ToggleButton, FInputChord(EKeys::C));
	UI_COMMAND(Chain, "Chain", "Click, click, click: each new pillar is linked to the last one; click the chain's first pillar to close the room. Esc ends the chain.", EUserInterfaceActionType::ToggleButton, FInputChord(EKeys::K));
	UI_COMMAND(Link, "Link", "Click two pillars to link them. With pillars selected: links them in selection order.", EUserInterfaceActionType::ToggleButton, FInputChord(EKeys::L));
	UI_COMMAND(Unlink, "Unlink", "Click two pillars to unlink them. With pillars selected: unlinks every linked pair among them.", EUserInterfaceActionType::ToggleButton, FInputChord(EKeys::U));
	UI_COMMAND(Door, "Door", "Hover a wall and click to put the chosen door preset there.", EUserInterfaceActionType::ToggleButton, FInputChord(EKeys::D));
	UI_COMMAND(Window, "Window", "Hover a wall and click to put the chosen window preset there.", EUserInterfaceActionType::ToggleButton, FInputChord(EKeys::N));
	UI_COMMAND(RoomVolume, "Volume", "Hover a room: the outline of its volumes follows the cursor; click to make one volume of each class in the set chosen in the panel (along the wall centreline, pillar bottom to top). Volumes follow their pillars.", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(InsertPillar, "Insert", "Put a pillar in the middle of each selected wall: the wall becomes two walls with the same thickness, alignment, sides and materials. A door or window in it is removed.", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Shift, EKeys::I));
	UI_COMMAND(Flip, "Flip", "Swap the Outer and Inner faces of the selected walls.", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Shift, EKeys::F));
	UI_COMMAND(Regenerate, "Rebuild", "Rebuild every DAB pillar, wall and room in the level.", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Shift, EKeys::R));
	UI_COMMAND(Bake, "Bake", "Bake the selected pillars and walls into static meshes with named material slots, and hide them. Selected baked meshes bake their sources again.", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Shift, EKeys::B));
}

TMap<FName, TArray<TSharedPtr<FUICommandInfo>>> FDABBuilderCommands::GetCommandMap()
{
	const FDABBuilderCommands& C = Get();
	TMap<FName, TArray<TSharedPtr<FUICommandInfo>>> Map;
	Map.Add(PaletteName, { C.Select, C.Column, C.Chain, C.Link, C.Unlink, C.Door, C.Window, C.RoomVolume, C.InsertPillar, C.Flip, C.Regenerate, C.Bake });
	return Map;
}

#undef LOCTEXT_NAMESPACE
