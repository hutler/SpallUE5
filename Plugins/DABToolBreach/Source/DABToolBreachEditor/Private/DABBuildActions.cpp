#include "DABBuildActions.h"

#include "DABBake.h"
#include "Engine/StaticMeshActor.h"

#include "DABBuilderSubsystem.h"
#include "DABColumn.h"
#include "DABRoomVolumes.h"
#include "DABInsertionPresetAsset.h"
#include "DABToolSettings.h"
#include "DABWall.h"
#include "Editor.h"
#include "Engine/Selection.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "ScopedTransaction.h"
#include "Settings/LevelEditorViewportSettings.h"

#define LOCTEXT_NAMESPACE "DABBuildActions"

namespace
{
	/** Ray against an axis-aligned box: distance to the entry point (or 0 if starting inside), false on a miss. */
	bool RayBox(const FVector& Origin, const FVector& Dir, const FBox& Box, double& OutT)
	{
		double TMin = 0.0;
		double TMax = TNumericLimits<double>::Max();
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			if (FMath::Abs(Dir[Axis]) < 1e-12)
			{
				if (Origin[Axis] < Box.Min[Axis] || Origin[Axis] > Box.Max[Axis])
				{
					return false;
				}
				continue;
			}
			double T0 = (Box.Min[Axis] - Origin[Axis]) / Dir[Axis];
			double T1 = (Box.Max[Axis] - Origin[Axis]) / Dir[Axis];
			if (T0 > T1)
			{
				Swap(T0, T1);
			}
			TMin = FMath::Max(TMin, T0);
			TMax = FMath::Min(TMax, T1);
			if (TMin > TMax)
			{
				return false;
			}
		}
		OutT = TMin;
		return true;
	}

	/** A ray in an actor-like frame (yaw only; DAB pieces never pitch, roll or scale). */
	void ToLocal(const FTransform& Frame, const FRay& Ray, FVector& OutOrigin, FVector& OutDir)
	{
		OutOrigin = Frame.InverseTransformPositionNoScale(Ray.Origin);
		OutDir = Frame.InverseTransformVectorNoScale(Ray.Direction);
	}

	FString NameOf(const AActor* Actor)
	{
		return Actor ? Actor->GetActorLabel() : FString();
	}

	/** A surface a pillar can stand on faces up at least this much (slopes up to about 45 degrees). */
	constexpr double MinStandNormalZ = 0.7;

	/** How many side faces, ceilings and slopes a placement ray may pass through before giving up on geometry. */
	constexpr int32 MaxPassThroughs = 8;

	/**
	 * A new pillar shaped like Model (size, buffers, turn, material) standing at Location. Deferred, so it is built
	 * once and already that size (a new pillar takes the project's defaults when it is created, before construction).
	 */
	ADABColumn* SpawnColumnLike(UWorld* World, const ADABColumn* Model, const FVector& Location)
	{
		const FTransform Frame(FRotator(0.0, Model->GetActorRotation().Yaw, 0.0), Location);
		ADABColumn* Column = World->SpawnActorDeferred<ADABColumn>(ADABColumn::StaticClass(), Frame);
		if (Column)
		{
			Column->Width = Model->Width;
			Column->Length = Model->Length;
			Column->Height = Model->Height;
			Column->FloorBuffer = Model->FloorBuffer;
			Column->CeilingBuffer = Model->CeilingBuffer;
			Column->Material = Model->Material;
			Column->FinishSpawning(Frame);
		}
		return Column;
	}

	/** The pillar a ray hits first (by its box) and how far along the ray, or null. */
	ADABColumn* ColumnUnder(UWorld* World, const FRay& Ray, double& OutT)
	{
		ADABColumn* Best = nullptr;
		double BestT = TNumericLimits<double>::Max();
		for (TActorIterator<ADABColumn> It(World); It; ++It)
		{
			if (!IsValid(*It) || It->IsActorBeingDestroyed())
			{
				continue;
			}
			const FDABPillarFootprint F = It->GetFootprint();
			const FTransform Frame(FRotator(0.0, F.YawDegrees, 0.0), FVector(F.Center.X, F.Center.Y, F.BaseZ));
			FVector Origin, Dir;
			ToLocal(Frame, Ray, Origin, Dir);
			double T = 0.0;
			if (RayBox(Origin, Dir, FBox(FVector(-F.HalfX, -F.HalfY, 0.0), FVector(F.HalfX, F.HalfY, F.TopZ - F.BaseZ)), T) && T < BestT)
			{
				BestT = T;
				Best = *It;
			}
		}
		OutT = BestT;
		return Best;
	}
}

namespace DABBuildActions
{
	FVector SnapToGrid(const FVector& Point)
	{
		const ULevelEditorViewportSettings* Viewport = GetDefault<ULevelEditorViewportSettings>();
		const float Grid = GEditor ? GEditor->GetGridSize() : 0.f;
		if (Viewport && Viewport->GridEnabled && Grid > 0.f)
		{
			return FVector(FMath::GridSnap(Point.X, Grid), FMath::GridSnap(Point.Y, Grid), Point.Z);
		}
		return Point;
	}

	bool RayToGround(UWorld* World, const FRay& Ray, FVector& OutPoint)
	{
		if (World)
		{
			// Pillars are found by their boxes (FindPlacement), whatever their collision, so the trace skips them.
			// A hit that does not face up (a wall's side, a ceiling, a steep slope) is passed through: the trace
			// starts again just beyond it, so the same actor's floor further on still counts.
			FCollisionQueryParams Params(SCENE_QUERY_STAT(DABGround), true);
			for (TActorIterator<ADABColumn> It(World); It; ++It)
			{
				Params.AddIgnoredActor(*It);
			}
			const FVector End = Ray.PointAt(1e7);
			FVector Start = Ray.Origin;
			for (int32 Pass = 0; Pass <= MaxPassThroughs; ++Pass)
			{
				FHitResult Hit;
				if (!World->LineTraceSingleByObjectType(Hit, Start, End, FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllObjects), Params))
				{
					break;
				}
				if (Hit.ImpactNormal.Z >= MinStandNormalZ)
				{
					OutPoint = Hit.ImpactPoint;
					return true;
				}
				Start = Hit.ImpactPoint + Ray.Direction * 0.5;
			}
		}
		if (Ray.Direction.Z < -1e-6)
		{
			OutPoint = Ray.PointAt(-Ray.Origin.Z / Ray.Direction.Z);
			return true;
		}
		return false;
	}

	bool FindPlacement(UWorld* World, const FRay& Ray, FDABPlacement& Out)
	{
		if (!World)
		{
			return false;
		}
		double ColumnT = 0.0;
		ADABColumn* Column = ColumnUnder(World, Ray, ColumnT);
		FVector Ground;
		const bool bGround = RayToGround(World, Ray, Ground);
		// A baked pillar's mesh and its hidden source share a top, so the pillar wins a near tie.
		if (Column && (!bGround || ColumnT <= FVector::DotProduct(Ground - Ray.Origin, Ray.Direction) + 1.0))
		{
			const FDABPillarFootprint F = Column->GetFootprint();
			Out.Location = FVector(F.Center.X, F.Center.Y, F.TopZ);
			Out.StackOn = Column;
			return true;
		}
		if (bGround)
		{
			Out.Location = SnapToGrid(Ground);
			Out.StackOn.Reset();
			return true;
		}
		return false;
	}

	ADABColumn* FindColumnUnder(UWorld* World, const FRay& Ray)
	{
		double T = 0.0;
		return ColumnUnder(World, Ray, T);
	}

	ADABWall* FindWallUnder(UWorld* World, const FRay& Ray, FVector& OutHit)
	{
		ADABWall* Best = nullptr;
		double BestT = TNumericLimits<double>::Max();
		for (TActorIterator<ADABWall> It(World); It; ++It)
		{
			if (!IsValid(*It) || It->IsActorBeingDestroyed())
			{
				continue;
			}
			const FDABWallLayout Layout = It->ComputeLayout();
			if (!Layout.bValid)
			{
				continue;
			}
			FVector Origin, Dir;
			ToLocal(Layout.Transform, Ray, Origin, Dir);
			double T = 0.0;
			if (RayBox(Origin, Dir, FBox(FVector(Layout.XStart, Layout.YMin, 0.0), FVector(Layout.XEnd, Layout.YMax, Layout.Height)), T) && T < BestT)
			{
				BestT = T;
				Best = *It;
			}
		}
		if (Best)
		{
			OutHit = Ray.PointAt(BestT);
		}
		return Best;
	}

	ADABColumn* PlaceColumn(UWorld* World, const FVector& Point)
	{
		if (!World)
		{
			return nullptr;
		}
		FDABPlacement Placement;
		Placement.Location = SnapToGrid(Point);
		return PlaceColumn(World, Placement);
	}

	ADABColumn* PlaceColumn(UWorld* World, const FDABPlacement& Placement)
	{
		if (!World)
		{
			return nullptr;
		}
		const FScopedTransaction Transaction(LOCTEXT("PlaceColumn", "DAB: Place pillar"));
		const ADABColumn* Below = Placement.StackOn.Get();
		if (!Below)
		{
			return World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(Placement.Location));
		}
		return SpawnColumnLike(World, Below, Placement.Location);
	}

	TArray<ADABColumn*> CopyAndLinkColumns(UWorld* World, const TArray<ADABColumn*>& Sources)
	{
		TArray<ADABColumn*> Copies;
		UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
		if (!Builder || Sources.Num() == 0)
		{
			return Copies;
		}
		const FScopedTransaction Transaction(LOCTEXT("CopyAndLink", "DAB: Copy and link pillars"));
		for (ADABColumn* Source : Sources)
		{
			if (!IsValid(Source))
			{
				continue;
			}
			if (ADABColumn* Copy = SpawnColumnLike(World, Source, Source->GetActorLocation()))
			{
				Builder->Link(Source, Copy);
				Copies.Add(Copy);
			}
		}
		return Copies;
	}

	int32 LinkInOrder(UWorld* World, const TArray<ADABColumn*>& Columns)
	{
		UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
		if (!Builder || Columns.Num() < 2)
		{
			return 0;
		}
		const FScopedTransaction Transaction(LOCTEXT("LinkInOrder", "DAB: Link pillars"));
		int32 Added = 0;
		for (int32 I = 0; I + 1 < Columns.Num(); ++I)
		{
			if (!Builder->FindWall(Columns[I], Columns[I + 1]) && Builder->Link(Columns[I], Columns[I + 1]))
			{
				++Added;
			}
		}
		return Added;
	}

	int32 UnlinkAmong(UWorld* World, const TArray<ADABColumn*>& Columns)
	{
		UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
		if (!Builder || Columns.Num() < 2)
		{
			return 0;
		}
		const FScopedTransaction Transaction(LOCTEXT("UnlinkAmong", "DAB: Unlink pillars"));
		int32 Removed = 0;
		for (int32 I = 0; I < Columns.Num(); ++I)
		{
			for (int32 J = I + 1; J < Columns.Num(); ++J)
			{
				if (Builder->Unlink(Columns[I], Columns[J]))
				{
					++Removed;
				}
			}
		}
		return Removed;
	}

	TArray<ADABColumn*> GetSelectedColumns()
	{
		TArray<ADABColumn*> Columns;
		if (GEditor)
		{
			for (FSelectionIterator It(*GEditor->GetSelectedActors()); It; ++It)
			{
				if (ADABColumn* Column = Cast<ADABColumn>(*It))
				{
					Columns.Add(Column);
				}
			}
		}
		return Columns;
	}

	TArray<ADABWall*> GetSelectedWalls()
	{
		TArray<ADABWall*> Walls;
		if (GEditor)
		{
			for (FSelectionIterator It(*GEditor->GetSelectedActors()); It; ++It)
			{
				if (ADABWall* Wall = Cast<ADABWall>(*It))
				{
					Walls.Add(Wall);
				}
			}
		}
		return Walls;
	}

	TArray<ADABColumn*> InsertPillars(UWorld* World, const TArray<ADABWall*>& Walls)
	{
		TArray<ADABColumn*> Inserted;
		UDABBuilderSubsystem* Builder = World ? UDABBuilderSubsystem::Get(World) : nullptr;
		if (!Builder || Walls.IsEmpty())
		{
			return Inserted;
		}
		const FScopedTransaction Transaction(LOCTEXT("InsertPillars", "DAB: Insert pillar"));
		for (ADABWall* Wall : Walls)
		{
			if (!IsValid(Wall) || !IsValid(Wall->ColumnA) || !IsValid(Wall->ColumnB))
			{
				continue;
			}
			const FDABWallLayout Layout = Wall->ComputeLayout();
			if (!Layout.bValid)
			{
				continue; // no wall there to split (its pillars stand on one spot or overlap)
			}
			// A baked wall comes back first, so its baked mesh does not outlive it.
			if (DABBake::IsBaked(Wall))
			{
				DABBake::Unbake({ Wall });
			}
			ADABColumn* A = Wall->ColumnA;
			ADABColumn* B = Wall->ColumnB;
			const float Thickness = Wall->Thickness;
			const EDABWallAlignment Alignment = Wall->Alignment;
			const bool bFlip = Wall->bFlipSides;
			const bool bInnerBothSides = Wall->bPartitionInnerBothSides;
			UMaterialInterface* Materials[5] = { Wall->OuterMaterial, Wall->InnerMaterial, Wall->EdgeMaterial, Wall->RevealMaterial, Wall->FrameMaterial };

			// Halfway along the line between the two pillars, at the height halfway between their bases and their tops.
			const FDABPillarFootprint FA = A->GetFootprint();
			const FDABPillarFootprint FB = B->GetFootprint();
			const FVector2D Mid = 0.5 * (FA.Center + FB.Center);
			const double Base = 0.5 * (FA.BaseZ + FB.BaseZ);
			const double Top = 0.5 * (FA.TopZ + FB.TopZ);
			const FTransform Frame(FRotator(0.0, Layout.Transform.Rotator().Yaw, 0.0), FVector(Mid.X, Mid.Y, Base));
			ADABColumn* Pillar = World->SpawnActorDeferred<ADABColumn>(ADABColumn::StaticClass(), Frame);
			if (!Pillar)
			{
				continue;
			}
			Pillar->Width = A->Width;
			Pillar->Length = A->Length;
			Pillar->FloorBuffer = A->FloorBuffer;
			Pillar->CeilingBuffer = A->CeilingBuffer;
			Pillar->Height = FMath::Max(1.f, float(Top - Base) - A->FloorBuffer - A->CeilingBuffer);
			Pillar->Material = A->Material;
			Pillar->FinishSpawning(Frame);

			// The old wall goes, with its door or window; A -> pillar -> B keeps its direction, so Outer stays on its side.
			Builder->Unlink(A, B);
			Builder->Link(A, Pillar);
			Builder->Link(Pillar, B);
			for (ADABWall* Half : { Builder->FindWall(A, Pillar), Builder->FindWall(Pillar, B) })
			{
				if (!Half)
				{
					continue;
				}
				Half->Modify();
				Half->Thickness = Thickness;
				Half->Alignment = Alignment;
				Half->bFlipSides = bFlip;
				Half->bPartitionInnerBothSides = bInnerBothSides;
				Half->OuterMaterial = Materials[0];
				Half->InnerMaterial = Materials[1];
				Half->EdgeMaterial = Materials[2];
				Half->RevealMaterial = Materials[3];
				Half->FrameMaterial = Materials[4];
				Half->Rebuild();
			}
			Inserted.Add(Pillar);
		}
		if (Inserted.Num() > 0 && GEditor)
		{
			GEditor->SelectNone(false, true);
			for (ADABColumn* Pillar : Inserted)
			{
				GEditor->SelectActor(Pillar, true, false);
			}
			GEditor->NoteSelectionChange();
		}
		return Inserted;
	}

	int32 RemoveInsertions(const TArray<ADABWall*>& Walls)
	{
		TArray<ADABWall*> WithOne = Walls.FilterByPredicate([](const ADABWall* Wall) { return IsValid(Wall) && Wall->bHasInsertion; });
		if (WithOne.IsEmpty())
		{
			return 0;
		}
		const FScopedTransaction Transaction(LOCTEXT("RemoveInsertions", "DAB: Remove doors and windows"));
		for (ADABWall* Wall : WithOne)
		{
			Wall->ClearInsertion();
		}
		return WithOne.Num();
	}

	TArray<ADABWall*> GetSelectedOpeningWalls()
	{
		TArray<ADABWall*> Walls = GetSelectedWalls();
		if (!GEditor)
		{
			return Walls;
		}
		for (FSelectionIterator It(GEditor->GetSelectedActorIterator()); It; ++It)
		{
			const AActor* Actor = Cast<AActor>(*It);
			if (!Actor || Actor->IsA<ADABWall>())
			{
				continue;
			}
			for (TActorIterator<ADABWall> Wall(Actor->GetWorld()); Wall; ++Wall)
			{
				if (Wall->InsertionActor == Actor)
				{
					Walls.AddUnique(*Wall);
				}
			}
		}
		return Walls;
	}

	void HandleDeletedActor(AActor* Actor)
	{
		UWorld* World = Actor ? Actor->GetWorld() : nullptr;
		if (!World || World->IsGameWorld() || GIsTransacting)
		{
			return;
		}
		for (TActorIterator<ADABWall> It(World); It; ++It)
		{
			if (It->InsertionActor == Actor && It->bHasInsertion)
			{
				It->ClearInsertion(); // its own transaction folds into the delete's
			}
		}
	}

	void HandleSettingsChanged(UObject* Object, FPropertyChangedEvent& Event)
	{
		if (!GEditor || !Object || Event.ChangeType == EPropertyChangeType::Interactive
			|| !(Object->IsA<UDABToolSettings>() || Object->IsA<UDABInsertionPresetAsset>()))
		{
			return;
		}
		for (const FWorldContext& Context : GEditor->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (!World || Context.WorldType != EWorldType::Editor)
			{
				continue;
			}
			for (TActorIterator<ADABColumn> It(World); It; ++It)
			{
				It->RebuildMesh();
			}
			for (TActorIterator<ADABWall> It(World); It; ++It)
			{
				It->PostEditChange(); // the wall's own path: swaps its actor (not while undoing), then rebuilds
			}
		}
	}

	void FlipWalls(const TArray<ADABWall*>& Walls)
	{
		if (Walls.IsEmpty())
		{
			return;
		}
		const FScopedTransaction Transaction(LOCTEXT("FlipWalls", "DAB: Flip walls"));
		for (ADABWall* Wall : Walls)
		{
			Wall->FlipSides();
		}
	}

	void SetWallThickness(const TArray<ADABWall*>& Walls, float Thickness)
	{
		if (Walls.IsEmpty())
		{
			return;
		}
		const FScopedTransaction Transaction(LOCTEXT("SetThickness", "DAB: Set wall thickness"));
		for (ADABWall* Wall : Walls)
		{
			Wall->Modify();
			Wall->Thickness = Thickness;
			Wall->Rebuild();
		}
	}

	void ApplyInsertionPreset(const TArray<ADABWall*>& Walls, FName Preset)
	{
		if (Walls.IsEmpty())
		{
			return;
		}
		const FScopedTransaction Transaction(LOCTEXT("ApplyPreset", "DAB: Set door or window"));
		for (ADABWall* Wall : Walls)
		{
			Wall->SetInsertionPresetAt(Preset, Wall->bHasInsertion ? Wall->InsertionHorizontalOffset : 0.f);
		}
	}

	void RegenerateAll(UWorld* World)
	{
		if (!World)
		{
			return;
		}
		// Rooms may open or close here (if something got out of step), so this is an undo step too.
		const FScopedTransaction Transaction(LOCTEXT("Regenerate", "DAB: Regenerate"));
		for (TActorIterator<ADABColumn> It(World); It; ++It)
		{
			It->RebuildMesh();
		}
		for (TActorIterator<ADABWall> It(World); It; ++It)
		{
			It->Rebuild();
		}
		if (UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World))
		{
			Builder->SyncRooms();
		}
	}

	float HorizontalOffsetAt(const ADABWall* Wall, const FVector& WorldPoint)
	{
		const FDABWallLayout Layout = Wall->ComputeLayout();
		return float(Layout.Transform.InverseTransformPositionNoScale(WorldPoint).X - Layout.GetVisibleMid());
	}

	bool PlaceInsertionAt(ADABWall* Wall, FName Preset, const FVector& WorldPoint)
	{
		if (!Wall)
		{
			return false;
		}
		Wall->SetInsertionPresetAt(Preset, HorizontalOffsetAt(Wall, WorldPoint));
		return Wall->GetOpening().bValid;
	}

	TArray<FName> GetPresetNames(EDABInsertionKind Kind)
	{
		TArray<FName> Names;
		for (const FDABInsertionPreset& Preset : DABPresets::GetAll())
		{
			if (Preset.Kind == Kind)
			{
				Names.Add(Preset.Name);
			}
		}
		return Names;
	}

	TArray<FDABWarning> CollectWarnings(UWorld* World)
	{
		TArray<FDABWarning> Out;
		if (!World)
		{
			return Out;
		}
		if (const UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World))
		{
			for (const FString& Message : Builder->GetLevelWarnings())
			{
				Out.Add({ nullptr, Message });
			}
		}
		auto Add = [&Out](AActor* Actor, const TArray<FString>& Messages)
		{
			for (const FString& Message : Messages)
			{
				Out.Add({ Actor, FString::Printf(TEXT("%s: %s"), *NameOf(Actor), *Message) });
			}
		};
		for (TActorIterator<ADABColumn> It(World); It; ++It)
		{
			Add(*It, It->Warnings);
		}
		for (TActorIterator<ADABWall> It(World); It; ++It)
		{
			Add(*It, It->Warnings);
		}
		// A source a bake hid, whose baked mesh actor has since been deleted: nothing shows that part any more.
		TSet<const AActor*> BakedSources;
		for (TActorIterator<AActor> It(World); It; ++It)  // static mesh actors and baked Spall panels
		{
			if (const AActor* Source = DABBake::FindSource(*It))
			{
				BakedSources.Add(Source);
			}
		}
		for (AActor* Source : DABBake::AllSources(World))
		{
			if (Source->bHiddenEd && !BakedSources.Contains(Source))
			{
				Add(Source, { TEXT("hidden by a bake, but its baked mesh is gone. Unbake it to show it again, or bake it again.") });
			}
			else if (BakedSources.Contains(Source) && DABBake::GetBakeState(Source) == EDABBakeState::OutOfDate)
			{
				Add(Source, { TEXT("changed since it was baked: bake it again (a cook fails until it is).") });
			}
		}
		DABRoomVolumes::CollectWarnings(World, Out);
		return Out;
	}

	FDABLevelSummary Summarize(UWorld* World)
	{
		FDABLevelSummary Summary;
		if (!World)
		{
			return Summary;
		}
		for (TActorIterator<ADABColumn> It(World); It; ++It)
		{
			Summary.Columns += IsValid(*It) ? 1 : 0;
		}
		for (TActorIterator<ADABWall> It(World); It; ++It)
		{
			if (IsValid(*It))
			{
				++Summary.Walls;
				Summary.Openings += It->GetOpening().bValid ? 1 : 0;
			}
		}
		if (const UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World))
		{
			Summary.Rooms = Builder->GetRoomCount();
		}
		TSet<AActor*> BakedSources;
		for (TActorIterator<AActor> It(World); It; ++It)  // static mesh actors and baked Spall panels
		{
			if (AActor* Source = DABBake::FindSource(*It))
			{
				BakedSources.Add(Source);
			}
		}
		Summary.Baked = BakedSources.Num();
		Summary.RoomVolumes = DABRoomVolumes::GetRoomVolumes(World).Num();
		for (const AActor* Source : BakedSources)
		{
			Summary.OutOfDate += DABBake::GetBakeState(Source) == EDABBakeState::OutOfDate ? 1 : 0;
		}
		return Summary;
	}
}

FDABChainBuilder::EResult FDABChainBuilder::Click(UWorld* World, const FVector& GroundPoint, ADABColumn* HitColumn)
{
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);
	if (!Builder)
	{
		return EResult::Ignored;
	}
	if (HitColumn && HitColumn == Last.Get())
	{
		return EResult::Ignored;
	}
	if (HitColumn && HitColumn == First.Get())
	{
		if (Pillars < 3)
		{
			// Two pillars and their wall are no room, and linking them again would add nothing.
			return EResult::Ignored;
		}
		const FScopedTransaction Transaction(LOCTEXT("ChainClose", "DAB: Close the room"));
		Builder->Link(Last.Get(), HitColumn);
		Reset();
		return EResult::Closed;
	}

	const FScopedTransaction Transaction(LOCTEXT("ChainStep", "DAB: Chain"));
	ADABColumn* Target = HitColumn ? HitColumn : World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(DABBuildActions::SnapToGrid(GroundPoint)));
	if (!Target)
	{
		return EResult::Ignored;
	}
	if (!Last.IsValid())
	{
		First = Target;
		Last = Target;
		Pillars = 1;
		return EResult::Started;
	}
	Builder->Link(Last.Get(), Target);
	Last = Target;
	++Pillars;
	return EResult::Extended;
}

void FDABChainBuilder::Reset()
{
	First.Reset();
	Last.Reset();
	Pillars = 0;
}

#undef LOCTEXT_NAMESPACE
