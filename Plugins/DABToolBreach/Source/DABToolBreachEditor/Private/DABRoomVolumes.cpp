#include "DABRoomVolumes.h"

#include "Components/BrushComponent.h"
#include "ConversionUtils/DynamicMeshToVolume.h"
#include "DABBuildActions.h"
#include "DABBuilderSubsystem.h"
#include "DABColumn.h"
#include "DABToolSettings.h"
#include "DABWall.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Editor.h"
#include "Engine/TriggerVolume.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Volume.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Crc.h"
#include "Model.h"
#include "ScopedTransaction.h"
#include "UDynamicMesh.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "DABRoomVolumes"

namespace DABRoomVolumes
{
	const FName VolumeTag(TEXT("DAB.RoomVolume"));
}

namespace
{
	const FString PillarTagPrefix(TEXT("DAB.RoomPillar."));
	const FString ShapeTagPrefix(TEXT("DAB.RoomShape."));

	/** Even-odd test of a point against a loop. */
	bool InsideLoop(const TArray<FVector2D>& Loop, const FVector2D& P)
	{
		bool bInside = false;
		for (int32 I = 0, J = Loop.Num() - 1; I < Loop.Num(); J = I++)
		{
			const FVector2D& A = Loop[I];
			const FVector2D& B = Loop[J];
			if ((A.Y > P.Y) != (B.Y > P.Y) && P.X < (B.X - A.X) * (P.Y - A.Y) / (B.Y - A.Y) + A.X)
			{
				bInside = !bInside;
			}
		}
		return bInside;
	}

	double Cross(const FVector2D& A, const FVector2D& B)
	{
		return A.X * B.Y - A.Y * B.X;
	}

	/** How far along the ray it enters the prism (0 when it starts inside); false when it never does. */
	bool EnterPrism(const DABRoomVolumes::FShape& Shape, const FRay& Ray, double& OutT)
	{
		const FVector& O = Ray.Origin;
		const FVector& D = Ray.Direction;
		if (O.Z >= Shape.BottomZ && O.Z <= Shape.TopZ && InsideLoop(Shape.Loop, FVector2D(O)))
		{
			OutT = 0.0;
			return true;
		}
		double Best = TNumericLimits<double>::Max();
		// Through the top or the bottom.
		if (FMath::Abs(D.Z) > 1e-9)
		{
			for (const double Z : { Shape.TopZ, Shape.BottomZ })
			{
				const double T = (Z - O.Z) / D.Z;
				if (T >= 0.0 && T < Best && InsideLoop(Shape.Loop, FVector2D(Ray.PointAt(T))))
				{
					Best = T;
				}
			}
		}
		// Through a side: O + T D meets A + S E in plan, at a height inside the prism.
		const FVector2D O2(O);
		const FVector2D D2(D);
		for (int32 I = 0; I < Shape.Loop.Num(); ++I)
		{
			const FVector2D A = Shape.Loop[I];
			const FVector2D E = Shape.Loop[(I + 1) % Shape.Loop.Num()] - A;
			const double Denom = Cross(D2, E);
			if (FMath::Abs(Denom) < 1e-12)
			{
				continue;
			}
			const FVector2D AO = A - O2;
			const double T = Cross(AO, E) / Denom;
			const double S = Cross(AO, D2) / Denom;
			const double Z = O.Z + T * D.Z;
			if (T >= 0.0 && T < Best && S >= 0.0 && S <= 1.0 && Z >= Shape.BottomZ && Z <= Shape.TopZ)
			{
				Best = T;
			}
		}
		OutT = Best;
		return Best < TNumericLimits<double>::Max();
	}

	/** The room's pillars starting from the one with the lowest GUID, so a room reads the same after any sync; empty if one is gone. */
	TArray<ADABColumn*> CanonicalPillars(const FDABRoom& Room)
	{
		TArray<ADABColumn*> Pillars;
		int32 First = 0;
		for (int32 I = 0; I < Room.Pillars.Num(); ++I)
		{
			ADABColumn* Pillar = Room.Pillars[I].Get();
			if (!IsValid(Pillar))
			{
				return {};
			}
			Pillars.Add(Pillar);
			if (Pillar->GetActorGuid() < Pillars[First]->GetActorGuid())
			{
				First = I;
			}
		}
		TArray<ADABColumn*> Rotated;
		for (int32 I = 0; I < Pillars.Num(); ++I)
		{
			Rotated.Add(Pillars[(First + I) % Pillars.Num()]);
		}
		return Rotated;
	}

	uint32 Fingerprint(const DABRoomVolumes::FShape& Shape)
	{
		TArray<int64> Values;
		for (const FVector2D& P : Shape.Loop)
		{
			Values.Add(FMath::RoundToInt64(P.X * 100.0));
			Values.Add(FMath::RoundToInt64(P.Y * 100.0));
		}
		for (int32 I = 0; I < Shape.Loop.Num(); ++I)
		{
			Values.Add(FMath::RoundToInt64(Shape.Bottoms[I] * 100.0));
			Values.Add(FMath::RoundToInt64(Shape.Tops[I] * 100.0));
		}
		return FCrc::MemCrc32(Values.GetData(), Values.Num() * sizeof(int64));
	}

	TArray<FGuid> StoredPillars(const AVolume* Volume)
	{
		TArray<FGuid> Guids;
		for (const FName& Tag : Volume->Tags)
		{
			const FString Text = Tag.ToString();
			FGuid Guid;
			if (Text.StartsWith(PillarTagPrefix) && FGuid::Parse(Text.RightChop(PillarTagPrefix.Len()), Guid))
			{
				Guids.Add(Guid);
			}
		}
		return Guids;
	}

	bool StoredShape(const AVolume* Volume, uint32& OutHash)
	{
		for (const FName& Tag : Volume->Tags)
		{
			const FString Text = Tag.ToString();
			if (Text.StartsWith(ShapeTagPrefix))
			{
				OutHash = FParse::HexNumber(*Text.RightChop(ShapeTagPrefix.Len()));
				return true;
			}
		}
		return false;
	}

	UDABBuilderSubsystem* Builder(UWorld* World)
	{
		return World ? UDABBuilderSubsystem::Get(World) : nullptr;
	}

	/** Writes the room into the volume: its tags, its place (the loop's centre at the bottom) and its brush. */
	void ApplyShape(AVolume* Volume, const TArray<ADABColumn*>& Pillars, const DABRoomVolumes::FShape& Shape)
	{
		Volume->Modify();
		Volume->Tags.RemoveAll([](const FName& Tag)
		{
			const FString Text = Tag.ToString();
			return Text.StartsWith(PillarTagPrefix) || Text.StartsWith(ShapeTagPrefix);
		});
		Volume->Tags.AddUnique(DABRoomVolumes::VolumeTag);
		for (const ADABColumn* Pillar : Pillars)
		{
			Volume->Tags.Add(FName(PillarTagPrefix + Pillar->GetActorGuid().ToString(EGuidFormats::Digits)));
		}
		Volume->Tags.Add(FName(FString::Printf(TEXT("%s%08x"), *ShapeTagPrefix, Fingerprint(Shape))));

		FVector2D Centre = FVector2D::ZeroVector;
		for (const FVector2D& P : Shape.Loop)
		{
			Centre += P;
		}
		Centre /= double(Shape.Loop.Num());
		TArray<FVector2D> Local;
		for (const FVector2D& P : Shape.Loop)
		{
			Local.Add(P - Centre);
		}
		UDynamicMesh* Mesh = NewObject<UDynamicMesh>(GetTransientPackage());
		FGeometryScriptPrimitiveOptions Options;
		Options.PolygroupMode = EGeometryScriptPrimitivePolygroupMode::PerFace;
		const double Height = Shape.TopZ - Shape.BottomZ;
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendSimpleExtrudePolygon(Mesh, Options, FTransform::Identity, Local,
			float(Height), 0, true, EGeometryScriptPrimitiveOriginMode::Base);
		// Each corner from its own pillar's base to its top, as the walls run: the prism's bottom and top vertices move
		// to their pillar's heights (the extrusion has no other vertices).
		Mesh->EditMesh([&Local, &Shape, Height](UE::Geometry::FDynamicMesh3& Edit)
		{
			for (const int32 Vid : Edit.VertexIndicesItr())
			{
				FVector3d P = Edit.GetVertex(Vid);
				const int32 Corner = Local.IndexOfByPredicate([&P](const FVector2D& C) { return FVector2D::Distance(C, FVector2D(P.X, P.Y)) < 0.01; });
				if (Corner != INDEX_NONE)
				{
					P.Z = (P.Z < 0.5 * Height ? Shape.Bottoms[Corner] : Shape.Tops[Corner]) - Shape.BottomZ;
					Edit.SetVertex(Vid, P);
				}
			}
		});

		if (!Volume->Brush)
		{
			Volume->BrushType = EBrushType::Brush_Add;
			Volume->Brush = NewObject<UModel>(Volume, NAME_None, RF_Transactional);
			Volume->GetBrushComponent()->Brush = Volume->Brush;
		}
		// The engine's own mesh-to-volume path (Modeling Mode's): it splits a concave room into convex pieces for
		// collision, and records the brush in the open transaction.
		UE::Conversion::FMeshToVolumeOptions Convert;
		Convert.bAutoSimplify = false;
		Convert.bCleanDegenerate = true;
		Mesh->ProcessMesh([Volume, &Convert](const FDynamicMesh3& Read)
		{
			UE::Conversion::DynamicMeshToVolume(Read, Volume, Convert);
		});
		Volume->SetActorTransform(FTransform(FVector(Centre.X, Centre.Y, Shape.BottomZ)));
		Volume->PostEditChange();
	}
}

namespace DABRoomVolumes
{
	FShape ShapeOf(const FDABRoom& Room)
	{
		FShape Shape;
		const TArray<ADABColumn*> Pillars = CanonicalPillars(Room);
		if (Pillars.Num() < 3)
		{
			return Shape;
		}
		Shape.BottomZ = TNumericLimits<double>::Max();
		Shape.TopZ = TNumericLimits<double>::Lowest();
		for (const ADABColumn* Pillar : Pillars)
		{
			const FDABPillarFootprint F = Pillar->GetFootprint();
			Shape.Loop.Add(F.Center);
			Shape.Bottoms.Add(F.BaseZ);
			Shape.Tops.Add(F.TopZ);
			Shape.BottomZ = FMath::Min(Shape.BottomZ, F.BaseZ);
			Shape.TopZ = FMath::Max(Shape.TopZ, F.TopZ);
		}
		return Shape;
	}

	int32 FindRoomUnder(UWorld* World, const FRay& Ray)
	{
		const UDABBuilderSubsystem* Rooms = Builder(World);
		if (!Rooms)
		{
			return INDEX_NONE;
		}
		int32 Best = INDEX_NONE;
		double BestT = TNumericLimits<double>::Max();
		for (int32 I = 0; I < Rooms->GetRooms().Num(); ++I)
		{
			const FShape Shape = ShapeOf(Rooms->GetRooms()[I]);
			double T = 0.0;
			if (Shape.IsValid() && EnterPrism(Shape, Ray, T) && T < BestT)
			{
				BestT = T;
				Best = I;
			}
		}
		return Best;
	}

	TArray<AVolume*> GetRoomVolumes(UWorld* World)
	{
		TArray<AVolume*> Volumes;
		if (World)
		{
			for (TActorIterator<AVolume> It(World); It; ++It)
			{
				if (IsValid(*It) && !It->IsActorBeingDestroyed() && It->Tags.Contains(VolumeTag))
				{
					Volumes.Add(*It);
				}
			}
		}
		return Volumes;
	}

	int32 FindRoomOf(UWorld* World, const AVolume* Volume)
	{
		const UDABBuilderSubsystem* Rooms = Builder(World);
		if (!Rooms || !Volume)
		{
			return INDEX_NONE;
		}
		const TSet<FGuid> Stored(StoredPillars(Volume));
		if (Stored.Num() < 3)
		{
			return INDEX_NONE;
		}
		int32 Best = INDEX_NONE;
		int32 BestShared = 0;
		double BestArea = 0.0;
		for (int32 I = 0; I < Rooms->GetRooms().Num(); ++I)
		{
			const FDABRoom& Room = Rooms->GetRooms()[I];
			int32 Shared = 0;
			for (const TWeakObjectPtr<ADABColumn>& Pillar : Room.Pillars)
			{
				Shared += (Pillar.IsValid() && Stored.Contains(Pillar->GetActorGuid())) ? 1 : 0;
			}
			if (Shared == Stored.Num() && Shared == Room.Pillars.Num())
			{
				return I;
			}
			if (Shared >= 3 && (Shared > BestShared || (Shared == BestShared && Room.Area > BestArea)))
			{
				Best = I;
				BestShared = Shared;
				BestArea = Room.Area;
			}
		}
		return Best;
	}

	AVolume* MakeVolume(UWorld* World, int32 RoomIndex, TSubclassOf<AVolume> Class)
	{
		const UDABBuilderSubsystem* Rooms = Builder(World);
		if (!Rooms || !Rooms->GetRooms().IsValidIndex(RoomIndex) || !Class)
		{
			return nullptr;
		}
		const FDABRoom& Room = Rooms->GetRooms()[RoomIndex];
		const FShape Shape = ShapeOf(Room);
		if (!Shape.IsValid())
		{
			return nullptr;
		}
		for (AVolume* Existing : GetRoomVolumes(World))
		{
			if (Existing->GetClass() == Class.Get() && FindRoomOf(World, Existing) == RoomIndex)
			{
				return Existing;
			}
		}
		const FScopedTransaction Transaction(LOCTEXT("MakeRoomVolume", "DAB: Make room volume"));
		FActorSpawnParameters Params;
		Params.ObjectFlags = RF_Transactional;
		AVolume* Volume = World->SpawnActor<AVolume>(Class, FTransform::Identity, Params);
		if (!Volume)
		{
			return nullptr;
		}
		Volume->SetActorLabel(FString::Printf(TEXT("DABRoom_%s"), *Class->GetName()));
		Volume->SetFolderPath(TEXT("DAB/Rooms"));
		ApplyShape(Volume, CanonicalPillars(Room), Shape);
		return Volume;
	}

	TArray<AVolume*> MakeVolumes(UWorld* World, int32 RoomIndex, const TArray<TSubclassOf<AVolume>>& Classes)
	{
		TArray<AVolume*> Made;
		const UDABBuilderSubsystem* Rooms = Builder(World);
		if (!Rooms || !Rooms->GetRooms().IsValidIndex(RoomIndex) || Classes.Num() == 0)
		{
			return Made;
		}
		const FScopedTransaction Transaction(LOCTEXT("MakeRoomVolumeSet", "DAB: Make room volumes"));
		for (const TSubclassOf<AVolume>& Class : Classes)
		{
			if (AVolume* Volume = MakeVolume(World, RoomIndex, Class))
			{
				Made.Add(Volume);
			}
		}
		return Made;
	}

	TArray<AVolume*> MakeForSelection(UWorld* World, const TArray<TSubclassOf<AVolume>>& Classes)
	{
		TArray<AVolume*> Made;
		const UDABBuilderSubsystem* Rooms = Builder(World);
		if (!Rooms)
		{
			return Made;
		}
		TSet<const ADABColumn*> Selected;
		for (const ADABColumn* Pillar : DABBuildActions::GetSelectedColumns())
		{
			Selected.Add(Pillar);
		}
		for (const ADABWall* Wall : DABBuildActions::GetSelectedWalls())
		{
			Selected.Add(Wall->ColumnA);
			Selected.Add(Wall->ColumnB);
		}
		TArray<int32> Wanted;
		for (int32 I = 0; I < Rooms->GetRooms().Num(); ++I)
		{
			const TArray<TWeakObjectPtr<ADABColumn>>& Pillars = Rooms->GetRooms()[I].Pillars;
			if (Pillars.Num() >= 3 && !Pillars.ContainsByPredicate([&Selected](const TWeakObjectPtr<ADABColumn>& P) { return !Selected.Contains(P.Get()); }))
			{
				Wanted.Add(I);
			}
		}
		if (Wanted.Num() == 0 || Classes.Num() == 0)
		{
			return Made;
		}
		const FScopedTransaction Transaction(LOCTEXT("MakeRoomVolumes", "DAB: Make room volumes"));
		for (const int32 Index : Wanted)
		{
			Made.Append(MakeVolumes(World, Index, Classes));
		}
		return Made;
	}

	TArray<AVolume*> MakeForAllRooms(UWorld* World, const TArray<TSubclassOf<AVolume>>& Classes)
	{
		TArray<AVolume*> Made;
		const UDABBuilderSubsystem* Rooms = Builder(World);
		if (!Rooms || Rooms->GetRooms().Num() == 0 || Classes.Num() == 0)
		{
			return Made;
		}
		const FScopedTransaction Transaction(LOCTEXT("MakeAllRoomVolumes", "DAB: Make room volumes"));
		for (int32 I = 0; I < Rooms->GetRooms().Num(); ++I)
		{
			Made.Append(MakeVolumes(World, I, Classes));
		}
		return Made;
	}

	// The active set and the on/off switch are per-user choices, so they never edit the project's DefaultGame.ini.
	static const TCHAR* ActiveSetSection = TEXT("DABTool.RoomVolumes");
	static const TCHAR* ActiveSetKey = TEXT("ActiveSet");
	static const TCHAR* EnabledKey = TEXT("Enabled");

	bool IsEnabled()
	{
		bool bEnabled = true;
		if (GConfig)
		{
			GConfig->GetBool(ActiveSetSection, EnabledKey, bEnabled, GEditorPerProjectIni);
		}
		return bEnabled;
	}

	void SetEnabled(bool bEnabled, UWorld* World)
	{
		if (GConfig)
		{
			GConfig->SetBool(ActiveSetSection, EnabledKey, bEnabled, GEditorPerProjectIni);
		}
		if (bEnabled && World)
		{
			// When nothing fell behind, nothing is recorded, and the editor drops the empty undo step (a planted
			// always-open transaction left the undo queue as it was).
			const FScopedTransaction Transaction(LOCTEXT("RoomVolumesOn", "DAB: Room volumes on"));
			Refresh(World);
		}
	}

	int32 ClearVolumes(UWorld* World)
	{
		const TArray<AVolume*> Volumes = GetRoomVolumes(World);
		if (Volumes.Num() == 0)
		{
			return 0;
		}
		const FScopedTransaction Transaction(LOCTEXT("ClearRoomVolumes", "DAB: Clear room volumes"));
		for (AVolume* Volume : Volumes)
		{
			World->EditorDestroyActor(Volume, true);
		}
		return Volumes.Num();
	}

	TArray<FName> GetSetNames()
	{
		TArray<FName> Names;
		for (const FDABRoomVolumeSet& Set : GetDefault<UDABToolSettings>()->RoomVolumeSets)
		{
			Names.AddUnique(Set.Name);
		}
		return Names;
	}

	FName GetActiveSet()
	{
		FString Stored;
		if (GConfig)
		{
			GConfig->GetString(ActiveSetSection, ActiveSetKey, Stored, GEditorPerProjectIni);
		}
		const TArray<FName> Names = GetSetNames();
		if (Names.Contains(FName(*Stored)))
		{
			return FName(*Stored);
		}
		return Names.Num() > 0 ? Names[0] : NAME_None;
	}

	void SetActiveSet(FName SetName)
	{
		if (GConfig)
		{
			GConfig->SetString(ActiveSetSection, ActiveSetKey, *SetName.ToString(), GEditorPerProjectIni);
		}
	}

	TArray<TSubclassOf<AVolume>> GetClasses(FName SetName)
	{
		TArray<TSubclassOf<AVolume>> Classes;
		const UDABToolSettings* Settings = GetDefault<UDABToolSettings>();
		if (Settings->RoomVolumeSets.Num() == 0)
		{
			Classes.Add(ATriggerVolume::StaticClass());
			return Classes;
		}
		if (const FDABRoomVolumeSet* Set = Settings->FindRoomVolumeSet(SetName))
		{
			for (const TSoftClassPtr<AVolume>& Entry : Set->Classes)
			{
				UClass* Class = Entry.LoadSynchronous();
				if (Class && !Class->HasAnyClassFlags(CLASS_Abstract))
				{
					Classes.AddUnique(Class);
				}
			}
		}
		return Classes;
	}

	TArray<TSubclassOf<AVolume>> GetActiveClasses()
	{
		return GetClasses(GetActiveSet());
	}

	void Refresh(UWorld* World)
	{
		const UDABBuilderSubsystem* Rooms = Builder(World);
		if (!Rooms || GIsTransacting || !IsEnabled())
		{
			return;
		}
		for (AVolume* Volume : GetRoomVolumes(World))
		{
			const int32 Index = FindRoomOf(World, Volume);
			if (Index == INDEX_NONE)
			{
				continue; // its room is gone: it keeps its last shape (CollectWarnings says so)
			}
			const TArray<ADABColumn*> Pillars = CanonicalPillars(Rooms->GetRooms()[Index]);
			const FShape Shape = ShapeOf(Rooms->GetRooms()[Index]);
			if (!Shape.IsValid())
			{
				continue;
			}
			TArray<FGuid> Now;
			for (const ADABColumn* Pillar : Pillars)
			{
				Now.Add(Pillar->GetActorGuid());
			}
			uint32 Hash = 0;
			if (StoredShape(Volume, Hash) && Hash == Fingerprint(Shape) && StoredPillars(Volume) == Now)
			{
				continue;
			}
			ApplyShape(Volume, Pillars, Shape);
		}
	}

	void CollectWarnings(UWorld* World, TArray<FDABWarning>& Out)
	{
		const UDABBuilderSubsystem* Rooms = Builder(World);
		const bool bEnabled = IsEnabled();
		for (AVolume* Volume : GetRoomVolumes(World))
		{
			const int32 Index = FindRoomOf(World, Volume);
			if (Index == INDEX_NONE)
			{
				Out.Add({ Volume, FString::Printf(TEXT("%s: its room is gone (a link was removed or a pillar deleted), so it keeps its last shape. Close the room again, or delete the volume."),
					*Volume->GetActorLabel()) });
				continue;
			}
			uint32 Hash = 0;
			const FShape Shape = ShapeOf(Rooms->GetRooms()[Index]);
			if (!bEnabled && Shape.IsValid() && (!StoredShape(Volume, Hash) || Hash != Fingerprint(Shape)))
			{
				Out.Add({ Volume, FString::Printf(TEXT("%s: its room has changed, but room volumes are switched off: it follows again when you switch them on."),
					*Volume->GetActorLabel()) });
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
