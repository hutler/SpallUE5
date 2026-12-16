// DABTool.MCP.*: the fork's toolset for an LLM over MCP (Spall's tasks/optimization_plan.md B6): list the walls, make one
// destructible with a Spall preset (or solid again), bake the level into Spall panels.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DABBake.h"
#include "DABBreachToolset.h"
#include "DABBuilderSubsystem.h"
#include "DABColumn.h"
#include "DABWall.h"
#include "Editor.h"
#include "SpallPanel.h"
#include "SpallPanelPreset.h"
#include "Tests/AutomationEditorCommon.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

namespace DABBreachToolsetTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	/** A new map with two pillars 500 cm apart and the wall between them. */
	ADABWall* WallInNewMap()
	{
		UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
		GEditor->ResetTransaction(FText::FromString(TEXT("DAB breach toolset test")));
		UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
		ADABColumn* A = World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FVector(0.0, 0.0, 0.0)));
		ADABColumn* B = World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FVector(500.0, 0.0, 0.0)));
		Builder->Link(A, B);
		return Builder->FindWall(A, B);
	}

	FString Raised(TFunction<void()>&& F)
	{
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		Handler.CaptureErrorsIn(MoveTemp(F));
		return Handler.GetException();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBreachToolsetWalls, "DABTool.MCP.BreachToolset.WallsBecomeDestructibleAndBake", DABBreachToolsetTest::Flags)
bool FDABBreachToolsetWalls::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("registered with the Toolset Registry"), UToolsetRegistry::IsToolsetClassRegistered(UDABBreachToolset::StaticClass()));
	ADABWall* Wall = DABBreachToolsetTest::WallInNewMap();
	if (!TestNotNull(TEXT("a wall"), Wall)) { return false; }
	TArray<ADABWall*> Walls;
	TestEqual(TEXT("ListWalls raises nothing"), DABBreachToolsetTest::Raised([&Walls]() { Walls = UDABBreachToolset::ListWalls(); }), FString());
	TestTrue(TEXT("lists the wall"), Walls.Num() == 1 && Walls[0] == Wall);

	// Not destructible yet: the bake makes static meshes and no panel.
	TestFalse(TEXT("a new wall is solid"), Wall->bDestructible);
	FDABBakeSummary Solid;
	TestEqual(TEXT("BakeLevel raises nothing"), DABBreachToolsetTest::Raised([&Solid]() { Solid = UDABBreachToolset::BakeLevel(); }), FString());
	TestTrue(TEXT("a solid wall: baked, no panel, no errors"), Solid.Sources >= 1 && Solid.Panels.Num() == 0 && Solid.Errors.Num() == 0);

	// Destructible with the default preset, as one undo step.
	TestEqual(TEXT("SetWallDestructible raises nothing"), DABBreachToolsetTest::Raised([Wall]() { UDABBreachToolset::SetWallDestructible(Wall, nullptr, true); }), FString());
	TestTrue(TEXT("destructible, default preset"), Wall->bDestructible && Wall->GetSpallPreset() && Wall->GetSpallPreset()->GetName() == TEXT("DA_Spall_DABWall20"));
	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestFalse(TEXT("undone: solid again"), Wall->bDestructible);
	TestTrue(TEXT("redo"), GEditor->RedoTransaction());
	TestTrue(TEXT("redone: destructible"), Wall->bDestructible);

	// With a chosen preset, then baked: the wall's Spall panel.
	USpallPanelPreset* Stud = LoadObject<USpallPanelPreset>(nullptr, TEXT("/Spall/Presets/DA_Spall_StudWall.DA_Spall_StudWall"));
	UDABBreachToolset::SetWallDestructible(Wall, Stud, true);
	TestTrue(TEXT("the chosen preset"), Wall->SpallPreset == Stud);
	const FDABBakeSummary Baked = UDABBreachToolset::BakeLevel();
	TestTrue(TEXT("one Spall panel, no errors"), Baked.Panels.Num() == 1 && Baked.Errors.Num() == 0);
	ASpallPanel* Panel = Baked.Panels.Num() == 1 ? Baked.Panels[0].Get() : nullptr;
	TestTrue(TEXT("the wall's baked panel, with its preset"), Panel && Panel == DABBake::FindBakedPanel(Wall) && Panel->Preset == Stud);

	// Solid again: the next bake takes the panel away.
	UDABBreachToolset::SetWallDestructible(Wall, Stud, false);
	const FDABBakeSummary Again = UDABBreachToolset::BakeLevel();
	TestTrue(TEXT("solid again: no panel after the bake"), Again.Panels.Num() == 0 && DABBake::FindBakedPanel(Wall) == nullptr);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBreachToolsetRaises, "DABTool.MCP.BreachToolset.NullWallRaises", DABBreachToolsetTest::Flags)
bool FDABBreachToolsetRaises::RunTest(const FString& Parameters)
{
	const FString Message = DABBreachToolsetTest::Raised([]() { UDABBreachToolset::SetWallDestructible(nullptr, nullptr, true); });
	TestTrue(*FString::Printf(TEXT("a null wall raises \"Wall is null\" (raised: \"%s\")"), *Message), Message.Contains(TEXT("Wall is null")));
	return true;
}

#endif
