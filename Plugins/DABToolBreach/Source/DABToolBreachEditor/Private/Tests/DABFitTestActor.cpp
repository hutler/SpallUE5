#include "DABFitTestActor.h"

#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "UObject/ConstructorHelpers.h"

ADABFitTestActor::ADABFitTestActor()
{
	PrimaryActorTick.bCanEverTick = false;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));

	Box = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Box"));
	Box->SetupAttachment(GetRootComponent());
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	Box->SetStaticMesh(Cube.Object);
	Box->SetRelativeLocation(FVector(30.0, 50.0, 120.0));
	Box->SetRelativeScale3D(FVector(0.1, 1.0, 2.2));

	Trigger = CreateDefaultSubobject<USphereComponent>(TEXT("Trigger"));
	Trigger->SetupAttachment(GetRootComponent());
	Trigger->SetSphereRadius(300.f);

	Helper = CreateEditorOnlyDefaultSubobject<UStaticMeshComponent>(TEXT("Helper"));
	Helper->SetupAttachment(GetRootComponent());
	Helper->SetStaticMesh(Cube.Object);
	Helper->SetRelativeScale3D(FVector(3.0));
}
