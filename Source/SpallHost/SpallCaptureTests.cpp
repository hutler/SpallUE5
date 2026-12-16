// SpallCapture.PoCProof: the proof picture (tasks/poc.md P12). Loads L_PoC in the editor, turns its destructible DAB
// walls into panels, applies a fixed list of hits and blasts to every panel, and renders two views to docs/images, then
// close-ups of the torn holes and their edge pieces (poc_edges_*.png; owner, 2026-10-23).
// Needs a GPU: Tools/test.ps1 -Render (its name has no "Spall." so the headless run skips it). The level is never saved.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Components/SceneCaptureComponent2D.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/StaticMeshActor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "RHIStats.h"
#include "RenderTimer.h"
#include "ContentStreaming.h"
#include "DABWall.h"
#include "Editor.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "GameFramework/PlayerController.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "SpallDebris.h"
#include "SpallSettings.h"
#include "SpallGameplayLibrary.h"
#include "SpallTestPawn.h"
#include "UObject/UObjectIterator.h"
#include "SpallPanel.h"
#include "SpallPanelPreset.h"
#include "SpallMaterial.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Tests/AutomationEditorCommon.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"

namespace SpallCaptureTest
{
	struct FShot
	{
		FString Name;
		FVector Eye;
		FVector Target;
		float Fov;
	};

	struct FState
	{
		TArray<FShot> Shots;
		TStrongObjectPtr<UTextureRenderTarget2D> Target;
		TWeakObjectPtr<ASceneCapture2D> Capture;
		int32 Shot = 0;
		int32 Frame = 0;
		int32 Written = 0;
	};

	const FIntPoint Size(1600, 900);
	constexpr int32 FramesPerShot = 12;

	FSpallEvent Hit(const ASpallPanel* Panel, double U, double V, ESpallStimulus S, uint8 Dir = 0)
	{
		FSpallEvent E;
		E.PanelId = Panel->PanelId;
		E.Stimulus = S;
		E.Size = 128;
		E.Dir = Dir;
		E.Pos = FIntPoint(FMath::RoundToInt(U * 2.0), FMath::RoundToInt(V * 2.0));
		return E;
	}

	/** A blast StandoffCm in front of the panel at (U, V). */
	void Blast(ASpallPanel* Panel, double U, double V, float RadiusCm, float StandoffCm = 50.f)
	{
		FSpallEvent E;
		const FVector Origin = Panel->PanelUVToWorld(FIntPoint(FMath::RoundToInt(U * 2.0), FMath::RoundToInt(V * 2.0)), 0.f) + Panel->PanelNormal() * StandoffCm;
		if (USpallGameplayLibrary::ResolveExplosion(*Panel, Origin, RadiusCm, ESpallStimulus::ExplosionLarge, E)) { Panel->ApplyConfirmed(E); }
	}

	ASpallPanel* Gallery(UWorld* World, const TCHAR* PresetName)
	{
		for (TActorIterator<ASpallPanel> It(World); It; ++It)
		{
			if (!It->GetOwner() && It->Preset && It->Preset->GetName() == FString::Printf(TEXT("DA_Spall_%s"), PresetName)) { return *It; }
		}
		return nullptr;
	}

	/** Looking at (U, V) on the panel's front from Distance, a little to the side and above, so rims and edge pieces show. */
	FShot CloseUp(const TCHAR* Name, const ASpallPanel* Panel, double U, double V, double Distance, float Fov = 55.f)
	{
		const FVector Target = Panel->PanelUVToWorld(FIntPoint(FMath::RoundToInt(U * 2.0), FMath::RoundToInt(V * 2.0)), 0.f);
		const FVector Eye = Target + Panel->PanelNormal() * Distance + Panel->GetActorForwardVector() * (0.35 * Distance) + FVector::UpVector * (0.15 * Distance);
		return FShot{Name, Eye, Target, Fov};
	}

	/** The fixed damage the picture shows. Every panel finishes its work before the capture. */
	int32 Damage(UWorld* World, TArray<FShot>* CloseUps = nullptr)
	{
		auto Add = [CloseUps](FShot&& Shot) { if (CloseUps) { CloseUps->Add(MoveTemp(Shot)); } };
		int32 Panels = 0;
		for (TActorIterator<ADABWall> It(World); It; ++It)
		{
			if (!It->bDestructible) { continue; }
			ASpallPanel* Panel = It->BreakIntoPanel();
			if (!Panel) { continue; }
			++Panels;
			const double W = Panel->WidthCm;
			if (It->InsertionPreset == TEXT("Door"))
			{
				for (int32 i = 0; i < 9; ++i) { Panel->ApplyConfirmed(Hit(Panel, 120.0 + 14.0 * (i % 3), 120.0 + 16.0 * (i / 3), ESpallStimulus::Medium)); }
				for (int32 i = 0; i < 6; ++i) { Panel->ApplyConfirmed(Hit(Panel, W - 170.0 + 9.0 * i, 160.0 + 5.0 * (i % 2), ESpallStimulus::Full)); }
				Blast(Panel, W - 110.0, 60.0, 110.f);
			}
			else if (It->bHasInsertion)
			{
				for (int32 i = 0; i < 5; ++i) { Panel->ApplyConfirmed(Hit(Panel, 120.0 + 20.0 * i, 60.0, ESpallStimulus::High)); }
			}
			else
			{
				Blast(Panel, 0.5 * W, 150.0, 140.f);
				if (!CloseUps || CloseUps->Num() == 0) { Add(CloseUp(TEXT("poc_edges_wall"), Panel, 0.5 * W, 150.0, 280.0)); }
			}
			Panel->WaitForWork();
		}
		if (ASpallPanel* P = Gallery(World, TEXT("StudWall")))
		{
			Blast(P, 150.0, 120.0, 110.f);
			P->ApplyConfirmed(Hit(P, 60.0, 230.0, ESpallStimulus::Full));
			P->ApplyConfirmed(Hit(P, 250.0, 230.0, ESpallStimulus::Medium));
			P->WaitForWork();
			Add(CloseUp(TEXT("poc_edges_drywall"), P, 150.0, 140.0, 230.0));
			++Panels;
		}
		if (ASpallPanel* P = Gallery(World, TEXT("Plank")))
		{
			for (int32 i = 0; i < 4; ++i) { P->ApplyConfirmed(Hit(P, 60.0 + 30.0 * i, 80.0 + 40.0 * i, ESpallStimulus::High, uint8(16 * i))); }
			Blast(P, 200.0, 220.0, 60.f);
			P->WaitForWork();
			Add(CloseUp(TEXT("poc_edges_plank"), P, 140.0, 160.0, 190.0));
			++Panels;
		}
		if (ASpallPanel* P = Gallery(World, TEXT("Plywood")))
		{
			for (int32 i = 0; i < 6; ++i) { P->ApplyConfirmed(Hit(P, 50.0 + 20.0 * i, 170.0, ESpallStimulus::Medium)); }
			P->ApplyConfirmed(Hit(P, 100.0, 80.0, ESpallStimulus::Full, 64));
			P->WaitForWork();
			++Panels;
		}
		if (ASpallPanel* P = Gallery(World, TEXT("Glass")))
		{
			for (int32 i = 0; i < 5; ++i) { P->ApplyConfirmed(Hit(P, 60.0 + 20.0 * i, 140.0 + 12.0 * (i % 2), ESpallStimulus::Medium)); }
			P->WaitForWork();
			++Panels;
		}
		if (ASpallPanel* P = Gallery(World, TEXT("Metal")))
		{
			for (int32 i = 0; i < 3; ++i) { P->ApplyConfirmed(Hit(P, 60.0 + 40.0 * i, 125.0, ESpallStimulus::Full)); }
			P->WaitForWork();
			++Panels;
		}
		return Panels;
	}
}

namespace SpallCaptureTest
{
	/** Renders each shot of an already damaged editor world to docs/images/<name>.png (latent: a few frames a shot, so
	 *  textures stream and shaders compile), then opens a blank map so the damage is never saved. */
	void CaptureShots(FAutomationTestBase& InTest, UWorld* World, TArray<FShot> Shots)
	{
		FAutomationTestBase* Test = &InTest;
		const TSharedRef<FState> State = MakeShared<FState>();
		State->Shots = MoveTemp(Shots);
		UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>();
		Target->RenderTargetFormat = RTF_RGBA8;
		Target->ClearColor = FLinearColor::Black;
		Target->InitAutoFormat(Size.X, Size.Y);
		Target->UpdateResourceImmediate(true);
		State->Target.Reset(Target);
		ASceneCapture2D* Capture = World->SpawnActor<ASceneCapture2D>(ASceneCapture2D::StaticClass(), FTransform::Identity);
		USceneCaptureComponent2D* Camera = Capture->GetCaptureComponent2D();
		Camera->bCaptureEveryFrame = false;
		Camera->bCaptureOnMovement = false;
		Camera->bAlwaysPersistRenderingState = true;
		Camera->CaptureSource = SCS_FinalColorLDR;
		Camera->TextureTarget = Target;
		Camera->PostProcessSettings.bOverride_AutoExposureMethod = true;
		Camera->PostProcessSettings.AutoExposureMethod = AEM_Manual;
		Camera->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
		Camera->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
		Camera->PostProcessSettings.bOverride_AutoExposureBias = true;
		Camera->PostProcessSettings.AutoExposureBias = 1.0f;
		Camera->ShowFlags.SetTemporalAA(false);
		State->Capture = Capture;

		ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Test, State]()
		{
			if (!State->Capture.IsValid()) { Test->AddError(TEXT("the scene capture vanished")); return true; }
			if (State->Shot >= State->Shots.Num())
			{
				Test->TestEqual(TEXT("every picture written"), State->Written, State->Shots.Num());
				return true;
			}
			const FShot& Shot = State->Shots[State->Shot];
			USceneCaptureComponent2D* Camera = State->Capture->GetCaptureComponent2D();
			if (State->Frame == 0)
			{
				State->Capture->SetActorLocationAndRotation(Shot.Eye, (Shot.Target - Shot.Eye).Rotation());
				Camera->FOVAngle = Shot.Fov;
			}
			// Every frame: a material first seen by this shot queues its shaders on the capture before; until they land it
			// draws as the engine's checker (found on the first gallery picture).
			if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
			IStreamingManager::Get().StreamAllResources(0.f);
			Camera->CaptureScene();
			if (++State->Frame < FramesPerShot) { return false; }
			FlushRenderingCommands();
			TArray<FColor> Pixels;
			if (State->Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels) && Pixels.Num() == Size.X * Size.Y)
			{
				int64 Sum = 0;
				for (FColor& P : Pixels) { P.A = 255; Sum += P.R + P.G + P.B; }
				Test->TestTrue(*(Shot.Name + TEXT(": not black")), Sum > int64(Pixels.Num()) * 30);
				TArray64<uint8> Png;
				FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Png);
				const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("docs/images") / (Shot.Name + TEXT(".png")));
				if (Test->TestTrue(*(Shot.Name + TEXT(": PNG written")), FFileHelper::SaveArrayToFile(Png, *Path)))
				{
					++State->Written;
					Test->AddInfo(FString::Printf(TEXT("proof picture %s"), *Path));
				}
			}
			else
			{
				Test->AddError(*(Shot.Name + TEXT(": could not read the render target")));
			}
			++State->Shot;
			State->Frame = 0;
			return false;
		}));
		// Leave the damaged level unsaved: open a blank map.
		ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([]() { FAutomationEditorCommonUtils::CreateNewMap(); return true; }));
	}
}

namespace SCT = SpallCaptureTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCapturePoCProof, "SpallCapture.PoCProof", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FSpallCapturePoCProof::RunTest(const FString& Parameters)
{
	UWorld* World = UEditorLoadingAndSavingUtils::LoadMap(TEXT("/Game/Maps/L_PoC"));
	if (!TestNotNull(TEXT("L_PoC loads"), World)) { return false; }
	TArray<SCT::FShot> CloseUps;
	TestEqual(TEXT("every panel took its damage (three walls, five gallery panels)"), SCT::Damage(World, &CloseUps), 8);
	TestEqual(TEXT("three close-ups (a wall blast, the gallery's stud wall and planks)"), CloseUps.Num(), 3);

	TArray<SCT::FShot> Shots = {
		{TEXT("poc_room"), FVector(-620.0, -260.0, 230.0), FVector(0.0, 40.0, 140.0), 75.f},
		{TEXT("poc_gallery"), FVector(-950.0, -1520.0, 210.0), FVector(-200.0, -1520.0, 130.0), 95.f},
	};
	Shots.Append(CloseUps);
	SCT::CaptureShots(*this, World, MoveTemp(Shots));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// SpallCapture.DebrisInPlay: in play, full hits and a charge on the front wall spawn NS_Spall_Debris bursts; the picture
// is taken while the chunks fly (docs/images/poc_debris.png). Needs a GPU: Niagara spawns nothing without a renderer.
// ---------------------------------------------------------------------------------------------------------------------

namespace SpallCaptureTest
{
	struct FDebrisShot
	{
		int32 Frames = 0;
		int32 PlayFrames = 0;
		int32 Phase = 0;
		int32 ShotFrame = 0;
		int32 CaptureFrames = 0;
		TWeakObjectPtr<ASceneCapture2D> Capture;
		TStrongObjectPtr<UTextureRenderTarget2D> Target;
	};

	int32 LiveDebris(UWorld* World)
	{
		int32 N = 0;
		for (TObjectIterator<UNiagaraComponent> It; It; ++It)
		{
			if (It->GetWorld() == World && It->GetAsset() && It->GetAsset()->GetName() == TEXT("NS_Spall_Debris") && It->IsActive()) { ++N; }
		}
		return N;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCaptureDebrisInPlay, "SpallCapture.DebrisInPlay", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FSpallCaptureDebrisInPlay::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("L_PoC loads"), UEditorLoadingAndSavingUtils::LoadMap(TEXT("/Game/Maps/L_PoC")))) { return false; }
	const TSharedRef<SCT::FDebrisShot> State = MakeShared<SCT::FDebrisShot>();
	ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]() -> bool
	{
		UWorld* Play = GEditor ? GEditor->PlayWorld.Get() : nullptr;
		if (!Play || !Play->HasBegunPlay())
		{
			if (++State->Frames > 1200) { AddError(TEXT("PIE did not start")); return true; }
			return false;
		}
		if (State->Phase == 0)
		{
			if (++State->PlayFrames < 30) { return false; }
			APlayerController* PC = Play->GetFirstPlayerController();
			ASpallTestPawn* Pawn = PC ? Cast<ASpallTestPawn>(PC->GetPawn()) : nullptr;
			ADABWall* Front = nullptr;
			for (TActorIterator<ADABWall> It(Play); It; ++It) { if (It->bDestructible && It->InsertionPreset == TEXT("Door")) { Front = *It; } }
			if (!TestNotNull(TEXT("pawn"), Pawn) || !TestTrue(TEXT("front wall panel"), Front && Front->SpallPanel)) { return true; }
			auto Aim = [Pawn, PC](const FVector& Target)
			{
				FVector Eyes;
				FRotator Unused;
				Pawn->GetActorEyesViewPoint(Eyes, Unused);
				PC->SetControlRotation((Target - Eyes).Rotation());
			};
			for (const FVector& T : {FVector(-10.0, 180.0, 160.0), FVector(-10.0, 215.0, 140.0), FVector(-10.0, 250.0, 175.0)})
			{
				Aim(T);
				Pawn->Fire(ESpallStimulus::Full);
				Front->SpallPanel->WaitForWork();
			}
			Aim(FVector(-10.0, 300.0, 90.0));
			Pawn->Explode();
			Front->SpallPanel->WaitForWork();
			USpallDebrisSubsystem* Debris = Play->GetSubsystem<USpallDebrisSubsystem>();
			TestTrue(TEXT("bursts spawned"), Debris && Debris->NumBurstsSpawned >= 4);
			TestTrue(TEXT("live NS_Spall_Debris components"), SCT::LiveDebris(Play) >= 1);
			AddInfo(FString::Printf(TEXT("debris in play: %d bursts spawned, %d live components, last sound %s"),
				Debris ? Debris->NumBurstsSpawned : -1, SCT::LiveDebris(Play), Debris ? *Debris->LastSound.ToString() : TEXT("-")));

			UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>();
			Target->RenderTargetFormat = RTF_RGBA8;
			Target->InitAutoFormat(SCT::Size.X, SCT::Size.Y);
			Target->UpdateResourceImmediate(true);
			State->Target.Reset(Target);
			const FVector Eye(-230.0, 60.0, 175.0), Look(-10.0, 240.0, 130.0);
			ASceneCapture2D* Capture = Play->SpawnActor<ASceneCapture2D>(ASceneCapture2D::StaticClass(), FTransform((Look - Eye).Rotation(), Eye));
			USceneCaptureComponent2D* Camera = Capture->GetCaptureComponent2D();
			Camera->bCaptureEveryFrame = false;
			Camera->bCaptureOnMovement = false;
			Camera->CaptureSource = SCS_FinalColorLDR;
			Camera->TextureTarget = Target;
			Camera->FOVAngle = 70.f;
			Camera->PostProcessSettings.bOverride_AutoExposureMethod = true;
			Camera->PostProcessSettings.AutoExposureMethod = AEM_Manual;
			Camera->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
			Camera->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
			Camera->PostProcessSettings.bOverride_AutoExposureBias = true;
			Camera->PostProcessSettings.AutoExposureBias = 1.0f;
			Camera->ShowFlags.SetTemporalAA(false);
			State->Capture = Capture;
			State->Phase = 1;
			return false;
		}
		// Let the chunks fly a few frames (shader compiles finish each frame, so game time stays short), then capture.
		if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
		if (!State->Capture.IsValid()) { AddError(TEXT("capture vanished")); return true; }
		State->Capture->GetCaptureComponent2D()->CaptureScene();
		if (++State->CaptureFrames < 10) { return false; }
		FlushRenderingCommands();
		TArray<FColor> Pixels;
		if (TestTrue(TEXT("read the render target"), State->Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels)))
		{
			for (FColor& P : Pixels) { P.A = 255; }
			TArray64<uint8> Png;
			FImageUtils::PNGCompressImageArray(SCT::Size.X, SCT::Size.Y, Pixels, Png);
			const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("docs/images/poc_debris.png"));
			if (TestTrue(TEXT("PNG written"), FFileHelper::SaveArrayToFile(Png, *Path))) { AddInfo(FString::Printf(TEXT("proof picture %s"), *Path)); }
		}
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// SpallCapture.DebrisPoolReuses (SPEC-spall-debris PoolReusesComponents): a volley of 30 bursts, then, once they have
// all finished, six more volleys the same way. The engine's Niagara pool hands the finished components back out, so the
// later volleys make no new ones (30 stays under the system's pool size, 32 by default). It also measures a pooled
// Spawn's game-thread time over the 180 later bursts (debris.spawn_p95_ms for test.ps1 -Perf; editor play, so an upper
// bound), with its three parts. Until 2026-10-24 it took 20 samples, whose p95 is the second largest: it read 0.12-0.22
// between runs. Needs a GPU.
// ---------------------------------------------------------------------------------------------------------------------

namespace SpallCaptureTest
{
	constexpr int32 PoolVolley = 30;
	constexpr int32 PoolVolleys = 7;  // the first fills the pool, the other six are measured

	struct FPool
	{
		int32 Frames = 0;
		int32 Phase = 0;
		int32 Spawned = 0;
		int32 AfterFirst = 0;
		double PhaseStart = 0.0;
		TArray<double> PooledMs, AcquireMs, ParamsMs, ActivateMs;
	};

	FSpallDebrisRequest PoolRequest(int32 i)
	{
		FSpallDebrisRequest R;
		R.ChunkCount = 24;
		R.Centre = FVector(-600.0 + 30.0 * i, -800.0, 150.0);
		for (int32 k = 0; k < R.ChunkCount; ++k) { R.Positions.Add(R.Centre + FVector(-10.0 + 20.0 * (k % 6) / 5.0, 0.5, -10.0 + 20.0 * (k / 6) / 3.0)); }
		R.MeshIndices.Init(0, R.ChunkCount);
		R.Direction = FVector(0.0, -1.0, 0.0);
		R.Speed = 300.f;
		R.ChunkScale = 0.03f;
		R.ChunkColor = FLinearColor(0.8f, 0.8f, 0.75f);
		R.DustCount = 4;
		R.DustRadius = 20.f;
		R.DustColor = FLinearColor(0.85f, 0.82f, 0.75f, 0.35f);
		return R;
	}

	double Percentile(TArray<double> V, double Q)
	{
		if (V.Num() == 0) { return 0.0; }
		V.Sort();
		return V[FMath::Clamp(int32(FMath::CeilToDouble(Q * V.Num())) - 1, 0, V.Num() - 1)];
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCaptureDebrisPoolReuses, "SpallCapture.DebrisPoolReuses", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FSpallCaptureDebrisPoolReuses::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("L_PoC loads"), UEditorLoadingAndSavingUtils::LoadMap(TEXT("/Game/Maps/L_PoC")))) { return false; }
	const TSharedRef<SCT::FPool> State = MakeShared<SCT::FPool>();
	ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]() -> bool
	{
		UWorld* Play = GEditor ? GEditor->PlayWorld.Get() : nullptr;
		if (!Play || !Play->HasBegunPlay())
		{
			if (++State->Frames > 1200) { AddError(TEXT("PIE did not start")); return true; }
			return false;
		}
		USpallDebrisSubsystem* Debris = Play->GetSubsystem<USpallDebrisSubsystem>();
		if (!TestNotNull(TEXT("debris subsystem"), Debris)) { return true; }
		if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
		const double Now = Play->GetTimeSeconds();
		if (State->Phase == 0 || State->Phase == 2)
		{
			// One burst a frame, a volley at a time.
			Debris->Spawn(SCT::PoolRequest(State->Spawned % 10));
			if (State->Spawned >= SCT::PoolVolley)
			{
				State->PooledMs.Add(Debris->LastSpawnMs);
				State->AcquireMs.Add(Debris->LastSpawnAcquireMs);
				State->ParamsMs.Add(Debris->LastSpawnParamsMs);
				State->ActivateMs.Add(Debris->LastSpawnActivateMs);
			}
			if (++State->Spawned % SCT::PoolVolley != 0) { return false; }
			if (State->Spawned == SCT::PoolVolley) { State->AfterFirst = Debris->NumDistinctComponents(); }
			if (State->Spawned > SCT::PoolVolley)
			{
				const TArray<double> Last(State->PooledMs.GetData() + State->PooledMs.Num() - SCT::PoolVolley, SCT::PoolVolley);
				AddInfo(FString::Printf(TEXT("volley %d: p50 %.4f p95 %.4f max %.4f ms"), State->Spawned / SCT::PoolVolley,
					SCT::Percentile(Last, 0.5), SCT::Percentile(Last, 0.95), SCT::Percentile(Last, 1.0)));
			}
			if (State->Spawned < SCT::PoolVolley * SCT::PoolVolleys)
			{
				AddInfo(FString::Printf(TEXT("volley %d: %d bursts, %d components, %d live"), State->Spawned / SCT::PoolVolley, Debris->NumBurstsSpawned, Debris->NumDistinctComponents(), SCT::LiveDebris(Play)));
				State->Phase = 1;
				State->PhaseStart = Now;
				return false;
			}
			const int32 After = Debris->NumDistinctComponents();
			const double P95 = SCT::Percentile(State->PooledMs, 0.95);
			const UNiagaraSystem* System = GetDefault<USpallSettings>()->DebrisSystem.Get();
			AddInfo(FString::Printf(TEXT("SPALL_PERF debris Spawn from the pool (%d spawns): p50 %.4f p95 %.4f max %.4f ms; components after %d volleys %d (pool size %d)"),
				State->PooledMs.Num(), SCT::Percentile(State->PooledMs, 0.5), P95, SCT::Percentile(State->PooledMs, 1.0), SCT::PoolVolleys, After,
				System ? int32(System->MaxPoolSize) : -1));
			AddInfo(FString::Printf(TEXT("SPALL_PERF debris Spawn parts p50 / p95 ms: acquire %.4f / %.4f, params %.4f / %.4f, activate %.4f / %.4f"),
				SCT::Percentile(State->AcquireMs, 0.5), SCT::Percentile(State->AcquireMs, 0.95), SCT::Percentile(State->ParamsMs, 0.5),
				SCT::Percentile(State->ParamsMs, 0.95), SCT::Percentile(State->ActivateMs, 0.5), SCT::Percentile(State->ActivateMs, 0.95)));
			AddInfo(FString::Printf(TEXT("SPALL_METRIC debris.spawn_p95_ms %.4f"), P95));
			TestEqual(TEXT("every burst spawned"), Debris->NumBurstsSpawned, SCT::PoolVolley * SCT::PoolVolleys);
			TestTrue(TEXT("the first volley used components"), State->AfterFirst >= 1);
			TestEqual(TEXT("the later volleys reused them: no new components"), After, State->AfterFirst);
			return true;
		}
		// Wait until every burst has finished (chunks live 3-5 s), at most 15 s of game time.
		if (SCT::LiveDebris(Play) > 0 && Now - State->PhaseStart < 15.0) { return false; }
		TestEqual(TEXT("the volley finished"), SCT::LiveDebris(Play), 0);
		State->Phase = 2;
		return false;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// SpallCapture.DebrisPerMaterial (B8): a drywall burst and a plank burst side by side in play, each built from its
// material's chunk meshes and colour, in front of a dark board. Each burst's component carries its material's meshes;
// both clusters show in the picture (pixels that differ from the board alone, on each side), the drywall's lighter;
// docs/images/debris_per_material.png. The bursts are made here, not shot, so they hang in front of the camera; the shot
// path into a burst is Spall.Debris.*'s. Game time runs at a fixed 1/60 s a frame, so the chunks barely move. Needs a GPU.
// ---------------------------------------------------------------------------------------------------------------------

namespace SpallCaptureTest
{
	struct FPerMaterial
	{
		int32 Frames = 0;
		int32 PlayFrames = 0;
		int32 Phase = 0;
		int32 CaptureFrames = 0;
		bool bFixedStep = false;
		double FixedDelta = 0.0;
		TArray<FColor> Board;
		TWeakObjectPtr<ASceneCapture2D> Capture;
		TStrongObjectPtr<UTextureRenderTarget2D> Target;
	};

	const FVector PerMaterialEye(-230.0, 60.0, 175.0), PerMaterialLook(-10.0, 240.0, 130.0);

	/** A burst of 12 chunks on a 4 x 3 grid around Centre, facing the camera, in M's chunk meshes (in turn) and colour. */
	FSpallDebrisRequest MaterialBurst(const USpallMaterial& M, const FVector& Centre, const FVector& Right, const FVector& Up)
	{
		FSpallDebrisRequest R;
		R.ChunkCount = 12;
		R.Centre = Centre;
		for (int32 k = 0; k < R.ChunkCount; ++k) { R.Positions.Add(Centre + Right * (-16.5 + 11.0 * (k % 4)) + Up * (-11.0 + 11.0 * (k / 4))); }
		for (const TObjectPtr<UStaticMesh>& Mesh : M.ChunkMeshes) { if (Mesh && R.Meshes.Num() < FSpallDebrisParams::MaxChunkMeshes) { R.Meshes.Add(Mesh); } }
		for (int32 k = 0; k < R.ChunkCount; ++k) { R.MeshIndices.Add(R.Meshes.Num() ? k % R.Meshes.Num() : 0); }
		R.Direction = (PerMaterialEye - Centre).GetSafeNormal();
		R.Speed = 20.f;
		R.ChunkScale = 0.1f;  // 10 cm chunks at 110 cm, to see their shapes
		R.ChunkColor = M.DebrisColor;
		R.DustCount = 0;
		return R;
	}

	/** The mesh a burst's component draws in chunk slot i. */
	UObject* ChunkMeshOf(UNiagaraComponent& C, int32 i)
	{
		const FNiagaraVariable Var(FNiagaraTypeDefinition(UStaticMesh::StaticClass()), FName(*(TEXT("User.") + FSpallDebrisParams::ChunkMeshes[i].ToString())));
		return C.GetOverrideParameters().GetUObject(Var);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCaptureDebrisPerMaterial, "SpallCapture.DebrisPerMaterial", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FSpallCaptureDebrisPerMaterial::RunTest(const FString& Parameters)
{
	USpallMaterial* Drywall = LoadObject<USpallMaterial>(nullptr, TEXT("/Spall/Materials/PM_Spall_Drywall.PM_Spall_Drywall"));
	USpallMaterial* Plank = LoadObject<USpallMaterial>(nullptr, TEXT("/Spall/Materials/PM_Spall_Plank.PM_Spall_Plank"));
	if (!TestNotNull(TEXT("PM_Spall_Drywall"), Drywall) || !TestNotNull(TEXT("PM_Spall_Plank"), Plank)) { return false; }
	TestTrue(TEXT("the two materials throw different chunk meshes"), Drywall->ChunkMeshes.Num() > 0 && Plank->ChunkMeshes.Num() > 0 && Drywall->ChunkMeshes[0] != Plank->ChunkMeshes[0]);
	if (!TestNotNull(TEXT("L_PoC loads"), UEditorLoadingAndSavingUtils::LoadMap(TEXT("/Game/Maps/L_PoC")))) { return false; }
	const TSharedRef<SCT::FPerMaterial> State = MakeShared<SCT::FPerMaterial>();
	State->bFixedStep = FApp::UseFixedTimeStep();
	State->FixedDelta = FApp::GetFixedDeltaTime();
	ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, Drywall, Plank]() -> bool
	{
		UWorld* Play = GEditor ? GEditor->PlayWorld.Get() : nullptr;
		if (!Play || !Play->HasBegunPlay())
		{
			if (++State->Frames > 1200) { AddError(TEXT("PIE did not start")); return true; }
			return false;
		}
		const FVector Forward = (SCT::PerMaterialLook - SCT::PerMaterialEye).GetSafeNormal();
		const FVector Right = FVector::CrossProduct(FVector::UpVector, Forward).GetSafeNormal();
		const FVector Up = FVector::CrossProduct(Forward, Right);
		auto Restore = [State]() { FApp::SetUseFixedTimeStep(State->bFixedStep); FApp::SetFixedDeltaTime(State->FixedDelta); };
		auto Read = [this, State](TArray<FColor>& Pixels) -> bool
		{
			State->Capture->GetCaptureComponent2D()->CaptureScene();
			FlushRenderingCommands();
			return TestTrue(TEXT("read the render target"), State->Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels));
		};
		if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
		if (State->Phase == 0)
		{
			if (++State->PlayFrames < 30) { return false; }
			FApp::SetUseFixedTimeStep(true);
			FApp::SetFixedDeltaTime(1.0 / 60.0);
			// The board: the engine cube, 180 x 120 x 2 cm, 190 cm in front of the camera, nearly black.
			AStaticMeshActor* Board = Play->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform(Forward.Rotation(), SCT::PerMaterialEye + Forward * 190.0, FVector(0.02, 1.8, 1.2)));
			UStaticMeshComponent* BoardMesh = Board ? Board->GetStaticMeshComponent() : nullptr;
			if (!TestNotNull(TEXT("the board"), BoardMesh)) { Restore(); return true; }
			BoardMesh->SetMobility(EComponentMobility::Movable);
			BoardMesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
			UMaterialInstanceDynamic* Dark = UMaterialInstanceDynamic::Create(LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")), Board);
			Dark->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.02f, 0.025f, 0.035f));
			BoardMesh->SetMaterial(0, Dark);

			UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>();
			Target->RenderTargetFormat = RTF_RGBA8;
			Target->InitAutoFormat(SCT::Size.X, SCT::Size.Y);
			Target->UpdateResourceImmediate(true);
			State->Target.Reset(Target);
			ASceneCapture2D* Capture = Play->SpawnActor<ASceneCapture2D>(ASceneCapture2D::StaticClass(), FTransform(Forward.Rotation(), SCT::PerMaterialEye));
			USceneCaptureComponent2D* Camera = Capture->GetCaptureComponent2D();
			Camera->bCaptureEveryFrame = false;
			Camera->bCaptureOnMovement = false;
			Camera->CaptureSource = SCS_FinalColorLDR;
			Camera->TextureTarget = Target;
			Camera->FOVAngle = 50.f;
			Camera->PostProcessSettings.bOverride_AutoExposureMethod = true;
			Camera->PostProcessSettings.AutoExposureMethod = AEM_Manual;
			Camera->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
			Camera->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
			Camera->PostProcessSettings.bOverride_AutoExposureBias = true;
			Camera->PostProcessSettings.AutoExposureBias = 1.0f;
			Camera->ShowFlags.SetTemporalAA(false);
			Camera->ShowFlags.SetMotionBlur(false);
			State->Capture = Capture;
			State->Phase = 1;
			return false;
		}
		if (!State->Capture.IsValid()) { AddError(TEXT("capture vanished")); Restore(); return true; }
		if (State->Phase == 1)
		{
			// The board alone (a few frames, so streaming and shaders settle), then the two bursts.
			if (++State->CaptureFrames < 5) { State->Capture->GetCaptureComponent2D()->CaptureScene(); return false; }
			if (!Read(State->Board)) { Restore(); return true; }
			USpallDebrisSubsystem* Debris = Play->GetSubsystem<USpallDebrisSubsystem>();
			if (!TestNotNull(TEXT("debris subsystem"), Debris)) { Restore(); return true; }
			TSet<UNiagaraComponent*> Before;
			for (TObjectIterator<UNiagaraComponent> It; It; ++It) { if (It->GetWorld() == Play && It->IsActive()) { Before.Add(*It); } }
			const FVector Centre = SCT::PerMaterialEye + Forward * 110.0;
			const int32 Spawned = Debris->NumBurstsSpawned;
			Debris->Spawn(SCT::MaterialBurst(*Drywall, Centre - Right * 24.0, Right, Up));  // left in the picture
			Debris->Spawn(SCT::MaterialBurst(*Plank, Centre + Right * 24.0, Right, Up));    // right
			TestEqual(TEXT("two bursts spawned"), Debris->NumBurstsSpawned, Spawned + 2);
			int32 Checked = 0;
			for (TObjectIterator<UNiagaraComponent> It; It; ++It)
			{
				if (It->GetWorld() != Play || !It->IsActive() || Before.Contains(*It)) { continue; }
				// Which burst: its first chunk mesh says; every slot the material fills must carry that material's mesh.
				const USpallMaterial* M = SCT::ChunkMeshOf(**It, 0) == Drywall->ChunkMeshes[0] ? Drywall : Plank;
				for (int32 i = 0; i < M->ChunkMeshes.Num(); ++i)
				{
					TestEqual(*FString::Printf(TEXT("%s burst: chunk slot %d draws %s"), *M->GetName(), i, *GetNameSafe(M->ChunkMeshes[i])), SCT::ChunkMeshOf(**It, i), static_cast<UObject*>(M->ChunkMeshes[i].Get()));
				}
				++Checked;
			}
			TestEqual(TEXT("two new burst components"), Checked, 2);
			State->CaptureFrames = 0;
			State->Phase = 2;
			return false;
		}
		State->Capture->GetCaptureComponent2D()->CaptureScene();
		if (++State->CaptureFrames < 4) { return false; }
		TArray<FColor> Pixels;
		if (Read(Pixels) && TestEqual(TEXT("same picture size"), Pixels.Num(), State->Board.Num()))
		{
			// Pixels that differ from the board alone, in the left and right halves of the middle band, and how light they are.
			int32 Changed[2] = {0, 0}, Band = 0;
			double Light[2] = {0.0, 0.0};
			for (int32 y = SCT::Size.Y / 4; y < SCT::Size.Y * 3 / 4; ++y)
			{
				for (int32 x = 0; x < SCT::Size.X; ++x)
				{
					const FColor A = Pixels[y * SCT::Size.X + x], B = State->Board[y * SCT::Size.X + x];
					++Band;
					if (FMath::Abs(A.R - B.R) + FMath::Abs(A.G - B.G) + FMath::Abs(A.B - B.B) <= 60) { continue; }
					const int32 Side = x < SCT::Size.X / 2 ? 0 : 1;
					++Changed[Side];
					Light[Side] += (A.R + A.G + A.B) / 3.0;
				}
			}
			const double Half = Band / 2.0;
			AddInfo(FString::Printf(TEXT("debris per material: drywall side %.2f%% of its half changed (mean %.0f), plank side %.2f%% (mean %.0f)"),
				100.0 * Changed[0] / Half, Changed[0] ? Light[0] / Changed[0] : 0.0, 100.0 * Changed[1] / Half, Changed[1] ? Light[1] / Changed[1] : 0.0));
			TestTrue(TEXT("the drywall chunks show (over 0.5% of the left half)"), Changed[0] > Half * 0.005);
			TestTrue(TEXT("the plank chunks show (over 0.5% of the right half)"), Changed[1] > Half * 0.005);
			TestTrue(TEXT("the drywall chunks are the lighter"), Changed[0] && Changed[1] && Light[0] / Changed[0] > Light[1] / Changed[1]);
			for (FColor& P : Pixels) { P.A = 255; }
			TArray64<uint8> Png;
			FImageUtils::PNGCompressImageArray(SCT::Size.X, SCT::Size.Y, Pixels, Png);
			const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("docs/images/debris_per_material.png"));
			if (TestTrue(TEXT("PNG written"), FFileHelper::SaveArrayToFile(Png, *Path))) { AddInfo(FString::Printf(TEXT("proof picture %s"), *Path)); }
		}
		Restore();
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// SpallCapture.Showcase: L_Showcase after a fixed volley on every panel (the floors hard-breached, the stud wall's beam
// sparing it from a charge on the player's side), rendered to docs/images/showcase_*.png. Needs a GPU.
// ---------------------------------------------------------------------------------------------------------------------

namespace SpallCaptureTest
{
	void HardBreach(ASpallPanel* Panel, double U, double V, uint8 Step)
	{
		FSpallEvent E;
		E.PanelId = Panel->PanelId;
		E.Type = ESpallEventType::Radial;
		E.Stimulus = ESpallStimulus::HardBreach;
		E.Pos = FIntPoint(FMath::RoundToInt(U * 2.0), FMath::RoundToInt(V * 2.0));
		E.Size = Step;  // 2 cm steps
		E.SupportBreakMask = 0xFFFF;
		Panel->ApplyConfirmed(E);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCaptureShowcase, "SpallCapture.Showcase", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FSpallCaptureShowcase::RunTest(const FString& Parameters)
{
	UWorld* World = UEditorLoadingAndSavingUtils::LoadMap(TEXT("/Game/Maps/L_Showcase"));
	if (!TestNotNull(TEXT("L_Showcase loads (make_content.ps1 builds it)"), World)) { return false; }
	int32 Damaged = 0;
	if (ASpallPanel* P = SCT::Gallery(World, TEXT("StudWall")))
	{
		for (int32 i = 0; i < 3; ++i) { P->ApplyConfirmed(SCT::Hit(P, 60.0 + 30.0 * i, 200.0 - 25.0 * i, ESpallStimulus::Full)); }
		// A charge on the player's side of the beam: the beam blocks it, the wall behind is spared.
		FSpallEvent E;
		TestFalse(TEXT("the beam spares the stud wall"), USpallGameplayLibrary::ResolveExplosion(*P, FVector(840.0, -1850.0, 150.0), 150.f, ESpallStimulus::ExplosionLarge, E));
		P->WaitForWork();
		++Damaged;
	}
	if (ASpallPanel* P = SCT::Gallery(World, TEXT("Plank")))
	{
		for (int32 i = 0; i < 3; ++i) { P->ApplyConfirmed(SCT::Hit(P, 40.0 + 25.0 * i, 190.0, ESpallStimulus::High, uint8(10 * i))); }
		SCT::Blast(P, 100.0, 90.0, 110.f, 60.f);
		P->WaitForWork();
		++Damaged;
	}
	if (ASpallPanel* P = SCT::Gallery(World, TEXT("Glass")))
	{
		for (int32 i = 0; i < 4; ++i) { P->ApplyConfirmed(SCT::Hit(P, 50.0 + 30.0 * i, 130.0 + 15.0 * (i % 2), ESpallStimulus::Low)); }
		P->WaitForWork();
		++Damaged;
	}
	if (ASpallPanel* P = SCT::Gallery(World, TEXT("Metal")))
	{
		P->ApplyConfirmed(SCT::Hit(P, 100.0, 125.0, ESpallStimulus::Full));
		P->WaitForWork();
		++Damaged;
	}
	if (ASpallPanel* P = SCT::Gallery(World, TEXT("Floor"))) { SCT::HardBreach(P, 150.0, 150.0, 45); P->WaitForWork(); ++Damaged; }
	if (ASpallPanel* P = SCT::Gallery(World, TEXT("SemiFloor")))
	{
		SCT::HardBreach(P, 100.0, 150.0, 40);
		SCT::HardBreach(P, 200.0, 140.0, 40);
		P->WaitForWork();
		++Damaged;
	}
	if (ASpallPanel* P = SCT::Gallery(World, TEXT("Plywood")))
	{
		for (int32 i = 0; i < 3; ++i) { P->ApplyConfirmed(SCT::Hit(P, 45.0 + 30.0 * i, 75.0, ESpallStimulus::Medium)); }
		P->WaitForWork();
		++Damaged;
	}
	TestEqual(TEXT("seven panels took their volley"), Damaged, 7);
	SCT::CaptureShots(*this, World, {
		{TEXT("showcase_overview"), FVector(-1300.0, 700.0, 650.0), FVector(450.0, -900.0, 30.0), 80.f},
		{TEXT("showcase_floors"), FVector(-650.0, 480.0, 330.0), FVector(0.0, 0.0, -30.0), 75.f},
		{TEXT("showcase_walls"), FVector(250.0, -1050.0, 230.0), FVector(1000.0, -1150.0, 130.0), 95.f},
	});
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// SpallCapture.RenderCost: what panels cost to draw (tasks/optimization_plan.md O0, O2). A list of phases, each measured
// over 60 frames of a scene capture after 20 warm-up frames, with ASpallPanel::bDrawUntouchedAsBoxes off (every tile its
// own mesh: a procedural mesh until O3, with no cached draw commands; a static-draw dynamic mesh since) and on (an
// untouched sheet one box, a changed sheet's untouched tiles instances, only cut tiles meshes):
//   A  100 untouched 3 x 3 m stud walls lying flat under a camera and a shadowing sun, boxes off;
//   C  the same, every sheet hidden (the studs and the scene: the floor of the comparison);
//   G  the 100 walls rebuilt with boxes on;
//   D  boxes off, three tiles hit on every wall (the mixed state after a fight);  H  the same with boxes on;
//   E  L_PoC as a game starts it (its destructible DAB walls broken into panels), the room view, boxes on;
//   E1 the same, boxes off;  E0 every sheet hidden.
// Reports draw calls, primitives and the capture's render-thread time. Budgets (O5, 2026-10-24) on what the walls add with
// boxes on, the shipped default: render.untouched_100_walls_* (G - C) and render.hit_100_walls_* (H - C).
// ---------------------------------------------------------------------------------------------------------------------

namespace SpallCaptureTest
{
	struct FCostPhase
	{
		FString Name;
		TFunction<void()> Setup;  // runs on the phase's first frame
		TArray<double> Draws, Prims, RenderMs;
	};

	struct FCostRun
	{
		TArray<FCostPhase> Phases;
		TWeakObjectPtr<ASceneCapture2D> Capture;
		TStrongObjectPtr<UTextureRenderTarget2D> Target;
		int32 Phase = 0, Frame = 0;
	};

	double Median(TArray<double> V)
	{
		V.Sort();
		return V.Num() ? V[V.Num() / 2] : 0.0;
	}

	UWorld* EditorWorld() { return GEditor->GetEditorWorldContext().World(); }

	/** Hides every component that draws a sheet (tile meshes, whole-sheet boxes, tile instances); a rebuild shows them again. */
	void HideSheets(UWorld* World)
	{
		for (TActorIterator<ASpallPanel> It(World); It; ++It)
		{
			TInlineComponentArray<UPrimitiveComponent*> Parts(*It);
			for (UPrimitiveComponent* C : Parts) { if (ASpallPanel::FromSheetComponent(C)) { C->SetVisibility(false); } }
		}
	}

	/** Hides only the cut tiles' meshes (O3's share of a hit wall), or only the edge pieces along cuts. */
	void HideTilePart(UWorld* World, bool bEdgePieces)
	{
		for (TActorIterator<ASpallPanel> It(World); It; ++It)
		{
			TInlineComponentArray<UPrimitiveComponent*> Parts(*It);
			for (UPrimitiveComponent* C : Parts)
			{
				const bool bMesh = Cast<USpallLayerComponent>(C) != nullptr;
				const bool bEdge = Cast<UInstancedStaticMeshComponent>(C) && !Cast<USpallTileInstances>(C) && C != It->GetSupportComponent();
				if (bEdgePieces ? bEdge : bMesh) { C->SetVisibility(false); }
			}
		}
	}

	/** Every panel in World rebuilt with untouched boxes on or off. */
	void RebuildPanels(UWorld* World, bool bBoxes)
	{
		for (TActorIterator<ASpallPanel> It(World); It; ++It)
		{
			It->bDrawUntouchedAsBoxes = bBoxes;
			It->Rebuild();
		}
	}

	/** A scene capture in World looking from Eye along Look, rendering every frame it is asked to. */
	void PlaceCamera(FCostRun& Run, UWorld* World, const FVector& Eye, const FRotator& Look, float Fov)
	{
		if (!Run.Target.IsValid())
		{
			UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>();
			Target->RenderTargetFormat = RTF_RGBA8;
			Target->InitAutoFormat(1280, 720);
			Target->UpdateResourceImmediate(true);
			Run.Target.Reset(Target);
		}
		ASceneCapture2D* Capture = World->SpawnActor<ASceneCapture2D>(Eye, Look);
		USceneCaptureComponent2D* Camera = Capture->GetCaptureComponent2D();
		Camera->bCaptureEveryFrame = false;
		Camera->bCaptureOnMovement = false;
		Camera->bAlwaysPersistRenderingState = true;
		Camera->CaptureSource = SCS_FinalColorLDR;
		Camera->TextureTarget = Run.Target.Get();
		Camera->FOVAngle = Fov;
		Run.Capture = Capture;
	}

	/** The 3 x 3 grid's tiles 0, 4 and 8 (the corners and the middle): a High hit at each tile's centre. */
	void HitThreeTiles(UWorld* World)
	{
		for (TActorIterator<ASpallPanel> It(World); It; ++It)
		{
			for (int32 k = 0; k < 3; ++k) { It->ApplyConfirmed(Hit(*It, 50.0 + 100.0 * k, 50.0 + 100.0 * k, ESpallStimulus::High)); }
			It->WaitForWork();
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCaptureRenderCost, "SpallCapture.RenderCost", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FSpallCaptureRenderCost::RunTest(const FString& Parameters)
{
	FAutomationEditorCommonUtils::CreateNewMap();
	UWorld* World = SCT::EditorWorld();
	USpallPanelPreset* Preset = LoadObject<USpallPanelPreset>(nullptr, TEXT("/Spall/Presets/DA_Spall_StudWall.DA_Spall_StudWall"));
	if (!TestNotNull(TEXT("the stud wall preset"), Preset)) { return false; }
	ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(FVector::ZeroVector, FRotator(-50.0, 30.0, 0.0));
	if (Sun) { Sun->GetLightComponent()->SetMobility(EComponentMobility::Movable); Sun->GetLightComponent()->SetCastShadows(true); }
	for (int32 i = 0; i < 100; ++i)
	{
		const FTransform At(FRotator(0.0, 0.0, 90.0), FVector(400.0 * (i % 10) - 1800.0, 400.0 * (i / 10) - 1800.0, 0.0));
		ASpallPanel* Panel = World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), At);
		Panel->WidthCm = 300.f;
		Panel->HeightCm = 300.f;
		Panel->Preset = Preset;
		Panel->bAsyncWork = false;
		Panel->bDrawUntouchedAsBoxes = false;
		Panel->FinishSpawning(At);
	}
	const TSharedRef<SCT::FCostRun> Run = MakeShared<SCT::FCostRun>();
	SCT::FCostRun* R = &Run.Get();  // the phases' lambdas live inside the run: a raw pointer, no reference cycle
	SCT::PlaceCamera(*Run, World, FVector(0.0, 0.0, 3200.0), FRotator(-90.0, 0.0, 0.0), 90.f);

	Run->Phases.Add({TEXT("A untouched walls, boxes off"), nullptr});
	Run->Phases.Add({TEXT("C every sheet hidden"), []() { SCT::HideSheets(SCT::EditorWorld()); }});
	Run->Phases.Add({TEXT("G untouched walls, boxes on"), []() { SCT::RebuildPanels(SCT::EditorWorld(), true); }});
	Run->Phases.Add({TEXT("D three tiles hit on every wall, boxes off"), []() { SCT::RebuildPanels(SCT::EditorWorld(), false); SCT::HitThreeTiles(SCT::EditorWorld()); }});
	Run->Phases.Add({TEXT("H three tiles hit on every wall, boxes on"), []() { SCT::RebuildPanels(SCT::EditorWorld(), true); SCT::HitThreeTiles(SCT::EditorWorld()); }});
	Run->Phases.Add({TEXT("H1 the same, the cut tiles' meshes hidden"), []() { SCT::HideTilePart(SCT::EditorWorld(), false); }});
	Run->Phases.Add({TEXT("H2 the same, the edge pieces hidden too"), []() { SCT::HideTilePart(SCT::EditorWorld(), true); }});
	Run->Phases.Add({TEXT("E L_PoC room, boxes on"), [R]()
	{
		UWorld* PoC = UEditorLoadingAndSavingUtils::LoadMap(TEXT("/Game/Maps/L_PoC"));
		if (!PoC) { return; }
		for (TActorIterator<ADABWall> It(PoC); It; ++It) { if (It->bDestructible) { It->BreakIntoPanel(); } }
		SCT::RebuildPanels(PoC, true);
		SCT::PlaceCamera(*R, PoC, FVector(-620.0, -260.0, 230.0), (FVector(0.0, 40.0, 140.0) - FVector(-620.0, -260.0, 230.0)).Rotation(), 75.f);
	}});
	Run->Phases.Add({TEXT("E1 L_PoC room, boxes off"), []() { SCT::RebuildPanels(SCT::EditorWorld(), false); }});
	Run->Phases.Add({TEXT("E0 L_PoC room, every sheet hidden"), []() { SCT::HideSheets(SCT::EditorWorld()); }});

	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]()
	{
		constexpr int32 Warmup = 20, Measured = 60;
		SCT::FCostPhase& Ph = Run->Phases[Run->Phase];
		if (Run->Frame == 0 && Ph.Setup) { Ph.Setup(); }
		if (!Run->Capture.IsValid()) { AddError(FString::Printf(TEXT("%s: no scene capture"), *Ph.Name)); return true; }
		if (GShaderCompilingManager && Run->Frame < Warmup) { GShaderCompilingManager->FinishAllCompilation(); }
		IStreamingManager::Get().StreamAllResources(0.f);
		// The capture's render-thread time: queue it, then wait until the render thread has done it. (GRenderThreadTime
		// is set by the Slate renderer and read 0 in a -RenderOffscreen run, 2026-10-24.)
		FlushRenderingCommands();
		const double C0 = FPlatformTime::Seconds();
		Run->Capture->GetCaptureComponent2D()->CaptureScene();
		FlushRenderingCommands();
		const double CaptureMs = (FPlatformTime::Seconds() - C0) * 1000.0;
		if (Run->Frame >= Warmup)
		{
			// The draw counters describe the frame before: the warm-up covers the carry-over from the previous phase.
			Ph.Draws.Add(GNumDrawCallsRHI[0]);
			Ph.Prims.Add(GNumPrimitivesDrawnRHI[0]);
			Ph.RenderMs.Add(CaptureMs);
		}
		if (++Run->Frame < Warmup + Measured) { return false; }
		Run->Frame = 0;
		if (++Run->Phase < Run->Phases.Num()) { return false; }
		TMap<FString, TPair<double, double>> M;  // phase letter -> (draws, render ms)
		for (const SCT::FCostPhase& P : Run->Phases)
		{
			AddInfo(FString::Printf(TEXT("SPALL_PERF render %s: %.0f draws, %.0f primitives, capture %.2f ms on the render thread (medians of %d frames)"),
				*P.Name, SCT::Median(P.Draws), SCT::Median(P.Prims), SCT::Median(P.RenderMs), P.Draws.Num()));
			FString Key;
			P.Name.Split(TEXT(" "), &Key, nullptr);
			M.Add(Key, {SCT::Median(P.Draws), SCT::Median(P.RenderMs)});
		}
		auto Delta = [&M](const TCHAR* A, const TCHAR* B) { return TPair<double, double>(M[A].Key - M[B].Key, M[A].Value - M[B].Value); };
		const auto Old = Delta(TEXT("A"), TEXT("C")), New = Delta(TEXT("G"), TEXT("C")), OldHit = Delta(TEXT("D"), TEXT("C")), NewHit = Delta(TEXT("H"), TEXT("C"));
		const auto PoCNew = Delta(TEXT("E"), TEXT("E0")), PoCOld = Delta(TEXT("E1"), TEXT("E0"));
		AddInfo(FString::Printf(TEXT("SPALL_PERF render 100 untouched walls: boxes off %.0f draws / %.2f ms, boxes on %.0f draws / %.2f ms"), Old.Key, Old.Value, New.Key, New.Value));
		AddInfo(FString::Printf(TEXT("SPALL_PERF render 100 walls with three tiles hit: boxes off %.0f draws / %.2f ms, boxes on %.0f draws / %.2f ms"), OldHit.Key, OldHit.Value, NewHit.Key, NewHit.Value));
		AddInfo(FString::Printf(TEXT("SPALL_PERF render L_PoC room view: boxes off %.0f draws / %.2f ms, boxes on %.0f draws / %.2f ms"), PoCOld.Key, PoCOld.Value, PoCNew.Key, PoCNew.Value));
		const auto Meshes = Delta(TEXT("H"), TEXT("H1")), Edges = Delta(TEXT("H1"), TEXT("H2")), Instances = Delta(TEXT("H2"), TEXT("C"));
		AddInfo(FString::Printf(TEXT("SPALL_PERF render 100 hit walls, by part: cut-tile meshes %.0f draws / %.2f ms; edge pieces %.0f / %.2f; tile instances %.0f / %.2f"),
			Meshes.Key, Meshes.Value, Edges.Key, Edges.Value, Instances.Key, Instances.Value));
		AddInfo(FString::Printf(TEXT("SPALL_METRIC render.untouched_100_walls_draws %.4f"), New.Key));
		AddInfo(FString::Printf(TEXT("SPALL_METRIC render.untouched_100_walls_ms %.4f"), New.Value));
		AddInfo(FString::Printf(TEXT("SPALL_METRIC render.hit_100_walls_draws %.4f"), NewHit.Key));
		AddInfo(FString::Printf(TEXT("SPALL_METRIC render.hit_100_walls_ms %.4f"), NewHit.Value));
		TestTrue(TEXT("the sheets draw something"), Old.Key > 0.0 && New.Key > 0.0);
		TestTrue(TEXT("boxes on draws fewer for untouched walls"), New.Key < Old.Key);
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([]() { FAutomationEditorCommonUtils::CreateNewMap(); return true; }));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// SpallCapture.BoxesLookLikeTiles (O2): one stud wall, lit, photographed close with untouched boxes off and on - first
// untouched (one box a sheet), then with three tiles hit (instances beside cut meshes). The pictures go to
// Saved/Spall/boxes_<state>_<off|on>.png (and the difference, x4, to boxes_<state>_diff.png); the test holds the two
// views of each state to nearly the same pixels.
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallCaptureBoxesLookLikeTiles, "SpallCapture.BoxesLookLikeTiles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FSpallCaptureBoxesLookLikeTiles::RunTest(const FString& Parameters)
{
	FAutomationEditorCommonUtils::CreateNewMap();
	UWorld* World = SCT::EditorWorld();
	USpallPanelPreset* Preset = LoadObject<USpallPanelPreset>(nullptr, TEXT("/Spall/Presets/DA_Spall_StudWall.DA_Spall_StudWall"));
	if (!TestNotNull(TEXT("the stud wall preset"), Preset)) { return false; }
	ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(FVector::ZeroVector, FRotator(-35.0, -60.0, 0.0));
	if (Sun) { Sun->GetLightComponent()->SetMobility(EComponentMobility::Movable); Sun->GetLightComponent()->SetIntensity(6.f); }
	ASpallPanel* Panel = World->SpawnActorDeferred<ASpallPanel>(ASpallPanel::StaticClass(), FTransform::Identity);
	Panel->WidthCm = 300.f;
	Panel->HeightCm = 300.f;
	Panel->Preset = Preset;
	Panel->bAsyncWork = false;
	Panel->bDrawUntouchedAsBoxes = false;
	// A fixed id: torn holes are seeded by the event, which carries the panel id, so with a random id each run's holes
	// differ and pictures from two runs cannot be compared (the O3 check against the procedural-mesh pictures, 2026-10-24).
	Panel->PanelId = 4242;
	Panel->FinishSpawning(FTransform::Identity);

	struct FLook
	{
		TWeakObjectPtr<ASpallPanel> Panel;
		TWeakObjectPtr<ASceneCapture2D> Capture;
		TStrongObjectPtr<UTextureRenderTarget2D> Target;
		TArray<FColor> Pictures[4];  // untouched off, untouched on, hit off, hit on
		int32 Shot = 0, Frame = 0;
	};
	const TSharedRef<FLook> L = MakeShared<FLook>();
	L->Panel = Panel;
	UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>();
	Target->RenderTargetFormat = RTF_RGBA8;
	Target->InitAutoFormat(SCT::Size.X, SCT::Size.Y);
	Target->UpdateResourceImmediate(true);
	L->Target.Reset(Target);
	// In front of the wall (its front faces +Y), a little up and to the side so the outer edge's sides show too.
	const FVector Eye(330.0, 260.0, 210.0), Look(150.0, 0.0, 150.0);
	ASceneCapture2D* Capture = World->SpawnActor<ASceneCapture2D>(Eye, (Look - Eye).Rotation());
	USceneCaptureComponent2D* Camera = Capture->GetCaptureComponent2D();
	Camera->bCaptureEveryFrame = false;
	Camera->bCaptureOnMovement = false;
	Camera->bAlwaysPersistRenderingState = true;
	Camera->CaptureSource = SCS_FinalColorLDR;
	Camera->TextureTarget = Target;
	Camera->FOVAngle = 70.f;
	Camera->ShowFlags.SetTemporalAA(false);
	Camera->PostProcessSettings.bOverride_AutoExposureMethod = true;
	Camera->PostProcessSettings.AutoExposureMethod = AEM_Manual;
	Camera->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	Camera->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
	Camera->PostProcessSettings.bOverride_AutoExposureBias = true;
	Camera->PostProcessSettings.AutoExposureBias = 1.0f;
	L->Capture = Capture;

	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, L]()
	{
		if (!L->Capture.IsValid() || !L->Panel.IsValid()) { AddError(TEXT("the capture or the panel vanished")); return true; }
		ASpallPanel* P = L->Panel.Get();
		if (L->Frame == 0)
		{
			// Shots 0 and 1 untouched, 2 and 3 with the same three hits (tiles 0, 4 and 8); even shots boxes off, odd on.
			P->bDrawUntouchedAsBoxes = (L->Shot % 2) == 1;
			P->Rebuild();
			if (L->Shot >= 2)
			{
				for (int32 k = 0; k < 3; ++k) { P->ApplyConfirmed(SCT::Hit(P, 50.0 + 100.0 * k, 50.0 + 100.0 * k, ESpallStimulus::High)); }
				P->WaitForWork();
			}
		}
		if (GShaderCompilingManager) { GShaderCompilingManager->FinishAllCompilation(); }
		IStreamingManager::Get().StreamAllResources(0.f);
		L->Capture->GetCaptureComponent2D()->CaptureScene();
		if (++L->Frame < 16) { return false; }
		FlushRenderingCommands();
		L->Target->GameThread_GetRenderTargetResource()->ReadPixels(L->Pictures[L->Shot]);
		L->Frame = 0;
		if (++L->Shot < 4) { return false; }

		const int32 N = SCT::Size.X * SCT::Size.Y;
		const TCHAR* States[2] = {TEXT("untouched"), TEXT("hit")};
		for (int32 k = 0; k < 2; ++k)
		{
			const TArray<FColor>& A = L->Pictures[2 * k];
			const TArray<FColor>& B = L->Pictures[2 * k + 1];
			if (!TestTrue(TEXT("both pictures read"), A.Num() == N && B.Num() == N)) { return true; }
			double Sum = 0.0, SumA = 0.0;
			int32 Off8 = 0, Off32 = 0;
			TArray<FColor> Diff;
			Diff.SetNum(N);
			for (int32 i = 0; i < N; ++i)
			{
				const int32 D = FMath::Max3(FMath::Abs(A[i].R - B[i].R), FMath::Abs(A[i].G - B[i].G), FMath::Abs(A[i].B - B[i].B));
				Sum += D;
				SumA += A[i].R + A[i].G + A[i].B;
				Off8 += D > 8 ? 1 : 0;
				Off32 += D > 32 ? 1 : 0;
				const uint8 V = uint8(FMath::Min(255, D * 4));
				Diff[i] = FColor(V, V, V, 255);
			}
			AddInfo(FString::Printf(TEXT("SPALL_PERF boxes vs meshes, %s wall: mean difference %.3f of 255; %.3f%% of pixels differ by more than 8, %.3f%% by more than 32"),
				States[k], Sum / N, 100.0 * Off8 / N, 100.0 * Off32 / N));
			TestTrue(*FString::Printf(TEXT("%s: the picture is not black"), States[k]), SumA > double(N) * 30.0);
			TestTrue(*FString::Printf(TEXT("%s: boxes look like the meshes (mean difference under 1 of 255)"), States[k]), Sum / N < 1.0);
			TestTrue(*FString::Printf(TEXT("%s: under 0.5%% of pixels differ by more than 32"), States[k]), 100.0 * Off32 / N < 0.5);
			const FString Dir = FPaths::ProjectSavedDir() / TEXT("Spall");
			const TPair<FString, const TArray<FColor>*> Files[3] = {{FString::Printf(TEXT("boxes_%s_off.png"), States[k]), &A},
				{FString::Printf(TEXT("boxes_%s_on.png"), States[k]), &B}, {FString::Printf(TEXT("boxes_%s_diff.png"), States[k]), &Diff}};
			for (const TPair<FString, const TArray<FColor>*>& F : Files)
			{
				TArray<FColor> Opaque = *F.Value;
				for (FColor& C : Opaque) { C.A = 255; }
				TArray64<uint8> Png;
				FImageUtils::PNGCompressImageArray(SCT::Size.X, SCT::Size.Y, Opaque, Png);
				FFileHelper::SaveArrayToFile(Png, *FPaths::ConvertRelativePathToFull(Dir / F.Key));
			}
		}
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([]() { FAutomationEditorCommonUtils::CreateNewMap(); return true; }));
	return true;
}

#endif
