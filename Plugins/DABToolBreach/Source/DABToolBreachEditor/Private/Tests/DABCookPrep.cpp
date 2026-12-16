// Makes the levels Tools/cook_check.ps1 cooks: /Game/DABCookCheck/L_Baked (everything baked, one wall with the
// example door), L_Unbaked (a wall never baked) and L_Stale (baked, then changed). Writes into the host's Content,
// so it does nothing unless the command line has -DABCookPrep (cook_check.ps1 passes it and deletes the folder after).

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DABBake.h"
#include "DABBuildActions.h"
#include "DABBuilderSubsystem.h"
#include "DABColumn.h"
#include "DABToolSettings.h"
#include "DABWall.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "FileHelpers.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopeExit.h"
#include "Tests/AutomationEditorCommon.h"

namespace DABCookPrep
{
	ADABColumn* Pillar(UWorld* World, double X, double Y, const TCHAR* Label)
	{
		ADABColumn* Column = World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FVector(X, Y, 0.0)));
		Column->SetActorLabel(Label);
		return Column;
	}

	/** A new level saved at Path, a room of four pillars and walls labelled W1..W4 (no class names in labels). */
	UWorld* Room(FAutomationTestBase& Test, const FString& Path, TArray<ADABWall*>& OutWalls)
	{
		UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
		Test.TestTrue(*(TEXT("saved ") + Path), UEditorLoadingAndSavingUtils::SaveMap(World, Path));
		const TArray<ADABColumn*> P = { Pillar(World, 0, 0, TEXT("P1")), Pillar(World, 500, 0, TEXT("P2")), Pillar(World, 500, 400, TEXT("P3")), Pillar(World, 0, 400, TEXT("P4")) };
		DABBuildActions::LinkInOrder(World, { P[0], P[1], P[2], P[3], P[0] });
		UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
		for (int32 I = 0; I < 4; ++I)
		{
			ADABWall* Wall = Builder->FindWall(P[I], P[(I + 1) % 4]);
			Wall->SetActorLabel(FString::Printf(TEXT("W%d"), I + 1));
			OutWalls.Add(Wall);
		}
		return World;
	}

	void SaveAll(FAutomationTestBase& Test, UWorld* World, const FString& Path, const FDABBakeResult& Baked)
	{
		TArray<UPackage*> Packages;
		for (UStaticMesh* Mesh : Baked.Meshes)
		{
			Packages.AddUnique(Mesh->GetOutermost());
		}
		Test.TestTrue(TEXT("baked meshes saved"), Packages.IsEmpty() || UEditorLoadingAndSavingUtils::SavePackages(Packages, false));
		Test.TestTrue(*(TEXT("saved again ") + Path), UEditorLoadingAndSavingUtils::SaveMap(World, Path));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABCookPrep, "DABCookPrep.MakeLevels", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FDABCookPrep::RunTest(const FString& Parameters)
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("DABCookPrep")))
	{
		AddInfo(TEXT("Skipped: writes into Content, run it through Tools/cook_check.ps1 (-DABCookPrep)."));
		return true;
	}
	const FString WasFolder = GetDefault<UDABToolSettings>()->BakeFolder.Path;
	GetMutableDefault<UDABToolSettings>()->BakeFolder.Path = TEXT("/Game/DABCookCheck/Baked");
	ON_SCOPE_EXIT { GetMutableDefault<UDABToolSettings>()->BakeFolder.Path = WasFolder; };

	{
		const FString Path = TEXT("/Game/DABCookCheck/L_Baked");
		TArray<ADABWall*> Walls;
		UWorld* World = DABCookPrep::Room(*this, Path, Walls);
		Walls[0]->SetInsertionPreset(TEXT("Door (example actor)"));
		Walls[1]->SetInsertionPreset(TEXT("Window"));
		const FDABBakeResult Baked = DABBake::BakeAll(World);
		TestEqual(TEXT("L_Baked: 4 pillars and 4 walls baked"), Baked.Sources, 8);
		TestEqual(TEXT("L_Baked: ready to cook"), DABBake::CookProblems(World->PersistentLevel).Num(), 0);
		DABCookPrep::SaveAll(*this, World, Path, Baked);
	}
	{
		const FString Path = TEXT("/Game/DABCookCheck/L_Unbaked");
		TArray<ADABWall*> Walls;
		UWorld* World = DABCookPrep::Room(*this, Path, Walls);
		TestEqual(TEXT("L_Unbaked: 8 problems"), DABBake::CookProblems(World->PersistentLevel).Num(), 8);
		DABCookPrep::SaveAll(*this, World, Path, FDABBakeResult());
	}
	{
		const FString Path = TEXT("/Game/DABCookCheck/L_Stale");
		TArray<ADABWall*> Walls;
		UWorld* World = DABCookPrep::Room(*this, Path, Walls);
		const FDABBakeResult Baked = DABBake::BakeAll(World);
		DABBuildActions::SetWallThickness({ Walls[0] }, 40.f);
		TestTrue(TEXT("L_Stale: one wall changed since its bake"),
			DABBake::CookProblems(World->PersistentLevel) == TArray<FString>({ TEXT("W1 changed since it was baked") }));
		DABCookPrep::SaveAll(*this, World, Path, Baked);
	}
	FAutomationEditorCommonUtils::CreateNewMap();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
