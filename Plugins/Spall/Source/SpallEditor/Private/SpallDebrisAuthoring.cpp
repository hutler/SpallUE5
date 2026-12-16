// Authoring help for NS_Spall_Debris (tasks/optimization_plan.md B8). The effect is edited in an editor over the engine's
// NiagaraToolsets, but those cannot create array user parameters ("We do not support setting data interfaces in
// SetParameter_InternalUseOnly()") nor bind a mesh slot to a user parameter (the binding's JSON wants the engine's
// run-time type index), so these console commands do both; everything else is edited over MCP:
//
//     UnrealEditor-Cmd SpallHost.uproject -ModelContextProtocolStartServer
//         -ExecCmds="Spall.Debris.AddArrayParameters,Spall.Debris.BindChunkMeshes"
//
// Spall.Debris.MakeChunkMeshes writes the shipped materials' chunk meshes (/Spall/Meshes/SM_Spall_Chunk_*): small flat
// prisms built from fixed seeds, so every run writes the same meshes. Tools/make_content.py runs it.

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/StaticMesh.h"
#include "FileHelpers.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"
#include "NiagaraDataInterfaceArrayFloat.h"
#include "NiagaraDataInterfaceArrayInt.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraMeshRendererProperties.h"
#include "NiagaraSystem.h"
#include "SpallDebris.h"
#include "SpallSettings.h"

namespace SpallDebrisAuthoring
{
	/** Adds the user parameter Name of the array class to System when it has none; returns whether it was added. */
	bool AddArrayParameter(UNiagaraSystem& System, UClass* ArrayClass, FName Name)
	{
		FNiagaraUserRedirectionParameterStore& Store = System.GetExposedParameters();
		const FNiagaraVariable Var(FNiagaraTypeDefinition(ArrayClass), FName(*(TEXT("User.") + Name.ToString())));
		if (Store.IndexOf(Var) != INDEX_NONE) { return false; }
		Store.AddParameter(Var, /*bInitialize*/ true, /*bTriggerRebind*/ true);
		if (!Store.GetDataInterface(Var))
		{
			Store.SetDataInterface(NewObject<UNiagaraDataInterface>(&System, ArrayClass, NAME_None, RF_Transactional | RF_Public), Var);
		}
		return true;
	}

	FAutoConsoleCommand AddArrayParameters(TEXT("Spall.Debris.AddArrayParameters"),
		TEXT("Adds NS_Spall_Debris's array user parameters (ChunkPositions, ChunkMeshIndices) when it lacks them; save the asset afterwards."),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			UNiagaraSystem* System = GetDefault<USpallSettings>()->DebrisSystem.LoadSynchronous();
			if (!System) { UE_LOG(LogTemp, Error, TEXT("Spall.Debris.AddArrayParameters: no debris system in Project Settings > Spall.")); return; }
			System->Modify();
			const bool bPositions = AddArrayParameter(*System, UNiagaraDataInterfaceArrayPosition::StaticClass(), FSpallDebrisParams::ChunkPositions);
			const bool bIndices = AddArrayParameter(*System, UNiagaraDataInterfaceArrayInt32::StaticClass(), FSpallDebrisParams::ChunkMeshIndices);
			System->MarkPackageDirty();
			UE_LOG(LogTemp, Display, TEXT("Spall.Debris.AddArrayParameters: %s ChunkPositions %s, ChunkMeshIndices %s."), *System->GetPathName(),
				bPositions ? TEXT("added") : TEXT("already there"), bIndices ? TEXT("added") : TEXT("already there"));
		}));

	FAutoConsoleCommand BindChunkMeshes(TEXT("Spall.Debris.BindChunkMeshes"),
		TEXT("Gives NS_Spall_Debris's Chunks mesh renderer one mesh slot per ChunkMesh0-3 user parameter, drawn by Particles.MeshIndex; save the asset afterwards."),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			UNiagaraSystem* System = GetDefault<USpallSettings>()->DebrisSystem.LoadSynchronous();
			if (!System) { UE_LOG(LogTemp, Error, TEXT("Spall.Debris.BindChunkMeshes: no debris system in Project Settings > Spall.")); return; }
			const FNiagaraEmitterHandle* Chunks = System->GetEmitterHandles().FindByPredicate([](const FNiagaraEmitterHandle& H) { return H.GetName() == FName(TEXT("Chunks")); });
			UNiagaraMeshRendererProperties* Renderer = nullptr;
			if (Chunks && Chunks->GetEmitterData())
			{
				for (UNiagaraRendererProperties* R : Chunks->GetEmitterData()->GetRenderers()) { if ((Renderer = Cast<UNiagaraMeshRendererProperties>(R))) { break; } }
			}
			if (!Renderer) { UE_LOG(LogTemp, Error, TEXT("Spall.Debris.BindChunkMeshes: %s has no Chunks emitter with a mesh renderer."), *System->GetPathName()); return; }

			UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
			System->Modify();
			Renderer->Modify();
			const FNiagaraMeshRendererMeshProperties Template = Renderer->Meshes.Num() ? Renderer->Meshes[0] : FNiagaraMeshRendererMeshProperties();
			Renderer->Meshes.Reset();
			for (const FName& Name : FSpallDebrisParams::ChunkMeshes)
			{
				FNiagaraMeshRendererMeshProperties& Slot = Renderer->Meshes.Add_GetRef(Template);
				Slot.Mesh = Cube;  // drawn only while the parameter is unset; SpawnDebris always sets all four
				const FNiagaraVariableBase Param(FNiagaraTypeDefinition(UStaticMesh::StaticClass()), FName(*(TEXT("User.") + Name.ToString())));
				Slot.MeshParameterBinding.ResolvedParameter = Param;
				Slot.MeshParameterBinding.AliasedParameter = Param;
			}
			Renderer->OnMeshChanged();  // MeshIndexBinding stays Particles.MeshIndex, the renderer's default
			System->RequestCompile(false);
			System->MarkPackageDirty();
			UE_LOG(LogTemp, Display, TEXT("Spall.Debris.BindChunkMeshes: %s Chunks renderer has %d mesh slots bound to ChunkMesh0-%d."),
				*System->GetPathName(), Renderer->Meshes.Num(), Renderer->Meshes.Num() - 1);
		}));

	/** One chunk mesh: an outline of Sides corners around the origin, Length along X and Width along Y (cm, at the 1 m scale
	 *  of the engine cube the chunks replace, so ChunkScale means the same), extruded Thickness along Z. Jitter moves the
	 *  corners (0 = a regular outline); TipWidth narrows it towards +X (1 = no narrowing, splinters go to a point). */
	struct FChunkShape
	{
		const TCHAR* Name;
		int32 Sides;
		float Length, Width, Thickness, Jitter, TipWidth;
		int32 Seed;
	};

	const FChunkShape ChunkShapes[] = {
		// Drywall: gypsum flakes, flat and roundish.
		{TEXT("Flake0"), 6, 90.f, 75.f, 14.f, 0.25f, 1.f, 101}, {TEXT("Flake1"), 7, 80.f, 70.f, 12.f, 0.3f, 1.f, 102}, {TEXT("Flake2"), 5, 95.f, 60.f, 16.f, 0.25f, 1.f, 103},
		// Wood: long splinters narrowing to a point.
		{TEXT("Splinter0"), 5, 100.f, 18.f, 10.f, 0.15f, 0.2f, 201}, {TEXT("Splinter1"), 6, 100.f, 14.f, 8.f, 0.2f, 0.1f, 202}, {TEXT("Splinter2"), 5, 85.f, 22.f, 12.f, 0.15f, 0.3f, 203},
		// Glass: thin shards.
		{TEXT("Shard0"), 3, 100.f, 60.f, 3.f, 0.2f, 1.f, 301}, {TEXT("Shard1"), 3, 90.f, 45.f, 3.f, 0.25f, 1.f, 302}, {TEXT("Shard2"), 4, 100.f, 40.f, 3.f, 0.3f, 0.4f, 303},
		// Metal: small flat scraps.
		{TEXT("Scrap0"), 4, 70.f, 45.f, 5.f, 0.2f, 1.f, 401}, {TEXT("Scrap1"), 5, 60.f, 50.f, 5.f, 0.25f, 1.f, 402},
	};

	/** The shape's outline, corners in increasing angle from +X towards +Y, centred on its bounding box. */
	TArray<FVector2f> Outline(const FChunkShape& S)
	{
		FRandomStream Random(S.Seed);
		TArray<FVector2f> Pts;
		FBox2f Box(ForceInit);
		for (int32 k = 0; k < S.Sides; ++k)
		{
			// Jitter stays under half a step, so the corners keep their order and the outline stays star-shaped.
			const float Angle = UE_TWO_PI * (k + 0.45f * S.Jitter * Random.FRandRange(-1.f, 1.f)) / S.Sides;
			const float Radius = FMath::Clamp(1.f + S.Jitter * Random.FRandRange(-1.f, 1.f), 0.5f, 1.3f);
			FVector2f P(FMath::Cos(Angle) * S.Length * 0.5f * Radius, FMath::Sin(Angle) * S.Width * 0.5f * Radius);
			P.Y *= FMath::Lerp(1.f, S.TipWidth, FMath::Clamp(P.X / S.Length + 0.5f, 0.f, 1.f));
			Pts.Add(P);
			Box += P;
		}
		for (FVector2f& P : Pts) { P -= Box.GetCenter(); }
		return Pts;
	}

	/** The outline extruded into a closed prism with flat normals: a fan on each face, two triangles per side. */
	void BuildPrism(const FChunkShape& S, FMeshDescription& MD)
	{
		FStaticMeshAttributes Attr(MD);
		Attr.Register();
		TVertexAttributesRef<FVector3f> Positions = Attr.GetVertexPositions();
		TVertexInstanceAttributesRef<FVector3f> Normals = Attr.GetVertexInstanceNormals();
		TVertexInstanceAttributesRef<FVector2f> UVs = Attr.GetVertexInstanceUVs();
		UVs.SetNumChannels(1);
		const FPolygonGroupID Group = MD.CreatePolygonGroup();
		Attr.GetPolygonGroupMaterialSlotNames()[Group] = FName(TEXT("Chunk"));
		// The engine winds triangles so that (C - A) x (B - A) points out of the face; each triangle is ordered to match.
		auto Triangle = [&](FVector3f A, FVector3f B, FVector3f C, const FVector3f& Out)
		{
			if (FVector3f::DotProduct(FVector3f::CrossProduct(C - A, B - A), Out) < 0.f) { Swap(B, C); }
			TArray<FVertexInstanceID, TInlineAllocator<3>> Corners;
			for (const FVector3f& P : {A, B, C})
			{
				const FVertexID V = MD.CreateVertex();
				Positions[V] = P;
				const FVertexInstanceID I = MD.CreateVertexInstance(V);
				Normals[I] = Out;
				UVs.Set(I, 0, FVector2f(P.X / 100.f + 0.5f, P.Y / 100.f + 0.5f));
				Corners.Add(I);
			}
			MD.CreateTriangle(Group, Corners);
		};
		const TArray<FVector2f> Pts = Outline(S);
		const float H = S.Thickness * 0.5f;
		for (int32 k = 0; k < Pts.Num(); ++k)
		{
			const FVector2f P = Pts[k], Q = Pts[(k + 1) % Pts.Num()];
			Triangle(FVector3f(0, 0, H), FVector3f(P.X, P.Y, H), FVector3f(Q.X, Q.Y, H), FVector3f(0, 0, 1));
			Triangle(FVector3f(0, 0, -H), FVector3f(P.X, P.Y, -H), FVector3f(Q.X, Q.Y, -H), FVector3f(0, 0, -1));
			const FVector3f Side = FVector3f(Q.Y - P.Y, P.X - Q.X, 0.f).GetSafeNormal();  // the edge's outward normal (corners in increasing angle)
			Triangle(FVector3f(P.X, P.Y, -H), FVector3f(Q.X, Q.Y, -H), FVector3f(Q.X, Q.Y, H), Side);
			Triangle(FVector3f(P.X, P.Y, -H), FVector3f(Q.X, Q.Y, H), FVector3f(P.X, P.Y, H), Side);
		}
	}

	FAutoConsoleCommand MakeChunkMeshes(TEXT("Spall.Debris.MakeChunkMeshes"),
		TEXT("Writes the shipped materials' chunk meshes, /Spall/Meshes/SM_Spall_Chunk_* (the same meshes every run)."),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			UMaterialInterface* Look = LoadObject<UMaterialInterface>(nullptr, TEXT("/Spall/FX/M_Spall_Debris.M_Spall_Debris"));
			TArray<UPackage*> Packages;
			for (const FChunkShape& S : ChunkShapes)
			{
				const FString Name = FString(TEXT("SM_Spall_Chunk_")) + S.Name;
				const FString PackageName = TEXT("/Spall/Meshes/") + Name;
				UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *(PackageName + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
				const bool bNew = Mesh == nullptr;
				UPackage* Package = bNew ? CreatePackage(*PackageName) : Mesh->GetPackage();
				if (bNew) { Mesh = NewObject<UStaticMesh>(Package, FName(*Name), RF_Public | RF_Standalone | RF_Transactional); }
				Mesh->PreEditChange(nullptr);
				Mesh->SetNumSourceModels(1);
				FMeshBuildSettings& Build = Mesh->GetSourceModel(0).BuildSettings;
				Build.bRecomputeNormals = false;
				Build.bRecomputeTangents = true;
				Build.bGenerateLightmapUVs = false;
				FMeshDescription* MD = Mesh->CreateMeshDescription(0);
				MD->Empty();
				BuildPrism(S, *MD);
				Mesh->CommitMeshDescription(0);
				Mesh->GetStaticMaterials().Reset();
				Mesh->GetStaticMaterials().Add(FStaticMaterial(Look, FName(TEXT("Chunk")), FName(TEXT("Chunk"))));
				Mesh->Build(/*bInSilent*/ true);
				Mesh->PostEditChange();
				Mesh->MarkPackageDirty();
				if (bNew) { FAssetRegistryModule::AssetCreated(Mesh); }
				Packages.Add(Package);
				UE_LOG(LogTemp, Display, TEXT("Spall.Debris.MakeChunkMeshes: %s, %d triangles, bounds %s"), *Mesh->GetPathName(), MD->Triangles().Num(), *Mesh->GetBoundingBox().GetSize().ToString());
			}
			const bool bSaved = UEditorLoadingAndSavingUtils::SavePackages(Packages, /*bOnlyDirty*/ false);
			UE_LOG(LogTemp, Display, TEXT("Spall.Debris.MakeChunkMeshes: %d meshes %s."), Packages.Num(), bSaved ? TEXT("saved") : TEXT("NOT saved"));
		}));
}
