#include "DABExampleDoor.h"

#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DABToolSettings.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Pawn.h"
#include "UObject/ConstructorHelpers.h"

ADABExampleDoor::ADABExampleDoor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	Hinge = CreateDefaultSubobject<USceneComponent>(TEXT("Hinge"));
	Hinge->SetupAttachment(Root);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	Leaf = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Leaf"));
	Leaf->SetupAttachment(Hinge);
	Leaf->SetStaticMesh(Cube.Object);
	Leaf->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);

	Trigger = CreateDefaultSubobject<UBoxComponent>(TEXT("Trigger"));
	Trigger->SetupAttachment(Root);
	Trigger->SetCollisionProfileName(TEXT("Trigger"));
	Trigger->OnComponentBeginOverlap.AddDynamic(this, &ADABExampleDoor::OnTriggerBegin);
	Trigger->OnComponentEndOverlap.AddDynamic(this, &ADABExampleDoor::OnTriggerEnd);
}

float ADABExampleDoor::GetOpenYaw() const
{
	// Left hinge sits at +Y and the leaf points to -Y; -90 turns it to -X, away from the Outer face.
	return LastInfo.HingeSide == EDABHingeSide::Left ? -90.f : 90.f;
}

void ADABExampleDoor::DAB_Configure_Implementation(const FDABOpeningInfo& Info)
{
	LastInfo = Info;
	const float Width = FMath::Max(1.f, Info.Width);
	const float Height = FMath::Max(1.f, Info.Height);
	const float LeafWidth = FMath::Max(1.f, Width - 2.f * Clearance);
	const float LeafHeight = FMath::Max(1.f, Height - Clearance);
	const float HingeY = (Info.HingeSide == EDABHingeSide::Left ? 1.f : -1.f) * (0.5f * Width - Clearance);

	Hinge->SetRelativeLocation(FVector(0.0, HingeY, 0.0));
	Hinge->SetRelativeRotation(FRotator(0.0, OpenAmount * GetOpenYaw(), 0.0));
	// The leaf runs from the hinge towards the other jamb; the engine cube is 100 cm, centred.
	const float Towards = Info.HingeSide == EDABHingeSide::Left ? -1.f : 1.f;
	Leaf->SetRelativeLocation(FVector(0.0, Towards * 0.5f * LeafWidth, 0.5f * LeafHeight));
	Leaf->SetRelativeScale3D(FVector(LeafThickness / 100.f, LeafWidth / 100.f, LeafHeight / 100.f));
	Leaf->SetMaterial(0, UDABToolSettings::ResolveMaterial(UDABToolSettings::Get()->FrameMaterial));

	Trigger->SetRelativeLocation(FVector(0.0, 0.0, 0.5f * Height));
	Trigger->SetBoxExtent(FVector(120.0, 0.5f * Width, 0.5f * Height));
}

bool ADABExampleDoor::DAB_GetDesiredOpening_Implementation(float& Width, float& Height) const
{
	if (!bUseOwnSize)
	{
		return false;
	}
	Width = OwnSize.X;
	Height = OwnSize.Y;
	return true;
}

void ADABExampleDoor::SetDoorOpen(bool bOpen)
{
	TargetAmount = bOpen ? 1.f : 0.f;
	SetActorTickEnabled(true);
}

void ADABExampleDoor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	OpenAmount = FMath::FInterpConstantTo(OpenAmount, TargetAmount, DeltaSeconds, 1.f / FMath::Max(0.05f, SwingTime));
	Hinge->SetRelativeRotation(FRotator(0.0, OpenAmount * GetOpenYaw(), 0.0));
	if (FMath::IsNearlyEqual(OpenAmount, TargetAmount))
	{
		SetActorTickEnabled(false);
	}
}

void ADABExampleDoor::OnTriggerBegin(UPrimitiveComponent*, AActor* OtherActor, UPrimitiveComponent*, int32, bool, const FHitResult&)
{
	if (Cast<APawn>(OtherActor))
	{
		SetDoorOpen(true);
	}
}

void ADABExampleDoor::OnTriggerEnd(UPrimitiveComponent*, AActor* OtherActor, UPrimitiveComponent*, int32)
{
	if (Cast<APawn>(OtherActor))
	{
		SetDoorOpen(false);
	}
}
