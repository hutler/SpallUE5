#include "DABExampleWindow.h"

#include "Components/StaticMeshComponent.h"
#include "DABToolSettings.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "UObject/ConstructorHelpers.h"

ADABExampleWindow::ADABExampleWindow()
{
	PrimaryActorTick.bCanEverTick = false;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	Pane = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Pane"));
	Pane->SetupAttachment(Root);
	Pane->SetStaticMesh(Cube.Object);
	Pane->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);

	GlassMaterial = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/DABToolBreach/M_DAB_Glass.M_DAB_Glass")));
}

void ADABExampleWindow::DAB_Configure_Implementation(const FDABOpeningInfo& Info)
{
	LastInfo = Info;
	const float Width = FMath::Max(1.f, Info.Width - 2.f);
	const float Height = FMath::Max(1.f, Info.Height - 2.f);
	Pane->SetRelativeLocation(FVector(0.0, 0.0, 0.5f * Info.Height));
	Pane->SetRelativeScale3D(FVector(PaneThickness / 100.f, Width / 100.f, Height / 100.f));
	Pane->SetMaterial(0, UDABToolSettings::ResolveMaterial(GlassMaterial));
}
