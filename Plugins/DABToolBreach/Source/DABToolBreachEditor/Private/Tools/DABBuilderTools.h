#pragma once

#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "CoreMinimal.h"
#include "DABBuildActions.h"
#include "DABTypes.h"
#include "InteractiveTool.h"
#include "InteractiveToolBuilder.h"

#include "DABBuilderTools.generated.h"

class ADABColumn;
class ADABWall;
class UCombinedTransformGizmo;
class UTransformProxy;

/**
 * The DAB Builder's interactive tools. They only turn mouse rays into DABBuildActions calls (which hold all the
 * logic and are tested headless) and draw a ghost of what a click would do. Esc ends any of them, like the
 * palette's Select button, and gives the viewport back to selecting, moving and deleting.
 */
UCLASS(Abstract, Transient)
class UDABClickHoverTool : public UInteractiveTool, public IClickBehaviorTarget, public IHoverBehaviorTarget, public IKeyInputBehaviorTarget
{
	GENERATED_BODY()

public:
	UWorld* TargetWorld = nullptr;

	virtual void Setup() override;
	virtual void OnTick(float DeltaTime) override;

	/** Esc: the tool ends on the next tick (not inside the input router's own key handling). */
	virtual void OnKeyReleased(const FKey& Key) override;
	bool IsExitRequested() const { return bExitRequested; }

	virtual FInputRayHit IsHitByClick(const FInputDeviceRay& ClickPos) override { return FInputRayHit(0.0); }
	virtual void OnClicked(const FInputDeviceRay& ClickPos) override { OnClickRay(ClickPos.WorldRay); }

	virtual FInputRayHit BeginHoverSequenceHitTest(const FInputDeviceRay& PressPos) override { return FInputRayHit(0.0); }
	virtual void OnBeginHover(const FInputDeviceRay& DevicePos) override { OnHoverRay(DevicePos.WorldRay); }
	virtual bool OnUpdateHover(const FInputDeviceRay& DevicePos) override { OnHoverRay(DevicePos.WorldRay); return true; }
	virtual void OnEndHover() override { bHovering = false; }

protected:
	virtual void OnClickRay(const FRay& Ray) {}
	virtual void OnHoverRay(const FRay& Ray) {}
	bool bHovering = false;
	bool bExitRequested = false;
};

/**
 * Click: a pillar stands there. On a pillar it stacks on top (centred, the same size and turn); on other geometry
 * facing up (a wall's top, a platform, a floor) it stands on it, snapped to the grid. A ghost follows the cursor.
 */
UCLASS(Transient)
class UDABColumnTool : public UDABClickHoverTool
{
	GENERATED_BODY()

public:
	virtual void Render(IToolsContextRenderAPI* RenderAPI) override;

protected:
	virtual void OnClickRay(const FRay& Ray) override;
	virtual void OnHoverRay(const FRay& Ray) override;
	FDABPlacement Ghost;
};

/** Click, click, click: pillars linked one after another; click the first pillar to close the room. */
UCLASS(Transient)
class UDABChainTool : public UDABClickHoverTool
{
	GENERATED_BODY()

public:
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	virtual void Render(IToolsContextRenderAPI* RenderAPI) override;

protected:
	virtual void OnClickRay(const FRay& Ray) override;
	virtual void OnHoverRay(const FRay& Ray) override;
	FDABChainBuilder Chain;
	FVector Ghost = FVector::ZeroVector;
	TWeakObjectPtr<ADABColumn> HoveredColumn;
};

/** Click two pillars to link (or unlink) them. Started with two or more pillars selected, it acts on them at once. */
UCLASS(Transient)
class UDABLinkTool : public UDABClickHoverTool
{
	GENERATED_BODY()

public:
	bool bUnlink = false;

	virtual void Setup() override;
	virtual void Render(IToolsContextRenderAPI* RenderAPI) override;

protected:
	virtual void OnClickRay(const FRay& Ray) override;
	virtual void OnHoverRay(const FRay& Ray) override;
	TWeakObjectPtr<ADABColumn> FirstPick;
	TWeakObjectPtr<ADABColumn> HoveredColumn;
};

/** Hover a room: the outline of its volumes follows the cursor; click to make one of each class in the panel's set. */
UCLASS(Transient)
class UDABRoomVolumeTool : public UDABClickHoverTool
{
	GENERATED_BODY()

public:
	virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	virtual void DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI) override;
	/** Room volumes switched off while the tool runs: it ends. */
	virtual void OnTick(float DeltaTime) override;

protected:
	virtual void OnClickRay(const FRay& Ray) override;
	virtual void OnHoverRay(const FRay& Ray) override;
	int32 HoveredRoom = INDEX_NONE;
};

UCLASS(Transient)
class UDABInsertionToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	/** The preset a click puts into the wall. */
	UPROPERTY(EditAnywhere, Category = "Insertion", meta = (GetOptions = "GetPresetNames"))
	FName Preset;

	EDABInsertionKind Kind = EDABInsertionKind::Door;

	UFUNCTION()
	TArray<FName> GetPresetNames() const;
};

/** Hover a wall: a ghost opening slides along it; click to put the preset there. */
UCLASS(Transient)
class UDABInsertionTool : public UDABClickHoverTool
{
	GENERATED_BODY()

public:
	EDABInsertionKind Kind = EDABInsertionKind::Door;

	virtual void Setup() override;
	virtual void Render(IToolsContextRenderAPI* RenderAPI) override;

protected:
	virtual void OnClickRay(const FRay& Ray) override;
	virtual void OnHoverRay(const FRay& Ray) override;

	UPROPERTY()
	TObjectPtr<UDABInsertionToolProperties> Properties;

	TWeakObjectPtr<ADABWall> HoveredWall;
	FVector HoverPoint = FVector::ZeroVector;
};

/**
 * Drag the selected wall's door or window with a gizmo that only moves along the wall and up and down (its
 * plane). The wall clamps every position; the gizmo snaps to the clamped place when the drag ends. Started by the
 * mode whenever exactly one wall with an opening is selected.
 */
UCLASS(Transient)
class UDABOpeningTool : public UInteractiveTool
{
	GENERATED_BODY()

public:
	TWeakObjectPtr<ADABWall> Wall;

	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	virtual void DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI) override;

	/** World transform of the opening centre in the wall's frame (X along the wall, Z up). */
	FTransform GetOpeningFrame() const;

	/** What a gizmo drag does with a new opening centre (public for the tests). */
	void MoveOpeningTo(const FVector& WorldCentre);

	UCombinedTransformGizmo* GetGizmo() const { return Gizmo; }

protected:
	UPROPERTY()
	TObjectPtr<UTransformProxy> Proxy;

	UPROPERTY()
	TObjectPtr<UCombinedTransformGizmo> Gizmo;

	void OnProxyChanged(UTransformProxy* ChangedProxy, FTransform Transform);
	void OnProxyEndEdit(UTransformProxy* ChangedProxy);
};

// ---- Builders ----

UCLASS(Transient)
class UDABColumnToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()
public:
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override { return SceneState.World != nullptr; }
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
};

UCLASS(Transient)
class UDABChainToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()
public:
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override { return SceneState.World != nullptr; }
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
};

UCLASS(Transient)
class UDABLinkToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()
public:
	bool bUnlink = false;
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override { return SceneState.World != nullptr; }
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
};

UCLASS(Transient)
class UDABRoomVolumeToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()
public:
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override { return SceneState.World != nullptr; }
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
};

UCLASS(Transient)
class UDABInsertionToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()
public:
	EDABInsertionKind Kind = EDABInsertionKind::Door;
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override { return SceneState.World != nullptr; }
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
};

UCLASS(Transient)
class UDABOpeningToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()
public:
	/** The one selected wall with an opening, or null. */
	static ADABWall* FindTarget(const FToolBuilderState& SceneState);
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override { return FindTarget(SceneState) != nullptr; }
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
};
