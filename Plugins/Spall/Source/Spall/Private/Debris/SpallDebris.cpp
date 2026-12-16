#include "SpallDebris.h"

#include "CompGeom/PolygonTriangulation.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "NiagaraComponent.h"
#include "NiagaraDataInterfaceArrayFloat.h"
#include "NiagaraDataInterfaceArrayFunctionLibrary.h"
#include "NiagaraDataInterfaceArrayInt.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "NiagaraTypes.h"
#include "Components/AudioComponent.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundConcurrency.h"
#include "SpallMaterial.h"
#include "SpallPanel.h"
#include "SpallPanelPreset.h"
#include "SpallSettings.h"
#include "SpallStimuli.h"
#include "SpallSubsystem.h"

const FName FSpallDebrisParams::ChunkCount(TEXT("ChunkCount"));
const FName FSpallDebrisParams::ChunkPositions(TEXT("ChunkPositions"));
const FName FSpallDebrisParams::ChunkMeshIndices(TEXT("ChunkMeshIndices"));
const FName FSpallDebrisParams::ChunkMeshes[FSpallDebrisParams::MaxChunkMeshes] = {FName(TEXT("ChunkMesh0")), FName(TEXT("ChunkMesh1")), FName(TEXT("ChunkMesh2")), FName(TEXT("ChunkMesh3"))};
const FName FSpallDebrisParams::ChunkDirection(TEXT("ChunkDirection"));
const FName FSpallDebrisParams::ChunkSpeed(TEXT("ChunkSpeed"));
const FName FSpallDebrisParams::ChunkScale(TEXT("ChunkScale"));
const FName FSpallDebrisParams::ChunkColor(TEXT("ChunkColor"));
const FName FSpallDebrisParams::DustCount(TEXT("DustCount"));
const FName FSpallDebrisParams::DustRadius(TEXT("DustRadius"));
const FName FSpallDebrisParams::DustColor(TEXT("DustColor"));

namespace
{
	/** The layer a shot met first: the front one, or the back one for a hit from behind. */
	int32 FirstLayerHit(const ASpallPanel& Panel, const FSpallEvent& Event)
	{
		const int32 Layers = Panel.Preset ? Panel.Preset->Layers.Num() : 0;
		if (Layers == 0) { return INDEX_NONE; }
		return (Event.Flags & 1) ? Layers - 1 : 0;
	}

	/** N points inside the piece (panel space, cm), by triangle area, from the seed: the outer ring is triangulated and a
	 *  point that lands in one of the piece's holes is drawn again (eight tries, then the triangle's centre). */
	TArray<FVector2D> SampleInside(const Spall::Geo::FPolygon& Shape, int32 N, uint32 Seed)
	{
		TArray<FVector2D> Out;
		if (N <= 0 || Shape.Outer.Pts.Num() < 3) { return Out; }
		TArray<FVector2d> Ring;
		for (const Spall::Geo::FPoint& P : Shape.Outer.Pts) { Ring.Add(FVector2d(P.X, P.Y) / double(Spall::Geo::UnitsPerCm)); }
		TArray<UE::Geometry::FIndex3i> Tris;
		PolygonTriangulation::TriangulateSimplePolygon<double>(Ring, Tris, /*bOrientAsHoleFill*/ false);
		TArray<double> Cumulative;
		double Total = 0.0;
		for (const UE::Geometry::FIndex3i& T : Tris)
		{
			Total += FMath::Abs((Ring[T.B] - Ring[T.A]) ^ (Ring[T.C] - Ring[T.A])) * 0.5;
			Cumulative.Add(Total);
		}
		Spall::Geo::FXorShift Rng(Seed);
		auto Unit = [&Rng]() { return double(Rng.Next()) / 4294967296.0; };
		for (int32 i = 0; i < N; ++i)
		{
			if (Tris.Num() == 0 || Total <= 0.0) { Out.Add(FVector2D(Ring[0])); continue; }
			FVector2d Point = Ring[0];
			for (int32 Try = 0; Try < 9; ++Try)
			{
				const double R = Unit() * Total;
				int32 t = 0;
				while (t < Cumulative.Num() - 1 && Cumulative[t] < R) { ++t; }
				const UE::Geometry::FIndex3i& T = Tris[t];
				double A = Unit(), B = Unit();
				if (A + B > 1.0) { A = 1.0 - A; B = 1.0 - B; }
				Point = Try < 8 ? Ring[T.A] + (Ring[T.B] - Ring[T.A]) * A + (Ring[T.C] - Ring[T.A]) * B : (Ring[T.A] + Ring[T.B] + Ring[T.C]) / 3.0;
				const Spall::Geo::FPoint Units{Spall::Geo::FCoord(FMath::RoundToInt(Point.X * Spall::Geo::UnitsPerCm)), Spall::Geo::FCoord(FMath::RoundToInt(Point.Y * Spall::Geo::UnitsPerCm))};
				if (Shape.Holes.Num() == 0 || Spall::Geo::Contains(Shape, Units)) { break; }
			}
			Out.Add(FVector2D(Point));
		}
		return Out;
	}

	const FSpallPiece* Largest(const FSpallChange& Change, bool bDroppedOnly)
	{
		const FSpallPiece* Best = nullptr;
		for (const FSpallPiece& P : Change.Pieces)
		{
			if (bDroppedOnly && !P.bDropped) { continue; }
			if (!Best || P.AreaCm2 > Best->AreaCm2) { Best = &P; }
		}
		return Best;
	}
}

FSpallDebrisRequest USpallDebrisSubsystem::BuildRequest(const ASpallPanel& Panel, const FSpallChange& Change, const FSpallPiece& Piece,
	const USpallSettings& Settings)
{
	FSpallDebrisRequest R;
	const USpallMaterial* M = Panel.GetLayerMaterial(Piece.LayerIndex);
	const float Density = M ? M->ChunksPerSquareMetre : 40.f;
	const float AreaM2 = Piece.AreaCm2 / 10000.f;
	R.ChunkCount = Piece.AreaCm2 < Settings.MinPieceAreaCm2 ? 0 : FMath::Clamp(FMath::RoundToInt(AreaM2 * Density), 1, Settings.MaxChunksPerPiece);

	const FVector N = Panel.PanelNormal();
	const bool bFromBehind = (Change.Event.Flags & 1) != 0;
	const FVector Off = N * (bFromBehind ? -0.5 : 0.5);
	R.Centre = Piece.Centre + Off;
	R.Orientation = Panel.GetActorQuat();
	const float Side = FMath::Sqrt(FMath::Max(Piece.AreaCm2, 0.f));

	// B8: each chunk starts inside the piece itself, on the piece's layer (the panel maps panel space as for its centre),
	// half a centimetre off the face that was hit; meshes round-robin over the material's.
	const FTransform& T = Panel.GetActorTransform();
	const double LayerY = T.InverseTransformPosition(Piece.Centre).Y;
	const uint32 Seed = Change.Event.Seed() ^ (uint32(Piece.LayerIndex) << 24) ^ uint32(FMath::RoundToInt(Piece.AreaCm2 * 16.f));
	for (const FVector2D& P : SampleInside(Piece.Shape, R.ChunkCount, Seed)) { R.Positions.Add(T.TransformPosition(FVector(P.X, LayerY, P.Y)) + Off); }
	if (R.Positions.Num() < R.ChunkCount) { R.Positions.Init(R.Centre, R.ChunkCount); }  // a piece without a shape
	if (M)
	{
		for (const TObjectPtr<UStaticMesh>& Mesh : M->ChunkMeshes) { if (Mesh && R.Meshes.Num() < FSpallDebrisParams::MaxChunkMeshes) { R.Meshes.Add(Mesh); } }
		R.System = M->DebrisSystem;
	}
	for (int32 i = 0; i < R.ChunkCount; ++i) { R.MeshIndices.Add(R.Meshes.Num() > 0 ? i % R.Meshes.Num() : 0); }

	const FVector Through = bFromBehind ? N : -N;  // the way the shot or blast travels
	if (Piece.bDropped)
	{
		R.Direction = FVector(0.0, 0.0, -1.0);  // a loose piece falls apart where it was
		R.Speed = 50.f;
		R.ChunkScale = FMath::Clamp(Side * 0.004f, 0.02f, 0.08f);
	}
	else
	{
		R.Direction = Through;
		R.Speed = Settings.ChunkSpeedCmPerSec * (Change.Event.Type == ESpallEventType::Radial ? 1.8f : 1.f);
		R.ChunkScale = FMath::Clamp(Side * 0.004f, 0.015f, 0.06f);
	}
	R.ChunkColor = M ? M->DebrisColor : FLinearColor(0.6f, 0.6f, 0.6f, 1.f);

	if (M && M->DustColor.A > 0.f)
	{
		R.DustCount = FMath::Clamp(FMath::RoundToInt(2.f + AreaM2 * 30.f), 2, 16);
		R.DustRadius = FMath::Sqrt(Piece.AreaCm2 / UE_PI);
		R.DustColor = M->DustColor;
	}
	return R;
}

TArray<FString> USpallDebrisSubsystem::ContractProblems(const UNiagaraSystem& System)
{
	TArray<FNiagaraVariable> Params;
	System.GetExposedParameters().GetUserParameters(Params);
	TMap<FName, FNiagaraTypeDefinition> Have;
	for (const FNiagaraVariable& V : Params) { Have.Add(FName(*V.GetName().ToString().Replace(TEXT("User."), TEXT(""))), V.GetType()); }
	TArray<TPair<FName, FNiagaraTypeDefinition>> Want = {
		{FSpallDebrisParams::ChunkCount, FNiagaraTypeDefinition::GetIntDef()},
		{FSpallDebrisParams::ChunkPositions, FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayPosition::StaticClass())},
		{FSpallDebrisParams::ChunkMeshIndices, FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayInt32::StaticClass())},
		{FSpallDebrisParams::ChunkDirection, FNiagaraTypeDefinition::GetVec3Def()},
		{FSpallDebrisParams::ChunkSpeed, FNiagaraTypeDefinition::GetFloatDef()},
		{FSpallDebrisParams::ChunkScale, FNiagaraTypeDefinition::GetFloatDef()},
		{FSpallDebrisParams::ChunkColor, FNiagaraTypeDefinition::GetColorDef()},
		{FSpallDebrisParams::DustCount, FNiagaraTypeDefinition::GetIntDef()},
		{FSpallDebrisParams::DustRadius, FNiagaraTypeDefinition::GetFloatDef()},
		{FSpallDebrisParams::DustColor, FNiagaraTypeDefinition::GetColorDef()}};
	for (const FName& Mesh : FSpallDebrisParams::ChunkMeshes) { Want.Add({Mesh, FNiagaraTypeDefinition(UStaticMesh::StaticClass())}); }
	TArray<FString> Out;
	for (const TPair<FName, FNiagaraTypeDefinition>& W : Want)
	{
		const FNiagaraTypeDefinition* Type = Have.Find(W.Key);
		if (!Type) { Out.Add(FString::Printf(TEXT("%s has no user parameter %s (%s)."), *System.GetName(), *W.Key.ToString(), *W.Value.GetName())); }
		else if (!(*Type == W.Value))
		{
			Out.Add(FString::Printf(TEXT("%s's user parameter %s is %s; the debris code sets %s."), *System.GetName(), *W.Key.ToString(), *Type->GetName(), *W.Value.GetName()));
		}
		Have.Remove(W.Key);
	}
	for (const TPair<FName, FNiagaraTypeDefinition>& Extra : Have)
	{
		Out.Add(FString::Printf(TEXT("%s has a user parameter %s the debris code never sets."), *System.GetName(), *Extra.Key.ToString()));
	}
	return Out;
}

int32 USpallDebrisSubsystem::PickSound(int32 NumSounds, const FSpallEvent& Event)
{
	return NumSounds > 0 ? int32((Event.Seed() >> 8) % uint32(NumSounds)) : -1;
}

FSpallSoundPlay USpallDebrisSubsystem::BuildSound(const ASpallPanel& Panel, const FSpallChange& Change) const
{
	FSpallSoundPlay Out;
	const FSpallEvent& E = Change.Event;
	const FSpallPiece* Dropped = Largest(Change, true);
	const FSpallPiece* Any = Largest(Change, false);
	Out.Location = Any ? Any->Centre : Panel.PanelUVToWorld(E.Pos, 0.f);
	Out.Pitch = 0.94f + 0.12f * float((E.Seed() >> 16) & 255) / 255.f;
	const FSpallStimulusDef* Stimulus = SpallStimuli::Project(E.Stimulus);
	auto Choose = [&Out, &E](const USpallMaterial* M, const TArray<TObjectPtr<USoundBase>>* Own, const TArray<TSoftObjectPtr<USoundBase>>* Theirs, bool bBreak)
	{
		if (Own && Own->Num() > 0) { Out.Sound = (*Own)[PickSound(Own->Num(), E)]; }
		else if (Theirs && Theirs->Num() > 0) { Out.Sound = (*Theirs)[PickSound(Theirs->Num(), E)].LoadSynchronous(); Out.bFromStimulus = true; }
		if (Out.Sound) { Out.Material = M; Out.bBreak = bBreak; }
	};

	// What broke: a piece that fell out (glass shatters this way), a blast, or a member.
	const bool bBroke = Dropped || (E.Type == ESpallEventType::Radial && Change.bChanged) || Change.SupportsNowBroken.Num() > 0;
	const USpallMaterial* Broke = Dropped ? Panel.GetLayerMaterial(Dropped->LayerIndex)
		: (E.Type == ESpallEventType::Radial && Change.bChanged) ? Panel.GetLayerMaterial(FirstLayerHit(Panel, E))
		: Change.SupportsNowBroken.Num() > 0 ? Panel.GetLayerMaterial(Panel.GetSupportLayerIndex()) : nullptr;
	const USpallMaterial* Hit = Panel.GetLayerMaterial(FirstLayerHit(Panel, E));
	Out.bBroke = bBroke;
	Out.BrokenMaterial = Broke;
	Out.HitMaterial = Hit;
	if (bBroke) { Choose(Broke, Broke ? &Broke->BreakSounds : nullptr, Stimulus ? &Stimulus->BreakSounds : nullptr, true); }
	if (!Out.Sound) { Choose(Hit, Hit ? &Hit->HitSounds : nullptr, Stimulus ? &Stimulus->HitSounds : nullptr, false); }
	if (Out.Sound)
	{
		Out.Attenuation = Out.Material && Out.Material->SoundAttenuation ? Out.Material->SoundAttenuation.Get() : GetDefaultAttenuation();
		Out.Concurrency = Out.Material && Out.Material->SoundConcurrency ? Out.Material->SoundConcurrency.Get() : GetDefaultConcurrency();
	}
	return Out;
}

UAudioComponent* USpallDebrisSubsystem::PlaySound(const FSpallSoundPlay& Play)
{
	if (!Play.Sound) { return nullptr; }
	UAudioComponent* C = UGameplayStatics::SpawnSoundAtLocation(this, Play.Sound, Play.Location, FRotator::ZeroRotator, 1.f, Play.Pitch, 0.f,
		Play.Attenuation, Play.Concurrency, /*bAutoDestroy*/ true);
	LastSoundComponent = C;
	return C;
}

USoundAttenuation* USpallDebrisSubsystem::GetDefaultAttenuation() const
{
	const USpallSettings* S = GetDefault<USpallSettings>();
	USoundAttenuation* Asset = S->SoundAttenuation.IsNull() ? nullptr : S->SoundAttenuation.LoadSynchronous();
	return Asset ? Asset : BuiltInAttenuation.Get();
}

USoundConcurrency* USpallDebrisSubsystem::GetDefaultConcurrency() const
{
	const USpallSettings* S = GetDefault<USpallSettings>();
	USoundConcurrency* Asset = S->SoundConcurrency.IsNull() ? nullptr : S->SoundConcurrency.LoadSynchronous();
	return Asset ? Asset : BuiltInConcurrency.Get();
}

bool USpallDebrisSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE);
}

void USpallDebrisSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	USpallSubsystem* Spall = Collection.InitializeDependency<USpallSubsystem>();
	if (Spall) { AppliedHandle = Spall->OnEventApplied.AddUObject(this, &USpallDebrisSubsystem::OnEventApplied); }
	const USpallSettings* S = GetDefault<USpallSettings>();
	BuiltInAttenuation = NewObject<USoundAttenuation>(this, NAME_None, RF_Transient);
	BuiltInAttenuation->Attenuation.bAttenuate = true;
	BuiltInAttenuation->Attenuation.bSpatialize = true;
	BuiltInAttenuation->Attenuation.AttenuationShape = EAttenuationShape::Sphere;
	BuiltInAttenuation->Attenuation.AttenuationShapeExtents = FVector(300.f, 0.f, 0.f);
	BuiltInAttenuation->Attenuation.FalloffDistance = S->SoundFalloffCm;
	BuiltInConcurrency = NewObject<USoundConcurrency>(this, NAME_None, RF_Transient);
	BuiltInConcurrency->Concurrency.MaxCount = FMath::Max(1, S->MaxConcurrentSounds);
	BuiltInConcurrency->Concurrency.ResolutionRule = EMaxConcurrentResolutionRule::StopFarthestThenOldest;
	// Loaded now, so no sound loads in the middle of a fight.
	if (UObject* A = S->SoundAttenuation.LoadSynchronous()) { PreloadedSounds.Add(A); }
	if (UObject* C = S->SoundConcurrency.LoadSynchronous()) { PreloadedSounds.Add(C); }
	for (const FSpallStimulusDef& Def : S->ProjectStimuli)
	{
		for (const TArray<TSoftObjectPtr<USoundBase>>* List : {&Def.HitSounds, &Def.BreakSounds})
		{
			for (const TSoftObjectPtr<USoundBase>& Sound : *List) { if (USoundBase* Loaded = Sound.LoadSynchronous()) { PreloadedSounds.Add(Loaded); } }
		}
	}
}

void USpallDebrisSubsystem::Deinitialize()
{
	if (USpallSubsystem* Spall = GetWorld() ? GetWorld()->GetSubsystem<USpallSubsystem>() : nullptr)
	{
		Spall->OnEventApplied.Remove(AppliedHandle);
	}
	Super::Deinitialize();
}

void USpallDebrisSubsystem::Spawn(const FSpallDebrisRequest& R)
{
	const double T0 = FPlatformTime::Seconds();
	if (!System) { System = GetDefault<USpallSettings>()->DebrisSystem.LoadSynchronous(); }
	if (!DefaultChunkMesh) { DefaultChunkMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")); }
	UNiagaraSystem* Effect = R.System ? R.System.Get() : System.Get();
	if (!Effect || !GetWorld()) { return; }
	UNiagaraComponent* C = UNiagaraFunctionLibrary::SpawnSystemAtLocation(GetWorld(), Effect, R.Centre, R.Orientation.Rotator(), FVector(1.0),
		/*bAutoDestroy*/ true, /*bAutoActivate*/ false, ENCPoolMethod::AutoRelease, /*bPreCullCheck*/ false);
	if (!C) { return; }
	Components.Add(C);
	const double T1 = FPlatformTime::Seconds();
	// Bare names (no "User."), and types exactly as the system declares them: a wrong type is silently ignored.
	C->SetVariableInt(FSpallDebrisParams::ChunkCount, R.ChunkCount);
	UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayPosition(C, FSpallDebrisParams::ChunkPositions, R.Positions);
	UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayInt32(C, FSpallDebrisParams::ChunkMeshIndices, R.MeshIndices);
	for (int32 i = 0; i < FSpallDebrisParams::MaxChunkMeshes; ++i)
	{
		C->SetVariableStaticMesh(FSpallDebrisParams::ChunkMeshes[i], R.Meshes.IsValidIndex(i) ? R.Meshes[i].Get() : DefaultChunkMesh.Get());
	}
	C->SetVariableVec3(FSpallDebrisParams::ChunkDirection, R.Direction);
	C->SetVariableFloat(FSpallDebrisParams::ChunkSpeed, R.Speed);
	C->SetVariableFloat(FSpallDebrisParams::ChunkScale, R.ChunkScale);
	C->SetVariableLinearColor(FSpallDebrisParams::ChunkColor, R.ChunkColor);
	C->SetVariableInt(FSpallDebrisParams::DustCount, R.DustCount);
	C->SetVariableFloat(FSpallDebrisParams::DustRadius, R.DustRadius);
	C->SetVariableLinearColor(FSpallDebrisParams::DustColor, R.DustColor);
	const double T2 = FPlatformTime::Seconds();
	C->Activate(true);
	const double T3 = FPlatformTime::Seconds();
	++NumBurstsSpawned;
	LastSpawnMs = (T3 - T0) * 1000.0;
	LastSpawnAcquireMs = (T1 - T0) * 1000.0;
	LastSpawnParamsMs = (T2 - T1) * 1000.0;
	LastSpawnActivateMs = (T3 - T2) * 1000.0;
}

void USpallDebrisSubsystem::OnEventApplied(ASpallPanel* Panel, const FSpallChange& Change)
{
	if (!Panel || GetWorld()->GetNetMode() == NM_DedicatedServer) { return; }  // nobody there to see or hear it
	const USpallSettings* S = GetDefault<USpallSettings>();
	if (GFrameCounter != BurstFrame)
	{
		BurstFrame = GFrameCounter;
		BurstsThisFrame = 0;
	}
	if (Change.bChanged)
	{
		for (const FSpallPiece& Piece : Change.Pieces)
		{
			const FSpallDebrisRequest R = BuildRequest(*Panel, Change, Piece, *S);
			if (R.IsEmpty()) { continue; }
			++NumBurstsRequested;
			LastRequest = R;
			if (bSpawnEffects && S->bDebris && BurstsThisFrame < S->MaxBurstsPerFrame)
			{
				Spawn(R);
				++BurstsThisFrame;
			}
		}
	}
	const FSpallSoundPlay Play = BuildSound(*Panel, Change);
	if (Play.Sound)
	{
		LastSound = Play.Sound->GetFName();
		++NumSoundsPlayed;
		if (bSpawnEffects && S->bSounds) { PlaySound(Play); }
	}
}
