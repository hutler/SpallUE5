#pragma once

// The contract every Spall module shares (SPEC-spall-panel "Shared types"). Events carry the stimulus, never the
// response: what a stimulus does is looked up in each layer's material, on every machine alike. Everything replicated
// later is an integer already, so the network can come without changing this file.

#include "CoreMinimal.h"
#include "SpallGeometry.h"
#include "SpallTypes.generated.h"

class UPackageMap;
class USoundBase;
class USpallCutter;

/** The eight built-in stimuli. A project adds its own in USpallSettings::ProjectStimuli (tasks/optimization_plan.md B2):
 *  they take the values 8 and up, in list order, and travel in the same byte (SpallStimuli, SpallStimuli.h). */
UENUM(BlueprintType)
enum class ESpallStimulus : uint8
{
	Low,
	Medium,
	High,
	Full,
	Melee,
	ExplosionSmall,
	ExplosionLarge,
	HardBreach,
	Count UMETA(Hidden),                // the number of built-ins; the first project stimulus
	LastProject = 70 UMETA(Hidden)      // 8 + 63: so an ESpallStimulus a game replicates as a plain enum carries 7 bits
};

UENUM(BlueprintType)
enum class ESpallEventType : uint8
{
	Point,      // hits and melee
	Radial,     // explosions
	Snapshot    // a whole panel's state (the network's; not used by the local router)
};

UENUM(BlueprintType)
enum class ESpallResponseKind : uint8
{
	None,       // nothing happens, and the hit goes no further
	Cut,
	Shatter     // the whole piece under the hit drops (glass)
};

UENUM(BlueprintType)
enum class ESpallCutterShape : uint8
{
	Ellipse,
	Rect,
	Splinter,
	Radial,
	Custom      // the row's Cutter asset (tasks/optimization_plan.md B3); point hits only, a blast stays radial
};

UENUM(BlueprintType)
enum class ESpallLayerKind : uint8
{
	Sheet,
	Support
};

/** One row of a material's table: the material's answer to one stimulus. */
USTRUCT(BlueprintType)
struct SPALL_API FSpallResponse
{
	GENERATED_BODY()

#if WITH_EDITORONLY_DATA
	/** The stimulus this row answers (the row's title in the details panel; set by USpallMaterial, not edited). */
	UPROPERTY(VisibleAnywhere, Category = "Spall")
	FName Stimulus;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall")
	ESpallResponseKind Kind = ESpallResponseKind::Cut;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall")
	ESpallCutterShape Shape = ESpallCutterShape::Ellipse;

	/** Custom: the outline cut, scaled by the size and aspect below and turned by the shot as a Rect is. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall", meta = (EditCondition = "Shape == ESpallCutterShape::Custom", EditConditionHides))
	TObjectPtr<USpallCutter> Cutter;

	/** Cutter radius (half-length for Rect and Splinter) for the weakest hit of this stimulus, in cm. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall", meta = (ClampMin = "0.1"))
	float MinSizeCm = 2.f;

	/** ... and for the strongest; an event's Size (0..255) picks a value between them. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall", meta = (ClampMin = "0.1"))
	float MaxSizeCm = 6.f;

	/** Length over width for Rect, Splinter and Custom. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall", meta = (ClampMin = "1.0"))
	float Aspect = 1.f;

	/** The hit carries on to the next layer. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall")
	bool bPenetrates = true;

	/** Members under the cutter break, if their own material allows it. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall")
	bool bBreaksSupports = false;

	/** A cut landing this close to an earlier hole (edge to edge, x2) joins it. 0 = never. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall", meta = (ClampMin = "0.0"))
	float MergeRadiusCm = 1.5f;

	/** How torn the hole's edge is (Ellipse, Radial, and Custom when its cutter is jagged): 0 a clean polygon, 0.6 very
	 *  ragged. For a blast, Aspect stretches the hole along the panel's width (wood tears along its boards). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall", meta = (ClampMin = "0.0", ClampMax = "0.6"))
	float Jaggedness = 0.f;
};

/** A project's own stimulus (USpallSettings::ProjectStimuli). Its value is 8 + its place in the list. */
USTRUCT(BlueprintType)
struct SPALL_API FSpallStimulusDef
{
	GENERATED_BODY()

	/** Unique, and not a built-in's name. Materials name it in their project rows. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall")
	FName Name;

	/** A material without a row for this stimulus answers as it does to this built-in. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall")
	ESpallStimulus LikeBuiltIn = ESpallStimulus::Medium;

	/** Clients may predict and report it (a bullet). Off: only the server makes it, as with melee and explosions. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall")
	bool bClientMayReport = true;

	/** How editor tools show it. Not part of the list's network hash. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall")
	FLinearColor Color = FLinearColor(1.f, 0.55f, 0.1f);

	/** Played where this stimulus lands in a material that has no hit sound of its own (B9); one picked by the event's
	 *  seed. Each machine plays its own: not part of the list's network hash. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Sounds")
	TArray<TSoftObjectPtr<USoundBase>> HitSounds;

	/** Played when this stimulus breaks something (a piece falls out, a blast opens it, a member breaks) in a material
	 *  that has no break sound of its own (B9). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall|Sounds")
	TArray<TSoftObjectPtr<USoundBase>> BreakSounds;
};

/** A material's row for one project stimulus (USpallMaterial::ProjectResponses). */
USTRUCT(BlueprintType)
struct SPALL_API FSpallProjectResponse
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall", meta = (GetOptions = "Spall.SpallSettings.GetProjectStimulusNames"))
	FName Stimulus;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall")
	FSpallResponse Response;
};

/** One stimulus at one point of one panel: 86 bits on the wire for a hit with a built-in stimulus but HardBreach, 92 for
 *  HardBreach or a project stimulus; an explosion adds 16 (FSpallEvent::NetSerialize). */
USTRUCT(BlueprintType)
struct SPALL_API FSpallEvent
{
	GENERATED_BODY()

	/** The panel's saved id (unique per map; SPEC S-R2). */
	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	int32 PanelId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	ESpallEventType Type = ESpallEventType::Point;

	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	ESpallStimulus Stimulus = ESpallStimulus::Medium;

	/** Bit 0: the hit came from the back face. The only bit sent: SubmitEvent clears the others. */
	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	uint8 Flags = 0;

	/** Panel UV in 0.5 cm units; each component fits int16. */
	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	FIntPoint Pos = FIntPoint::ZeroValue;

	/** Point: picks the response size between min and max. Radial: radius in 2 cm steps. */
	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	uint8 Size = 0;

	/** 0..255 turns in the panel plane: the direction a splinter runs. */
	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	uint8 Dir = 0;

	/** Radial only: the members the blast resolved as broken. */
	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	int32 SupportBreakMask = 0;

	bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess);

	/** With exact input replication the position is a good seed, and the jitter still looks random (Siege's trick). */
	uint32 Seed() const;

	bool operator==(const FSpallEvent& O) const
	{
		return PanelId == O.PanelId && Type == O.Type && Stimulus == O.Stimulus && Flags == O.Flags && Pos == O.Pos &&
			Size == O.Size && Dir == O.Dir && SupportBreakMask == O.SupportBreakMask;
	}
};

template<>
struct TStructOpsTypeTraits<FSpallEvent> : public TStructOpsTypeTraitsBase2<FSpallEvent>
{
	enum { WithNetSerializer = true };
};

/** A piece a change produced: what was pulverised by a cut, or a whole piece that fell out. For debris and sound. */
USTRUCT(BlueprintType)
struct SPALL_API FSpallPiece
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	int32 LayerIndex = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	float AreaCm2 = 0.f;

	/** Centre of the piece in world space. */
	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	FVector Centre = FVector::ZeroVector;

	/** True for a piece that fell out whole; false for material a cut pulverised. */
	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	bool bDropped = false;

	/** The piece itself, in panel space (0.1 mm units): debris samples its chunks inside it (B8). Not reflected. */
	Spall::Geo::FPolygon Shape;
};

/** What one applied event did to a panel. */
USTRUCT(BlueprintType)
struct SPALL_API FSpallChange
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	FSpallEvent Event;

	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	bool bChanged = false;

	/** The hit point is now open through every sheet, and was not before. */
	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	bool bOpenedThrough = false;

	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	TArray<FSpallPiece> Pieces;

	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	TArray<int32> SupportsNowBroken;

	/** The shooter's own prediction, shown before the server confirmed it (its confirmation is not broadcast again). */
	UPROPERTY(BlueprintReadOnly, Category = "Spall")
	bool bPredicted = false;
};
