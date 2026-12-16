#include "DABWall.h"

#include "Components/DynamicMeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DABBuilderSubsystem.h"
#include "DABColumn.h"
#include "DABInsertionActor.h"
#include "DABInsertionComponent.h"
#include "DABInsertionPresetAsset.h"
#include "DABPrivate.h"
#include "DABToolSettings.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/CoreMisc.h"
#include "Misc/PackageName.h"
#include "SpallPanel.h"
#include "SpallPanelPreset.h"
#include "UDynamicMesh.h"

#if WITH_EDITOR
#include "ScopedTransaction.h"
#endif

#define LOCTEXT_NAMESPACE "DABWall"

namespace
{
	const FName ManagedTag(TEXT("DAB.Managed"));

	/**
	 * The actor's box in opening space at scale 1, turned by Yaw: what Actor Fit measures. Only what shows in the game
	 * counts: IsVisible() is false for anything hidden in game (every trigger shape, by default), and editor-only parts
	 * do not exist in the game. Either would make a door seem metres wide. False: nothing to measure.
	 */
	bool MeasureInsertionActor(const AActor* Actor, double Yaw, FBox& OutBox)
	{
		OutBox = FBox(ForceInit);
		if (!IsValid(Actor))
		{
			return false;
		}
		const FTransform ActorTransform = Actor->GetActorTransform();
		const FTransform Turn(FRotator(0.0, Yaw, 0.0));
		TInlineComponentArray<UPrimitiveComponent*> Primitives(Actor);
		for (const UPrimitiveComponent* Primitive : Primitives)
		{
			if (!Primitive->IsRegistered() || Primitive->IsEditorOnly() || !Primitive->IsVisible())
			{
				continue;
			}
			// Relative to the actor, so the scale a previous fit gave the actor is not measured again.
			const FTransform InOpening = Primitive->GetComponentTransform().GetRelativeTransform(ActorTransform) * Turn;
			OutBox += Primitive->CalcBounds(InOpening).GetBox();
		}
		return OutBox.IsValid && OutBox.GetSize().Y > UE_KINDA_SMALL_NUMBER && OutBox.GetSize().Z > UE_KINDA_SMALL_NUMBER;
	}

	/**
	 * The preset's actor class, or null. A Blueprint path whose package does not exist is reported missing
	 * without a load attempt, so a deleted Blueprint does not spam the log on every rebuild.
	 */
	UClass* ResolveActorClass(const FDABInsertionPreset& Preset, bool& bOutMissing)
	{
		bOutMissing = false;
		if (Preset.ActorClass.IsNull())
		{
			return nullptr;
		}
		const FString PackageName = Preset.ActorClass.ToSoftObjectPath().GetLongPackageName();
		if (!PackageName.StartsWith(TEXT("/Script/")) && !FPackageName::DoesPackageExist(PackageName))
		{
			bOutMissing = true;
			return nullptr;
		}
		UClass* Class = Preset.ActorClass.LoadSynchronous();
		bOutMissing = Class == nullptr;
		return Class;
	}
}

ADABWall::ADABWall()
{
	PrimaryActorTick.bCanEverTick = false;

	Mesh = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("Mesh"));
	Mesh->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	Mesh->SetComplexAsSimpleCollisionEnabled(true, false);
	SetRootComponent(Mesh);

	FrameMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("FrameMesh"));
	FrameMesh->SetupAttachment(Mesh);
	FrameMesh->SetVisibility(false);
	FrameMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);

	InsertionHandle = CreateDefaultSubobject<UDABInsertionComponent>(TEXT("InsertionHandle"));
	InsertionHandle->SetupAttachment(Mesh);
	InsertionHandle->SetVisibility(false);
}

bool ADABWall::Joins(const ADABColumn* Column) const
{
	return Column && (ColumnA == Column || ColumnB == Column);
}

bool ADABWall::Joins(const ADABColumn* First, const ADABColumn* Second) const
{
	return First && Second && ((ColumnA == First && ColumnB == Second) || (ColumnA == Second && ColumnB == First));
}

ADABColumn* ADABWall::GetOtherColumn(const ADABColumn* Column) const
{
	if (ColumnA == Column)
	{
		return ColumnB;
	}
	return ColumnB == Column ? ColumnA.Get() : nullptr;
}

FDABWallLayout ADABWall::ComputeLayout() const
{
	if (!IsValid(ColumnA) || !IsValid(ColumnB))
	{
		FDABWallLayout Missing;
		Missing.Warnings.Add(TEXT("The wall has lost one of its pillars."));
		return Missing;
	}
	FDABWallInput Input;
	Input.A = ColumnA->GetFootprint();
	Input.B = ColumnB->GetFootprint();
	Input.Thickness = Thickness;
	Input.Alignment = Alignment;
	Input.bFlipSides = bFlipSides;
	return DABGeometry::ComputeWallLayout(Input);
}

TArray<FName> ADABWall::GetInsertionPresetNames() const
{
	return DABPresets::GetNames();
}

bool ADABWall::FindInsertionPreset(FDABInsertionPreset& OutPreset) const
{
	return bHasInsertion && DABPresets::Find(InsertionPreset, OutPreset);
}

void ADABWall::ApplyPresetSizes(const FDABInsertionPreset& Preset)
{
	InsertionWidth = Preset.Width;
	InsertionHeight = Preset.Height;
	InsertionVerticalOffset = Preset.DefaultSill;
}

FDABOpeningInput ADABWall::MakeOpeningInput(const FDABInsertionPreset* Preset) const
{
	FDABOpeningInput In;
	In.bEnabled = bHasInsertion;
	In.Width = InsertionWidth;
	In.Height = InsertionHeight;
	In.HorizontalOffset = InsertionHorizontalOffset;
	In.Sill = InsertionVerticalOffset;
	if (!Preset)
	{
		In.Kind = InsertionVerticalOffset > 0.f ? EDABInsertionKind::Window : EDABInsertionKind::Door;
		In.FrameMode = EDABFrameMode::None;
		return In;
	}
	In.Kind = Preset->Kind;
	In.FrameMode = Preset->FrameMode;
	In.FrameWidth = Preset->FrameWidth;
	In.FrameExtraDepth = Preset->FrameExtraDepth;
	float Width = 0.f;
	float Height = 0.f;
	FBox Box;
	if (Preset->bOpeningSizeFromActor && DABInsertionCalls::GetDesiredOpening(InsertionActor, Width, Height))
	{
		In.Width = Width;
		In.Height = Height;
	}
	else if (Preset->ActorFit == EDABActorFit::OpeningFitsActor && MeasureInsertionActor(InsertionActor, Preset->ActorYaw, Box))
	{
		In.Width = Box.GetSize().Y + 2.0 * Preset->ActorFitMargin;
		In.Height = Box.GetSize().Z + Preset->ActorFitMargin;
	}
	return In;
}

void ADABWall::Rebuild()
{
	const UDABToolSettings* Settings = UDABToolSettings::Get();
	const FDABWallLayout Layout = ComputeLayout();
	Warnings = Layout.Warnings;

	FDABInsertionPreset Preset;
	const bool bPreset = FindInsertionPreset(Preset);
	if (bHasInsertion && !bPreset)
	{
		Warnings.Add(FString::Printf(TEXT("Insertion preset '%s' not found: the opening keeps its own size, with no frame and no actor."), *InsertionPreset.ToString()));
	}
	if (bPreset)
	{
		bool bMissing = false;
		ResolveActorClass(Preset, bMissing);
		if (bMissing)
		{
			Warnings.Add(FString::Printf(TEXT("The preset's actor class '%s' could not be found: the opening has no actor."), *Preset.ActorClass.ToString()));
		}
		FBox Box;
		if (Preset.ActorFit != EDABActorFit::None && IsValid(InsertionActor) && !MeasureInsertionActor(InsertionActor, Preset.ActorYaw, Box))
		{
			Warnings.Add(FString::Printf(TEXT("The insertion actor '%s' has nothing visible to measure: it is placed without fitting, and the opening keeps its own size."), *InsertionActor->GetActorNameOrLabel()));
		}
	}

	CachedOpening = DABGeometry::ComputeOpening(Layout, MakeOpeningInput(bPreset ? &Preset : nullptr));
	Warnings.Append(CachedOpening.Warnings);

	if (Layout.bValid)
	{
		SetActorTransform(Layout.Transform);
	}
	DABGeometry::BuildWall(*Mesh->GetDynamicMesh(), Layout, &CachedOpening, Settings->UVTileSize);

	auto Pick = [](UMaterialInterface* Own, const TSoftObjectPtr<UMaterialInterface>& Default)
	{
		return Own ? Own : UDABToolSettings::ResolveMaterial(Default);
	};
	UMaterialInterface* Frame = (bPreset && !Preset.FrameMaterial.IsNull())
		? UDABToolSettings::ResolveMaterial(Preset.FrameMaterial)
		: Pick(FrameMaterial, Settings->FrameMaterial);
	UMaterialInterface* Inner = Pick(InnerMaterial, Settings->WallInnerMaterial);
	const bool bInnerBothSides = bIsPartition && bPartitionInnerBothSides;
	Mesh->ConfigureMaterialSet({
		bInnerBothSides ? Inner : Pick(OuterMaterial, Settings->WallOuterMaterial),
		Inner,
		Pick(EdgeMaterial, Settings->WallEdgeMaterial),
		Pick(RevealMaterial, Settings->RevealMaterial),
		Frame });

	UpdateFrameMesh(CachedOpening, bPreset ? &Preset : nullptr);
	UpdateHandle(CachedOpening);
	PlaceInsertionActor(Layout, CachedOpening, bPreset ? &Preset : nullptr);
}

void ADABWall::UpdateFrameMesh(const FDABOpeningLayout& Opening, const FDABInsertionPreset* Preset)
{
	const bool bWanted = Opening.bValid && Preset && Preset->FrameMode == EDABFrameMode::StaticMesh;
	UStaticMesh* Asset = (bWanted && !Preset->FrameMesh.IsNull()) ? Preset->FrameMesh.LoadSynchronous() : nullptr;
	if (bWanted && Preset->FrameMesh.IsNull())
	{
		Warnings.Add(FString::Printf(TEXT("The preset '%s' has a static mesh frame but no frame mesh: the opening has no frame. Pick a mesh, or set Frame Mode to Procedural or None."), *Preset->Name.ToString()));
	}
	else if (bWanted && !Asset)
	{
		Warnings.Add(FString::Printf(TEXT("The preset's frame mesh '%s' could not be loaded: the opening has no frame."), *Preset->FrameMesh.ToString()));
	}
	// Overrides are per component and stay until removed: a cleared Frame Material or a new mesh must not keep the old one.
	FrameMesh->EmptyOverrideMaterials();
	if (!Asset)
	{
		FrameMesh->SetStaticMesh(nullptr);
		FrameMesh->SetVisibility(false);
		FrameMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		return;
	}
	FrameMesh->SetStaticMesh(Asset);
	FrameMesh->SetVisibility(true);
	FrameMesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	FrameMesh->SetRelativeLocationAndRotation(Opening.GetBottomCentre(), FRotator::ZeroRotator);
	const FVector Scale = bScaleFrameToOpening
		? FVector(Opening.Width / FMath::Max(1.f, Preset->Width), 1.0, Opening.Height / FMath::Max(1.f, Preset->Height))
		: FVector::OneVector;
	FrameMesh->SetRelativeScale3D(Scale);
	if (!Preset->FrameMaterial.IsNull())
	{
		FrameMesh->SetMaterial(0, UDABToolSettings::ResolveMaterial(Preset->FrameMaterial));
	}
}

void ADABWall::UpdateHandle(const FDABOpeningLayout& Opening)
{
	if (!Opening.bValid)
	{
		InsertionHandle->SetVisibility(false);
		return;
	}
	InsertionHandle->SetVisibility(true);
	InsertionHandle->SetBoxExtent(FVector(0.5 * Opening.Width, 0.5 * Thickness + 1.0, 0.5 * Opening.Height), false);
	InsertionHandle->SetRelativeLocationAndRotation(Opening.GetCentre(), FRotator::ZeroRotator);
	InsertionHandle->SetRelativeScale3D(FVector::OneVector);
}

void ADABWall::PlaceInsertionActor(const FDABWallLayout& Layout, const FDABOpeningLayout& Opening, const FDABInsertionPreset* Preset)
{
	if (!IsValid(InsertionActor) || InsertionActor->IsActorBeingDestroyed() || !Opening.bValid)
	{
		return;
	}
	// Bottom centre of the opening on the wall's centre plane, X out of the Outer face (or the Inner one).
	const bool bFaceOutside = Preset ? Preset->bFaceOutside : true;
	const double Yaw = (Layout.OuterSign > 0.0 ? 90.0 : -90.0) + (bFaceOutside ? 0.0 : 180.0);
	const FTransform OpeningFrame = FTransform(FRotator(0.0, Yaw, 0.0), Opening.GetBottomCentre()) * GetActorTransform();
	FTransform InOpening = FTransform::Identity;
	if (Preset)
	{
		const FQuat Turn = FRotator(0.0, Preset->ActorYaw, 0.0).Quaternion();
		FVector Shift = FVector::ZeroVector;
		FVector Scale = FVector::OneVector;
		FBox Box;
		if (Preset->ActorFit != EDABActorFit::None && MeasureInsertionActor(InsertionActor, Preset->ActorYaw, Box))
		{
			// Stretch in opening space (along the wall and up), then centre the actor's box bottom on the opening's.
			FVector Stretch = FVector::OneVector;
			if (Preset->ActorFit == EDABActorFit::ActorFitsOpening)
			{
				const double Margin = Preset->ActorFitMargin;
				Stretch.Y = FMath::Max(1.0, Opening.Width - 2.0 * Margin) / Box.GetSize().Y;
				Stretch.Z = FMath::Max(1.0, Opening.Height - Margin) / Box.GetSize().Z;
			}
			Shift = -(Stretch * FVector(Box.GetCenter().X, Box.GetCenter().Y, Box.Min.Z));
			// The same stretch in the actor's own axes (an actor scales before it turns): exact for 90-degree steps.
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				FVector Unit = FVector::ZeroVector;
				Unit[Axis] = 1.0;
				const FVector Dir = Turn.RotateVector(Unit).GetAbs();
				Scale[Axis] = Dir.X * Stretch.X + Dir.Y * Stretch.Y + Dir.Z * Stretch.Z;
			}
		}
		InOpening = FTransform(Turn, Shift + Preset->ActorOffset, Scale);
	}
	const FTransform World = InOpening * OpeningFrame;
	if (!DABPrivate::IsTransacting() && InsertionActor->GetAttachParentActor() != this && !InsertionActor->ActorHasTag(BakedInsertionTag))
	{
		InsertionActor->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
	}
	InsertionActor->SetActorTransform(World);

	{
		FDABOpeningInfo Info;
		Info.Width = Opening.Width;
		Info.Height = Opening.Height;
		Info.Sill = Opening.Sill;
		Info.WallThickness = Thickness;
		Info.PresetName = InsertionPreset;
		Info.Kind = Preset ? Preset->Kind : EDABInsertionKind::Door;
		Info.HingeSide = Preset ? Preset->HingeSide : EDABHingeSide::Left;
		Info.bFacesOutside = bFaceOutside;
		Info.Wall = this;
		Info.ColumnA = ColumnA;
		Info.ColumnB = ColumnB;
		DABInsertionCalls::Configure(InsertionActor, Info);
	}
}

void ADABWall::SyncInsertionActor()
{
	FDABInsertionPreset Preset;
	UClass* Desired = nullptr;
	if (FindInsertionPreset(Preset))
	{
		bool bMissing = false;
		Desired = ResolveActorClass(Preset, bMissing);
	}

	// Gone without the editor's delete event (which removes the opening): forget it, and respawn below if the preset still wants one.
	if (InsertionActor && (!IsValid(InsertionActor) || InsertionActor->IsActorBeingDestroyed()))
	{
		Modify();
		InsertionActor = nullptr;
	}
	if (InsertionActor && InsertionActor->GetClass() != Desired)
	{
		DestroyInsertionActor();
	}
	if (!InsertionActor && Desired)
	{
		FActorSpawnParameters Params;
		Params.OverrideLevel = GetLevel();
		const FTransform SpawnAt = GetActorTransform();
		if (AActor* Spawned = GetWorld()->SpawnActor(Desired, &SpawnAt, Params))
		{
			Modify();
			InsertionActor = Spawned;
			Spawned->Tags.AddUnique(ManagedTag);
#if WITH_EDITOR
			Spawned->SetActorLabel(FString::Printf(TEXT("%s_%s"), *GetActorLabel(), *InsertionPreset.ToString().Replace(TEXT(" "), TEXT(""))));
#endif
		}
	}
}

void ADABWall::DestroyInsertionActor()
{
	// Forgotten first: the editor reacts to a hand-deleted door or window by removing the opening (DABToolEditor),
	// and it must not take the wall's own destroy, a preset swap say, for one.
	AActor* Doomed = InsertionActor;
	Modify();
	InsertionActor = nullptr;
	if (IsValid(Doomed) && !Doomed->IsActorBeingDestroyed())
	{
#if WITH_EDITOR
		GetWorld()->EditorDestroyActor(Doomed, true);
#else
		Doomed->Destroy();
#endif
	}
}

void ADABWall::OnInsertionHandleMoved(const FVector& RelativeLocation)
{
	const FDABWallLayout Layout = ComputeLayout();
	FDABInsertionPreset Preset;
	const bool bPreset = FindInsertionPreset(Preset);
	FDABOpeningInput In = MakeOpeningInput(bPreset ? &Preset : nullptr);
	const FDABOpeningLayout Current = DABGeometry::ComputeOpening(Layout, In);
	if (!Current.bValid)
	{
		Rebuild();
		return;
	}
	In.HorizontalOffset = RelativeLocation.X - Layout.GetVisibleMid();
	In.Sill = RelativeLocation.Z - Layout.FloorZ - 0.5 * Current.Height;
	const FDABOpeningLayout Moved = DABGeometry::ComputeOpening(Layout, In);

	Modify();
	InsertionHorizontalOffset = float(Moved.HorizontalOffset);
	InsertionVerticalOffset = float(Moved.Sill);
	Rebuild();
}

void ADABWall::SetInsertionPreset(FName PresetName)
{
	SetInsertionPresetAt(PresetName, 0.f);
}

void ADABWall::SetInsertionPresetAt(FName PresetName, float HorizontalOffset)
{
#if WITH_EDITOR
	const FScopedTransaction Transaction(LOCTEXT("SetInsertion", "DAB: Set door or window"));
#endif
	Modify();
	bHasInsertion = true;
	InsertionPreset = PresetName;
	InsertionHorizontalOffset = HorizontalOffset;
	FDABInsertionPreset Preset;
	if (DABPresets::Find(PresetName, Preset))
	{
		ApplyPresetSizes(Preset);
	}
	SyncInsertionActor();
	Rebuild();
}

void ADABWall::ClearInsertion()
{
#if WITH_EDITOR
	const FScopedTransaction Transaction(LOCTEXT("ClearInsertion", "DAB: Remove door or window"));
#endif
	Modify();
	bHasInsertion = false;
	SyncInsertionActor();
	Rebuild();
}

void ADABWall::ApplySettingsDefaults()
{
	Thickness = UDABToolSettings::Get()->DefaultWallThickness;
}

void ADABWall::FlipSides()
{
#if WITH_EDITOR
	const FScopedTransaction Transaction(LOCTEXT("FlipSides", "DAB: Flip wall sides"));
#endif
	Modify();
	bFlipSides = !bFlipSides;
	Rebuild();
}

void ADABWall::PostActorCreated()
{
	Super::PostActorCreated();
	if (!DABPrivate::IsImportingT3D())
	{
		ApplySettingsDefaults();
	}
}

const FName ADABWall::BakedInsertionTag(TEXT("DAB.BakedInsertion"));

void ADABWall::Destroyed()
{
	if (UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(this))
	{
		Builder->OnWallDestroyed(this);
	}
	// The insertion actor belongs to the wall: it goes in the same undo step. Once a bake has detached it, it
	// belongs to the baked building and stays.
	if (IsValid(InsertionActor) && !InsertionActor->IsActorBeingDestroyed() && !InsertionActor->ActorHasTag(BakedInsertionTag))
	{
		DestroyInsertionActor();
	}
	Super::Destroyed();
}

#if WITH_EDITOR
// Also the undo/redo path (UObject::PostEditUndo -> PostEditChange), see ADABColumn. During an undo nothing
// is spawned or destroyed: the transaction restores the insertion actor itself.
void ADABWall::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	if (!IsValid(this))
	{
		return;
	}
	if (!GIsTransacting)
	{
		const FName Changed = PropertyChangedEvent.GetPropertyName();
		const bool bPicked = Changed == GET_MEMBER_NAME_CHECKED(ADABWall, InsertionPreset);
		const bool bTurnedOnEmpty = Changed == GET_MEMBER_NAME_CHECKED(ADABWall, bHasInsertion) && bHasInsertion && InsertionPreset.IsNone();
		if (bTurnedOnEmpty)
		{
			const TArray<FName> Names = GetInsertionPresetNames();
			InsertionPreset = Names.Num() > 0 ? Names[0] : NAME_None;
		}
		FDABInsertionPreset Preset;
		if ((bPicked || bTurnedOnEmpty) && FindInsertionPreset(Preset))
		{
			ApplyPresetSizes(Preset);
		}
		SyncInsertionActor();
	}
	Rebuild();
}

void ADABWall::PostEditMove(bool bFinished)
{
	Super::PostEditMove(bFinished);
	// A wall goes where its pillars put it: dragging it snaps it back.
	Rebuild();
}
#endif

// ---- Destruction (DABToolBreach: Spall) ----

const TCHAR* ADABWall::DefaultSpallPresetPath = TEXT("/Spall/Presets/DA_Spall_DABWall20.DA_Spall_DABWall20");

USpallPanelPreset* ADABWall::GetSpallPreset() const
{
	return SpallPreset ? SpallPreset.Get() : LoadObject<USpallPanelPreset>(nullptr, DefaultSpallPresetPath);
}

FDABSpallPlan ADABWall::ComputeSpallPlan() const
{
	FDABSpallPlan Plan;
	const FDABWallLayout Layout = ComputeLayout();
	if (!Layout.bValid) { return Plan; }
	const double U0 = Layout.VisibleStart, U1 = Layout.VisibleEnd;
	const double Width = U1 - U0;
	if (Width < 1.0) { return Plan; }
	const USpallPanelPreset* Preset = GetSpallPreset();
	const double T = Preset && Preset->TotalThicknessCm() > 0.f ? Preset->TotalThicknessCm() : Thickness;
	// The panel's front face is its +Y; centre its thickness on the wall's.
	const double YMid = 0.5 * (Layout.YMin + Layout.YMax);
	Plan.Transform = FTransform(FVector(U0, YMid + 0.5 * T, 0.0)) * Layout.Transform;
	Plan.WidthCm = Width;
	Plan.HeightCm = Layout.Height;
	Plan.OutlineCm = {FVector2D(0.0, Layout.BottomAt(U0)), FVector2D(Width, Layout.BottomAt(U1)),
		FVector2D(Width, Layout.TopAt(U1)), FVector2D(0.0, Layout.TopAt(U0))};
	// The opening exactly as Rebuild cuts it (CachedOpening is not a property, so play worlds recompute it).
	FDABInsertionPreset Insertion;
	const bool bPreset = FindInsertionPreset(Insertion);
	const FDABOpeningLayout Opening = DABGeometry::ComputeOpening(Layout, MakeOpeningInput(bPreset ? &Insertion : nullptr));
	if (bHasInsertion && Opening.bValid && Opening.Cutter.IsValid)
	{
		const FVector2D Min(FMath::Clamp(Opening.Cutter.Min.X - U0, 0.0, Width), Opening.Cutter.Min.Z);
		const FVector2D Max(FMath::Clamp(Opening.Cutter.Max.X - U0, 0.0, Width), Opening.Cutter.Max.Z);
		if (Max.X > Min.X && Max.Y > Min.Y) { Plan.OpeningsCm.Add(FBox2D(Min, Max)); }
	}
	Plan.bValid = true;
	return Plan;
}

bool ADABWall::IsTopHeld() const
{
	if (SpallTopHold != EDABSpallTopHold::Auto) { return SpallTopHold == EDABSpallTopHold::Held; }
	const UWorld* World = GetWorld();
	const FDABWallLayout Layout = ComputeLayout();
	if (!World || !Layout.bValid) { return false; }
	FCollisionQueryParams Params(SCENE_QUERY_STAT(DABWallCeiling), /*bTraceComplex*/ false, this);
	if (ColumnA) { Params.AddIgnoredActor(ColumnA); }
	if (ColumnB) { Params.AddIgnoredActor(ColumnB); }
	if (SpallPanel) { Params.AddIgnoredActor(SpallPanel); }
	const double YMid = 0.5 * (Layout.YMin + Layout.YMax);
	int32 Hits = 0;
	for (const double F : {0.25, 0.5, 0.75})
	{
		const double X = FMath::Lerp(Layout.VisibleStart, Layout.VisibleEnd, F);
		const FVector Top = Layout.Transform.TransformPosition(FVector(X, YMid, Layout.TopAt(X)));
		FHitResult Hit;
		if (World->LineTraceSingleByChannel(Hit, Top + FVector(0.0, 0.0, 1.0), Top + FVector(0.0, 0.0, 30.0), ECC_WorldStatic, Params)) { ++Hits; }
	}
	return Hits >= 2;
}

int32 ADABWall::GetEffectiveSpallPanelId() const
{
	if (SpallPanelId != 0) { return SpallPanelId; }
	// The same map gives the same path on every machine; play-in-editor copies carry a prefix the others lack.
	const int32 Id = int32(GetTypeHash(UWorld::RemovePIEPrefix(GetPathName())) & 0x7fffffff);
	return Id != 0 ? Id : 1;
}

ASpallPanel* ADABWall::FindBakedSpallPanel() const
{
	const ULevel* Level = GetLevel();
	if (!Level) { return nullptr; }
	const int32 Id = GetEffectiveSpallPanelId();
	for (AActor* Actor : Level->Actors)
	{
		ASpallPanel* Panel = Cast<ASpallPanel>(Actor);
		if (IsValid(Panel) && Panel != SpallPanel && Panel->PanelId == Id && Panel->ActorHasTag(BakedSpallPanelTag)) { return Panel; }
	}
	return nullptr;
}

const FName ADABWall::BakedSpallPanelTag(TEXT("DAB.BakedSpallPanel"));

ASpallPanel* ADABWall::BreakIntoPanel()
{
	if (SpallPanel) { return SpallPanel; }
	UWorld* World = GetWorld();
	if (ASpallPanel* Baked = FindBakedSpallPanel())
	{
		// A bake already put this wall's panel in the level (what a cooked game shows, where walls do not exist):
		// take it over rather than stand a second panel, with the same id, in the same place.
		Mesh->SetHiddenInGame(true);
		Mesh->SetVisibility(false);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		SpallPanel = Baked;
		return Baked;
	}
	const FDABSpallPlan Plan = ComputeSpallPlan();
	USpallPanelPreset* Preset = GetSpallPreset();
	if (!World || !Plan.bValid || !Preset)
	{
		UE_LOG(LogTemp, Warning, TEXT("DAB wall %s stays whole: %s"), *GetName(),
			!Plan.bValid ? TEXT("its layout is invalid") : TEXT("no Spall preset (run Tools/make_content.ps1)"));
		return nullptr;
	}
	FActorSpawnParameters Params;
	Params.Owner = this;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Params.bDeferConstruction = true;
	ASpallPanel* Panel = World->SpawnActor<ASpallPanel>(ASpallPanel::StaticClass(), Plan.Transform, Params);
	if (!Panel) { return nullptr; }
	Panel->WidthCm = float(Plan.WidthCm);
	Panel->HeightCm = float(Plan.HeightCm);
	Panel->Preset = Preset;
	Panel->OutlineCm = Plan.OutlineCm;
	Panel->OpeningsCm = Plan.OpeningsCm;
	Panel->PanelId = GetEffectiveSpallPanelId();
	// Held by its pillars and the floor; its top only under a ceiling (a pristine wall is held either way).
	Panel->Anchors.bMinU = true;
	Panel->Anchors.bMaxU = true;
	Panel->Anchors.bMinV = true;
	Panel->Anchors.bMaxV = IsTopHeld();
	Panel->FinishSpawning(Plan.Transform);
	// The wall stays (its pillars, door and window keep their links) but no longer shows or blocks.
	Mesh->SetHiddenInGame(true);
	Mesh->SetVisibility(false);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SpallPanel = Panel;
	return Panel;
}

void ADABWall::BeginPlay()
{
	Super::BeginPlay();
	if (bDestructible && GetWorld() && GetWorld()->IsGameWorld()) { BreakIntoPanel(); }
}

#undef LOCTEXT_NAMESPACE
