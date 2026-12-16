#include "Tools/DABBuilderTools.h"

#include "BaseBehaviors/KeyInputBehavior.h"
#include "BaseBehaviors/MouseHoverBehavior.h"
#include "BaseBehaviors/SingleClickBehavior.h"
#include "BaseGizmos/CombinedTransformGizmo.h"
#include "BaseGizmos/TransformGizmoUtil.h"
#include "BaseGizmos/TransformProxy.h"
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "DABBuilderSubsystem.h"
#include "DABColumn.h"
#include "DABGeometry.h"
#include "DABInsertionPresetAsset.h"
#include "DABRoomVolumes.h"
#include "DABToolSettings.h"
#include "DABWall.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "GameFramework/Volume.h"
#include "InteractiveGizmoManager.h"
#include "InteractiveToolManager.h"
#include "SceneManagement.h"
#include "ToolContextInterfaces.h"

#define LOCTEXT_NAMESPACE "DABBuilderTools"

namespace
{
	const FLinearColor GhostColour(0.30f, 0.85f, 0.55f);
	const FLinearColor PickColour(1.0f, 0.77f, 0.0f);
	const FLinearColor RemoveColour(0.95f, 0.30f, 0.25f);

	/** A pillar-sized wire box standing at a point (project default size). */
	void DrawGhostPillar(FPrimitiveDrawInterface* PDI, const FVector& Base, const FLinearColor& Colour)
	{
		const UDABToolSettings* S = UDABToolSettings::Get();
		const double Total = S->DefaultFloorBuffer + S->DefaultColumnHeight + S->DefaultCeilingBuffer;
		const FBox Box(FVector(-0.5 * S->DefaultColumnWidth, -0.5 * S->DefaultColumnLength, 0.0), FVector(0.5 * S->DefaultColumnWidth, 0.5 * S->DefaultColumnLength, Total));
		DrawWireBox(PDI, FTranslationMatrix(Base), Box, Colour, SDPG_Foreground, 1.5f);
	}

	/** The pillar a click would place: project default size, or the size and turn of the pillar it stacks on. */
	void DrawGhostPillar(FPrimitiveDrawInterface* PDI, const FDABPlacement& Placement, const FLinearColor& Colour)
	{
		const ADABColumn* Below = Placement.StackOn.Get();
		if (!Below)
		{
			DrawGhostPillar(PDI, Placement.Location, Colour);
			return;
		}
		const FDABPillarFootprint F = Below->GetFootprint();
		const FBox Box(FVector(-F.HalfX, -F.HalfY, 0.0), FVector(F.HalfX, F.HalfY, F.TopZ - F.BaseZ));
		DrawWireBox(PDI, FRotationTranslationMatrix(FRotator(0.0, F.YawDegrees, 0.0), Placement.Location), Box, Colour, SDPG_Foreground, 1.5f);
	}

	/** A wire box around an existing pillar. */
	void DrawPillarOutline(FPrimitiveDrawInterface* PDI, const ADABColumn* Column, const FLinearColor& Colour)
	{
		const FDABPillarFootprint F = Column->GetFootprint();
		const FBox Box(FVector(-F.HalfX - 2.0, -F.HalfY - 2.0, 0.0), FVector(F.HalfX + 2.0, F.HalfY + 2.0, F.TopZ - F.BaseZ));
		const FMatrix Frame = FRotationTranslationMatrix(FRotator(0.0, F.YawDegrees, 0.0), FVector(F.Center.X, F.Center.Y, F.BaseZ));
		DrawWireBox(PDI, Frame, Box, Colour, SDPG_Foreground, 2.0f);
	}

	/** The opening rectangle on both faces of the wall. */
	void DrawOpening(FPrimitiveDrawInterface* PDI, const FDABWallLayout& Layout, const FDABOpeningLayout& Opening, const FLinearColor& Colour)
	{
		const double X0 = Opening.CentreX - 0.5 * Opening.Width;
		const double X1 = Opening.CentreX + 0.5 * Opening.Width;
		const double Z0 = Opening.BottomZ;
		const double Z1 = Opening.BottomZ + Opening.Height;
		const FBox Box(FVector(X0, Layout.YMin - 1.0, Z0), FVector(X1, Layout.YMax + 1.0, Z1));
		DrawWireBox(PDI, Layout.Transform.ToMatrixNoScale(), Box, Colour, SDPG_Foreground, 2.0f);
	}

	FVector PillarBase(const ADABColumn* Column)
	{
		const FDABPillarFootprint F = Column->GetFootprint();
		return FVector(F.Center.X, F.Center.Y, F.FloorZ);
	}
}

// ---------------------------------------------------------------------------------------------------

void UDABClickHoverTool::Setup()
{
	UInteractiveTool::Setup();
	USingleClickInputBehavior* Click = NewObject<USingleClickInputBehavior>(this);
	Click->Initialize(this);
	AddInputBehavior(Click);
	UMouseHoverBehavior* Hover = NewObject<UMouseHoverBehavior>(this);
	Hover->Initialize(this);
	AddInputBehavior(Hover);
	UKeyInputBehavior* Escape = NewObject<UKeyInputBehavior>(this);
	Escape->Initialize(this, EKeys::Escape);
	AddInputBehavior(Escape);
}

void UDABClickHoverTool::OnKeyReleased(const FKey& Key)
{
	if (Key == EKeys::Escape)
	{
		bExitRequested = true;
	}
}

void UDABClickHoverTool::OnTick(float DeltaTime)
{
	if (bExitRequested)
	{
		bExitRequested = false;
		GetToolManager()->PostActiveToolShutdownRequest(this, EToolShutdownType::Completed);
	}
}

// ---- Column ----

void UDABColumnTool::OnHoverRay(const FRay& Ray)
{
	bHovering = DABBuildActions::FindPlacement(TargetWorld, Ray, Ghost);
}

void UDABColumnTool::OnClickRay(const FRay& Ray)
{
	FDABPlacement Placement;
	if (DABBuildActions::FindPlacement(TargetWorld, Ray, Placement))
	{
		DABBuildActions::PlaceColumn(TargetWorld, Placement);
	}
}

void UDABColumnTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	if (!bHovering)
	{
		return;
	}
	FPrimitiveDrawInterface* PDI = RenderAPI->GetPrimitiveDrawInterface();
	if (const ADABColumn* Below = Ghost.StackOn.Get())
	{
		DrawPillarOutline(PDI, Below, PickColour);
	}
	DrawGhostPillar(PDI, Ghost, GhostColour);
}

// ---- Chain ----

void UDABChainTool::OnHoverRay(const FRay& Ray)
{
	HoveredColumn = DABBuildActions::FindColumnUnder(TargetWorld, Ray);
	FVector Point;
	bHovering = HoveredColumn.IsValid() || DABBuildActions::RayToGround(TargetWorld, Ray, Point);
	if (!HoveredColumn.IsValid() && bHovering)
	{
		Ghost = DABBuildActions::SnapToGrid(Point);
	}
}

void UDABChainTool::OnClickRay(const FRay& Ray)
{
	ADABColumn* Hit = DABBuildActions::FindColumnUnder(TargetWorld, Ray);
	FVector Point = FVector::ZeroVector;
	if (Hit || DABBuildActions::RayToGround(TargetWorld, Ray, Point))
	{
		Chain.Click(TargetWorld, Point, Hit);
	}
}

void UDABChainTool::Shutdown(EToolShutdownType ShutdownType)
{
	Chain.Reset();
}

void UDABChainTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	FPrimitiveDrawInterface* PDI = RenderAPI->GetPrimitiveDrawInterface();
	if (Chain.First.IsValid())
	{
		DrawPillarOutline(PDI, Chain.First.Get(), PickColour);
	}
	if (!bHovering)
	{
		return;
	}
	const bool bClosing = HoveredColumn.IsValid() && HoveredColumn == Chain.First && Chain.Pillars >= 3;
	FVector Target = Ghost;
	if (HoveredColumn.IsValid())
	{
		DrawPillarOutline(PDI, HoveredColumn.Get(), bClosing ? GhostColour : PickColour);
		Target = PillarBase(HoveredColumn.Get());
	}
	else
	{
		DrawGhostPillar(PDI, Ghost, GhostColour);
		Target.Z += UDABToolSettings::Get()->DefaultFloorBuffer;
	}
	if (Chain.Last.IsValid())
	{
		// The wall the next click would make, as a line along its centre at floor and ceiling height.
		const FVector From = PillarBase(Chain.Last.Get());
		const FVector Up(0.0, 0.0, UDABToolSettings::Get()->DefaultColumnHeight);
		PDI->DrawLine(From, Target, GhostColour, SDPG_Foreground, 2.0f);
		PDI->DrawLine(From + Up, Target + Up, GhostColour, SDPG_Foreground, 2.0f);
	}
}

// ---- Link / Unlink ----

void UDABLinkTool::Setup()
{
	Super::Setup();
	const TArray<ADABColumn*> Selected = DABBuildActions::GetSelectedColumns();
	if (Selected.Num() >= 2)
	{
		if (bUnlink)
		{
			DABBuildActions::UnlinkAmong(TargetWorld, Selected);
		}
		else
		{
			DABBuildActions::LinkInOrder(TargetWorld, Selected);
		}
		GetToolManager()->PostActiveToolShutdownRequest(this, EToolShutdownType::Completed);
	}
}

void UDABLinkTool::OnHoverRay(const FRay& Ray)
{
	HoveredColumn = DABBuildActions::FindColumnUnder(TargetWorld, Ray);
	bHovering = HoveredColumn.IsValid();
}

void UDABLinkTool::OnClickRay(const FRay& Ray)
{
	ADABColumn* Hit = DABBuildActions::FindColumnUnder(TargetWorld, Ray);
	if (!Hit)
	{
		FirstPick.Reset();
		return;
	}
	if (!FirstPick.IsValid() || FirstPick == Hit)
	{
		FirstPick = Hit;
		return;
	}
	const TArray<ADABColumn*> Pair = { FirstPick.Get(), Hit };
	if (bUnlink)
	{
		DABBuildActions::UnlinkAmong(TargetWorld, Pair);
	}
	else
	{
		DABBuildActions::LinkInOrder(TargetWorld, Pair);
	}
	FirstPick.Reset();
}

void UDABLinkTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	FPrimitiveDrawInterface* PDI = RenderAPI->GetPrimitiveDrawInterface();
	const FLinearColor Colour = bUnlink ? RemoveColour : GhostColour;
	if (FirstPick.IsValid())
	{
		DrawPillarOutline(PDI, FirstPick.Get(), PickColour);
	}
	if (HoveredColumn.IsValid())
	{
		DrawPillarOutline(PDI, HoveredColumn.Get(), FirstPick.IsValid() ? Colour : PickColour);
		if (FirstPick.IsValid() && FirstPick != HoveredColumn)
		{
			PDI->DrawLine(PillarBase(FirstPick.Get()), PillarBase(HoveredColumn.Get()), Colour, SDPG_Foreground, 2.0f);
		}
	}
}

// ---- Room volume ----

void UDABRoomVolumeTool::OnHoverRay(const FRay& Ray)
{
	HoveredRoom = DABRoomVolumes::FindRoomUnder(TargetWorld, Ray);
	bHovering = HoveredRoom != INDEX_NONE;
}

void UDABRoomVolumeTool::OnClickRay(const FRay& Ray)
{
	const int32 Room = DABRoomVolumes::FindRoomUnder(TargetWorld, Ray);
	const TArray<AVolume*> Volumes = DABRoomVolumes::MakeVolumes(TargetWorld, Room, DABRoomVolumes::GetActiveClasses());
	if (Volumes.Num() > 0)
	{
		// Selected, so their own settings (reverb, post-process, events) show in the details panel.
		GEditor->SelectNone(false, true);
		for (AVolume* Volume : Volumes)
		{
			GEditor->SelectActor(Volume, true, false);
		}
		GEditor->NoteSelectionChange();
	}
}

void UDABRoomVolumeTool::OnTick(float DeltaTime)
{
	Super::OnTick(DeltaTime);
	if (!DABRoomVolumes::IsEnabled())
	{
		GetToolManager()->PostActiveToolShutdownRequest(this, EToolShutdownType::Completed);
	}
}

void UDABRoomVolumeTool::DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI)
{
	if (!Canvas || !GEngine)
	{
		return;
	}
	TArray<FString> Names;
	for (const TSubclassOf<AVolume>& Class : DABRoomVolumes::GetActiveClasses())
	{
		Names.Add(Class->GetDisplayNameText().ToString());
	}
	const FString Text = Names.Num() > 0
		? FString::Printf(TEXT("Volume set %s: %s"), *DABRoomVolumes::GetActiveSet().ToString(), *FString::Join(Names, TEXT(", ")))
		: FString::Printf(TEXT("Volume set %s has no volume classes: add some in Project Settings > Plugins > DAB Tool"), *DABRoomVolumes::GetActiveSet().ToString());
	FCanvasTextItem Item(FVector2D(16.0, 48.0), FText::FromString(Text), GEngine->GetSmallFont(), FLinearColor::White);
	Item.EnableShadow(FLinearColor::Black);
	Canvas->DrawItem(Item);
}

void UDABRoomVolumeTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	const UDABBuilderSubsystem* Builder = TargetWorld ? UDABBuilderSubsystem::Get(TargetWorld) : nullptr;
	if (!bHovering || !Builder || !Builder->GetRooms().IsValidIndex(HoveredRoom))
	{
		return;
	}
	const DABRoomVolumes::FShape Shape = DABRoomVolumes::ShapeOf(Builder->GetRooms()[HoveredRoom]);
	FPrimitiveDrawInterface* PDI = RenderAPI->GetPrimitiveDrawInterface();
	for (int32 I = 0; I < Shape.Loop.Num(); ++I)
	{
		const int32 J = (I + 1) % Shape.Loop.Num();
		const FVector2D& A = Shape.Loop[I];
		const FVector2D& B = Shape.Loop[J];
		PDI->DrawLine(FVector(A, Shape.Bottoms[I]), FVector(B, Shape.Bottoms[J]), GhostColour, SDPG_Foreground, 2.0f);
		PDI->DrawLine(FVector(A, Shape.Tops[I]), FVector(B, Shape.Tops[J]), GhostColour, SDPG_Foreground, 2.0f);
		PDI->DrawLine(FVector(A, Shape.Bottoms[I]), FVector(A, Shape.Tops[I]), GhostColour, SDPG_Foreground, 1.0f);
	}
}

// ---- Door / Window ----

TArray<FName> UDABInsertionToolProperties::GetPresetNames() const
{
	return DABBuildActions::GetPresetNames(Kind);
}

void UDABInsertionTool::Setup()
{
	Super::Setup();
	Properties = NewObject<UDABInsertionToolProperties>(this, TEXT("Insertion"));
	Properties->Kind = Kind;
	const TArray<FName> Names = Properties->GetPresetNames();
	Properties->Preset = Names.Num() > 0 ? Names[0] : NAME_None;
	AddToolPropertySource(Properties);
}

void UDABInsertionTool::OnHoverRay(const FRay& Ray)
{
	HoveredWall = DABBuildActions::FindWallUnder(TargetWorld, Ray, HoverPoint);
	bHovering = HoveredWall.IsValid();
}

void UDABInsertionTool::OnClickRay(const FRay& Ray)
{
	FVector Hit;
	if (ADABWall* Wall = DABBuildActions::FindWallUnder(TargetWorld, Ray, Hit))
	{
		DABBuildActions::PlaceInsertionAt(Wall, Properties->Preset, Hit);
	}
}

void UDABInsertionTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	if (!bHovering || !HoveredWall.IsValid())
	{
		return;
	}
	FDABInsertionPreset Preset;
	if (!DABPresets::Find(Properties->Preset, Preset))
	{
		return;
	}
	const FDABWallLayout Layout = HoveredWall->ComputeLayout();
	FDABOpeningInput In;
	In.bEnabled = true;
	In.Width = Preset.Width;
	In.Height = Preset.Height;
	In.Sill = Preset.DefaultSill;
	In.Kind = Preset.Kind;
	In.FrameMode = Preset.FrameMode;
	In.FrameWidth = Preset.FrameWidth;
	In.FrameExtraDepth = Preset.FrameExtraDepth;
	In.HorizontalOffset = DABBuildActions::HorizontalOffsetAt(HoveredWall.Get(), HoverPoint);
	const FDABOpeningLayout Opening = DABGeometry::ComputeOpening(Layout, In);
	if (Opening.bValid)
	{
		DrawOpening(RenderAPI->GetPrimitiveDrawInterface(), Layout, Opening, GhostColour);
	}
}

// ---- Opening gizmo ----

FTransform UDABOpeningTool::GetOpeningFrame() const
{
	if (!Wall.IsValid())
	{
		return FTransform::Identity;
	}
	const FTransform WallFrame = Wall->GetActorTransform();
	return FTransform(WallFrame.GetRotation(), WallFrame.TransformPositionNoScale(Wall->GetOpening().GetCentre()));
}

void UDABOpeningTool::Setup()
{
	UInteractiveTool::Setup();
	Proxy = NewObject<UTransformProxy>(this);
	Gizmo = UE::TransformGizmoUtil::CreateCustomTransformGizmo(GetToolManager(),
		ETransformGizmoSubElements::TranslateAxisX | ETransformGizmoSubElements::TranslateAxisZ | ETransformGizmoSubElements::TranslatePlaneXZ, this);
	if (Gizmo)
	{
		// Always in the wall's own frame: X along the wall, Z up, whatever the editor's world/local setting is.
		Gizmo->bUseContextCoordinateSystem = false;
		Gizmo->CurrentCoordinateSystem = EToolContextCoordinateSystem::Local;
		Gizmo->SetActiveTarget(Proxy, GetToolManager());
		Gizmo->ReinitializeGizmoTransform(GetOpeningFrame());
	}
	Proxy->OnTransformChanged.AddUObject(this, &UDABOpeningTool::OnProxyChanged);
	Proxy->OnEndTransformEdit.AddUObject(this, &UDABOpeningTool::OnProxyEndEdit);
}

void UDABOpeningTool::Shutdown(EToolShutdownType ShutdownType)
{
	if (UInteractiveGizmoManager* Gizmos = GetToolManager()->GetPairedGizmoManager())
	{
		Gizmos->DestroyAllGizmosByOwner(this);
	}
	Gizmo = nullptr;
}

void UDABOpeningTool::MoveOpeningTo(const FVector& WorldCentre)
{
	if (Wall.IsValid())
	{
		Wall->OnInsertionHandleMoved(Wall->GetActorTransform().InverseTransformPositionNoScale(WorldCentre));
	}
}

void UDABOpeningTool::OnProxyChanged(UTransformProxy* ChangedProxy, FTransform Transform)
{
	MoveOpeningTo(Transform.GetLocation());
}

void UDABOpeningTool::OnProxyEndEdit(UTransformProxy* ChangedProxy)
{
	// The wall clamped the opening; put the gizmo where the opening really is.
	if (Gizmo)
	{
		Gizmo->ReinitializeGizmoTransform(GetOpeningFrame());
	}
}

void UDABOpeningTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	if (Wall.IsValid() && Wall->GetOpening().bValid)
	{
		DrawOpening(RenderAPI->GetPrimitiveDrawInterface(), Wall->ComputeLayout(), Wall->GetOpening(), PickColour);
	}
}

void UDABOpeningTool::DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI)
{
	if (!Canvas || !Wall.IsValid() || !GEngine)
	{
		return;
	}
	const FString Text = FString::Printf(TEXT("%s   offset %.1f cm   sill %.1f cm   %.0f x %.0f cm"),
		*Wall->InsertionPreset.ToString(), Wall->InsertionHorizontalOffset, Wall->InsertionVerticalOffset,
		Wall->GetOpening().Width, Wall->GetOpening().Height);
	FCanvasTextItem Item(FVector2D(16.0, 48.0), FText::FromString(Text), GEngine->GetSmallFont(), FLinearColor::White);
	Item.EnableShadow(FLinearColor::Black);
	Canvas->DrawItem(Item);
}

// ---- Builders ----

UInteractiveTool* UDABColumnToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UDABColumnTool* Tool = NewObject<UDABColumnTool>(SceneState.ToolManager);
	Tool->TargetWorld = SceneState.World;
	return Tool;
}

UInteractiveTool* UDABChainToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UDABChainTool* Tool = NewObject<UDABChainTool>(SceneState.ToolManager);
	Tool->TargetWorld = SceneState.World;
	return Tool;
}

UInteractiveTool* UDABRoomVolumeToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UDABRoomVolumeTool* Tool = NewObject<UDABRoomVolumeTool>(SceneState.ToolManager);
	Tool->TargetWorld = SceneState.World;
	return Tool;
}

UInteractiveTool* UDABLinkToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UDABLinkTool* Tool = NewObject<UDABLinkTool>(SceneState.ToolManager);
	Tool->TargetWorld = SceneState.World;
	Tool->bUnlink = bUnlink;
	return Tool;
}

UInteractiveTool* UDABInsertionToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UDABInsertionTool* Tool = NewObject<UDABInsertionTool>(SceneState.ToolManager);
	Tool->TargetWorld = SceneState.World;
	Tool->Kind = Kind;
	return Tool;
}

ADABWall* UDABOpeningToolBuilder::FindTarget(const FToolBuilderState& SceneState)
{
	if (SceneState.SelectedActors.Num() != 1)
	{
		return nullptr;
	}
	ADABWall* Wall = Cast<ADABWall>(SceneState.SelectedActors[0]);
	return (Wall && Wall->bHasInsertion && Wall->GetOpening().bValid) ? Wall : nullptr;
}

UInteractiveTool* UDABOpeningToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UDABOpeningTool* Tool = NewObject<UDABOpeningTool>(SceneState.ToolManager);
	Tool->Wall = FindTarget(SceneState);
	return Tool;
}

#undef LOCTEXT_NAMESPACE
