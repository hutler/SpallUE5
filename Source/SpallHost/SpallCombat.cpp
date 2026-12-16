#include "SpallCombat.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Net/UnrealNetwork.h"
#include "UObject/ConstructorHelpers.h"

void ASpallTestPlayerState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASpallTestPlayerState, Kills);
	DOREPLIFETIME(ASpallTestPlayerState, Deaths);
}

ASpallTracer::ASpallTracer()
{
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cylinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Glow(TEXT("/Engine/EngineMaterials/EmissiveMeshMaterial.EmissiveMeshMaterial"));
	Beam = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Beam"));
	SetRootComponent(Beam);
	Flash = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Flash"));
	Flash->SetupAttachment(Beam);
	for (UStaticMeshComponent* C : { Beam.Get(), Flash.Get() })
	{
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCastShadow(false);
		C->SetMaterial(0, Glow.Object);
	}
	Beam->SetStaticMesh(Cylinder.Object);
	Flash->SetStaticMesh(Sphere.Object);
	SetReplicates(false);
	InitialLifeSpan = 0.07f;
}

int32 ASpallTracer::NumSpawned = 0;

void ASpallTracer::Spawn(UWorld* World, const FVector& Muzzle, const FVector& End)
{
	if (!World || World->GetNetMode() == NM_DedicatedServer) { return; }  // nobody there to see it
	const FVector Along = End - Muzzle;
	const double Length = Along.Size();
	if (Length < 1.0) { return; }
	// The engine cylinder is 100 cm tall along Z, centred: stand it on the segment's middle, Z along the shot.
	const FTransform At(FRotationMatrix::MakeFromZ(Along / Length).ToQuat(), Muzzle + Along * 0.5, FVector(0.012, 0.012, Length / 100.0));
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ASpallTracer* Tracer = World->SpawnActor<ASpallTracer>(ASpallTracer::StaticClass(), At, Params);
	if (!Tracer) { return; }
	++NumSpawned;
	const FLinearColor Hot(4.f, 3.f, 1.2f);
	for (UStaticMeshComponent* C : { Tracer->Beam.Get(), Tracer->Flash.Get() })
	{
		UMaterialInstanceDynamic* M = C->CreateAndSetMaterialInstanceDynamic(0);
		if (M) { M->SetVectorParameterValue(TEXT("Color"), Hot); }
	}
	// The flash sits at the muzzle, round, whatever the beam's stretch.
	Tracer->Flash->SetUsingAbsoluteScale(true);
	Tracer->Flash->SetWorldLocation(Muzzle);
	Tracer->Flash->SetWorldScale3D(FVector(0.09));
}
