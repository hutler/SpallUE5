#include "SpallGameplayLibrary.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "SpallLog.h"
#include "SpallMaterial.h"
#include "SpallPanel.h"
#include "SpallPanelPreset.h"
#include "NiagaraSystem.h"
#include "SpallSettings.h"
#include "SpallStimuli.h"
#include "SpallSubsystem.h"

bool USpallGameplayLibrary::FindStimulus(FName Name, ESpallStimulus& Stimulus) { return SpallStimuli::Find(Name, Stimulus); }
FName USpallGameplayLibrary::GetStimulusName(ESpallStimulus Stimulus) { return SpallStimuli::Name(Stimulus); }

USpallSettings::USpallSettings()
{
	DebrisSystem = TSoftObjectPtr<UNiagaraSystem>(FSoftObjectPath(TEXT("/Spall/FX/NS_Spall_Debris.NS_Spall_Debris")));
	DefaultPreset = TSoftObjectPtr<USpallPanelPreset>(FSoftObjectPath(TEXT("/Spall/Presets/DA_Spall_StudWall.DA_Spall_StudWall")));
}

namespace
{
	FVector ShotDirection(const FHitResult& Hit, const FVector& ShotDir)
	{
		if (!ShotDir.IsNearlyZero()) { return ShotDir.GetSafeNormal(); }
		const FVector Trace = Hit.TraceEnd - Hit.TraceStart;
		return Trace.IsNearlyZero() ? -Hit.ImpactNormal : Trace.GetSafeNormal();
	}

	int32 ClampInt16(int64 V) { return int32(FMath::Clamp<int64>(V, MIN_int16, MAX_int16)); }

	/** Blocked by a tagged actor (or by anything, when the world counts) between the blast and a point on a panel. */
	bool IsBlocked(const UWorld& World, const FVector& From, const FVector& To, const FCollisionQueryParams& Params)
	{
		const USpallSettings* Settings = GetDefault<USpallSettings>();
		FHitResult Hit;
		if (!World.LineTraceSingleByChannel(Hit, From, To, Settings->ExplosionTraceChannel, Params)) { return false; }
		const AActor* Actor = Hit.GetActor();
		return (Actor && Actor->ActorHasTag(Settings->BlockerTag)) || Settings->bExplosionsRespectWorld;
	}

	FCollisionQueryParams BlastParams(const UWorld& World)
	{
		FCollisionQueryParams Params(SCENE_QUERY_STAT(SpallBlast), /*bTraceComplex*/ false);
		if (const USpallSubsystem* Subsystem = World.GetSubsystem<USpallSubsystem>())
		{
			for (ASpallPanel* Panel : Subsystem->GetPanels()) { Params.AddIgnoredActor(Panel); }
		}
		return Params;
	}
}

ASpallPanel* USpallGameplayLibrary::ResolveHit(const FHitResult& Hit, ESpallStimulus Stimulus, uint8 Size, const FVector& ShotDir, FSpallEvent& Out)
{
	// A tile mesh, a whole-sheet box or tile instances: whatever draws the sheet there (O2).
	ASpallPanel* Panel = ASpallPanel::FromSheetComponent(Hit.GetComponent());
	if (!Panel) { return nullptr; }

	const FVector Dir = ShotDirection(Hit, ShotDir);
	const FIntPoint UV = Panel->WorldToPanelUV(Hit.ImpactPoint);
	FSpallEvent E;
	E.PanelId = Panel->PanelId;
	E.Type = ESpallEventType::Point;
	E.Stimulus = Stimulus;
	E.Size = Size;
	// A grazing hit on a rim still lands on the panel.
	E.Pos = FIntPoint(FMath::Clamp(UV.X, 0, FMath::RoundToInt(Panel->WidthCm * 2.f)), FMath::Clamp(UV.Y, 0, FMath::RoundToInt(Panel->HeightCm * 2.f)));
	// The shot's direction in the panel plane: where a splinter runs.
	const FVector L = Panel->GetActorTransform().InverseTransformVectorNoScale(Dir);
	if (FMath::Square(L.X) + FMath::Square(L.Z) > 1e-8)
	{
		const double Turns = FMath::Atan2(L.Z, L.X) / (2.0 * UE_DOUBLE_PI);
		E.Dir = uint8(FMath::RoundToInt(Turns * 256.0) & 255);
	}
	E.Flags = Panel->IsFrontFacing(-Dir) ? 0 : 1;
	Out = E;
	return Panel;
}

bool USpallGameplayLibrary::ApplyHit(const FHitResult& Hit, ESpallStimulus Stimulus, uint8 Size, const FVector& ShotDir, AController* Instigator)
{
	FSpallEvent Event;
	ASpallPanel* Panel = ResolveHit(Hit, Stimulus, Size, ShotDir, Event);
	USpallSubsystem* Subsystem = Panel ? USpallSubsystem::Get(Panel) : nullptr;
	return Subsystem && Subsystem->SubmitEvent(Event, Instigator, false);
}

bool USpallGameplayLibrary::ApplyMelee(const FHitResult& Hit, AController* Instigator)
{
	FVector Dir = Hit.TraceEnd - Hit.TraceStart;
	if (Dir.IsNearlyZero() && Instigator) { Dir = Instigator->GetControlRotation().Vector(); }
	FSpallEvent Event;
	ASpallPanel* Panel = ResolveHit(Hit, ESpallStimulus::Melee, 128, Dir, Event);
	USpallSubsystem* Subsystem = Panel ? USpallSubsystem::Get(Panel) : nullptr;
	return Subsystem && Subsystem->SubmitEvent(Event, Instigator, true);
}

bool USpallGameplayLibrary::ResolveExplosion(ASpallPanel& Panel, const FVector& Origin, float RadiusCm, ESpallStimulus Stimulus, FSpallEvent& Out)
{
	const FTransform T = Panel.GetActorTransform();
	const FVector L = T.InverseTransformPosition(Origin);  // panel cm: X = u, Z = v, front face at Y = 0, back at -thickness
	const double Thick = Panel.GetTotalThicknessCm();
	const bool bBack = L.Y < -Thick * 0.5;
	const double D = L.Y >= 0.0 ? L.Y : (L.Y <= -Thick ? -Thick - L.Y : 0.0);
	if (D >= RadiusCm) { return false; }
	const double R = FMath::Sqrt(double(RadiusCm) * RadiusCm - D * D);
	// The blast circle must reach the panel's rectangle.
	const double DU = FMath::Max(0.0, FMath::Max(-L.X, L.X - Panel.WidthCm));
	const double DV = FMath::Max(0.0, FMath::Max(-L.Z, L.Z - Panel.HeightCm));
	if (DU * DU + DV * DV >= R * R) { return false; }

	UWorld* World = Panel.GetWorld();
	const FCollisionQueryParams Params = World ? BlastParams(*World) : FCollisionQueryParams();
	const double FaceY = bBack ? -Thick : 0.0;
	if (World && IsBlocked(*World, Origin, T.TransformPosition(FVector(L.X, FaceY, L.Z)), Params)) { return false; }

	FSpallEvent E;
	E.PanelId = Panel.PanelId;
	E.Type = ESpallEventType::Radial;
	E.Stimulus = Stimulus;
	E.Flags = bBack ? 1 : 0;
	E.Pos = FIntPoint(ClampInt16(FMath::RoundToInt64(L.X * 2.0)), ClampInt16(FMath::RoundToInt64(L.Z * 2.0)));
	E.Size = uint8(FMath::Clamp(FMath::RoundToInt(R / 2.0), 1, 255));
	E.Dir = 0;

	// Members whose centre line passes within the blast circle break, unless something blocks the way or their material
	// shrugs the stimulus off.
	const Spall::Geo::FSupportLayout& M = Panel.GetSupportLayout();
	const USpallMaterial* SupportMaterial = Panel.GetSupportLayerIndex() != INDEX_NONE ? Panel.GetLayerMaterial(Panel.GetSupportLayerIndex()) : nullptr;
	if (SupportMaterial && SupportMaterial->IsBreakableBy(Stimulus))
	{
		const double Span = M.bAlongV ? Panel.HeightCm : Panel.WidthCm;
		for (int32 m = 0; m < M.Count && m < 16; ++m)
		{
			const double C = double(M.FirstCenter + m * M.Spacing) / Spall::Geo::UnitsPerCm;
			const double Across = M.bAlongV ? L.X : L.Z;   // distance across the member
			const double Along = M.bAlongV ? L.Z : L.X;    // position along it
			const double DA = FMath::Abs(Across - C);
			const double DL = FMath::Max(0.0, FMath::Max(-Along, Along - Span));
			if (DA * DA + DL * DL > R * R) { continue; }
			const double NearAlong = FMath::Clamp(Along, 0.0, Span);
			const double MemberDepth = -Thick * 0.5;
			const FVector Nearest = M.bAlongV ? FVector(C, MemberDepth, NearAlong) : FVector(NearAlong, MemberDepth, C);
			if (World && IsBlocked(*World, Origin, T.TransformPosition(Nearest), Params)) { continue; }
			E.SupportBreakMask |= 1 << m;
		}
	}
	Out = E;
	return true;
}

int32 USpallGameplayLibrary::ApplyExplosion(UObject* WorldContext, const FVector& Origin, float RadiusCm, ESpallStimulus Stimulus, AController* Instigator)
{
	USpallSubsystem* Subsystem = USpallSubsystem::Get(WorldContext);
	if (!Subsystem || RadiusCm <= 0.f) { return 0; }
	if (!Subsystem->GetRouter().HasAuthority(*Subsystem->GetWorld()))
	{
		UE_LOG(LogSpall, Warning, TEXT("ApplyExplosion called on a client; explosions are the server's."));
		return 0;
	}
	int32 Count = 0;
	for (ASpallPanel* Panel : Subsystem->GetPanels())
	{
		FSpallEvent Event;
		if (ResolveExplosion(*Panel, Origin, RadiusCm, Stimulus, Event) && Subsystem->SubmitEvent(Event, Instigator, true)) { ++Count; }
	}
	return Count;
}

TArray<FSpallBlastLayer> USpallGameplayLibrary::QueryBlast(UObject* WorldContext, const FVector& Origin, const FVector& Target)
{
	// Measured on the panels' own states, not traced: a multi-hit trace stops at the first blocking layer, and a hole's
	// collision lands a frame after its cut.
	TArray<FSpallBlastLayer> Out;
	const USpallSubsystem* Subsystem = USpallSubsystem::Get(WorldContext);
	if (!Subsystem) { return Out; }
	for (ASpallPanel* Panel : Subsystem->GetPanels())
	{
		const FTransform T = Panel->GetActorTransform();
		const FVector A = T.InverseTransformPosition(Origin), B = T.InverseTransformPosition(Target);
		const double DY = B.Y - A.Y;
		if (FMath::Abs(DY) < 1e-6) { continue; }  // along the panel's plane: through no face
		for (int32 s = 0; s < Panel->NumSheetLayers(); ++s)
		{
			// Panel cm: the sheet fills y in [-(Depth + Thickness), -Depth]. The line enters it by the face nearer the origin.
			const double YFront = -Panel->GetSheetDepthCm(s), YBack = YFront - Panel->GetSheetThicknessCm(s);
			const double TFront = (YFront - A.Y) / DY, TBack = (YBack - A.Y) / DY;
			const double TIn = FMath::Min(TFront, TBack), TOut = FMath::Max(TFront, TBack);
			if (TOut < 0.0 || TIn > 1.0) { continue; }
			const FVector P = A + (B - A) * FMath::Clamp(TIn, 0.0, 1.0);
			const Spall::Geo::FPoint UV{Spall::Geo::FCoord(FMath::RoundToInt64(P.X * Spall::Geo::UnitsPerCm)),
				Spall::Geo::FCoord(FMath::RoundToInt64(P.Z * Spall::Geo::UnitsPerCm))};
			if (!Spall::Geo::Contains(Panel->GetSheetPristine(s), UV)) { continue; }  // outside the panel, or an opening
			FSpallBlastLayer& L = Out.AddDefaulted_GetRef();
			L.Panel = Panel;
			L.LayerIndex = Panel->GetSheetLayerIndex(s);
			L.Material = Panel->GetLayerMaterial(L.LayerIndex);
			L.DistanceCm = float((T.TransformPosition(P) - Origin).Size());
			L.bIntact = Spall::Geo::Contains(Panel->GetSheetState(s), UV);
		}
	}
	Out.StableSort([](const FSpallBlastLayer& X, const FSpallBlastLayer& Y) { return X.DistanceCm < Y.DistanceCm; });
	return Out;
}

FSpallPenetration USpallGameplayLibrary::TracePenetration(UObject* WorldContext, const FVector& Start, const FVector& End, ESpallStimulus Stimulus)
{
	FSpallPenetration Out;
	TArray<FSpallBlastLayer> Crossed = QueryBlast(WorldContext, Start, End);  // the sheets
	const USpallSubsystem* Subsystem = USpallSubsystem::Get(WorldContext);
	if (Subsystem)
	{
		// The members: where the line crosses the middle of the support layer, an intact stud or joist there counts.
		for (ASpallPanel* Panel : Subsystem->GetPanels())
		{
			if (Panel->GetSupportLayerIndex() == INDEX_NONE) { continue; }
			const FTransform T = Panel->GetActorTransform();
			const FVector A = T.InverseTransformPosition(Start), B = T.InverseTransformPosition(End);
			const double DY = B.Y - A.Y;
			if (FMath::Abs(DY) < 1e-6) { continue; }
			const double YMid = -(Panel->GetSupportDepthCm() + 0.5 * Panel->GetSupportThicknessCm());
			const double TMid = (YMid - A.Y) / DY;
			if (TMid < 0.0 || TMid > 1.0) { continue; }
			const FVector P = A + (B - A) * TMid;
			const Spall::Geo::FPoint UV{Spall::Geo::FCoord(FMath::RoundToInt64(P.X * Spall::Geo::UnitsPerCm)),
				Spall::Geo::FCoord(FMath::RoundToInt64(P.Z * Spall::Geo::UnitsPerCm))};
			if (Panel->GetMemberAt(UV) == INDEX_NONE) { continue; }
			FSpallBlastLayer& L = Crossed.AddDefaulted_GetRef();
			L.Panel = Panel;
			L.LayerIndex = Panel->GetSupportLayerIndex();
			L.Material = Panel->GetLayerMaterial(L.LayerIndex);
			L.DistanceCm = float((T.TransformPosition(P) - Start).Size());
			L.bIntact = true;
			L.bSupport = true;
		}
	}
	Crossed.StableSort([](const FSpallBlastLayer& X, const FSpallBlastLayer& Y) { return X.DistanceCm < Y.DistanceCm; });
	double Kept = 1.0;
	for (const FSpallBlastLayer& L : Crossed)
	{
		Out.Layers.Add(L);
		if (!L.bIntact || !L.Material) { continue; }
		const bool bStops = L.Material->PenetrationKeep <= 0.f || (!L.bSupport && !L.Material->Response(Stimulus).bPenetrates);
		if (bStops)
		{
			Out.bStopped = true;
			Out.StoppedAtCm = L.DistanceCm;
			Kept = 0.0;
			break;
		}
		Kept *= L.Material->PenetrationKeep;
	}
	Out.DamageKept = float(Kept);
	return Out;
}

USpallMaterial* USpallGameplayLibrary::GetMaterialAt(const FHitResult& Hit)
{
	if (USpallMaterial* M = Cast<USpallMaterial>(Hit.PhysMaterial.Get())) { return M; }
	int32 Layer = INDEX_NONE;
	if (const ASpallPanel* Panel = ASpallPanel::FromSheetComponent(Hit.GetComponent(), &Layer))
	{
		if (USpallMaterial* M = Panel->GetLayerMaterial(Layer)) { return M; }
	}
	if (const ASpallPanel* Panel = Cast<ASpallPanel>(Hit.GetActor()))
	{
		if (Hit.GetComponent() && Hit.GetComponent() == (UPrimitiveComponent*)Panel->GetSupportComponent() && Panel->GetSupportLayerIndex() != INDEX_NONE)
		{
			return Panel->GetLayerMaterial(Panel->GetSupportLayerIndex());
		}
	}
	if (UPhysicalMaterial* Physical = Hit.PhysMaterial.Get())
	{
		if (const TSoftObjectPtr<USpallMaterial>* Link = GetDefault<USpallSettings>()->MaterialLinks.Find(TSoftObjectPtr<UPhysicalMaterial>(Physical)))
		{
			return Link->LoadSynchronous();
		}
	}
	return nullptr;
}
