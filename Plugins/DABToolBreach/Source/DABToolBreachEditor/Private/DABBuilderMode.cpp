#include "DABBuilderMode.h"

#include "DABBake.h"
#include "DABBuildActions.h"
#include "DABBuilderCommands.h"
#include "DABBuilderToolkit.h"
#include "DABToolStyle.h"
#include "BaseGizmos/TransformGizmoUtil.h"
#include "Components/PrimitiveComponent.h"
#include "DABBuilderSubsystem.h"
#include "DABColumn.h"
#include "DABRoomVolumes.h"
#include "DABWall.h"
#include "Editor.h"
#include "EditorViewportClient.h"
#include "EditorGizmos/EditorTransformGizmoUtil.h"
#include "EditorGizmos/TransformGizmo.h"
#include "EditorModeManager.h"
#include "Engine/Selection.h"
#include "InteractiveToolManager.h"
#include "Tools/DABBuilderTools.h"
#include "Tools/EdModeInteractiveToolsContext.h"

#define LOCTEXT_NAMESPACE "DABBuilderMode"

const FEditorModeID UDABBuilderMode::ModeId = TEXT("EM_DABBuilder");
const FString UDABBuilderMode::ColumnToolName = TEXT("DAB_Column");
const FString UDABBuilderMode::ChainToolName = TEXT("DAB_Chain");
const FString UDABBuilderMode::LinkToolName = TEXT("DAB_Link");
const FString UDABBuilderMode::UnlinkToolName = TEXT("DAB_Unlink");
const FString UDABBuilderMode::DoorToolName = TEXT("DAB_Door");
const FString UDABBuilderMode::WindowToolName = TEXT("DAB_Window");
const FString UDABBuilderMode::RoomVolumeToolName = TEXT("DAB_RoomVolume");
const FString UDABBuilderMode::OpeningToolName = TEXT("DAB_Opening");

UDABBuilderMode::UDABBuilderMode()
{
	Info = FEditorModeInfo(ModeId, LOCTEXT("ModeName", "DAB Builder"),
		FSlateIcon(FDABToolStyle::GetStyleSetName(), TEXT("DABTool.Mode"), TEXT("DABTool.Mode.Small")), true);
}

void UDABBuilderMode::Enter()
{
	Super::Enter();
	// The opening gizmo is made by the context's transform gizmo factory, which a mode must register itself
	// (Modeling Mode does the same). Without it the gizmo tool starts with no gizmo.
	UE::TransformGizmoUtil::RegisterTransformGizmoContextObject(GetInteractiveToolsContext());
	const FDABBuilderCommands& Commands = FDABBuilderCommands::Get();
	RegisterTool(Commands.Column, ColumnToolName, NewObject<UDABColumnToolBuilder>(this));
	RegisterTool(Commands.Chain, ChainToolName, NewObject<UDABChainToolBuilder>(this));
	RegisterTool(Commands.Link, LinkToolName, NewObject<UDABLinkToolBuilder>(this));
	UDABLinkToolBuilder* Unlink = NewObject<UDABLinkToolBuilder>(this);
	Unlink->bUnlink = true;
	RegisterTool(Commands.Unlink, UnlinkToolName, Unlink);
	RegisterTool(Commands.Door, DoorToolName, NewObject<UDABInsertionToolBuilder>(this));
	UDABInsertionToolBuilder* Window = NewObject<UDABInsertionToolBuilder>(this);
	Window->Kind = EDABInsertionKind::Window;
	RegisterTool(Commands.Window, WindowToolName, Window);
	RegisterTool(Commands.RoomVolume, RoomVolumeToolName, NewObject<UDABRoomVolumeToolBuilder>(this));
	// No palette button: the mode starts this one from the selection.
	GetToolManager()->RegisterToolType(OpeningToolName, NewObject<UDABOpeningToolBuilder>(this));
	UpdateOpeningTool();
}

void UDABBuilderMode::Exit()
{
	OnDragEnded();
	UE::TransformGizmoUtil::DeregisterTransformGizmoContextObject(GetInteractiveToolsContext());
	Super::Exit();
}

void UDABBuilderMode::CreateToolkit()
{
	Toolkit = MakeShared<FDABBuilderToolkit>();
}

TMap<FName, TArray<TSharedPtr<FUICommandInfo>>> UDABBuilderMode::GetModeCommands() const
{
	return FDABBuilderCommands::GetCommandMap();
}

void UDABBuilderMode::BindCommands()
{
	Super::BindCommands();
	if (!Toolkit.IsValid())
	{
		return;
	}
	const FDABBuilderCommands& Commands = FDABBuilderCommands::Get();
	const TSharedRef<FUICommandList>& List = Toolkit->GetToolkitCommands();
	List->MapAction(Commands.Select,
		FExecuteAction::CreateUObject(this, &UDABBuilderMode::SelectMode),
		FCanExecuteAction(),
		FIsActionChecked::CreateUObject(this, &UDABBuilderMode::IsSelectModeActive));
	List->MapAction(Commands.InsertPillar,
		FExecuteAction::CreateLambda([this]() { DABBuildActions::InsertPillars(GetWorld(), DABBuildActions::GetSelectedWalls()); }),
		FCanExecuteAction::CreateLambda([]() { return DABBuildActions::GetSelectedWalls().Num() > 0; }));
	List->MapAction(Commands.Flip,
		FExecuteAction::CreateLambda([]() { DABBuildActions::FlipWalls(DABBuildActions::GetSelectedWalls()); }),
		FCanExecuteAction::CreateLambda([]() { return DABBuildActions::GetSelectedWalls().Num() > 0; }));
	List->MapAction(Commands.Regenerate,
		FExecuteAction::CreateUObject(this, &UDABBuilderMode::RegenerateLevel));
	List->MapAction(Commands.Bake,
		FExecuteAction::CreateLambda([]() { DABBake::Report(DABBake::Bake(DABBake::GetSelectedSources())); }),
		FCanExecuteAction::CreateLambda([]() { return DABBake::GetSelectedSources().Num() > 0; }));
}

void UDABBuilderMode::RegenerateLevel()
{
	DABBuildActions::RegenerateAll(GetWorld());
}

void UDABBuilderMode::ActorSelectionChangeNotify()
{
	Super::ActorSelectionChangeNotify();
	UpdateOpeningTool();
}

void UDABBuilderMode::OnToolEnded(UInteractiveToolManager* Manager, UInteractiveTool* Tool)
{
	Super::OnToolEnded(Manager, Tool);
	if (!Cast<UDABOpeningTool>(Tool))
	{
		bOpeningToolPending = true;
	}
}

void UDABBuilderMode::ModeTick(float DeltaTime)
{
	Super::ModeTick(DeltaTime);
	// The TRS gizmo translates the camera after InputWidgetDelta, outside UpdateInternalData.
	RestoreCamera();
	if (bOpeningToolPending)
	{
		bOpeningToolPending = false;
		UpdateOpeningTool();
	}
}

bool UDABBuilderMode::ShouldToolStartBeAllowed(const FString& ToolIdentifier) const
{
	if (ToolIdentifier == RoomVolumeToolName && !DABRoomVolumes::IsEnabled())
	{
		return false;
	}
	return Super::ShouldToolStartBeAllowed(ToolIdentifier);
}

bool UDABBuilderMode::BeginTransform(const FGizmoState& InState)
{
	// Observe the transaction, leaving the level viewport in charge of manipulation and undo.
	// An unspecified mode is resolved from the viewport on the first delta.
	OnDragStarted();
	// Arrow-key nudges use the same transaction callbacks, but are not mouse drags.
	const UTransformGizmo* Gizmo = UE::EditorTransformGizmoUtil::FindDefaultTransformGizmo(
		GetModeManager()->GetInteractiveToolsContext()->ToolManager);
	if (!Gizmo || !Gizmo->bInInteraction ||
		(InState.TransformMode != EGizmoTransformMode::Translate && InState.TransformMode != EGizmoTransformMode::None))
	{
		DragState = EDragState::Moving;
	}
	return false;
}

bool UDABBuilderMode::EndTransform(const FGizmoState& InState)
{
	// ITF also calls EndTransform before rolling back a canceled drag.
	OnDragEnded();
	return false;
}

bool UDABBuilderMode::StartTracking(FEditorViewportClient* ViewportClient, FViewport* Viewport)
{
	OnDragStarted();
	return false; // the level editor keeps its move transaction: the copies join it
}

bool UDABBuilderMode::EndTracking(FEditorViewportClient* ViewportClient, FViewport* Viewport)
{
	OnDragEnded();
	return false;
}

bool UDABBuilderMode::InputDelta(FEditorViewportClient* ViewportClient, FViewport* Viewport, FVector& Drag, FRotator& Rot, FVector& Scale)
{
	if (Super::InputDelta(ViewportClient, Viewport, Drag, Rot, Scale))
	{
		return true;
	}
	if (DragState == EDragState::Undecided && ViewportClient && ViewportClient->Viewport)
	{
		const UEditorTransformGizmoContextObject* Context = GetModeManager()->GetGizmoContext();
		const bool bMoveSelection = ViewportClient->GetWidgetMode() == UE::Widget::WM_Translate
			&& !(Context && Context->bIsManipulatingPivot) && !ViewportClient->IsAltPressed();
		OnDragDelta(ViewportClient->IsShiftPressed(), bMoveSelection, Drag);
		HoldCamera(ViewportClient);
	}
	// Not handled: the level editor moves the selection, which after a copy is the copies.
	return false;
}

void UDABBuilderMode::UpdateInternalData()
{
	Super::UpdateInternalData();
	// Classic controls apply camera movement before this notification.
	RestoreCamera();
}

void UDABBuilderMode::RestoreCamera()
{
	if (HeldCameraClient && GEditor && GEditor->GetAllViewportClients().Contains(HeldCameraClient))
	{
		if (HeldCameraClient->GetViewLocation() != HeldCameraLocation)
		{
			HeldCameraClient->SetViewLocation(HeldCameraLocation);
		}
		if (HeldCameraClient->GetLookAtLocation() != HeldLookAt)
		{
			HeldCameraClient->SetLookAtLocation(HeldLookAt);
		}
	}
}

void UDABBuilderMode::HoldCamera(FEditorViewportClient* ViewportClient)
{
	if (DragState == EDragState::Copying && ViewportClient && !HeldCameraClient)
	{
		HeldCameraClient = ViewportClient;
		HeldCameraLocation = ViewportClient->GetViewLocation();
		HeldLookAt = ViewportClient->GetLookAtLocation();
	}
}

void UDABBuilderMode::OnDragStarted()
{
	DragState = EDragState::Undecided;
	HeldCameraClient = nullptr;
}

void UDABBuilderMode::OnDragEnded()
{
	RestoreCamera();
	// Both input paths finish here before the viewport closes its move transaction.
	UDABBuilderSubsystem* Builder = DragState == EDragState::Copying ? UDABBuilderSubsystem::Get(GetWorld()) : nullptr;
	for (const TPair<TWeakObjectPtr<ADABColumn>, TWeakObjectPtr<ADABColumn>>& Pair : CopiedFrom)
	{
		ADABColumn* Copy = Pair.Key.Get();
		ADABColumn* Source = Pair.Value.Get();
		const ADABWall* Wall = (Builder && Copy && Source) ? Builder->FindWall(Source, Copy) : nullptr;
		if (Wall && !Wall->ComputeLayout().bValid)
		{
			Builder->Unlink(Source, Copy);
		}
	}
	CopiedFrom.Reset();
	DragState = EDragState::None;
	HeldCameraClient = nullptr;
}

bool UDABBuilderMode::OnDragDelta(bool bShiftDown, bool bTranslating, const FVector& Drag)
{
	if (DragState != EDragState::Undecided || Drag.IsNearlyZero())
	{
		return false;
	}
	// The first movement decides, as the level editor's Alt-drag duplicate does: Shift then, or an ordinary move.
	DragState = EDragState::Moving;
	const TArray<ADABColumn*> Sources = DABBuildActions::GetSelectedColumns();
	if (!bShiftDown || !bTranslating || !GEditor || Sources.IsEmpty() || GEditor->GetSelectedActorCount() != Sources.Num()
		|| Sources.ContainsByPredicate([](const ADABColumn* Column) { return Column->IsLockLocation(); }))
	{
		return false;
	}
	const TArray<ADABColumn*> Copies = DABBuildActions::CopyAndLinkColumns(GetWorld(), Sources);
	if (Copies.Num() == 0)
	{
		return false;
	}
	CopiedFrom.Reset();
	for (ADABColumn* Copy : Copies)
	{
		CopiedFrom.Emplace(Copy, Copy->LinkedColumns.Num() == 1 ? Copy->LinkedColumns[0].Get() : nullptr);
	}
	// The drag carries the selection: make it the copies. The level editor marked the sources as being moved
	// when the drag began and clears the mark on what is selected when it ends, so hand the mark over too.
	GEditor->SelectNone(false, true);
	for (ADABColumn* Copy : Copies)
	{
		GEditor->SelectActor(Copy, true, false);
	}
	GEditor->NoteSelectionChange();
	for (ADABColumn* Source : Sources)
	{
		TInlineComponentArray<UPrimitiveComponent*> Components(Source);
		for (UPrimitiveComponent* Component : Components)
		{
			Component->SetIsBeingMovedByEditor(false);
		}
	}
	for (ADABColumn* Copy : Copies)
	{
		TInlineComponentArray<UPrimitiveComponent*> Components(Copy);
		for (UPrimitiveComponent* Component : Components)
		{
			Component->SetIsBeingMovedByEditor(true);
		}
	}
	DragState = EDragState::Copying;
	return true;
}

void UDABBuilderMode::SelectMode()
{
	UInteractiveToolManager* Tools = GetToolManager();
	if (Tools && Tools->HasActiveTool(EToolSide::Left) && Tools->GetActiveToolName(EToolSide::Left) != OpeningToolName)
	{
		Tools->DeactivateTool(EToolSide::Left, EToolShutdownType::Completed);
	}
	bOpeningToolPending = false;
	UpdateOpeningTool();
}

bool UDABBuilderMode::IsSelectModeActive() const
{
	UInteractiveToolManager* Tools = GetToolManager();
	const FString Active = Tools ? Tools->GetActiveToolName(EToolSide::Left) : FString();
	return Active.IsEmpty() || Active == OpeningToolName;
}

void UDABBuilderMode::UpdateOpeningTool()
{
	UInteractiveToolManager* Tools = GetToolManager();
	if (!Tools || !GEditor)
	{
		return;
	}
	const FString Active = Tools->GetActiveToolName(EToolSide::Left);
	if (!Active.IsEmpty() && Active != OpeningToolName)
	{
		return; // another tool is working; leave it alone
	}
	if (Active == OpeningToolName)
	{
		Tools->DeactivateTool(EToolSide::Left, EToolShutdownType::Completed);
	}
	const TArray<ADABWall*> Walls = DABBuildActions::GetSelectedWalls();
	if (GEditor->GetSelectedActorCount() == 1 && Walls.Num() == 1 && Walls[0]->bHasInsertion && Walls[0]->GetOpening().bValid)
	{
		Tools->SelectActiveToolType(EToolSide::Left, OpeningToolName);
		Tools->ActivateTool(EToolSide::Left);
	}
}

#undef LOCTEXT_NAMESPACE
