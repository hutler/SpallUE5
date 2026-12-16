#pragma once

#include "CoreMinimal.h"
#include "UObject/SoftObjectPtr.h"

#include "DABTypes.generated.h"

class AActor;
class UMaterialInterface;
class UStaticMesh;

/** What an insertion preset is for. Drives the panel's tiles and the default sill, nothing else. */
UENUM(BlueprintType)
enum class EDABInsertionKind : uint8
{
	Door,
	Window,
	Other
};

/** How the frame around an opening is made. */
UENUM(BlueprintType)
enum class EDABFrameMode : uint8
{
	/** A bare hole: the reveal faces are the only thing around the opening. */
	None,
	/** A rectangular frame generated into the wall mesh on the Frame material slot. */
	Procedural,
	/** The preset's static mesh, placed at the opening. */
	StaticMesh
};

/**
 * How an insertion actor and its opening are matched (owner, 2026-10-23: custom doors that do not know about the plugin).
 * The actor is measured by its visible primitives (hidden trigger shapes and editor-only components do not count), in
 * opening space after Actor Yaw: X out of the wall, Y along it, Z up.
 */
UENUM(BlueprintType)
enum class EDABActorFit : uint8
{
	/** The actor's pivot goes to the opening's bottom centre, unscaled. */
	None UMETA(DisplayName = "Place only"),
	/** The hole is cut to the actor's size (plus the margin), and the actor is centred in it by its bounds. */
	OpeningFitsActor UMETA(DisplayName = "Opening fits the actor"),
	/** The actor is stretched to the hole along the wall and up (not in depth), and centred in it by its bounds. */
	ActorFitsOpening UMETA(DisplayName = "Actor fits the opening")
};

/** Which side a door leaf hangs on, seen from the wall's Outer side. Passed on to insertion actors. */
UENUM(BlueprintType)
enum class EDABHingeSide : uint8
{
	Left,
	Right
};

/** Where a wall sits across its pillars. Outer and Inner follow the wall's Outer side (and so its Flip). */
UENUM(BlueprintType)
enum class EDABWallAlignment : uint8
{
	/** On the pillar centreline; the pillar sticks out equally on both sides. */
	Centre,
	/** Flush with the pillar on the wall's Outer side. */
	Outer,
	/** Flush with the pillar on the wall's Inner side. */
	Inner
};

/** Collision a baked element gets. */
UENUM(BlueprintType)
enum class EDABCollisionMode : uint8
{
	/** The render triangles are the collision. Needed for walls with openings so doors stay walkable. */
	ComplexAsSimple,
	/** One box around the element. */
	SimpleBox,
	NoCollision
};

/**
 * A door, window or other opening that can be put into a wall.
 * Frame and actor are independent: a preset can be a hole, a frame, a Blueprint door that brings its
 * own frame and logic, or a frame plus an actor. All sizes in centimetres.
 */
USTRUCT(BlueprintType)
struct DABTOOLBREACH_API FDABInsertionPreset
{
	GENERATED_BODY()

	/** Unique name; walls refer to a preset by it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Insertion")
	FName Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Insertion")
	EDABInsertionKind Kind = EDABInsertionKind::Door;

	/** Opening width, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Insertion", meta = (ClampMin = "1", Units = "cm"))
	float Width = 90.f;

	/** Opening height, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Insertion", meta = (ClampMin = "1", Units = "cm"))
	float Height = 210.f;

	/** Height of the opening's bottom above the interior floor when the preset is first applied, cm. 0 for doors. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Insertion", meta = (ClampMin = "0", Units = "cm"))
	float DefaultSill = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Frame")
	EDABFrameMode FrameMode = EDABFrameMode::Procedural;

	/** Width of the procedural frame's profile, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Frame", meta = (ClampMin = "0", Units = "cm", EditCondition = "FrameMode == EDABFrameMode::Procedural"))
	float FrameWidth = 5.f;

	/** How much deeper than the wall the procedural frame is, cm (split evenly between both sides). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Frame", meta = (ClampMin = "0", Units = "cm", EditCondition = "FrameMode == EDABFrameMode::Procedural"))
	float FrameExtraDepth = 2.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Frame", meta = (EditCondition = "FrameMode == EDABFrameMode::StaticMesh"))
	TSoftObjectPtr<UStaticMesh> FrameMesh;

	/** Material for the frame. Empty uses the project's default frame material. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Frame")
	TSoftObjectPtr<UMaterialInterface> FrameMaterial;

	/** Optional actor spawned in the opening: a door or window Blueprint carrying the project's own logic. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Actor")
	TSoftClassPtr<AActor> ActorClass;

	/** Ask the actor for the opening size instead of using Width and Height (needs the DAB insertion interface). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Actor")
	bool bOpeningSizeFromActor = false;

	/**
	 * Match the actor and the opening by measuring the actor: for doors and windows that do not implement the DAB
	 * insertion interface. An actor that answers the interface (Opening Size From Actor) sets the size first.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Actor")
	EDABActorFit ActorFit = EDABActorFit::None;

	/** Clearance between the actor and the opening, on both sides and at the top, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Actor", meta = (ClampMin = "0", Units = "cm", EditCondition = "ActorFit != EDABActorFit::None"))
	float ActorFitMargin = 0.f;

	/** Turns the actor about its vertical axis first, for a model built facing another way. Fitting is exact in steps of 90 degrees. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Actor", meta = (Units = "Degrees"))
	float ActorYaw = 0.f;

	/** Offset of the actor from the opening centre, in opening space (X out of the wall, Y along it, Z up), cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Actor")
	FVector ActorOffset = FVector::ZeroVector;

	/** The actor's X axis points out of the Outer side. Off: it points out of the Inner side. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Actor")
	bool bFaceOutside = true;

	/** Passed to the actor; the example door hangs its leaf on this side. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Actor")
	EDABHingeSide HingeSide = EDABHingeSide::Left;
};

/** What an insertion actor is told about its opening (IDABInsertionActor::DAB_Configure). Lengths in cm. */
USTRUCT(BlueprintType)
struct DABTOOLBREACH_API FDABOpeningInfo
{
	GENERATED_BODY()

	/** Opening width and height after clamping: the hole that is actually cut. */
	UPROPERTY(BlueprintReadOnly, Category = "DAB")
	float Width = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "DAB")
	float Height = 0.f;

	/** Opening bottom above the interior floor. */
	UPROPERTY(BlueprintReadOnly, Category = "DAB")
	float Sill = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "DAB")
	float WallThickness = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "DAB")
	FName PresetName;

	UPROPERTY(BlueprintReadOnly, Category = "DAB")
	EDABInsertionKind Kind = EDABInsertionKind::Door;

	UPROPERTY(BlueprintReadOnly, Category = "DAB")
	EDABHingeSide HingeSide = EDABHingeSide::Left;

	/** The actor's X axis points out of the wall's Outer face. */
	UPROPERTY(BlueprintReadOnly, Category = "DAB")
	bool bFacesOutside = true;

	/** The DAB wall (an ADABWall) and its two pillars (ADABColumn). */
	UPROPERTY(BlueprintReadOnly, Category = "DAB")
	TObjectPtr<AActor> Wall;

	UPROPERTY(BlueprintReadOnly, Category = "DAB")
	TObjectPtr<AActor> ColumnA;

	UPROPERTY(BlueprintReadOnly, Category = "DAB")
	TObjectPtr<AActor> ColumnB;
};

/** A named bundle of thickness and materials, applied to many walls at once. */
USTRUCT(BlueprintType)
struct DABTOOLBREACH_API FDABWallStyle
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wall Style")
	FName Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wall Style", meta = (ClampMin = "1", Units = "cm"))
	float Thickness = 20.f;

	/** Empty uses the project's default for that slot. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wall Style")
	TSoftObjectPtr<UMaterialInterface> OuterMaterial;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wall Style")
	TSoftObjectPtr<UMaterialInterface> InnerMaterial;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wall Style")
	TSoftObjectPtr<UMaterialInterface> EdgeMaterial;
};
