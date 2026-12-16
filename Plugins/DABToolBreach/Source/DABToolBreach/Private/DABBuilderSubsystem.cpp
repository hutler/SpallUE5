#include "DABBuilderSubsystem.h"

#include "DABColumn.h"
#include "DABGraph.h"
#include "DABPrivate.h"
#include "DABToolSettings.h"
#include "DABTool.h"
#include "DABWall.h"
#include "Engine/World.h"
#include "EngineUtils.h"

#if WITH_EDITOR
#include "ScopedTransaction.h"
#endif

#define LOCTEXT_NAMESPACE "DABBuilder"

UDABBuilderSubsystem* UDABBuilderSubsystem::Get(const UObject* WorldContextObject)
{
	const UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UDABBuilderSubsystem>() : nullptr;
}

bool UDABBuilderSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Editor;
}

bool UDABBuilderSubsystem::CanLink(const ADABColumn* First, const ADABColumn* Second) const
{
	return IsValid(First) && IsValid(Second) && First != Second
		&& !First->IsActorBeingDestroyed() && !Second->IsActorBeingDestroyed()
		&& First->GetWorld() == GetWorld() && Second->GetWorld() == GetWorld();
}

bool UDABBuilderSubsystem::Link(ADABColumn* A, ADABColumn* B)
{
	if (!CanLink(A, B))
	{
		return false;
	}
#if WITH_EDITOR
	const FScopedTransaction Transaction(LOCTEXT("Link", "DAB: Link pillars"));
#endif
	AddLinkEntry(A, B);
	SyncLinks(A);
	return FindWall(A, B) != nullptr;
}

bool UDABBuilderSubsystem::Unlink(ADABColumn* A, ADABColumn* B)
{
	if (!IsValid(A) || !IsValid(B) || !FindWall(A, B))
	{
		return false;
	}
#if WITH_EDITOR
	const FScopedTransaction Transaction(LOCTEXT("Unlink", "DAB: Unlink pillars"));
#endif
	RemoveLinkEntry(A, B);
	RemoveLinkEntry(B, A);
	SyncLinks(A);
	return true;
}

ADABWall* UDABBuilderSubsystem::FindWall(const ADABColumn* A, const ADABColumn* B) const
{
	for (TActorIterator<ADABWall> It(GetWorld()); It; ++It)
	{
		if (IsValid(*It) && !It->IsActorBeingDestroyed() && It->Joins(A, B))
		{
			return *It;
		}
	}
	return nullptr;
}

TArray<ADABWall*> UDABBuilderSubsystem::GetWallsOf(const ADABColumn* Column) const
{
	TArray<ADABWall*> Walls;
	for (TActorIterator<ADABWall> It(GetWorld()); It; ++It)
	{
		if (IsValid(*It) && !It->IsActorBeingDestroyed() && It->Joins(Column))
		{
			Walls.Add(*It);
		}
	}
	return Walls;
}

TArray<ADABWall*> UDABBuilderSubsystem::GetAllWalls() const
{
	TArray<ADABWall*> Walls;
	for (TActorIterator<ADABWall> It(GetWorld()); It; ++It)
	{
		if (IsValid(*It) && !It->IsActorBeingDestroyed())
		{
			Walls.Add(*It);
		}
	}
	return Walls;
}

void UDABBuilderSubsystem::SyncLinks(ADABColumn* Column)
{
	if (!IsValid(Column))
	{
		return;
	}
	// Column's own list is the truth for its edges. Nulls (a freshly added array slot) and self-links are
	// left in the list untouched and simply ignored, so the details panel can still fill the slot in.
	TArray<ADABColumn*> Wanted;
	for (ADABColumn* Other : Column->LinkedColumns)
	{
		if (CanLink(Column, Other))
		{
			Wanted.AddUnique(Other);
		}
	}

	for (ADABWall* Wall : GetWallsOf(Column))
	{
		ADABColumn* Other = Wall->GetOtherColumn(Column);
		if (!Wanted.Contains(Other))
		{
			if (IsValid(Other))
			{
				RemoveLinkEntry(Other, Column);
			}
			DestroyWall(Wall);
		}
	}

	for (ADABColumn* Other : Wanted)
	{
		AddLinkEntry(Other, Column);
		if (!FindWall(Column, Other))
		{
			SpawnWall(Column, Other);
		}
	}
	SyncRooms();
}

void UDABBuilderSubsystem::RebuildWallsOf(const ADABColumn* Column)
{
	for (ADABWall* Wall : GetWallsOf(Column))
	{
		Wall->Rebuild();
	}
}

void UDABBuilderSubsystem::OnColumnDestroyed(ADABColumn* Column)
{
	for (ADABWall* Wall : GetWallsOf(Column))
	{
		if (ADABColumn* Other = Wall->GetOtherColumn(Column); IsValid(Other))
		{
			RemoveLinkEntry(Other, Column);
		}
		DestroyWall(Wall);
	}
	SyncRooms();
}

void UDABBuilderSubsystem::OnWallDestroyed(ADABWall* Wall)
{
	if (Wall == WallBeingDestroyed || !Wall)
	{
		return;
	}
	// The user deleted the wall itself: that means "unlink these pillars".
	if (IsValid(Wall->ColumnA) && IsValid(Wall->ColumnB))
	{
		RemoveLinkEntry(Wall->ColumnA, Wall->ColumnB);
		RemoveLinkEntry(Wall->ColumnB, Wall->ColumnA);
	}
	SyncRooms();
}

ADABWall* UDABBuilderSubsystem::SpawnWall(ADABColumn* A, ADABColumn* B)
{
	FActorSpawnParameters Params;
	Params.OverrideLevel = A->GetLevel();
	ADABWall* Wall = GetWorld()->SpawnActor<ADABWall>(ADABWall::StaticClass(), FTransform::Identity, Params);
	if (!Wall)
	{
		UE_LOG(LogDABTool, Error, TEXT("Could not spawn the wall between %s and %s."), *A->GetName(), *B->GetName());
		return nullptr;
	}
	Wall->Modify();
	Wall->ColumnA = A;
	Wall->ColumnB = B;
#if WITH_EDITOR
	Wall->SetActorLabel(FString::Printf(TEXT("DABWall_%s_%s"), *A->GetActorLabel(), *B->GetActorLabel()));
	Wall->SetFolderPath(TEXT("DAB/Walls"));
#endif
	Wall->Rebuild();
	return Wall;
}

void UDABBuilderSubsystem::DestroyWall(ADABWall* Wall)
{
	ADABWall* Previous = WallBeingDestroyed;
	WallBeingDestroyed = Wall;
#if WITH_EDITOR
	GetWorld()->EditorDestroyActor(Wall, true);
#else
	Wall->Destroy();
#endif
	WallBeingDestroyed = Previous;
}

void UDABBuilderSubsystem::AddLinkEntry(ADABColumn* Owner, ADABColumn* Other)
{
	if (!Owner->LinkedColumns.Contains(Other))
	{
		Owner->Modify();
		Owner->LinkedColumns.Add(Other);
	}
}

void UDABBuilderSubsystem::RemoveLinkEntry(ADABColumn* Owner, ADABColumn* Other)
{
	if (Owner->LinkedColumns.Contains(Other))
	{
		Owner->Modify();
		Owner->LinkedColumns.Remove(Other);
	}
}

FOnDABRoomsSynced UDABBuilderSubsystem::OnRoomsSynced;

void UDABBuilderSubsystem::SyncRooms()
{
	LevelWarnings.Reset();

	TArray<ADABColumn*> Columns;
	TMap<const ADABColumn*, int32> Index;
	TArray<FVector2D> Points;
	for (TActorIterator<ADABColumn> It(GetWorld()); It; ++It)
	{
		if (IsValid(*It) && !It->IsActorBeingDestroyed())
		{
			Index.Add(*It, Columns.Num());
			Columns.Add(*It);
			Points.Add(It->GetFootprint().Center);
		}
	}
	TArray<FIntPoint> Edges;
	TArray<FVector2D> Spans;
	TArray<ADABWall*> EdgeWalls;
	for (ADABWall* Wall : GetAllWalls())
	{
		const int32* A = Index.Find(Wall->ColumnA);
		const int32* B = Index.Find(Wall->ColumnB);
		if (A && B)
		{
			// The wall's height, as DABGeometry builds it: from the higher base to the lower top.
			const FDABPillarFootprint FA = Columns[*A]->GetFootprint();
			const FDABPillarFootprint FB = Columns[*B]->GetFootprint();
			Edges.Add(FIntPoint(*A, *B));
			Spans.Add(FVector2D(FMath::Max(FA.BaseZ, FB.BaseZ), FMath::Min(FA.TopZ, FB.TopZ)));
			EdgeWalls.Add(Wall);
		}
	}

	const FDABGraphResult Graph = DABGraph::FindRooms(Points, Edges, Spans);
	RoomCount = Graph.Faces.Num();
	Rooms.Reset();
	for (const FDABGraphFace& Face : Graph.Faces)
	{
		FDABRoom& Room = Rooms.AddDefaulted_GetRef();
		Room.Area = Face.Area;
		for (const int32 Node : Face.Nodes)
		{
			Room.Pillars.Add(Columns[Node]);
		}
	}
	auto Name = [](const AActor* Actor)
	{
#if WITH_EDITOR
		return Actor->GetActorLabel();
#else
		return Actor->GetName();
#endif
	};
	for (const FIntPoint& Pair : Graph.Crossings)
	{
		if (EdgeWalls.IsValidIndex(Pair.X) && EdgeWalls.IsValidIndex(Pair.Y))
		{
			const ADABWall* L = EdgeWalls[Pair.X];
			const ADABWall* R = EdgeWalls[Pair.Y];
			LevelWarnings.Add(FString::Printf(TEXT("Links %s-%s and %s-%s cross or overlap: their pillars get no rooms."),
				*Name(L->ColumnA), *Name(L->ColumnB), *Name(R->ColumnA), *Name(R->ColumnB)));
		}
	}
	if (Graph.SkippedFaceNodes.Num() > 0)
	{
		LevelWarnings.Add(FString::Printf(TEXT("A room with a wall bridging into it (through %s) is not counted as a room, so its walls are not partitions."), *Name(Columns[Graph.SkippedFaceNodes[0]])));
	}

	// During an undo or redo the transaction restores the partition flags itself: count only.
	if (DABPrivate::IsTransacting())
	{
		return;
	}

	// A wall walked by two rooms is a partition.
	for (int32 I = 0; I < Edges.Num(); ++I)
	{
		ADABWall* Wall = EdgeWalls[I];
		const bool bPartition = DABGraph::CountFacesWithEdge(Graph.Faces, Edges[I].X, Edges[I].Y) >= 2;
		if (Wall->bIsPartition != bPartition)
		{
			Wall->Modify();
			Wall->bIsPartition = bPartition;
			Wall->Rebuild();
		}
	}
	OnRoomsSynced.Broadcast(this);
}

#undef LOCTEXT_NAMESPACE
