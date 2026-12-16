#include "SpallTestPawn.h"

#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Components/InputComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Net/UnrealNetwork.h"
#include "SpallCombat.h"
#include "SpallGameplayLibrary.h"
#include "SpallMaterial.h"
#include "SpallNet.h"
#include "SpallPanel.h"
#include "SpallStimuli.h"
#include "SpallSubsystem.h"
#include "SpallTestPlayerController.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"
#include "CanvasItem.h"

DEFINE_LOG_CATEGORY_STATIC(LogSpallGame, Log, All);

namespace
{
	/** For the HUD and the kill feed: the built-ins in words, a project stimulus by its name (B2). */
	FString StimulusName(ESpallStimulus S)
	{
		static const TCHAR* Names[] = {TEXT("Low"), TEXT("Medium"), TEXT("High"), TEXT("Full"), TEXT("Melee"),
			TEXT("Explosion small"), TEXT("Explosion large"), TEXT("Hard breach")};
		if (int32(S) < UE_ARRAY_COUNT(Names)) { return Names[int32(S)]; }
		const FName Name = SpallStimuli::Name(S);
		return Name.IsNone() ? FString(TEXT("?")) : Name.ToString();
	}

	/** A colour per player, from its id: the same on every machine. */
	FLinearColor PlayerColour(int32 PlayerId)
	{
		static const FLinearColor Palette[] = {
			FLinearColor(0.95f, 0.45f, 0.12f), FLinearColor(0.15f, 0.55f, 0.95f), FLinearColor(0.35f, 0.85f, 0.35f),
			FLinearColor(0.9f, 0.25f, 0.55f), FLinearColor(0.95f, 0.85f, 0.2f), FLinearColor(0.6f, 0.4f, 0.95f)};
		return Palette[uint32(PlayerId) % UE_ARRAY_COUNT(Palette)];
	}

	/** Collision queries that see what the game owns (walls, floors, crates), not Spall panels (TracePenetration measures
	 *  those) or characters. */
	FCollisionQueryParams StaticOnly(const UWorld* World, const AActor* Shooter)
	{
		FCollisionQueryParams Params(SCENE_QUERY_STAT(SpallStaticOnly), /*bTraceComplex*/ true, Shooter);
		if (const USpallSubsystem* Spall = World ? World->GetSubsystem<USpallSubsystem>() : nullptr)
		{
			for (ASpallPanel* Panel : Spall->GetPanels()) { Params.AddIgnoredActor(Panel); }
		}
		for (TActorIterator<ASpallTestPawn> It(const_cast<UWorld*>(World)); It; ++It) { Params.AddIgnoredActor(*It); }
		return Params;
	}

	FCollisionObjectQueryParams WorldObjects()
	{
		FCollisionObjectQueryParams Objects;
		Objects.AddObjectTypesToQuery(ECC_WorldStatic);
		Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
		return Objects;
	}

	bool StaticBlocks(const UWorld* World, const AActor* Shooter, const FVector& From, const FVector& To)
	{
		FHitResult Hit;
		return World && World->LineTraceSingleByObjectType(Hit, From, To, WorldObjects(), StaticOnly(World, Shooter));
	}
}

ASpallTestPawn::ASpallTestPawn()
{
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cylinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Shape(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));

	GetCapsuleComponent()->InitCapsuleSize(34.f, 88.f);
	BaseEyeHeight = 64.f;
	bUseControllerRotationYaw = true;
	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(GetCapsuleComponent());
	Camera->SetRelativeLocation(FVector(0.f, 0.f, BaseEyeHeight));
	Camera->bUsePawnControlRotation = true;
	GetCharacterMovement()->MaxWalkSpeed = 450.f;
	PrimaryActorTick.bCanEverTick = true;

	// A body from engine shapes: a 130 cm cylinder, a head, a gun at the chest. Visual only: the capsule is the body for
	// collision and for being shot.
	auto Part = [this](const TCHAR* Name, UStaticMesh* ShapeMesh, USceneComponent* Parent, const FVector& At, const FVector& Scale)
	{
		UStaticMeshComponent* C = CreateDefaultSubobject<UStaticMeshComponent>(Name);
		C->SetupAttachment(Parent);
		C->SetStaticMesh(ShapeMesh);
		C->SetMaterial(0, Shape.Object);
		C->SetRelativeLocation(At);
		C->SetRelativeScale3D(Scale);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetGenerateOverlapEvents(false);
		return C;
	};
	Body = Part(TEXT("Body"), Cylinder.Object, GetCapsuleComponent(), FVector(0.0, 0.0, -23.0), FVector(0.55, 0.55, 1.3));
	Head = Part(TEXT("Head"), Sphere.Object, GetCapsuleComponent(), FVector(0.0, 0.0, 62.0), FVector(0.42));
	Gun = Part(TEXT("Gun"), Cube.Object, GetCapsuleComponent(), FVector(38.0, 16.0, 30.0), FVector(0.55, 0.08, 0.1));
	ViewGun = Part(TEXT("ViewGun"), Cube.Object, Camera, FVector(42.0, 16.0, -18.0), FVector(0.45, 0.06, 0.08));
	for (UStaticMeshComponent* C : { Body.Get(), Head.Get(), Gun.Get() }) { C->SetOwnerNoSee(true); }
	ViewGun->SetOnlyOwnerSee(true);
	ViewGun->SetCastShadow(false);
}

void ASpallTestPawn::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ASpallTestPawn, Health);
	DOREPLIFETIME(ASpallTestPawn, bDead);
}

void ASpallTestPawn::BeginPlay()
{
	Super::BeginPlay();
	ApplyColour();
}

void ASpallTestPawn::PossessedBy(AController* NewController)
{
	Super::PossessedBy(NewController);
	ApplyColour();
}

void ASpallTestPawn::OnRep_PlayerState()
{
	Super::OnRep_PlayerState();
	ApplyColour();
}

void ASpallTestPawn::ApplyColour()
{
	const APlayerState* PS = GetPlayerState();
	const FLinearColor C = PlayerColour(PS ? PS->GetPlayerId() : 0);
	for (UStaticMeshComponent* Part : { Body.Get(), Head.Get() })
	{
		if (UMaterialInstanceDynamic* M = Part->CreateAndSetMaterialInstanceDynamic(0)) { M->SetVectorParameterValue(TEXT("Color"), C); }
	}
	for (UStaticMeshComponent* Part : { Gun.Get(), ViewGun.Get() })
	{
		if (UMaterialInstanceDynamic* M = Part->CreateAndSetMaterialInstanceDynamic(0)) { M->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.05f, 0.05f, 0.06f)); }
	}
}

// ---- Health -----------------------------------------------------------------------------------------------------------

float ASpallTestPawn::BaseDamage(ESpallStimulus Stimulus)
{
	switch (Stimulus)
	{
	case ESpallStimulus::Low:    return 15.f;
	case ESpallStimulus::Medium: return 25.f;
	case ESpallStimulus::High:   return 35.f;
	case ESpallStimulus::Full:   return 50.f;
	case ESpallStimulus::Melee:  return 55.f;
	default:                     break;
	}
	// A project stimulus hurts like the built-in it is like (B2); the other built-ins (blasts) are handled elsewhere.
	return SpallStimuli::IsProject(Stimulus) ? BaseDamage(SpallStimuli::BuiltInFor(Stimulus)) : 0.f;
}

void ASpallTestPawn::TakeHit(float Amount, AController* Attacker, const FString& How)
{
	if (!HasAuthority() || bDead || Amount <= 0.f) { return; }
	const float Old = Health;
	Health = FMath::Max(0.f, Health - Amount);
	OnRep_Health(Old);  // the server's own player (a listen host) gets its flash too
	if (Health > 0.f) { return; }
	bDead = true;
	OnRep_Dead();
	if (ASpallTestGameMode* Mode = GetWorld()->GetAuthGameMode<ASpallTestGameMode>()) { Mode->PawnKilled(this, Attacker, How); }
}

void ASpallTestPawn::OnRep_Health(float OldHealth)
{
	if (Health < OldHealth) { LastHurtTime = GetWorld()->GetTimeSeconds(); }
}

void ASpallTestPawn::OnRep_Dead()
{
	if (bDead) { ApplyDeadLook(); }
}

void ASpallTestPawn::ApplyDeadLook()
{
	// Out of the fight until the respawn: no body, no collision (shots and players pass), no walking.
	DeathTime = GetWorld()->GetTimeSeconds();
	for (UStaticMeshComponent* Part : { Body.Get(), Head.Get(), Gun.Get(), ViewGun.Get() }) { Part->SetVisibility(false); }
	GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	GetCharacterMovement()->DisableMovement();
}

ASpallTestPawn* ASpallTestPawn::FindTarget(const FVector& Start, const FVector& End, FVector& OutHitPoint) const
{
	TArray<FHitResult> Hits;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(SpallFindTarget), /*bTraceComplex*/ false, this);
	GetWorld()->LineTraceMultiByObjectType(Hits, Start, End, FCollisionObjectQueryParams(ECC_Pawn), Params);
	for (const FHitResult& H : Hits)  // nearest first
	{
		ASpallTestPawn* Other = Cast<ASpallTestPawn>(H.GetActor());
		if (!Other || Other == this || Other->bDead) { continue; }
		if (StaticBlocks(GetWorld(), this, Start, H.ImpactPoint)) { return nullptr; }  // a wall the game owns is in the way
		OutHitPoint = H.ImpactPoint;
		return Other;
	}
	return nullptr;
}

FVector ASpallTestPawn::MuzzleLocation() const
{
	const UStaticMeshComponent* G = IsLocallyControlled() ? ViewGun.Get() : Gun.Get();
	return G->GetComponentTransform().TransformPosition(FVector(50.0, 0.0, 0.0));  // the cube's front face
}

// ---- Actions ----------------------------------------------------------------------------------------------------------

bool ASpallTestPawn::TraceView(FHitResult& OutHit) const
{
	FVector Eyes;
	FRotator View;
	GetActorEyesViewPoint(Eyes, View);  // the control rotation, at once (the camera follows a frame later)
	FCollisionQueryParams Params(SCENE_QUERY_STAT(SpallTestPawn), /*bTraceComplex*/ true, this);
	Params.bReturnPhysicalMaterial = true;
	return GetWorld() && GetWorld()->LineTraceSingleByChannel(OutHit, Eyes, Eyes + View.Vector() * RangeCm, ECC_Visibility, Params);
}

bool ASpallTestPawn::Fire(ESpallStimulus Stimulus)
{
	if (bDead) { return false; }
	FVector Eyes;
	FRotator View;
	GetActorEyesViewPoint(Eyes, View);
	const FVector End = Eyes + View.Vector() * RangeCm;
	// Who it hits, and what the walls on the way let through - measured before this shot's own hole is cut: the bullet
	// goes through the material that hole was.
	FVector TargetPoint = End;
	ASpallTestPawn* Target = FindTarget(Eyes, End, TargetPoint);
	float Kept = 0.f;
	if (Target) { Kept = USpallGameplayLibrary::TracePenetration(this, Eyes, TargetPoint, Stimulus).DamageKept; }
	if (Kept <= 0.f) { Target = nullptr; }
	FHitResult Hit;
	const bool bPanel = TraceView(Hit) && USpallGameplayLibrary::ApplyHit(Hit, Stimulus, 128, Hit.TraceEnd - Hit.TraceStart, GetController());
	const FVector ShotEnd = Target ? TargetPoint : (Hit.bBlockingHit ? Hit.ImpactPoint : End);
	ASpallTracer::Spawn(GetWorld(), MuzzleLocation(), ShotEnd);  // the shooter sees its own shot at once
	if (HasAuthority()) { Server_Fire_Implementation(Eyes, ShotEnd, Stimulus, Target, Kept); }
	else { Server_Fire(Eyes, ShotEnd, Stimulus, Target, Kept); }
	LastAction = FString::Printf(TEXT("%s: %s%s"), *StimulusName(Stimulus), bPanel ? TEXT("hit a panel") : TEXT("no panel there"),
		Target ? *FString::Printf(TEXT(", and %s behind it (%.0f%% of the damage)"), *Target->GetName(), Kept * 100.f) : TEXT(""));
	return bPanel;
}

void ASpallTestPawn::Server_Fire_Implementation(FVector_NetQuantize Start, FVector_NetQuantize End, ESpallStimulus Stimulus, ASpallTestPawn* Target, float DamageKept)
{
	if (bDead) { return; }
	const double Now = GetWorld()->GetTimeSeconds();
	if (Now - LastServerShotTime < 0.06) { return; }  // faster than any finger: refused
	LastServerShotTime = Now;
	if (FVector::Dist(Start, GetPawnViewLocation()) > 150.f) { return; }  // not from where this player stands
	Multicast_ShotFx(MuzzleLocation(), End);
	if (!IsValid(Target) || Target == this || Target->bDead || BaseDamage(Stimulus) <= 0.f) { return; }
	if (FVector::Dist(Start, End) > RangeCm + 10.f || FVector::Dist(End, Target->GetActorLocation()) > 200.f) { return; }
	if (StaticBlocks(GetWorld(), this, Start, End)) { return; }  // a wall the game owns, in the server's world
	Target->TakeHit(BaseDamage(Stimulus) * FMath::Clamp(DamageKept, 0.f, 1.f), GetController(), StimulusName(Stimulus));
	Client_HitConfirmed(Target->bDead);
}

void ASpallTestPawn::Multicast_ShotFx_Implementation(FVector_NetQuantize Muzzle, FVector_NetQuantize End)
{
	if (IsLocallyControlled()) { return; }  // the shooter drew its own
	ASpallTracer::Spawn(GetWorld(), MuzzleLocation(), End);
}

void ASpallTestPawn::Client_HitConfirmed_Implementation(bool bKilled)
{
	LastHitConfirmTime = GetWorld()->GetTimeSeconds();
	bLastHitKilled = bKilled;
}

int32 ASpallTestPawn::Blast(ESpallStimulus Stimulus, float RadiusCm, float StandoffCm, const TCHAR* What)
{
	if (bDead) { return 0; }
	FHitResult Hit;
	if (!TraceView(Hit))
	{
		LastAction = FString::Printf(TEXT("%s: nothing under the crosshair"), What);
		return 0;
	}
	const FVector Origin = Hit.ImpactPoint + Hit.ImpactNormal * StandoffCm;
	if (!HasAuthority())
	{
		Server_Blast(Stimulus, RadiusCm, Origin);
		LastAction = FString::Printf(TEXT("%s: asked the server"), What);
		return 0;
	}
	BlastDamage(Origin, RadiusCm, Stimulus);  // before the cut: walls shield by what they were
	const int32 Panels = USpallGameplayLibrary::ApplyExplosion(this, Origin, RadiusCm, Stimulus, GetController());
	LastAction = FString::Printf(TEXT("%s: %d panel%s"), What, Panels, Panels == 1 ? TEXT("") : TEXT("s"));
	return Panels;
}

void ASpallTestPawn::BlastDamage(const FVector& Origin, float RadiusCm, ESpallStimulus Stimulus)
{
	// Full damage at the charge, none at 1.6 radii; a wall in between shields by what it lets through.
	const float Peak = Stimulus == ESpallStimulus::HardBreach ? 60.f : 120.f;
	const float Reach = RadiusCm * 1.6f;
	TArray<ASpallTestPawn*> Victims;
	for (TActorIterator<ASpallTestPawn> It(GetWorld()); It; ++It) { if (!It->bDead) { Victims.Add(*It); } }
	for (ASpallTestPawn* Victim : Victims)
	{
		const FVector Centre = Victim->GetActorLocation();
		const float Distance = float(FVector::Dist(Origin, Centre));
		if (Distance >= Reach || StaticBlocks(GetWorld(), this, Origin, Centre)) { continue; }
		const float Kept = USpallGameplayLibrary::TracePenetration(this, Origin, Centre, Stimulus).DamageKept;
		Victim->TakeHit(Peak * (1.f - Distance / Reach) * Kept, GetController(), StimulusName(Stimulus));
	}
}

int32 ASpallTestPawn::Explode()
{
	return Blast(ESpallStimulus::ExplosionLarge, ExplosionRadiusCm, ExplosionStandoffCm, TEXT("Explosion"));
}

int32 ASpallTestPawn::HardBreach()
{
	return Blast(ESpallStimulus::HardBreach, HardBreachRadiusCm, 10.f, TEXT("Hard breach"));
}

bool ASpallTestPawn::Melee()
{
	if (bDead) { return false; }
	FHitResult Hit;
	if (!HasAuthority())
	{
		const bool bNear = TraceView(Hit) && Hit.Distance <= 200.f;
		if (bNear) { Server_Melee(Hit.TraceStart, Hit.ImpactPoint + (Hit.ImpactPoint - Hit.TraceStart).GetSafeNormal() * 5.0); }
		LastAction = bNear ? TEXT("Melee: asked the server") : TEXT("Melee: nothing within 2 m");
		return bNear;
	}
	const bool bHit = TraceView(Hit) && Hit.Distance <= 200.f;
	if (bHit) { Server_Melee_Implementation(Hit.TraceStart, Hit.ImpactPoint + (Hit.ImpactPoint - Hit.TraceStart).GetSafeNormal() * 5.0); }
	LastAction = bHit ? TEXT("Melee: hit") : TEXT("Melee: nothing within 2 m");
	return bHit;
}

void ASpallTestPawn::ResetPanels()
{
	if (!HasAuthority())
	{
		Server_ResetPanels();
		LastAction = TEXT("Reset: asked the server");
		return;
	}
	int32 N = 0;
	if (USpallSubsystem* Spall = USpallSubsystem::Get(this))
	{
		ASpallNetState* Net = ASpallNetState::Get(GetWorld());
		for (ASpallPanel* Panel : Spall->GetPanels())
		{
			Panel->Rebuild();
			if (Net) { Net->AppendSnapshot(Panel->PanelId); }  // the clients take the pristine state from the log
			++N;
		}
	}
	LastAction = FString::Printf(TEXT("Reset %d panels"), N);
}

void ASpallTestPawn::Server_Blast_Implementation(ESpallStimulus Stimulus, float RadiusCm, FVector_NetQuantize Origin)
{
	// Only the two charges the pawn carries, set off within its reach.
	const bool bKnown = (Stimulus == ESpallStimulus::ExplosionLarge && FMath::IsNearlyEqual(RadiusCm, ExplosionRadiusCm))
		|| (Stimulus == ESpallStimulus::HardBreach && FMath::IsNearlyEqual(RadiusCm, HardBreachRadiusCm));
	if (bDead || !bKnown || FVector::Dist(Origin, GetPawnViewLocation()) > RangeCm + ExplosionStandoffCm) { return; }
	BlastDamage(Origin, RadiusCm, Stimulus);
	USpallGameplayLibrary::ApplyExplosion(this, Origin, RadiusCm, Stimulus, GetController());
}

void ASpallTestPawn::Server_Melee_Implementation(FVector_NetQuantize Start, FVector_NetQuantize End)
{
	if (bDead || FVector::Dist(Start, GetPawnViewLocation()) > 100.f || FVector::Dist(Start, End) > 210.f) { return; }
	FVector At;
	if (ASpallTestPawn* Victim = FindTarget(Start, End, At))
	{
		Victim->TakeHit(BaseDamage(ESpallStimulus::Melee), GetController(), StimulusName(ESpallStimulus::Melee));
		Client_HitConfirmed(Victim->bDead);
		return;
	}
	FHitResult Hit;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(SpallTestPawn), /*bTraceComplex*/ true, this);
	Params.bReturnPhysicalMaterial = true;
	if (GetWorld()->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Params)) { USpallGameplayLibrary::ApplyMelee(Hit, GetController()); }
}

void ASpallTestPawn::Server_ResetPanels_Implementation()
{
	ResetPanels();
}

void ASpallTestPawn::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const APlayerController* PC = Cast<APlayerController>(GetController());
	if (!PC || bDead) { return; }
	auto Axis = [PC](const FKey& Plus, const FKey& Minus) { return (PC->IsInputKeyDown(Plus) ? 1.f : 0.f) - (PC->IsInputKeyDown(Minus) ? 1.f : 0.f); };
	AddMovementInput(GetActorForwardVector(), Axis(EKeys::W, EKeys::S));
	AddMovementInput(GetActorRightVector(), Axis(EKeys::D, EKeys::A));
}

void ASpallTestPawn::SetupPlayerInputComponent(UInputComponent* Input)
{
	Super::SetupPlayerInputComponent(Input);
	Input->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &ASpallTestPawn::FirePrimary);
	Input->BindKey(EKeys::RightMouseButton, IE_Pressed, this, &ASpallTestPawn::FireFull);
	Input->BindKey(EKeys::F, IE_Pressed, this, &ASpallTestPawn::DoExplode);
	Input->BindKey(EKeys::H, IE_Pressed, this, &ASpallTestPawn::DoHardBreach);
	Input->BindKey(EKeys::V, IE_Pressed, this, &ASpallTestPawn::DoMelee);
	Input->BindKey(EKeys::R, IE_Pressed, this, &ASpallTestPawn::ResetPanels);
	Input->BindKey(EKeys::One, IE_Pressed, this, &ASpallTestPawn::Choose1);
	Input->BindKey(EKeys::Two, IE_Pressed, this, &ASpallTestPawn::Choose2);
	Input->BindKey(EKeys::Three, IE_Pressed, this, &ASpallTestPawn::Choose3);
	Input->BindKey(EKeys::Four, IE_Pressed, this, &ASpallTestPawn::Choose4);
	Input->BindKey(EKeys::SpaceBar, IE_Pressed, this, &ACharacter::Jump);
	// W, A, S and D are buttons, not axes (BindAxisKey ensures on them): Tick polls them.
	Input->BindAxisKey(EKeys::MouseX, this, &ASpallTestPawn::Turn);
	Input->BindAxisKey(EKeys::MouseY, this, &ASpallTestPawn::LookUp);
}

// ---- HUD --------------------------------------------------------------------------------------------------------------

void ASpallTestHUD::DrawHUD()
{
	Super::DrawHUD();
	if (!Canvas) { return; }
	const float CX = Canvas->ClipX * 0.5f, CY = Canvas->ClipY * 0.5f;
	const ASpallTestPawn* Pawn = Cast<ASpallTestPawn>(GetOwningPawn());
	const double Now = GetWorld()->GetTimeSeconds();
	if (Pawn && Now - Pawn->LastHurtTime < 0.4)
	{
		// Hurt: the screen flashes red, fading over 0.4 s.
		const float A = float(0.35 * (1.0 - (Now - Pawn->LastHurtTime) / 0.4));
		FCanvasTileItem Flash(FVector2D(0, 0), FVector2D(Canvas->ClipX, Canvas->ClipY), FLinearColor(0.8f, 0.f, 0.f, A));
		Flash.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Flash);
	}
	if (!Pawn || !Pawn->bDead)
	{
		DrawLine(CX - 8.f, CY, CX + 8.f, CY, FLinearColor::White, 1.5f);
		DrawLine(CX, CY - 8.f, CX, CY + 8.f, FLinearColor::White, 1.5f);
	}
	if (Pawn && Now - Pawn->LastHitConfirmTime < 0.25)
	{
		// A hit marker: an X around the crosshair, red for a kill.
		const FLinearColor C = Pawn->bLastHitKilled ? FLinearColor(1.f, 0.2f, 0.15f) : FLinearColor::White;
		for (const float SX : { -1.f, 1.f })
		{
			for (const float SY : { -1.f, 1.f }) { DrawLine(CX + SX * 7.f, CY + SY * 7.f, CX + SX * 15.f, CY + SY * 15.f, C, 2.f); }
		}
	}
	DrawNameTags();

	const ASpallTestPlayerController* PC = Cast<ASpallTestPlayerController>(GetOwningPlayerController());
	UFont* Font = GEngine ? GEngine->GetMediumFont() : nullptr;
	float Y = 20.f;
	auto Line = [this, Font, &Y](const FString& Text, const FLinearColor& Color)
	{
		DrawText(Text, Color, 20.f, Y, Font);
		Y += 22.f;
	};
	if (PC)
	{
		const TArray<FString> Lobby = PC->LobbyLines();
		if (!Lobby.IsEmpty())
		{
			DrawRect(FLinearColor(0.01f, 0.02f, 0.04f, 0.88f), 10.f, 10.f, Canvas->ClipX - 20.f, 22.f * Lobby.Num() + 20.f);
			for (const FString& Text : Lobby) { Line(Text, FLinearColor(0.6f, 0.95f, 1.f)); }
			return;
		}
	}
	if (!Pawn) { return; }
	Line(FString::Printf(TEXT("M lobby   LMB %s   RMB Full   F explosion   H hard breach   V melee   1-4 Low..Full   R reset"), *StimulusName(Pawn->PrimaryStimulus)), FLinearColor::White);
	Line(FString::Printf(TEXT("Health %.0f"), Pawn->Health), FLinearColor(1.f, 0.6f, 0.6f));
	FHitResult Hit;
	if (Pawn->TraceView(Hit))
	{
		const USpallMaterial* M = USpallGameplayLibrary::GetMaterialAt(Hit);
		const ASpallPanel* Panel = Cast<ASpallPanel>(Hit.GetActor());
		FString Text = FString::Printf(TEXT("Aiming at: %s"), M ? *M->GetName() : TEXT("(not a Spall material)"));
		if (Panel)
		{
			Text += FString::Printf(TEXT("   panel %d   hash %016llx"), Panel->PanelId, (unsigned long long)Panel->GetStateHash());
			if (Panel->PendingCount() > 0) { Text += FString::Printf(TEXT("   %d predicted"), Panel->PendingCount()); }
		}
		Line(Text, FLinearColor(0.7f, 0.9f, 1.f));
		if (Panel)
		{
			const FSpallPanelStats& S = Panel->GetLastStats();
			Line(FString::Printf(TEXT("Last change: cut %.2f ms, mesh %.2f ms (worker); publish %.2f ms (game thread); %d triangles"),
				S.CutMs, S.MeshMs, S.PublishMs, S.Triangles), FLinearColor(0.8f, 0.8f, 0.8f));
		}
	}
	if (!Pawn->LastAction.IsEmpty()) { Line(Pawn->LastAction, FLinearColor(1.f, 0.85f, 0.4f)); }
	const ENetMode Mode = GetWorld()->GetNetMode();
	if (Mode != NM_Standalone)
	{
		const USpallReporterComponent* Reporter = USpallReporterComponent::Find(GetOwningPlayerController());
		const ASpallNetState* Net = ASpallNetState::Get(GetWorld());
		Line(FString::Printf(TEXT("%s   log: %s   rejected hits: %d"), Mode == NM_Client ? TEXT("Client") : TEXT("Listen server"),
			Net ? *FString::Printf(TEXT("%d items"), Net->Log.Items.Num()) : TEXT("not here yet"), Reporter ? Reporter->NumRejected : 0),
			FLinearColor(0.6f, 1.f, 0.6f));
	}
}

void ASpallTestHUD::DrawNameTags()
{
	// Every other living player in plain sight gets its name over its head (not through walls: that would be a wallhack).
	const APlayerController* PC = GetOwningPlayerController();
	if (!PC || !PC->PlayerCameraManager) { return; }
	const FVector Eye = PC->PlayerCameraManager->GetCameraLocation();
	UFont* Font = GEngine ? GEngine->GetSmallFont() : nullptr;
	for (TActorIterator<ASpallTestPawn> It(GetWorld()); It; ++It)
	{
		const ASpallTestPawn* Other = *It;
		if (Other == GetOwningPawn() || Other->bDead || !Other->GetPlayerState()) { continue; }
		const FVector Top = Other->GetActorLocation() + FVector(0.0, 0.0, 110.0);
		if (FVector::Dist(Eye, Top) > 4000.0) { continue; }
		FHitResult Hit;
		FCollisionQueryParams Params(SCENE_QUERY_STAT(SpallNameTag), true, GetOwningPawn());
		Params.AddIgnoredActor(Other);
		if (GetWorld()->LineTraceSingleByChannel(Hit, Eye, Top, ECC_Visibility, Params)) { continue; }
		const FVector Screen = Project(Top, false);
		if (Screen.Z <= 0.f) { continue; }  // behind the camera
		const FString Name = Other->GetPlayerState()->GetPlayerName();
		float W = 0.f, H = 0.f;
		GetTextSize(Name, W, H, Font);
		DrawText(Name, FLinearColor::White, Screen.X - W * 0.5f, Screen.Y - H, Font);
	}
}

// ---- Game mode --------------------------------------------------------------------------------------------------------

ASpallTestGameMode::ASpallTestGameMode()
{
	DefaultPawnClass = ASpallTestPawn::StaticClass();
	PlayerControllerClass = ASpallTestPlayerController::StaticClass();
	PlayerStateClass = ASpallTestPlayerState::StaticClass();
	HUDClass = ASpallTestHUD::StaticClass();
}

void ASpallTestGameMode::PawnKilled(ASpallTestPawn* Victim, AController* Killer, const FString& How)
{
	AController* VictimController = Victim ? Victim->GetController() : nullptr;
	ASpallTestPlayerState* VictimState = Victim ? Victim->GetPlayerState<ASpallTestPlayerState>() : nullptr;
	ASpallTestPlayerState* KillerState = Killer ? Killer->GetPlayerState<ASpallTestPlayerState>() : nullptr;
	if (VictimState) { ++VictimState->Deaths; }
	if (KillerState && KillerState != VictimState) { ++KillerState->Kills; }
	const FString VictimName = VictimState ? VictimState->GetPlayerName() : TEXT("someone");
	const FString Line = !KillerState || KillerState == VictimState
		? FString::Printf(TEXT("%s blew themselves up"), *VictimName)
		: FString::Printf(TEXT("%s got %s (%s)"), *KillerState->GetPlayerName(), *VictimName, *How);
	UE_LOG(LogSpallGame, Display, TEXT("SPALL_KILL %s"), *Line);
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		if (ASpallTestPlayerController* PC = Cast<ASpallTestPlayerController>(It->Get())) { PC->Client_KillFeed(Line); }
	}
	if (!VictimController) { return; }
	TWeakObjectPtr<AController> WeakController = VictimController;
	TWeakObjectPtr<ASpallTestPawn> WeakVictim = Victim;
	FTimerHandle Handle;
	GetWorldTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(this, [this, WeakController, WeakVictim]()
	{
		AController* Controller = WeakController.Get();
		if (!Controller) { return; }
		if (ASpallTestPawn* Old = WeakVictim.Get())
		{
			Controller->UnPossess();
			Old->Destroy();
		}
		RestartPlayer(Controller);
	}), RespawnDelaySec, false);
}
