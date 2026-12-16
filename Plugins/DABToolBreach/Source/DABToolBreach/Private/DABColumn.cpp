#include "DABColumn.h"

#include "Components/DynamicMeshComponent.h"
#include "DABBuilderSubsystem.h"
#include "DABPrivate.h"
#include "DABToolSettings.h"
#include "Engine/CollisionProfile.h"
#include "Misc/CoreMisc.h"
#include "UDynamicMesh.h"

ADABColumn::ADABColumn()
{
	PrimaryActorTick.bCanEverTick = false;

	Mesh = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("Mesh"));
	Mesh->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	Mesh->SetComplexAsSimpleCollisionEnabled(true, false);
	SetRootComponent(Mesh);
}

double ADABColumn::GetFloorZ() const
{
	return GetActorLocation().Z + FloorBuffer;
}

FDABPillarFootprint ADABColumn::GetFootprint() const
{
	const FVector Location = GetActorLocation();
	FDABPillarFootprint Footprint;
	Footprint.Center = FVector2D(Location.X, Location.Y);
	Footprint.YawDegrees = GetActorRotation().Yaw;
	Footprint.HalfX = 0.5 * Width;
	Footprint.HalfY = 0.5 * Length;
	Footprint.BaseZ = Location.Z;
	Footprint.TopZ = Location.Z + GetTotalHeight();
	Footprint.FloorZ = Location.Z + FloorBuffer;
	Footprint.CeilingZ = Location.Z + FloorBuffer + Height;
	return Footprint;
}

void ADABColumn::ApplySettingsDefaults()
{
	const UDABToolSettings* Settings = UDABToolSettings::Get();
	Width = Settings->DefaultColumnWidth;
	Length = Settings->DefaultColumnLength;
	Height = Settings->DefaultColumnHeight;
	FloorBuffer = Settings->DefaultFloorBuffer;
	CeilingBuffer = Settings->DefaultCeilingBuffer;
}

void ADABColumn::RebuildMesh()
{
	const UDABToolSettings* Settings = UDABToolSettings::Get();

	Warnings.Reset();
	const FRotator Rotation = GetActorRotation();
	if (!FMath::IsNearlyZero(Rotation.Pitch, 0.01) || !FMath::IsNearlyZero(Rotation.Roll, 0.01))
	{
		Warnings.Add(TEXT("Only the pillar's yaw is used: walls ignore its pitch and roll."));
	}
	if (!GetActorScale3D().Equals(FVector::OneVector, 1e-4))
	{
		Warnings.Add(TEXT("Walls ignore the pillar's scale: size it with Width, Length and Height instead."));
	}

	DABGeometry::BuildColumn(*Mesh->GetDynamicMesh(), Width, Length, GetTotalHeight(), Settings->UVTileSize);
	UMaterialInterface* Resolved = Material ? Material.Get() : UDABToolSettings::ResolveMaterial(Settings->ColumnMaterial);
	Mesh->ConfigureMaterialSet({ Resolved });
}

void ADABColumn::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	RebuildMesh();
}

void ADABColumn::PostActorCreated()
{
	Super::PostActorCreated();
	// A paste or duplicate imports the original's values right after this; a fresh pillar takes the
	// project's defaults. Loaded pillars never come here, so changing the settings never resizes a level.
	if (!DABPrivate::IsImportingT3D())
	{
		ApplySettingsDefaults();
	}
}

void ADABColumn::Destroyed()
{
	if (UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(this))
	{
		Builder->OnColumnDestroyed(this);
	}
	Super::Destroyed();
}

#if WITH_EDITOR
// Also the undo/redo path: UObject::PostEditUndo calls PostEditChange, which lands here with no property
// (seen in a stack trace, 2026-10-22). So this is where meshes are rebuilt after an undo too. During an
// undo the transaction itself restores walls and links, so nothing may be spawned or destroyed here then.
void ADABColumn::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	if (!IsValid(this))
	{
		return;
	}
	RebuildMesh();

	if (UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(this))
	{
		const FName Changed = PropertyChangedEvent.GetMemberPropertyName();
		if (!GIsTransacting && Changed == GET_MEMBER_NAME_CHECKED(ADABColumn, LinkedColumns))
		{
			Builder->SyncLinks(this);
		}
		Builder->RebuildWallsOf(this);
		// Rooms: during an undo this only rebuilds; otherwise a typed-in position can open or close a room too.
		Builder->SyncRooms();
	}
}

void ADABColumn::PostEditMove(bool bFinished)
{
	Super::PostEditMove(bFinished);
	RebuildMesh();
	if (UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(this))
	{
		Builder->RebuildWallsOf(this);
		// Rooms (and so partitions) are worked out again when the drag ends.
		if (bFinished)
		{
			Builder->SyncRooms();
		}
	}
}
#endif
