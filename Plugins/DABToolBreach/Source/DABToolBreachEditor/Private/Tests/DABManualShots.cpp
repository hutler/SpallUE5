// Renders the pictures the user manual uses, in Unreal, offscreen: a two-room building made with the plugin, lit,
// seen by a scene capture. Writes Saved/DABPreview/manual/<shot>.png. Needs a real RHI: Tools/test.ps1 -Render
// (its name starts "DABCapture", so the normal "DABTool" run skips it). Tools/make_manual.py takes the files from there.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/DirectionalLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "ContentStreaming.h"
#include "DABBuildActions.h"
#include "DABBuilderSubsystem.h"
#include "DABColumn.h"
#include "DABWall.h"
#include "Editor.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TextureCube.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "Tests/AutomationCommon.h"
#include "Tests/AutomationEditorCommon.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"

namespace DABManualShots
{
	struct FShot
	{
		FString Name;
		FVector Eye;
		FVector Target;
		float Fov = 45.f;
		/** Above 0: orthographic, this many cm wide, looking straight down with +X to the right. */
		float OrthoWidth = 0.f;
		/** Exposure compensation, EV. */
		float Bias = 0.25f;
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

	/** Rendered at twice the page size; the manual builder scales it down (cheap anti-aliasing). */
	const FIntPoint Size(2400, 1350);
	/** Frames each shot is captured before it is kept: shadows, shaders and textures settle. */
	constexpr int32 FramesPerShot = 6;

	ADABColumn* Pillar(UWorld* World, double X, double Y, const TCHAR* Label)
	{
		ADABColumn* Column = World->SpawnActor<ADABColumn>(ADABColumn::StaticClass(), FTransform(FVector(X, Y, 0.0)));
		Column->SetActorLabel(Label);
		return Column;
	}

	void Step(const TCHAR* Name)
	{
		UE_LOG(LogTemp, Display, TEXT("DABManualShots step: %s"), Name);
		GLog->Flush();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDABManualShots, "DABCapture.ManualShots", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FDABManualShots::RunTest(const FString& Parameters)
{
	using namespace DABManualShots;
	if (!FApp::CanEverRender())
	{
		AddError(TEXT("The manual shots need a real RHI: run Tools/test.ps1 -Render."));
		return false;
	}

	Step(TEXT("level"));
	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	UDABBuilderSubsystem* Builder = UDABBuilderSubsystem::Get(World);

	// The ground: the engine cube, flattened, in the engine's plain shape material (its grid material turns to noise here).
	AStaticMeshActor* Ground = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(),
		FTransform(FQuat::Identity, FVector(500.0, 200.0, -5.0), FVector(300.0, 300.0, 0.1)));
	Ground->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Ground->GetStaticMeshComponent()->SetMaterial(0, LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")));

	// Two rooms side by side: six pillars, seven walls, the middle one a partition. Front walls face -Y (their Outer side).
	const TArray<ADABColumn*> P = {
		Pillar(World, 0, 0, TEXT("P1")), Pillar(World, 500, 0, TEXT("P2")), Pillar(World, 1000, 0, TEXT("P3")),
		Pillar(World, 1000, 400, TEXT("P4")), Pillar(World, 500, 400, TEXT("P5")), Pillar(World, 0, 400, TEXT("P6")) };
	DABBuildActions::LinkInOrder(World, { P[0], P[1], P[2], P[3], P[4], P[5], P[0] });
	Builder->Link(P[1], P[4]);
	Builder->FindWall(P[0], P[1])->SetInsertionPreset(TEXT("Door (example actor)"));
	Builder->FindWall(P[1], P[2])->SetInsertionPreset(TEXT("Window"));
	Builder->FindWall(P[2], P[3])->SetInsertionPreset(TEXT("Window (example actor)"));
	Builder->FindWall(P[4], P[5])->SetInsertionPreset(TEXT("Double door"));
	TestEqual(TEXT("two rooms"), Builder->GetRoomCount(), 2);

	// Away from the rooms (behind the overview camera): a taller pillar between two default ones, so both walls
	// climb to it - the manual's picture of walls following their pillars (exposed like the door shot, so the faces read).
	ADABColumn* Low1 = Pillar(World, 0, -3000, TEXT("S1"));
	ADABColumn* Tall = Pillar(World, 400, -3000, TEXT("S2"));
	ADABColumn* Low2 = Pillar(World, 800, -3000, TEXT("S3"));
	Tall->Height = 500.f;
	Tall->RebuildMesh();
	DABBuildActions::LinkInOrder(World, { Low1, Tall, Low2 });
	TestEqual(TEXT("still two rooms"), Builder->GetRoomCount(), 2);

	// Light: a low sun and a daylight sky.
	ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(ADirectionalLight::StaticClass(), FTransform(FRotator(-38.0, 62.0, 0.0), FVector(0.0, 0.0, 800.0)));
	Sun->GetLightComponent()->SetIntensity(10.f);
	ASkyLight* Sky = World->SpawnActor<ASkyLight>(ASkyLight::StaticClass(), FTransform(FVector(0.0, 0.0, 600.0)));
	USkyLightComponent* SkyLight = Sky->GetLightComponent();
	SkyLight->SourceType = SLS_SpecifiedCubemap;
	SkyLight->Cubemap = LoadObject<UTextureCube>(nullptr, TEXT("/Engine/MapTemplates/Sky/DaylightAmbientCubemap.DaylightAmbientCubemap"));
	SkyLight->SetIntensity(1.2f);
	SkyLight->RecaptureSky();

	const TSharedRef<FState> State = MakeShared<FState>();
	State->Shots = {
		{ TEXT("overview"), FVector(-520.0, -1050.0, 820.0), FVector(520.0, 220.0, 60.0), 42.f },
		{ TEXT("door"), FVector(120.0, -470.0, 240.0), FVector(250.0, 0.0, 120.0), 50.f, 0.f, 1.5f },
		{ TEXT("top"), FVector(500.0, 200.0, 2000.0), FVector(500.0, 200.0, 0.0), 45.f, 1300.f, -2.0f },
		{ TEXT("slope"), FVector(400.0, -4300.0, 900.0), FVector(400.0, -3000.0, 220.0), 45.f, 0.f, 1.75f },
	};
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
	Camera->PostProcessSettings.AutoExposureBias = 1.5f;
	Camera->ShowFlags.SetTemporalAA(false);
	State->Capture = Capture;

	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]()
	{
		if (!State->Capture.IsValid())
		{
			AddError(TEXT("the scene capture vanished"));
			return true;
		}
		if (State->Shot >= State->Shots.Num())
		{
			TestEqual(TEXT("every shot written"), State->Written, State->Shots.Num());
			return true;
		}
		const FShot& Shot = State->Shots[State->Shot];
		USceneCaptureComponent2D* Camera = State->Capture->GetCaptureComponent2D();
		if (State->Frame == 0)
		{
			Step(*(TEXT("shot ") + Shot.Name));
			// Straight down, the look-at rotation would put +X up the picture; a plan reads with +X to the right.
			const FRotator Look = Shot.OrthoWidth > 0.f ? FRotator(-90.0, -90.0, 0.0) : (Shot.Target - Shot.Eye).Rotation();
			State->Capture->SetActorLocationAndRotation(Shot.Eye, Look);
			Camera->PostProcessSettings.AutoExposureBias = Shot.Bias;
			Camera->ProjectionType = Shot.OrthoWidth > 0.f ? ECameraProjectionMode::Orthographic : ECameraProjectionMode::Perspective;
			Camera->OrthoWidth = Shot.OrthoWidth > 0.f ? Shot.OrthoWidth : Camera->OrthoWidth;
			Camera->FOVAngle = Shot.Fov;
			if (GShaderCompilingManager)
			{
				GShaderCompilingManager->FinishAllCompilation();
			}
			IStreamingManager::Get().StreamAllResources(0.f);
		}
		Camera->CaptureScene();
		if (++State->Frame < FramesPerShot)
		{
			return false;
		}
		FlushRenderingCommands();
		TArray<FColor> Pixels;
		if (State->Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels) && Pixels.Num() == Size.X * Size.Y)
		{
			for (FColor& Pixel : Pixels)
			{
				Pixel.A = 255;
			}
			TArray64<uint8> Png;
			FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Png);
			const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("DABPreview/manual") / (Shot.Name + TEXT(".png")));
			if (TestTrue(*(Shot.Name + TEXT(": PNG written")), FFileHelper::SaveArrayToFile(Png, *Path)))
			{
				++State->Written;
				AddInfo(FString::Printf(TEXT("manual shot %s"), *Path));
			}
		}
		else
		{
			AddError(*(Shot.Name + TEXT(": could not read the render target")));
		}
		++State->Shot;
		State->Frame = 0;
		return false;
	}));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
