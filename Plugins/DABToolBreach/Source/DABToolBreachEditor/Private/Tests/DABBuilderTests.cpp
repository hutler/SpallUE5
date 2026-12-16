// M4 automation tests: the DAB Builder's wiring (icons, commands and hotkeys, the mode) and everything its tools
// and buttons do (DABBuildActions), headless. The tools themselves only turn mouse rays into these calls.
// Helpers are qualified (DBT::) because unity builds merge the test files.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BaseBehaviors/KeyInputBehavior.h"
#include "Brushes/SlateImageBrush.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DABBuildActions.h"
#include "DABBuilderCommands.h"
#include "DABBuilderMode.h"
#include "DABBuilderSubsystem.h"
#include "DABManual.h"
#include "DABColumn.h"
#include "DABToolSettings.h"
#include "DABToolStyle.h"
#include "DABWall.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "EditorModeManager.h"
#include "EditorModes.h"
#include "BaseGizmos/StateTargets.h"
#include "EditorGizmos/EditorTransformGizmoUtil.h"
#include "EditorGizmos/EditorTransformProxy.h"
#include "EditorGizmos/EditorTRSGizmo.h"
#include "EditorInteractiveGizmoManager.h"
#include "Slate/SceneViewport.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "InputRouter.h"
#include "LevelEditorViewport.h"
#include "InteractiveToolManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/ScopeExit.h"
#include "Interfaces/IPluginManager.h"
#include "InteractiveToolBuilder.h"
#include "Misc/Paths.h"
#include "SDABBuilderPanel.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Tests/AutomationEditorCommon.h"
#include "ToolContextInterfaces.h"
#include "Tools/DABBuilderTools.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "UDynamicMesh.h"

namespace DABBuilderTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	UWorld* NewMap()
	{
		UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
		GEditor->ResetTransaction(FText::FromString(TEXT("DAB test")));
		return World;
	}

	ADABColumn* Column(UWorld* World, double X, double Y)
	{
		return World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FVector(X, Y, 0.0)));
	}

	ADABWall* Wall500(UWorld* World)
	{
		ADABColumn* A = Column(World, 0, 0);
		ADABColumn* B = Column(World, 500, 0);
		UDABBuilderSubsystem::Get(World)->Link(A, B);
		return UDABBuilderSubsystem::Get(World)->FindWall(A, B);
	}

	/** Grid snapping on, with the editor's grid size, for the duration. */
	struct FGridOn
	{
		bool bWas;
		FGridOn() : bWas(GetDefault<ULevelEditorViewportSettings>()->GridEnabled) { GetMutableDefault<ULevelEditorViewportSettings>()->GridEnabled = true; }
		~FGridOn() { GetMutableDefault<ULevelEditorViewportSettings>()->GridEnabled = bWas; }
	};

	int32 CountWalls(UWorld* World) { return UDABBuilderSubsystem::Get(World)->GetAllWalls().Num(); }

	/** An engine cube scaled to Size (cm), centred at Centre. */
	AStaticMeshActor* Block(UWorld* World, const FVector& Centre, const FVector& Size)
	{
		UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform(FRotator::ZeroRotator, Centre, Size / 100.0));
		Actor->GetStaticMeshComponent()->SetStaticMesh(Cube);
		return Actor;
	}

	/** DAB Builder active for the duration (the unattended test editor has the level editor that hosts modes). */
	struct FModeOn
	{
		UDABBuilderMode* Mode = nullptr;
		FModeOn()
		{
			FEditorModeTools& Modes = GLevelEditorModeTools();
			if (Modes.HasToolkitHost())
			{
				Modes.ActivateMode(UDABBuilderMode::ModeId);
				Mode = Cast<UDABBuilderMode>(Modes.GetActiveScriptableMode(UDABBuilderMode::ModeId));
			}
		}
		~FModeOn()
		{
			GEditor->SelectNone(true, true);
			GLevelEditorModeTools().DeactivateMode(UDABBuilderMode::ModeId);
			GLevelEditorModeTools().ActivateDefaultMode();
		}
	};

	void SelectOnly(const TArray<AActor*>& Actors)
	{
		GEditor->SelectNone(false, true);
		for (AActor* Actor : Actors)
		{
			GEditor->SelectActor(Actor, true, false);
		}
		GEditor->NoteSelectionChange();
	}

	int32 CountColumns(UWorld* World)
	{
		int32 Count = 0;
		for (TActorIterator<ADABColumn> It(World); It; ++It)
		{
			Count += IsValid(*It) ? 1 : 0;
		}
		return Count;
	}

	/** A 40 x 50 pillar, 5 + 250 + 15 tall, in the engine's basic material: not the project's defaults. */
	ADABColumn* OddColumn(UWorld* World, const FVector& Location, double Yaw)
	{
		ADABColumn* Column = World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FRotator(0.0, Yaw, 0.0), Location));
		Column->Width = 40.f;
		Column->Length = 50.f;
		Column->Height = 250.f;
		Column->FloorBuffer = 5.f;
		Column->CeilingBuffer = 15.f;
		Column->Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
		Column->RebuildMesh();
		return Column;
	}

	/** A ray straight down from high above. */
	FRay Down(double X, double Y) { return FRay(FVector(X, Y, 2000.0), FVector(0.0, 0.0, -1.0)); }

	/** A key pressed and released through an input router, as the level viewport sends it. */
	void PressAndRelease(UInputRouter* Router, const FKey& Key)
	{
		for (const bool bDown : { true, false })
		{
			FInputDeviceState State;
			State.InputDevice = EInputDevices::Keyboard;
			State.Keyboard.ActiveKey.Button = Key;
			State.Keyboard.ActiveKey.SetStates(bDown, bDown, !bDown);
			Router->PostInputEvent(State);
		}
	}
}

namespace DBT = DABBuilderTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBuilderIcons, "DABTool.Builder.EveryIconIsRegisteredAndOnDisk", DBT::Flags)
bool FDABBuilderIcons::RunTest(const FString& Parameters)
{
	if (!TestTrue(TEXT("style set registered"), FDABToolStyle::IsInitialized()))
	{
		return false;
	}
	const ISlateStyle& Style = FDABToolStyle::Get();
	for (const FName& Name : FDABToolStyle::GetIconNames())
	{
		for (const FString& Key : { TEXT("DABBuilder.") + Name.ToString(), TEXT("DABTool.") + Name.ToString(), TEXT("DABTool.") + Name.ToString() + TEXT(".Small") })
		{
			const FSlateBrush* Brush = Style.GetOptionalBrush(*Key, nullptr, nullptr);
			if (TestNotNull(FString::Printf(TEXT("brush %s"), *Key), Brush))
			{
				const FString File = Brush->GetResourceName().ToString();
				TestTrue(FString::Printf(TEXT("%s: %s exists"), *Key, *File), FPaths::FileExists(File));
				TestTrue(FString::Printf(TEXT("%s: is an SVG"), *Key), File.EndsWith(TEXT(".svg")));
			}
		}
	}
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("DABToolBreach"));
	TestTrue(TEXT("plugin icon Resources/Icon128.png"), Plugin.IsValid() && FPaths::FileExists(Plugin->GetBaseDir() / TEXT("Resources/Icon128.png")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBuilderCommandsTest, "DABTool.Builder.CommandsHaveTheirHotkeysAndIcons", DBT::Flags)
bool FDABBuilderCommandsTest::RunTest(const FString& Parameters)
{
	if (!TestTrue(TEXT("commands registered"), FDABBuilderCommands::IsRegistered()))
	{
		return false;
	}
	const FDABBuilderCommands& C = FDABBuilderCommands::Get();
	struct FExpected
	{
		TSharedPtr<FUICommandInfo> Command;
		const TCHAR* Name;
		FKey Key;
		bool bShift;
	};
	if (TestTrue(TEXT("Select exists"), C.Select.IsValid()))
	{
		// Q is the level editor's own select; Esc ends a tool. So the button has no key of its own.
		TestFalse(TEXT("Select: no default key"), C.Select->GetDefaultChord(EMultipleKeyBindingIndex::Primary).IsValidChord());
		TestEqual(TEXT("Select: icon name"), C.Select->GetIcon().GetStyleName(), FName(TEXT("DABBuilder.Select")));
	}
	if (TestTrue(TEXT("Volume exists"), C.RoomVolume.IsValid()))
	{
		TestFalse(TEXT("Volume: no default key"), C.RoomVolume->GetDefaultChord(EMultipleKeyBindingIndex::Primary).IsValidChord());
		TestEqual(TEXT("Volume: icon name"), C.RoomVolume->GetIcon().GetStyleName(), FName(TEXT("DABBuilder.RoomVolume")));
	}
	const FExpected Expected[] = {
		{ C.Column, TEXT("Column"), EKeys::C, false },
		{ C.Chain, TEXT("Chain"), EKeys::K, false },
		{ C.Link, TEXT("Link"), EKeys::L, false },
		{ C.Unlink, TEXT("Unlink"), EKeys::U, false },
		{ C.Door, TEXT("Door"), EKeys::D, false },
		{ C.Window, TEXT("Window"), EKeys::N, false },
		{ C.InsertPillar, TEXT("InsertPillar"), EKeys::I, true },
		{ C.Flip, TEXT("Flip"), EKeys::F, true },
		{ C.Regenerate, TEXT("Regenerate"), EKeys::R, true },
		{ C.Bake, TEXT("Bake"), EKeys::B, true },
	};
	for (const FExpected& E : Expected)
	{
		if (!TestTrue(FString::Printf(TEXT("%s exists"), E.Name), E.Command.IsValid()))
		{
			continue;
		}
		const FInputChord Chord = E.Command->GetDefaultChord(EMultipleKeyBindingIndex::Primary);
		TestTrue(FString::Printf(TEXT("%s: default key"), E.Name), Chord.Key == E.Key);
		TestEqual(FString::Printf(TEXT("%s: Shift"), E.Name), Chord.bShift, E.bShift);
		TestFalse(FString::Printf(TEXT("%s: no Ctrl/Alt"), E.Name), Chord.bCtrl || Chord.bAlt);
		TestEqual(FString::Printf(TEXT("%s: icon style"), E.Name), E.Command->GetIcon().GetStyleSetName(), FDABToolStyle::GetStyleSetName());
		TestEqual(FString::Printf(TEXT("%s: icon name"), E.Name), E.Command->GetIcon().GetStyleName(), FName(*(TEXT("DABBuilder.") + FString(E.Name))));
	}
	const TMap<FName, TArray<TSharedPtr<FUICommandInfo>>> Palette = FDABBuilderCommands::GetCommandMap();
	TestTrue(TEXT("one 'Build' palette of twelve buttons"), Palette.Num() == 1 && Palette.Contains(FDABBuilderCommands::PaletteName) && Palette[FDABBuilderCommands::PaletteName].Num() == 12);
	TestTrue(TEXT("Volume follows Window"), Palette.Contains(FDABBuilderCommands::PaletteName) && Palette[FDABBuilderCommands::PaletteName].IndexOfByKey(C.RoomVolume) == Palette[FDABBuilderCommands::PaletteName].IndexOfByKey(C.Window) + 1);
	TestTrue(TEXT("Select comes first"), Palette.Contains(FDABBuilderCommands::PaletteName) && Palette[FDABBuilderCommands::PaletteName][0] == C.Select);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBuilderSelectMode, "DABTool.Builder.SelectAndEscEndToolsAndTheGizmoStays", DBT::Flags)
bool FDABBuilderSelectMode::RunTest(const FString& Parameters)
{
	UWorld* World = DBT::NewMap();
	FEditorModeTools& Modes = GLevelEditorModeTools();
	if (!TestTrue(TEXT("the level editor hosts editor modes"), Modes.HasToolkitHost()))
	{
		return false;
	}
	Modes.ActivateMode(UDABBuilderMode::ModeId);
	ON_SCOPE_EXIT
	{
		GEditor->SelectNone(true, true);
		Modes.DeactivateMode(UDABBuilderMode::ModeId);
		Modes.ActivateDefaultMode();
	};
	UDABBuilderMode* Mode = Cast<UDABBuilderMode>(Modes.GetActiveScriptableMode(UDABBuilderMode::ModeId));
	if (!TestNotNull(TEXT("DAB Builder is active"), Mode))
	{
		return false;
	}
	TestFalse(TEXT("it replaces the default mode"), Modes.IsModeActive(FBuiltinEditorModes::EM_Default));
	// With DAB Builder the only active mode, the level editor asks it whether to draw its gizmo and box select.
	TestFalse(TEXT("DAB allows ITF viewport interactions"), Modes.RequiresLegacyViewportInteractions());
	TestNotNull(TEXT("DAB receives editor TRS transactions"), Cast<IGizmoEdModeInterface>(Mode));
	TestTrue(TEXT("the level editor draws its transform gizmo"), Modes.UsesTransformWidget());
	TestTrue(TEXT("the gizmo moves"), Modes.UsesTransformWidget(UE::Widget::WM_Translate));
	TestTrue(TEXT("box selection works"), Modes.AllowsViewportDragTool());

	UInteractiveToolManager* Tools = Mode->GetToolManager();
	UInputRouter* Router = Mode->GetInteractiveToolsContext()->InputRouter;
	TestTrue(TEXT("no tool at first: Select is lit"), Mode->IsSelectModeActive());
	Tools->SelectActiveToolType(EToolSide::Left, UDABBuilderMode::ColumnToolName);
	TestTrue(TEXT("Column starts"), Tools->ActivateTool(EToolSide::Left));
	TestFalse(TEXT("Select is off while Column runs"), Mode->IsSelectModeActive());
	Mode->SelectMode();
	TestFalse(TEXT("Select ends Column"), Tools->HasActiveTool(EToolSide::Left));
	TestTrue(TEXT("and is lit"), Mode->IsSelectModeActive());

	Tools->SelectActiveToolType(EToolSide::Left, UDABBuilderMode::ChainToolName);
	Tools->ActivateTool(EToolSide::Left);
	DBT::PressAndRelease(Router, EKeys::SpaceBar);
	Tools->Tick(0.016f);
	TestEqual(TEXT("another key leaves the tool alone"), Tools->GetActiveToolName(EToolSide::Left), UDABBuilderMode::ChainToolName);
	DBT::PressAndRelease(Router, EKeys::Escape);
	TestEqual(TEXT("Esc: the tool runs until its next tick"), Tools->GetActiveToolName(EToolSide::Left), UDABBuilderMode::ChainToolName);
	Tools->Tick(0.016f);
	TestFalse(TEXT("Esc ends Chain"), Tools->HasActiveTool(EToolSide::Left));

	// The opening gizmo belongs to selecting: Select leaves it on; a tool replaces it and it returns when Esc ends the tool.
	ADABWall* Wall = DBT::Wall500(World);
	Wall->SetInsertionPreset(TEXT("Window"));
	GEditor->SelectNone(false, true);
	GEditor->SelectActor(Wall, true, true);
	Mode->UpdateOpeningTool();
	TestEqual(TEXT("one wall with a window selected: the opening gizmo"), Tools->GetActiveToolName(EToolSide::Left), UDABBuilderMode::OpeningToolName);
	const UDABOpeningTool* Opening = Cast<UDABOpeningTool>(Tools->GetActiveTool(EToolSide::Left));
	TestTrue(TEXT("the gizmo tool has its gizmo"), Opening && Opening->GetGizmo() != nullptr);
	TestTrue(TEXT("Select stays lit with the gizmo"), Mode->IsSelectModeActive());
	Mode->SelectMode();
	TestEqual(TEXT("Select keeps the gizmo"), Tools->GetActiveToolName(EToolSide::Left), UDABBuilderMode::OpeningToolName);
	Tools->SelectActiveToolType(EToolSide::Left, UDABBuilderMode::DoorToolName);
	Tools->ActivateTool(EToolSide::Left);
	TestEqual(TEXT("Door replaces the gizmo"), Tools->GetActiveToolName(EToolSide::Left), UDABBuilderMode::DoorToolName);
	DBT::PressAndRelease(Router, EKeys::Escape);
	Tools->Tick(0.016f);
	TestFalse(TEXT("Esc ends Door"), Tools->HasActiveTool(EToolSide::Left));
	Mode->ModeTick(0.016f);
	TestEqual(TEXT("the gizmo is back on the mode's next tick"), Tools->GetActiveToolName(EToolSide::Left), UDABBuilderMode::OpeningToolName);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBuilderManual, "DABTool.Builder.HelpOpensTheManualInTheEditorsLanguage", DBT::Flags)
bool FDABBuilderManual::RunTest(const FString& Parameters)
{
	const FString Russian = DABManual::GetManualPath(TEXT("ru"));
	const FString English = DABManual::GetManualPath(TEXT("en"));
	TestTrue(TEXT("Russian editor: the Russian manual"), Russian.EndsWith(TEXT("/Docs/DABTool_Manual_RU.pdf")));
	TestTrue(TEXT("English editor: the English manual"), English.EndsWith(TEXT("/Docs/DABTool_Manual_EN.pdf")));
	TestEqual(TEXT("any other language: English"), DABManual::GetManualPath(TEXT("de")), English);
	TestEqual(TEXT("case does not matter"), DABManual::GetManualPath(TEXT("RU")), Russian);
	TestTrue(TEXT("the Russian PDF ships with the plugin"), FPaths::FileExists(Russian));
	TestTrue(TEXT("the English PDF ships with the plugin"), FPaths::FileExists(English));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBuilderModeRegistered, "DABTool.Builder.ModeIsRegistered", DBT::Flags)
bool FDABBuilderModeRegistered::RunTest(const FString& Parameters)
{
	UAssetEditorSubsystem* Editors = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
	FEditorModeInfo Info;
	if (!TestTrue(TEXT("DAB Builder is a known editor mode"), Editors && Editors->FindEditorModeInfo(UDABBuilderMode::ModeId, Info)))
	{
		return false;
	}
	TestEqual(TEXT("name"), Info.Name.ToString(), FString(TEXT("DAB Builder")));
	TestTrue(TEXT("shown in the Modes list"), Info.IsVisible());
	TestEqual(TEXT("icon style"), Info.IconBrush.GetStyleSetName(), FDABToolStyle::GetStyleSetName());
	TestEqual(TEXT("icon"), Info.IconBrush.GetStyleName(), FName(TEXT("DABTool.Mode")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBuilderPlacement, "DABTool.Builder.ColumnPlacementSnapsPicksAndUndoes", DBT::Flags)
bool FDABBuilderPlacement::RunTest(const FString& Parameters)
{
	UWorld* World = DBT::NewMap();
	const DBT::FGridOn Grid;
	const float G = GEditor->GetGridSize();
	ADABColumn* Placed = DABBuildActions::PlaceColumn(World, FVector(123.4, 456.7, 0.0));
	if (!TestNotNull(TEXT("placed"), Placed))
	{
		return false;
	}
	TestEqual(TEXT("snapped to the editor grid"), Placed->GetActorLocation(), FVector(FMath::GridSnap(123.4, double(G)), FMath::GridSnap(456.7, double(G)), 0.0), 1e-3f);

	const FVector At = Placed->GetActorLocation();
	TestTrue(TEXT("a ray from above hits it"), DABBuildActions::FindColumnUnder(World, FRay(At + FVector(5.0, 5.0, 1000.0), FVector(0.0, 0.0, -1.0))) == Placed);
	TestNull(TEXT("a ray beside it misses"), DABBuildActions::FindColumnUnder(World, FRay(At + FVector(40.0, 0.0, 1000.0), FVector(0.0, 0.0, -1.0))));
	FVector Ground;
	TestTrue(TEXT("an empty level's ground is the plane z 0"), DABBuildActions::RayToGround(World, FRay(FVector(70.0, 80.0, 500.0), FVector(0.0, 0.0, -1.0)), Ground));
	TestEqual(TEXT("ground point"), Ground, FVector(70.0, 80.0, 0.0), 1e-3f);

	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestFalse(TEXT("undo: the pillar is gone from the level"), World->GetCurrentLevel()->Actors.Contains(Placed));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBuilderTRS, "DABTool.Builder.EditorTRSShiftDragAndUndo", DBT::Flags)
bool FDABBuilderTRS::RunTest(const FString& Parameters)
{
	UWorld* World = DBT::NewMap();
	const DBT::FModeOn On;
	FEditorModeTools& Modes = GLevelEditorModeTools();
	if (!TestNotNull(TEXT("DAB Builder"), On.Mode) || !TestFalse(TEXT("no legacy requirement"), Modes.RequiresLegacyViewportInteractions()))
	{
		return false;
	}
	if (!UEditorInteractiveGizmoManager::UsesNewTRSGizmos())
	{
		AddInfo(TEXT("Classic controls selected by the user. Skipping the TRS viewport exercise."));
		return true;
	}
	FEditorViewportClient* Previous = Modes.GetFocusedViewportClient();
	FEditorViewportClient* Client = Previous;
	if (!Client && !GEditor->GetLevelViewportClients().IsEmpty())
	{
		Client = GEditor->GetLevelViewportClients()[0];
	}
	FSceneViewport* View = Client && Client->Viewport ? Client->Viewport->AsSceneViewport() : nullptr;
	if (!TestNotNull(TEXT("level scene viewport"), View)) { return false; }
	if (!Previous) { Modes.ReceivedFocus(Client, View); }
	const UE::Widget::EWidgetMode OriginalMode = Modes.GetWidgetMode();
	const FVector Eye = Client->GetViewLocation();
	const FVector Aim = Client->GetLookAtLocation();
	ON_SCOPE_EXIT
	{
		Client->SetViewLocation(Eye);
		Client->SetLookAtLocation(Aim);
		Modes.SetWidgetMode(OriginalMode);
		if (!Previous) { Modes.LostFocus(Client, View); }
	};
	Modes.SetWidgetMode(UE::Widget::WM_Translate);
	ADABColumn* Source = DBT::Column(World, 0, 0);
	DBT::SelectOnly({ Source });
	UModeManagerInteractiveToolsContext* Context = Modes.GetInteractiveToolsContext();
	Modes.Tick(Client, 0.016f);
	TestTrue(TEXT("editor gizmos remain enabled"), UEditorInteractiveGizmoManager::AreEditorGizmosAllowed(&Modes));
	UTransformGizmo* Gizmo = UE::EditorTransformGizmoUtil::FindDefaultTransformGizmo(Context->ToolManager);
	UEditorTransformProxy* Proxy = Gizmo ? Cast<UEditorTransformProxy>(Gizmo->ActiveTarget) : nullptr;
	if (!TestNotNull(TEXT("editor TRS proxy"), Proxy)) { return false; }

	if (UEditorInteractiveGizmoManager::GetTransformGizmoVersion() == 2)
	{
		TestTrue(TEXT("UE 5.8 TRS gizmo is active"), Gizmo->IsA<UEditorTRSGizmo>());
	}
	AddInfo(FString::Printf(TEXT("DAB editor gizmo: %s, viewport ITF: %d"), *Gizmo->GetClass()->GetName(), Modes.UsesViewportITF()));

	// Use the editor's actual state target, proxy and viewport. No StartTracking callbacks.
	const FKeyEvent Shift(EKeys::LeftShift, FModifierKeysState(), 0, false, 0, 0);
	View->OnKeyDown(View->GetCachedGeometry(), Shift);
	ON_SCOPE_EXIT { View->OnKeyUp(View->GetCachedGeometry(), Shift); };
	IGizmoStateTarget* Target = Modes.GetGizmoStateTarget();
	// A keyboard nudge starts a transaction without pointer capture. Cancel rolls it back.
	Target->BeginUpdate();
	Proxy->InputTranslateDelta(FVector(10, 0, 0), EAxisList::X);
	TestFalse(TEXT("Shift + arrow does not copy"), On.Mode->IsCopyDragActive());
	TestEqual(TEXT("nudge moved the source"), Source->GetActorLocation(), FVector(10, 0, 0), 1.e-3f);
	Target->CancelUpdate();
	Modes.EndTracking(Client, View);
	TestEqual(TEXT("canceled nudge"), Source->GetActorLocation(), FVector::ZeroVector, 1.e-3f);

	// Stand in for a captured pointer without requiring real screen coordinates.
	TGuardValue<bool> PointerInteraction(Gizmo->bInInteraction, true);
	Target->BeginUpdate();
	Proxy->InputTranslateDelta(FVector(200, 0, 0), EAxisList::X);
	TestTrue(TEXT("ITF started copy drag"), On.Mode->IsCopyDragActive());
	// TRS follows the selection after delivering each delta to the viewport.
	Client->SetViewLocation(Eye + FVector(200, 0, 0));
	Client->SetLookAtLocation(Aim + FVector(200, 0, 0));
	On.Mode->ModeTick(0.016f);
	TestEqual(TEXT("TRS keeps the camera still"), Client->GetViewLocation(), Eye, 1.e-3f);
	TestEqual(TEXT("TRS keeps the orbit target"), Client->GetLookAtLocation(), Aim, 1.e-3f);
	Proxy->InputTranslateDelta(FVector(100, 0, 0), EAxisList::X);
	Client->SetViewLocation(Eye + FVector(100, 0, 0));
	Target->EndUpdate();
	Modes.EndTracking(Client, View);
	TestFalse(TEXT("copy finished"), On.Mode->IsCopyDragActive());
	TestEqual(TEXT("last camera movement undone on release"), Client->GetViewLocation(), Eye, 1.e-3f);
	TestEqual(TEXT("one copy across two deltas"), DBT::CountColumns(World), 2);
	TestEqual(TEXT("one connecting wall"), DBT::CountWalls(World), 1);
	TestEqual(TEXT("source did not move"), Source->GetActorLocation(), FVector::ZeroVector, 1.e-3f);
	const TArray<ADABColumn*> Selected = DABBuildActions::GetSelectedColumns();
	if (TestEqual(TEXT("one selected pillar"), Selected.Num(), 1))
	{
		TestEqual(TEXT("both deltas went to the copy"), Selected[0]->GetActorLocation(), FVector(300, 0, 0), 1.e-3f);
	}
	TestTrue(TEXT("undo the TRS gesture"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo removes the copy"), DBT::CountColumns(World), 1);
	TestEqual(TEXT("undo removes its wall"), DBT::CountWalls(World), 0);

	DBT::SelectOnly({ Source });
	Target->BeginUpdate();
	Proxy->InputTranslateDelta(FVector(200, 0, 0), EAxisList::X);
	TestTrue(TEXT("new Shift drag after undo"), On.Mode->IsCopyDragActive());
	Target->CancelUpdate();
	Modes.EndTracking(Client, View);
	TestFalse(TEXT("Escape ends the copy drag"), On.Mode->IsCopyDragActive());
	TestEqual(TEXT("Escape removes the copy"), DBT::CountColumns(World), 1);
	TestEqual(TEXT("Escape removes its wall"), DBT::CountWalls(World), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBuilderShiftCopy, "DABTool.Builder.ShiftDragCopiesAndLinksThePillar", DBT::Flags)
bool FDABBuilderShiftCopy::RunTest(const FString& Parameters)
{
	UWorld* World = DBT::NewMap();
	const DBT::FModeOn On;
	UDABBuilderMode* Mode = On.Mode;
	if (!TestNotNull(TEXT("DAB Builder is active"), Mode))
	{
		return false;
	}
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	ADABColumn* Source = DBT::OddColumn(World, FVector(100.0, 200.0, 0.0), 0.0);
	DBT::SelectOnly({ Source });

	// Without Shift, or rotating, a drag moves the pillar itself; its first movement decides for the whole drag.
	Mode->OnDragStarted();
	TestFalse(TEXT("no Shift: no copy"), Mode->OnDragDelta(false, true, FVector(10.0, 0.0, 0.0)));
	TestFalse(TEXT("Shift pressed later in the same drag: still no copy"), Mode->OnDragDelta(true, true, FVector(10.0, 0.0, 0.0)));
	Mode->OnDragEnded();
	Mode->OnDragStarted();
	TestFalse(TEXT("Shift while rotating: no copy"), Mode->OnDragDelta(true, false, FVector(10.0, 0.0, 0.0)));
	Mode->OnDragEnded();
	Source->SetLockLocation(true);
	Mode->OnDragStarted();
	TestFalse(TEXT("Shift on a locked pillar: no copy"), Mode->OnDragDelta(true, true, FVector(10.0, 0.0, 0.0)));
	Mode->OnDragEnded();
	Source->SetLockLocation(false);
	TestFalse(TEXT("Shift with no drag begun: no copy"), Mode->OnDragDelta(true, true, FVector(10.0, 0.0, 0.0)));
	TestEqual(TEXT("still one pillar"), DBT::CountColumns(World), 1);

	// Shift: a delta of zero decides nothing; the first movement copies, once. The level editor's move transaction
	// is open around the drag.
	GEditor->BeginTransaction(TEXT("DABTest"), FText::FromString(TEXT("Move Elements")), nullptr);
	Mode->OnDragStarted();
	TestFalse(TEXT("zero delta: nothing yet"), Mode->OnDragDelta(true, true, FVector::ZeroVector));
	TestTrue(TEXT("first movement with Shift: copies"), Mode->OnDragDelta(true, true, FVector(10.0, 0.0, 0.0)));
	TestTrue(TEXT("a copy drag"), Mode->IsCopyDragActive());
	TestFalse(TEXT("once per drag"), Mode->OnDragDelta(true, true, FVector(10.0, 0.0, 0.0)));
	TestEqual(TEXT("two pillars"), DBT::CountColumns(World), 2);
	const TArray<ADABColumn*> Selected = DABBuildActions::GetSelectedColumns();
	if (!TestTrue(TEXT("one pillar selected, not the source"), Selected.Num() == 1 && Selected[0] != Source))
	{
		GEditor->EndTransaction();
		return false;
	}
	ADABColumn* Copy = Selected[0];
	TestEqual(TEXT("only the copy is selected"), GEditor->GetSelectedActorCount(), 1);
	TestEqual(TEXT("copy: where the source stands"), Copy->GetActorLocation(), FVector(100.0, 200.0, 0.0), 1e-3f);
	TestEqual(TEXT("copy: width"), Copy->Width, 40.f);
	TestEqual(TEXT("copy: length"), Copy->Length, 50.f);
	TestEqual(TEXT("copy: height"), Copy->Height, 250.f);
	TestEqual(TEXT("copy: floor buffer"), Copy->FloorBuffer, 5.f);
	TestEqual(TEXT("copy: ceiling buffer"), Copy->CeilingBuffer, 15.f);
	TestTrue(TEXT("copy: material"), Copy->Material == Source->Material && Copy->Material != nullptr);
	TestTrue(TEXT("linked both ways"), Source->LinkedColumns.Contains(Copy) && Copy->LinkedColumns.Contains(Source));
	ADABWall* Wall = Builder->FindWall(Source, Copy);
	if (!TestNotNull(TEXT("a wall between them"), Wall))
	{
		GEditor->EndTransaction();
		return false;
	}
	TestFalse(TEXT("on the same spot the wall has no geometry yet"), Wall->ComputeLayout().bValid);
	// What the level editor does next: it moves the selection, the copy, by the drag.
	Copy->SetActorLocation(FVector(600.0, 200.0, 0.0));
	Copy->PostEditMove(true);
	Mode->OnDragEnded();
	GEditor->EndTransaction();
	TestFalse(TEXT("drag over"), Mode->IsCopyDragActive());
	const FDABWallLayout Layout = Wall->ComputeLayout();
	TestTrue(TEXT("moved apart: the wall has geometry"), Layout.bValid);
	TestEqual(TEXT("its visible span: 500 between centres less two half widths of 20"), Layout.VisibleEnd - Layout.VisibleStart, 460.0, 1e-3);
	TestEqual(TEXT("its height: 5 + 250 + 15"), Layout.Height, 270.0, 1e-3);

	// Again from the copy, which is selected now: the next wall continues from it.
	GEditor->BeginTransaction(TEXT("DABTest"), FText::FromString(TEXT("Move Elements")), nullptr);
	Mode->OnDragStarted();
	TestTrue(TEXT("second Shift drag: copies"), Mode->OnDragDelta(true, true, FVector(0.0, 10.0, 0.0)));
	const TArray<ADABColumn*> Next = DABBuildActions::GetSelectedColumns();
	ADABColumn* Third = Next.Num() == 1 ? Next[0] : nullptr;
	if (Third)
	{
		TestTrue(TEXT("the new copy is linked to the first copy only"), Third->LinkedColumns.Num() == 1 && Third->LinkedColumns[0] == Copy);
		Third->SetActorLocation(FVector(600.0, 700.0, 0.0));
		Third->PostEditMove(true);
	}
	Mode->OnDragEnded();
	GEditor->EndTransaction();
	if (!TestNotNull(TEXT("the second copy is selected"), Third))
	{
		return false;
	}
	TestEqual(TEXT("the source keeps one link"), Source->LinkedColumns.Num(), 1);
	TestEqual(TEXT("two walls"), DBT::CountWalls(World), 2);

	// One undo step per drag: the copy, its link and its wall go, and the selection goes back.
	TestTrue(TEXT("undo the second drag"), GEditor->UndoTransaction());
	TestFalse(TEXT("undo: the second copy is gone"), World->GetCurrentLevel()->Actors.Contains(Third));
	TestEqual(TEXT("undo: one wall"), DBT::CountWalls(World), 1);
	TestEqual(TEXT("undo: the first copy has one link again"), Copy->LinkedColumns.Num(), 1);
	TestTrue(TEXT("undo: the first copy is selected again"), Copy->IsSelected());
	TestTrue(TEXT("undo the first drag"), GEditor->UndoTransaction());
	TestFalse(TEXT("undo: the first copy is gone"), World->GetCurrentLevel()->Actors.Contains(Copy));
	TestEqual(TEXT("undo: no wall"), DBT::CountWalls(World), 0);
	TestEqual(TEXT("undo: the source has no link"), Source->LinkedColumns.Num(), 0);
	TestTrue(TEXT("undo: the source is selected again"), Source->IsSelected());

	// Several pillars: each copy is linked to its own source, with its turn.
	ADABColumn* Turned = World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FRotator(0.0, 30.0, 0.0), FVector(100.0, 1200.0, 0.0)));
	DBT::SelectOnly({ Source, Turned });
	Mode->OnDragStarted();
	TestTrue(TEXT("two pillars: copies"), Mode->OnDragDelta(true, true, FVector(10.0, 0.0, 0.0)));
	const TArray<ADABColumn*> Pair = DABBuildActions::GetSelectedColumns();
	TestEqual(TEXT("two copies selected"), Pair.Num(), 2);
	for (ADABColumn* Each : Pair)
	{
		const ADABColumn* Its = Each->LinkedColumns.Num() == 1 ? Each->LinkedColumns[0].Get() : nullptr;
		if (TestNotNull(TEXT("each copy has one link"), Its))
		{
			TestTrue(TEXT("to the source it stands on"), Its != Each && Its->GetActorLocation().Equals(Each->GetActorLocation(), 1e-3));
			TestEqual(TEXT("with that source's turn"), Each->GetActorRotation().Yaw, Its->GetActorRotation().Yaw, 1e-3);
		}
		// What the drag then does: carries the copies 300 along X, so each has a wall to its source.
		Each->SetActorLocation(Each->GetActorLocation() + FVector(300.0, 0.0, 0.0));
		Each->PostEditMove(true);
	}
	Mode->OnDragEnded();
	for (const ADABColumn* Each : Pair)
	{
		TestEqual(TEXT("carried away: still linked to its source"), Each->LinkedColumns.Num(), 1);
	}

	// Anything but pillars selected: an ordinary move.
	ADABWall* Other = DBT::Wall500(World);
	DBT::SelectOnly({ Source, Other });
	Mode->OnDragStarted();
	TestFalse(TEXT("a wall in the selection: no copy"), Mode->OnDragDelta(true, true, FVector(10.0, 0.0, 0.0)));
	Mode->OnDragEnded();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBuilderShiftCopyUp, "DABTool.Builder.ShiftDragStraightUpStacksWithoutALink", DBT::Flags)
bool FDABBuilderShiftCopyUp::RunTest(const FString& Parameters)
{
	UWorld* World = DBT::NewMap();
	const DBT::FModeOn On;
	UDABBuilderMode* Mode = On.Mode;
	if (!TestNotNull(TEXT("DAB Builder is active"), Mode))
	{
		return false;
	}
	ADABColumn* Source = DBT::OddColumn(World, FVector(100.0, 200.0, 0.0), 0.0);
	ADABColumn* Other = DBT::Column(World, 600.0, 200.0);
	UDABBuilderSubsystem::Get(World)->Link(Source, Other);
	DBT::SelectOnly({ Source });

	// Shift-drag straight up onto the source's top (5 + 250 + 15): the copy stacks, and is not linked to its source.
	GEditor->BeginTransaction(TEXT("DABTest"), FText::FromString(TEXT("Move Elements")), nullptr);
	Mode->OnDragStarted();
	TestTrue(TEXT("Shift drag up: copies"), Mode->OnDragDelta(true, true, FVector(0.0, 0.0, 10.0)));
	const TArray<ADABColumn*> Selected = DABBuildActions::GetSelectedColumns();
	ADABColumn* Copy = Selected.Num() == 1 ? Selected[0] : nullptr;
	if (Copy)
	{
		Copy->SetActorLocation(FVector(100.0, 200.0, 270.0));
		Copy->PostEditMove(true);
	}
	Mode->OnDragEnded();
	GEditor->EndTransaction();
	if (!TestNotNull(TEXT("the copy"), Copy))
	{
		return false;
	}
	TestEqual(TEXT("the copy stands on its source"), Copy->GetActorLocation(), FVector(100.0, 200.0, 270.0), 1e-3f);
	TestEqual(TEXT("the copy has no link"), Copy->LinkedColumns.Num(), 0);
	TestTrue(TEXT("the source keeps only its own link"), Source->LinkedColumns.Num() == 1 && Source->LinkedColumns[0] == Other);
	TestEqual(TEXT("one wall: the source's own"), DBT::CountWalls(World), 1);
	TestEqual(TEXT("no warnings"), DABBuildActions::CollectWarnings(World).Num(), 0);
	TestTrue(TEXT("one undo step"), GEditor->UndoTransaction());
	TestFalse(TEXT("undo: the copy is gone"), World->GetCurrentLevel()->Actors.Contains(Copy));
	TestEqual(TEXT("undo: the source's link stays"), Source->LinkedColumns.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBuilderShiftCopyCamera, "DABTool.Builder.ShiftDragCopyKeepsTheCameraStill", DBT::Flags)
bool FDABBuilderShiftCopyCamera::RunTest(const FString& Parameters)
{
	UWorld* World = DBT::NewMap();
	const DBT::FModeOn On;
	UDABBuilderMode* Mode = On.Mode;
	if (!TestNotNull(TEXT("DAB Builder is active"), Mode) || !TestTrue(TEXT("a level viewport"), GEditor->GetLevelViewportClients().Num() > 0))
	{
		return false;
	}
	FEditorViewportClient* Client = GEditor->GetLevelViewportClients()[0];
	const FVector Start = Client->GetViewLocation();
	const FVector Followed = Start + FVector(50.0, 0.0, 0.0);
	ON_SCOPE_EXIT { Client->SetViewLocation(Start); };
	DBT::SelectOnly({ DBT::Column(World, 0.0, 0.0) });

	// An ordinary move: the camera is the level editor's business.
	Mode->OnDragStarted();
	Mode->OnDragDelta(false, true, FVector(10.0, 0.0, 0.0));
	Mode->HoldCamera(Client);
	Client->SetViewLocation(Followed);
	GLevelEditorModeTools().UpdateInternalData();
	TestEqual(TEXT("ordinary move: the camera is left where the level editor put it"), Client->GetViewLocation(), Followed, 1e-3f);
	Mode->OnDragEnded();

	// A copy drag: the level editor moves the camera along with a Shift drag, then calls UpdateInternalData.
	Client->SetViewLocation(Start);
	Mode->OnDragStarted();
	TestTrue(TEXT("copies"), Mode->OnDragDelta(true, true, FVector(10.0, 0.0, 0.0)));
	Mode->HoldCamera(Client);
	Client->SetViewLocation(Followed);
	GLevelEditorModeTools().UpdateInternalData();
	TestEqual(TEXT("copy drag: the camera is put back"), Client->GetViewLocation(), Start, 1e-3f);
	Mode->OnDragEnded();
	Client->SetViewLocation(Followed);
	GLevelEditorModeTools().UpdateInternalData();
	TestEqual(TEXT("after the drag: left alone again"), Client->GetViewLocation(), Followed, 1e-3f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBuilderInsert, "DABTool.Builder.InsertPillarSplitsTheWall", DBT::Flags)
bool FDABBuilderInsert::RunTest(const FString& Parameters)
{
	UWorld* World = DBT::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	UMaterialInterface* Brick = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	ADABColumn* A = DBT::Column(World, 0, 0);
	ADABColumn* B = DBT::Column(World, 500, 0);
	Builder->Link(A, B);
	ADABWall* Wall = Builder->FindWall(A, B);
	if (!TestNotNull(TEXT("wall"), Wall))
	{
		return false;
	}
	Wall->Thickness = 30.f;
	Wall->Alignment = EDABWallAlignment::Outer;
	Wall->bFlipSides = true;
	Wall->OuterMaterial = Brick;
	Wall->SetInsertionPreset(TEXT("Door (example actor)"));
	AActor* Door = Wall->InsertionActor;
	TestNotNull(TEXT("the wall has a door actor"), Door);

	TestEqual(TEXT("nothing selected: nothing inserted"), DABBuildActions::InsertPillars(World, {}).Num(), 0);
	const TArray<ADABColumn*> New = DABBuildActions::InsertPillars(World, { Wall });
	if (!TestEqual(TEXT("one new pillar"), New.Num(), 1))
	{
		return false;
	}
	ADABColumn* C = New[0];
	TestEqual(TEXT("in the middle"), C->GetActorLocation(), FVector(250.0, 0.0, 0.0), 1e-3f);
	TestEqual(TEXT("turned along the wall"), C->GetActorRotation().Yaw, 0.0, 1e-3);
	TestTrue(TEXT("sized like pillar A"), C->Width == 30.f && C->Length == 30.f && C->Height == 300.f && C->FloorBuffer == 10.f && C->CeilingBuffer == 10.f);
	TestFalse(TEXT("the old wall is gone"), World->GetCurrentLevel()->Actors.Contains(Wall));
	TestFalse(TEXT("its door is gone"), World->GetCurrentLevel()->Actors.Contains(Door));
	TestNull(TEXT("A and B no longer linked"), Builder->FindWall(A, B));
	TestEqual(TEXT("two walls"), DBT::CountWalls(World), 2);
	ADABWall* Left = Builder->FindWall(A, C);
	ADABWall* Right = Builder->FindWall(C, B);
	if (TestTrue(TEXT("A - C and C - B"), Left && Right))
	{
		TestTrue(TEXT("still running A to B"), Left->ColumnA == A && Left->ColumnB == C && Right->ColumnA == C && Right->ColumnB == B);
		for (const ADABWall* Half : { Left, Right })
		{
			TestEqual(TEXT("half: thickness"), Half->Thickness, 30.f);
			TestTrue(TEXT("half: alignment, flip, material"), Half->Alignment == EDABWallAlignment::Outer && Half->bFlipSides && Half->OuterMaterial == Brick);
			TestFalse(TEXT("half: no door"), Half->bHasInsertion);
		}
	}
	TestTrue(TEXT("the new pillar is selected, alone"), C->IsSelected() && GEditor->GetSelectedActorCount() == 1);

	TestTrue(TEXT("one undo step"), GEditor->UndoTransaction());
	TestFalse(TEXT("undo: the pillar is gone"), World->GetCurrentLevel()->Actors.Contains(C));
	ADABWall* Back = Builder->FindWall(A, B);
	TestTrue(TEXT("undo: the wall is back with its door"), Back && Back->bHasInsertion && IsValid(Back->InsertionActor));
	TestEqual(TEXT("undo: one wall"), DBT::CountWalls(World), 1);
	TestTrue(TEXT("redo"), GEditor->RedoTransaction());
	TestTrue(TEXT("redo: the pillar again"), World->GetCurrentLevel()->Actors.Contains(C));
	TestTrue(TEXT("redo: the halves keep the thickness"), Builder->FindWall(A, C) && Builder->FindWall(A, C)->Thickness == 30.f);

	// Pillars of different heights and bases (0..320 and 100..520): the new one stands on the halfway line, 50..420.
	ADABColumn* Low = DBT::Column(World, 0, 1000);
	ADABColumn* High = World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FVector(500.0, 1000.0, 100.0)));
	High->Height = 400.f;
	High->RebuildMesh();
	Builder->Link(Low, High);
	const TArray<ADABColumn*> Mid = DABBuildActions::InsertPillars(World, { Builder->FindWall(Low, High) });
	if (TestEqual(TEXT("sloped: one pillar"), Mid.Num(), 1))
	{
		TestEqual(TEXT("sloped: its base halfway"), Mid[0]->GetActorLocation(), FVector(250.0, 1000.0, 50.0), 1e-3f);
		TestEqual(TEXT("sloped: its top halfway"), Mid[0]->GetFootprint().TopZ, 420.0, 1e-3);
		TestEqual(TEXT("sloped: so its height is 370 less the buffers"), Mid[0]->Height, 350.f);
	}

	// A wall at an angle: the pillar turns with it. Two walls at once: one undo step.
	ADABColumn* P = DBT::Column(World, 2000, 0);
	ADABColumn* Q = DBT::Column(World, 2300, 400);
	ADABColumn* R = DBT::Column(World, 2300, 1000);
	Builder->Link(P, Q);
	Builder->Link(Q, R);
	const TArray<ADABColumn*> Two = DABBuildActions::InsertPillars(World, { Builder->FindWall(P, Q), Builder->FindWall(Q, R) });
	if (TestEqual(TEXT("two walls: two pillars"), Two.Num(), 2))
	{
		TestEqual(TEXT("angled: in the middle"), Two[0]->GetActorLocation(), FVector(2150.0, 200.0, 0.0), 1e-3f);
		TestEqual(TEXT("angled: turned along it, atan(400 / 300)"), Two[0]->GetActorRotation().Yaw, 53.130102, 1e-4);
		TestEqual(TEXT("two walls: Q now meets the two new pillars"), Builder->GetWallsOf(Q).Num(), 2);
	}
	TestTrue(TEXT("two walls: one undo step"), GEditor->UndoTransaction() && Builder->FindWall(P, Q) && Builder->FindWall(Q, R));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBuilderStack, "DABTool.Builder.ColumnStacksOnThePillarUnderTheCursor", DBT::Flags)
bool FDABBuilderStack::RunTest(const FString& Parameters)
{
	UWorld* World = DBT::NewMap();
	const DBT::FGridOn Grid;
	const double G = GEditor->GetGridSize();
	UMaterialInterface* Brick = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	// Turned, resized and off the grid on purpose: a stacked pillar copies the one below and is centred, never snapped.
	ADABColumn* Lower = World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FRotator(0.0, 30.0, 0.0), FVector(203.0, 297.0, 0.0)));
	Lower->Width = 40.f;
	Lower->Length = 50.f;
	Lower->Height = 250.f;
	Lower->FloorBuffer = 5.f;
	Lower->CeilingBuffer = 15.f;
	Lower->Material = Brick;
	Lower->RebuildMesh();

	FDABPlacement Placement;
	TestTrue(TEXT("a ray down onto the pillar"), DABBuildActions::FindPlacement(World, DBT::Down(210.0, 290.0), Placement));
	TestTrue(TEXT("stacks on that pillar"), Placement.StackOn.Get() == Lower);
	TestEqual(TEXT("centred on its top (5 + 250 + 15)"), Placement.Location, FVector(203.0, 297.0, 270.0), 1e-3f);
	ADABColumn* Upper = DABBuildActions::PlaceColumn(World, Placement);
	if (!TestNotNull(TEXT("placed"), Upper))
	{
		return false;
	}
	TestEqual(TEXT("upper: there"), Upper->GetActorLocation(), FVector(203.0, 297.0, 270.0), 1e-3f);
	TestEqual(TEXT("upper: the same turn"), Upper->GetActorRotation().Yaw, 30.0, 1e-3);
	TestEqual(TEXT("upper: width"), Upper->Width, 40.f);
	TestEqual(TEXT("upper: length"), Upper->Length, 50.f);
	TestEqual(TEXT("upper: height"), Upper->Height, 250.f);
	TestEqual(TEXT("upper: floor buffer"), Upper->FloorBuffer, 5.f);
	TestEqual(TEXT("upper: ceiling buffer"), Upper->CeilingBuffer, 15.f);
	TestTrue(TEXT("upper: material"), Upper->Material == Brick);
	// Built at that size from the start: the spawn is deferred, so the project's 30 x 30 x 320 never shows.
	const UE::Geometry::FAxisAlignedBox3d Bounds = Upper->Mesh->GetDynamicMesh()->GetMeshRef().GetBounds();
	TestEqual(TEXT("upper mesh: min corner"), FVector(Bounds.Min), FVector(-20.0, -25.0, 0.0), 1e-3f);
	TestEqual(TEXT("upper mesh: max corner"), FVector(Bounds.Max), FVector(20.0, 25.0, 270.0), 1e-3f);

	TestTrue(TEXT("again: a ray down"), DABBuildActions::FindPlacement(World, DBT::Down(203.0, 297.0), Placement));
	TestTrue(TEXT("again: on the nearer, upper pillar"), Placement.StackOn.Get() == Upper);
	TestEqual(TEXT("again: on its top"), Placement.Location, FVector(203.0, 297.0, 540.0), 1e-3f);
	TestTrue(TEXT("side: a ray at the lower pillar's side"), DABBuildActions::FindPlacement(World, FRay(FVector(-500.0, 297.0, 100.0), FVector(1.0, 0.0, 0.0)), Placement));
	TestTrue(TEXT("side: stacks on it too"), Placement.StackOn.Get() == Lower);
	TestEqual(TEXT("side: on its top"), Placement.Location, FVector(203.0, 297.0, 270.0), 1e-3f);
	TestTrue(TEXT("beside: the ground"), DABBuildActions::FindPlacement(World, DBT::Down(123.4, 456.7), Placement));
	TestNull(TEXT("beside: no pillar"), Placement.StackOn.Get());
	TestEqual(TEXT("beside: snapped"), Placement.Location, FVector(FMath::GridSnap(123.4, G), FMath::GridSnap(456.7, G), 0.0), 1e-3f);

	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestFalse(TEXT("undo: the stacked pillar is gone"), World->GetCurrentLevel()->Actors.Contains(Upper));
	TestTrue(TEXT("redo"), GEditor->RedoTransaction());
	TestTrue(TEXT("redo: it is back"), World->GetCurrentLevel()->Actors.Contains(Upper));
	TestEqual(TEXT("redo: still the lower pillar's width"), Upper->Width, 40.f);
	TestEqual(TEXT("redo: still its height"), Upper->Height, 250.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBuilderSurfaces, "DABTool.Builder.ColumnStandsOnTopsAndPassesSides", DBT::Flags)
bool FDABBuilderSurfaces::RunTest(const FString& Parameters)
{
	UWorld* World = DBT::NewMap();
	const DBT::FGridOn Grid;
	const double G = GEditor->GetGridSize();

	// A 200 x 200 x 100 platform: x 900..1100, y -100..100, top at z 100.
	DBT::Block(World, FVector(1000.0, 0.0, 50.0), FVector(200.0, 200.0, 100.0));
	FDABPlacement Placement;
	TestTrue(TEXT("platform: a ray down"), DABBuildActions::FindPlacement(World, DBT::Down(1013.0, 7.0), Placement));
	TestNull(TEXT("platform: no pillar"), Placement.StackOn.Get());
	TestEqual(TEXT("platform: on its top, snapped"), Placement.Location, FVector(FMath::GridSnap(1013.0, G), FMath::GridSnap(7.0, G), 100.0), 1e-2f);
	// Its side is struck at x 900, z 30: the ray goes on through and reaches the plane z 0 at x 1200.
	FVector Ground;
	TestTrue(TEXT("platform side: a slanting ray"), DABBuildActions::RayToGround(World, FRay(FVector(700.0, 0.0, 50.0), FVector(1.0, 0.0, -0.1)), Ground));
	TestEqual(TEXT("platform side: passed through to the ground beyond"), Ground, FVector(1200.0, 0.0, 0.0), 1e-2f);

	// A wall between pillars at x 0 and 500 is 20 thick (y -10..10) and spans their full height, z 0..320.
	DBT::Wall500(World);
	TestTrue(TEXT("wall top: a ray down"), DABBuildActions::RayToGround(World, DBT::Down(250.0, 3.0), Ground));
	TestEqual(TEXT("wall top: hit"), Ground, FVector(250.0, 3.0, 320.0), 1e-2f);
	TestTrue(TEXT("wall top: a placement"), DABBuildActions::FindPlacement(World, DBT::Down(253.0, 3.0), Placement));
	TestEqual(TEXT("wall top: on it, snapped"), Placement.Location, FVector(FMath::GridSnap(253.0, G), FMath::GridSnap(3.0, G), 320.0), 1e-2f);
	// Its face is struck at y -10, z 42: through the wall to the plane z 0 at y 200.
	TestTrue(TEXT("wall face: a slanting ray"), DABBuildActions::RayToGround(World, FRay(FVector(250.0, -300.0, 100.0), FVector(0.0, 1.0, -0.2)), Ground));
	TestEqual(TEXT("wall face: passed through to the ground beyond"), Ground, FVector(250.0, 200.0, 0.0), 1e-2f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBuilderChain, "DABTool.Builder.FourClicksAndTheFirstPillarCloseARoom", DBT::Flags)
bool FDABBuilderChain::RunTest(const FString& Parameters)
{
	UWorld* World = DBT::NewMap();
	FDABChainBuilder Chain;
	using R = FDABChainBuilder::EResult;
	TestTrue(TEXT("click 1 starts"), Chain.Click(World, FVector(0, 0, 0), nullptr) == R::Started);
	TestTrue(TEXT("click 2 extends"), Chain.Click(World, FVector(500, 0, 0), nullptr) == R::Extended);
	TestTrue(TEXT("click 3 extends"), Chain.Click(World, FVector(500, 400, 0), nullptr) == R::Extended);
	TestTrue(TEXT("click 4 extends"), Chain.Click(World, FVector(0, 400, 0), nullptr) == R::Extended);
	TestEqual(TEXT("four pillars, three walls"), DBT::CountWalls(World), 3);
	ADABColumn* First = Chain.First.Get();
	TestTrue(TEXT("clicking the last pillar again does nothing"), Chain.Click(World, FVector::ZeroVector, Chain.Last.Get()) == R::Ignored);
	TestTrue(TEXT("clicking the first pillar closes the room"), Chain.Click(World, FVector::ZeroVector, First) == R::Closed);
	TestFalse(TEXT("the chain is over"), Chain.IsActive());
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	TestEqual(TEXT("four walls"), DBT::CountWalls(World), 4);
	TestEqual(TEXT("one room"), Builder->GetRoomCount(), 1);
	TestEqual(TEXT("one room"), Builder->GetRoomCount(), 1);

	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo: the closing wall is gone (one click, one step)"), DBT::CountWalls(World), 3);
	TestEqual(TEXT("undo: no room"), Builder->GetRoomCount(), 0);

	// Two pillars are not a room: clicking the first one again does nothing and the chain goes on from the second.
	FDABChainBuilder Short;
	Short.Click(World, FVector(2000, 0, 0), nullptr);
	Short.Click(World, FVector(2500, 0, 0), nullptr);
	TestTrue(TEXT("two pillars: the first one does not close"), Short.Click(World, FVector::ZeroVector, Short.First.Get()) == R::Ignored);
	TestTrue(TEXT("two pillars: the chain goes on"), Short.IsActive() && Short.Pillars == 2);
	TestEqual(TEXT("two pillars: still one wall between them (three from before)"), DBT::CountWalls(World), 3 + 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBuilderLinks, "DABTool.Builder.LinkInOrderAndUnlinkAmong", DBT::Flags)
bool FDABBuilderLinks::RunTest(const FString& Parameters)
{
	UWorld* World = DBT::NewMap();
	const TArray<ADABColumn*> P = { DBT::Column(World, 0, 0), DBT::Column(World, 400, 0), DBT::Column(World, 400, 300) };
	TestEqual(TEXT("link in order: two new walls"), DABBuildActions::LinkInOrder(World, P), 2);
	TestEqual(TEXT("two walls"), DBT::CountWalls(World), 2);
	TestTrue(TEXT("A-B and B-C, not A-C"), UDABBuilderSubsystem::Get(World)->FindWall(P[0], P[1]) && UDABBuilderSubsystem::Get(World)->FindWall(P[1], P[2]) && !UDABBuilderSubsystem::Get(World)->FindWall(P[0], P[2]));
	TestEqual(TEXT("again: nothing new"), DABBuildActions::LinkInOrder(World, P), 0);
	TestEqual(TEXT("unlink among: both removed"), DABBuildActions::UnlinkAmong(World, P), 2);
	TestEqual(TEXT("no walls"), DBT::CountWalls(World), 0);
	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("undo: both back in one step"), DBT::CountWalls(World), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBuilderInsertion, "DABTool.Builder.DoorOrWindowWhereTheCursorIs", DBT::Flags)
bool FDABBuilderInsertion::RunTest(const FString& Parameters)
{
	UWorld* World = DBT::NewMap();
	ADABWall* Wall = DBT::Wall500(World);

	// A ray at the wall's Outer face (local -Y = world -Y) 100 cm towards pillar B from the middle.
	FVector Hit;
	ADABWall* Under = DABBuildActions::FindWallUnder(World, FRay(FVector(350.0, -500.0, 150.0), FVector(0.0, 1.0, 0.0)), Hit);
	TestTrue(TEXT("the ray finds the wall"), Under == Wall);
	TestEqual(TEXT("on its Outer face"), Hit, FVector(350.0, -10.0, 150.0), 1e-3f);
	TestEqual(TEXT("offset under the point"), DABBuildActions::HorizontalOffsetAt(Wall, Hit), 100.f, 1e-3f);

	TestTrue(TEXT("window placed"), DABBuildActions::PlaceInsertionAt(Wall, TEXT("Window"), Hit));
	TestEqual(TEXT("preset"), Wall->InsertionPreset, FName(TEXT("Window")));
	TestEqual(TEXT("offset"), Wall->InsertionHorizontalOffset, 100.f, 1e-3f);
	TestEqual(TEXT("sill from the preset"), Wall->InsertionVerticalOffset, 90.f);
	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	TestFalse(TEXT("undo: no opening"), Wall->bHasInsertion);

	// Pillars of different sizes: the visible span runs from A's face at x 15 to B's face at x 455, so its middle is
	// at x 235 and a click at x 350 is 115 cm from it. The opening must land under the cursor, not 100 cm off.
	ADABColumn* Small = DBT::Column(World, 0, 1000);
	ADABColumn* Big = DBT::Column(World, 500, 1000);
	Big->Width = 90.f;
	Big->Length = 90.f;
	Big->RebuildMesh();
	UDABBuilderSubsystem::Get(World)->Link(Small, Big);
	ADABWall* Uneven = UDABBuilderSubsystem::Get(World)->FindWall(Small, Big);
	FVector UnevenHit;
	TestTrue(TEXT("uneven: the ray finds the wall"), DABBuildActions::FindWallUnder(World, FRay(FVector(350.0, 500.0, 150.0), FVector(0.0, 1.0, 0.0)), UnevenHit) == Uneven);
	TestTrue(TEXT("uneven: window placed"), DABBuildActions::PlaceInsertionAt(Uneven, TEXT("Window"), UnevenHit));
	TestEqual(TEXT("uneven: offset from the middle of the visible span"), Uneven->InsertionHorizontalOffset, 115.f, 1e-3f);
	const FVector OpeningCentre = Uneven->GetActorTransform().TransformPositionNoScale(Uneven->GetOpening().GetCentre());
	TestEqual(TEXT("uneven: the opening is centred under the cursor"), OpeningCentre.X, 350.0, 1e-3);

	TestTrue(TEXT("window presets"), DABBuildActions::GetPresetNames(EDABInsertionKind::Window) == TArray<FName>({ TEXT("Window"), TEXT("Window (example actor)") }));
	TestEqual(TEXT("door presets"), DABBuildActions::GetPresetNames(EDABInsertionKind::Door).Num(), 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBuilderBatch, "DABTool.Builder.PanelActionsAreOneUndoStepEach", DBT::Flags)
bool FDABBuilderBatch::RunTest(const FString& Parameters)
{
	UWorld* World = DBT::NewMap();
	ADABColumn* A = DBT::Column(World, 0, 0);
	ADABColumn* B = DBT::Column(World, 500, 0);
	ADABColumn* C = DBT::Column(World, 500, 400);
	DABBuildActions::LinkInOrder(World, { A, B, C });
	const TArray<ADABWall*> Walls = UDABBuilderSubsystem::Get(World)->GetAllWalls();
	if (!TestEqual(TEXT("two walls"), Walls.Num(), 2))
	{
		return false;
	}

	// The step undo would take back next, by its title. A fresh wall also has thickness 20, so without this an undo
	// that took back the link instead of the thickness would still read "both 20".
	auto NextUndo = []()
	{
		const int32 Index = GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount() - 1;
		const FTransaction* Transaction = Index >= 0 ? GEditor->Trans->GetTransaction(Index) : nullptr;
		return Transaction ? Transaction->GetTitle().ToString() : FString();
	};
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);

	DABBuildActions::FlipWalls(Walls);
	TestTrue(TEXT("flip: both"), Walls[0]->bFlipSides && Walls[1]->bFlipSides);
	TestEqual(TEXT("flip: its own undo step"), NextUndo(), FString(TEXT("DAB: Flip walls")));
	GEditor->UndoTransaction();
	TestTrue(TEXT("undo flip: both back in one step"), !Walls[0]->bFlipSides && !Walls[1]->bFlipSides);
	TestEqual(TEXT("undo flip: the walls stay"), Builder->GetAllWalls().Num(), 2);

	DABBuildActions::SetWallThickness(Walls, 30.f);
	TestTrue(TEXT("thickness: both 30"), Walls[0]->Thickness == 30.f && Walls[1]->Thickness == 30.f);
	TestEqual(TEXT("thickness: its own undo step"), NextUndo(), FString(TEXT("DAB: Set wall thickness")));
	GEditor->UndoTransaction();
	TestTrue(TEXT("undo thickness: both 20"), Walls[0]->Thickness == 20.f && Walls[1]->Thickness == 20.f);
	TestEqual(TEXT("undo thickness: the walls stay"), Builder->GetAllWalls().Num(), 2);

	DABBuildActions::ApplyInsertionPreset(Walls, TEXT("Door"));
	TestTrue(TEXT("preset: both doors"), Walls[0]->bHasInsertion && Walls[1]->bHasInsertion && Walls[0]->InsertionPreset == FName(TEXT("Door")));
	TestEqual(TEXT("preset: its own undo step"), NextUndo(), FString(TEXT("DAB: Set door or window")));
	GEditor->UndoTransaction();
	TestTrue(TEXT("undo preset: neither"), !Walls[0]->bHasInsertion && !Walls[1]->bHasInsertion);
	TestEqual(TEXT("undo preset: the walls stay"), Builder->GetAllWalls().Num(), 2);

	const int32 Before = GEditor->Trans->GetQueueLength();
	DABBuildActions::FlipWalls({});
	TestEqual(TEXT("nothing selected: no undo step"), GEditor->Trans->GetQueueLength(), Before);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBuilderWarnings, "DABTool.Builder.WarningsSummaryAndThePanel", DBT::Flags)
bool FDABBuilderWarnings::RunTest(const FString& Parameters)
{
	UWorld* World = DBT::NewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	// A closed room with a window, plus a too-thick wall elsewhere, plus two crossing links.
	const TArray<ADABColumn*> Room = { DBT::Column(World, 0, 0), DBT::Column(World, 500, 0), DBT::Column(World, 500, 400), DBT::Column(World, 0, 400) };
	DABBuildActions::LinkInOrder(World, { Room[0], Room[1], Room[2], Room[3], Room[0] });
	Builder->FindWall(Room[0], Room[1])->SetInsertionPreset(TEXT("Window"));
	ADABColumn* T1 = DBT::Column(World, 1000, 0);
	ADABColumn* T2 = DBT::Column(World, 1500, 0);
	Builder->Link(T1, T2);
	ADABWall* Thick = Builder->FindWall(T1, T2);
	DABBuildActions::SetWallThickness({ Thick }, 40.f);
	const TArray<ADABColumn*> X = { DBT::Column(World, 2000, 0), DBT::Column(World, 2400, 400), DBT::Column(World, 2400, 0), DBT::Column(World, 2000, 400) };
	Builder->Link(X[0], X[1]);
	Builder->Link(X[2], X[3]);

	const TArray<FDABWarning> Warnings = DABBuildActions::CollectWarnings(World);
	TestTrue(TEXT("the crossing is a level warning (no actor)"), Warnings.ContainsByPredicate([](const FDABWarning& W) { return !W.Actor.IsValid() && W.Message.Contains(TEXT("cross")); }));
	TestTrue(TEXT("the thick wall's warnings name it"), Warnings.ContainsByPredicate([Thick](const FDABWarning& W) { return W.Actor.Get() == Thick && W.Message.StartsWith(Thick->GetActorLabel()); }));

	const FDABLevelSummary Summary = DABBuildActions::Summarize(World);
	TestEqual(TEXT("pillars"), Summary.Columns, 10);
	TestEqual(TEXT("walls"), Summary.Walls, 7);
	TestEqual(TEXT("rooms"), Summary.Rooms, 1);
	TestEqual(TEXT("doors and windows"), Summary.Openings, 1);

	const TSharedRef<SDABBuilderPanel> Panel = SNew(SDABBuilderPanel).World(World);
	Panel->RefreshNow();
	TestEqual(TEXT("the panel lists every warning"), Panel->GetWarningCount(), Warnings.Num());
	TestEqual(TEXT("the panel's summary"), Panel->GetSummaryText().ToString(), FString(TEXT("10 pillars, 7 walls, 1 room, 1 door or window")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABBuilderOpening, "DABTool.Builder.OpeningGizmoMovesAlongTheWallAndClamps", DBT::Flags)
bool FDABBuilderOpening::RunTest(const FString& Parameters)
{
	UWorld* World = DBT::NewMap();
	ADABWall* Wall = DBT::Wall500(World);
	Wall->SetInsertionPreset(TEXT("Window"));

	FToolBuilderState State;
	State.World = World;
	State.SelectedActors = { Wall };
	TestTrue(TEXT("the gizmo starts for one wall with an opening"), UDABOpeningToolBuilder::FindTarget(State) == Wall);
	ADABWall* Plain = DBT::Wall500(World);
	State.SelectedActors = { Plain };
	TestNull(TEXT("not for a wall without one"), UDABOpeningToolBuilder::FindTarget(State));
	State.SelectedActors = { Wall, Plain };
	TestNull(TEXT("not for two walls"), UDABOpeningToolBuilder::FindTarget(State));

	UDABOpeningTool* Tool = NewObject<UDABOpeningTool>();
	Tool->Wall = Wall;
	const FTransform Frame = Tool->GetOpeningFrame();
	TestEqual(TEXT("gizmo at the opening centre (10 + 90 + 60)"), Frame.GetLocation(), FVector(250.0, 0.0, 160.0), 1e-3f);
	TestTrue(TEXT("gizmo in the wall's frame"), Frame.GetRotation().Equals(Wall->GetActorQuat(), 1e-4));

	GEditor->BeginTransaction(TEXT("DABTest"), FText::FromString(TEXT("gizmo drag")), nullptr);
	Tool->MoveOpeningTo(FVector(350.0, 25.0, 200.0));
	GEditor->EndTransaction();
	TestEqual(TEXT("drag: offset along the wall"), Wall->InsertionHorizontalOffset, 100.f, 1e-3f);
	TestEqual(TEXT("drag: sill (200 - 10 - 60)"), Wall->InsertionVerticalOffset, 130.f, 1e-3f);
	Tool->MoveOpeningTo(FVector(5000.0, 0.0, 5000.0));
	TestEqual(TEXT("far drag: clamped along"), Wall->InsertionHorizontalOffset, 169.f, 1e-3f);
	TestEqual(TEXT("far drag: clamped up"), Wall->InsertionVerticalOffset, 175.f, 1e-3f);
	TestEqual(TEXT("the gizmo goes back to the clamped opening"), Tool->GetOpeningFrame().GetLocation(), FVector(250.0 + 169.0, 0.0, 10.0 + 175.0 + 60.0), 1e-3f);

	// A wall along +Y away from the origin: the drag must be turned into the wall's own frame, not read as is.
	ADABColumn* C = DBT::Column(World, 1000, 1000);
	ADABColumn* D = DBT::Column(World, 1000, 1500);
	UDABBuilderSubsystem::Get(World)->Link(C, D);
	ADABWall* Turned = UDABBuilderSubsystem::Get(World)->FindWall(C, D);
	Turned->SetInsertionPreset(TEXT("Window"));
	Tool->Wall = Turned;
	TestEqual(TEXT("turned wall: gizmo at the opening centre"), Tool->GetOpeningFrame().GetLocation(), FVector(1000.0, 1250.0, 160.0), 1e-3f);
	Tool->MoveOpeningTo(FVector(1000.0 + 25.0, 1250.0 + 100.0, 200.0));
	TestEqual(TEXT("turned wall: offset along the wall"), Turned->InsertionHorizontalOffset, 100.f, 1e-3f);
	TestEqual(TEXT("turned wall: sill"), Turned->InsertionVerticalOffset, 130.f, 1e-3f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
