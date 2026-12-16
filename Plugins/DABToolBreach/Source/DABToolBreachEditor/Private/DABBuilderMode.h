#pragma once

#include "CoreMinimal.h"
#include "GizmoEdModeInterface.h"
#include "Tools/LegacyEdModeWidgetHelpers.h"

#include "DABBuilderMode.generated.h"

class ADABColumn;
class FEditorViewportClient;

/**
 * DAB Builder: the editor mode with the DAB tool palette (Select, Column, Chain, Link, Unlink, Door, Window, Volume,
 * Insert, Flip, Rebuild, Bake) and the builder panel. Selecting a single wall with a door or window starts the opening gizmo.
 * Open it from the Modes dropdown or the level editor toolbar's DAB Builder button.
 *
 * UE 5.8 uses IGizmoEdModeInterface for TRS transactions. Keep the same widget base as the editor's
 * Selection mode for axis input, marquee selection and users who opt into the classic controls.
 *
 * Shift-drag of the move gizmo with only pillars selected copies them, links each copy to its source and selects the
 * copies, which the drag then carries away: a wall is drawn from each selected pillar. A copy that ends where no wall
 * can stand between it and its source (straight above or below it, or overlapping it) is unlinked when the drag ends:
 * Shift-dragging pillars up stacks a floor without links that only warn. It works like the level
 * editor's own Alt-drag duplicate (the first movement decides; the copies join the drag's undo step), and the camera
 * stays still although Shift normally makes it follow the drag.
 */
UCLASS()
class UDABBuilderMode : public UBaseLegacyWidgetEdMode, public IGizmoEdModeInterface
{
	GENERATED_BODY()

public:
	static const FEditorModeID ModeId;
	static const FString ColumnToolName;
	static const FString ChainToolName;
	static const FString LinkToolName;
	static const FString UnlinkToolName;
	static const FString DoorToolName;
	static const FString WindowToolName;
	static const FString RoomVolumeToolName;
	static const FString OpeningToolName;

	UDABBuilderMode();

	virtual void Enter() override;
	virtual void Exit() override;
	virtual void CreateToolkit() override;
	virtual TMap<FName, TArray<TSharedPtr<FUICommandInfo>>> GetModeCommands() const override;
	virtual void ActorSelectionChangeNotify() override;
	virtual void BindCommands() override;
	virtual void ModeTick(float DeltaTime) override;
	virtual void OnToolEnded(UInteractiveToolManager* Manager, UInteractiveTool* Tool) override;
	// Opt into the editor's TRS gizmo and viewport interactions without changing user preferences.
	virtual bool RequiresLegacyViewportInteractions() const override { return false; }
	virtual bool BeginTransform(const FGizmoState& InState) override;
	virtual bool EndTransform(const FGizmoState& InState) override;

	// Fallback for viewports that still use mouse tracking.
	virtual bool StartTracking(FEditorViewportClient* ViewportClient, FViewport* Viewport) override;
	virtual bool EndTracking(FEditorViewportClient* ViewportClient, FViewport* Viewport) override;
	virtual bool InputDelta(FEditorViewportClient* ViewportClient, FViewport* Viewport, FVector& Drag, FRotator& Rot, FVector& Scale) override;
	virtual void UpdateInternalData() override;
	/** The Volume tool cannot start while room volumes are switched off. */
	virtual bool ShouldToolStartBeAllowed(const FString& ToolIdentifier) const override;

	/** Starts (or stops) the opening gizmo to match the selection. */
	void UpdateOpeningTool();

	/** The Select button: ends the active tool, so clicks select and the gizmo moves the selection again. */
	void SelectMode();

	/** Select is lit while no tool runs (the opening gizmo is part of selecting, not a tool). */
	bool IsSelectModeActive() const;

	/** The Regenerate command: rebuild every DAB piece in the mode's world. */
	void RegenerateLevel();

	// The Shift-drag copy without a viewport: the overrides above pass in the viewport's state; tests call these.
	void OnDragStarted();
	/** One gizmo delta. True when it made the copies (the first movement of a Shift translate drag of pillars only). */
	bool OnDragDelta(bool bShiftDown, bool bTranslating, const FVector& Drag);
	void OnDragEnded();
	bool IsCopyDragActive() const { return DragState == EDragState::Copying; }

	/** Cache the initial camera and orbit target for the entire copy drag. */
	void HoldCamera(FEditorViewportClient* ViewportClient);

private:
	/** A tool ended: look at the selection again on the next tick (not inside the tool manager's shutdown). */
	bool bOpeningToolPending = false;

	enum class EDragState : uint8
	{
		None,		// no gizmo drag
		Undecided,	// a drag began; its first movement decides
		Moving,		// an ordinary move
		Copying		// the copies were made and are being carried
	};
	EDragState DragState = EDragState::None;

	FEditorViewportClient* HeldCameraClient = nullptr;
	FVector HeldCameraLocation = FVector::ZeroVector;
	FVector HeldLookAt = FVector::ZeroVector;
	void RestoreCamera();

	/** This drag's copies and the pillar each was copied from. */
	TArray<TPair<TWeakObjectPtr<ADABColumn>, TWeakObjectPtr<ADABColumn>>> CopiedFrom;
};
