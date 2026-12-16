#include "DABBreachToolset.h"

#include "DABBake.h"
#include "DABWall.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "Kismet/KismetSystemLibrary.h"
#include "ScopedTransaction.h"
#include "SpallPanel.h"
#include "SpallPanelPreset.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DABBreachToolset)

#define LOCTEXT_NAMESPACE "DABBreachToolset"

namespace
{
	UWorld* EditorWorld()
	{
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!World) { UKismetSystemLibrary::RaiseScriptError(TEXT("There is no editor level.")); }
		return World;
	}
}

TArray<ADABWall*> UDABBreachToolset::ListWalls()
{
	TArray<ADABWall*> Out;
	if (UWorld* World = EditorWorld())
	{
		for (TActorIterator<ADABWall> It(World); It; ++It) { Out.Add(*It); }
	}
	return Out;
}

void UDABBreachToolset::SetWallDestructible(ADABWall* Wall, USpallPanelPreset* Preset, bool bDestructible)
{
	if (!Wall) { UKismetSystemLibrary::RaiseScriptError(TEXT("Wall is null.")); return; }
	const FScopedTransaction Transaction(LOCTEXT("SetWallDestructible", "DAB: set a wall destructible"));
	Wall->Modify();
	Wall->bDestructible = bDestructible;
	if (bDestructible) { Wall->SpallPreset = Preset; }
	Wall->PostEditChange();
}

FDABBakeSummary UDABBreachToolset::BakeLevel()
{
	FDABBakeSummary Summary;
	UWorld* World = EditorWorld();
	if (!World) { return Summary; }
	const FDABBakeResult Result = DABBake::BakeAll(World);
	Summary.Panels.Append(Result.Panels);
	Summary.Sources = Result.Sources;
	Summary.Errors = Result.Errors;
	return Summary;
}

#undef LOCTEXT_NAMESPACE
