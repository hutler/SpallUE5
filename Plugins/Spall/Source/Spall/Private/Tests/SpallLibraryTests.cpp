// Spall.Material.LibraryBehavesAsSpecified, PhysMaterialResolves, Spall.Content.PresetsAreBuildable: the shipped content
// (made by Tools/make_content.py) against a C++ restatement of SPEC-spall-panel's material table, field by field.

#include "Engine/World.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "SpallDebris.h"
#include "SpallMaterial.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraMeshRendererProperties.h"
#include "NiagaraSystem.h"
#include "Engine/StaticMesh.h"
#include "Sound/SoundBase.h"
#include "SpallPanelPreset.h"
#include "SpallSettings.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace SpallTests::Library
{
namespace SpallLibraryTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	struct FRow
	{
		ESpallResponseKind Kind;
		ESpallCutterShape Shape;
		float Lo, Hi, Aspect;
		bool bPenetrates, bSupports;
		float Merge;
		float Jag = 0.f;
	};

	using K = ESpallResponseKind;
	using S = ESpallCutterShape;
	constexpr FRow None{K::None, S::Ellipse, 1, 1, 1, false, false, 0};
	constexpr FRow Shatter{K::Shatter, S::Ellipse, 1, 1, 1, true, false, 0};
	constexpr FRow Cut(S Shape, float Lo, float Hi, float Aspect = 1, bool bSupports = false, float Merge = 1.5f, float Jag = 0.f)
	{
		return FRow{K::Cut, Shape, Lo, Hi, Aspect, true, bSupports, Merge, Jag};
	}
	/** A blast shaped by the material: torn, and stretched along the panel's width by Aspect. */
	constexpr FRow Blast(float Lo, float Hi, float Aspect, float Jag) { return Cut(S::Radial, Lo, Hi, Aspect, false, 1.5f, Jag); }
	constexpr FRow Torn(float Lo, float Hi, float Jag, bool bSupports = false, float Merge = 1.5f) { return Cut(S::Ellipse, Lo, Hi, 1, bSupports, Merge, Jag); }

	// SPEC-spall-panel, "The shipped library"; stimulus order Low, Medium, High, Full, Melee, ExplSmall, ExplLarge, HardBreach.
	const TMap<FString, TArray<FRow>>& Library()
	{
		static const TMap<FString, TArray<FRow>> Table = {
			{TEXT("Drywall"), {Torn(1, 2, 0.2f, false, 0), Torn(3, 5, 0.3f), Torn(5, 8, 0.35f), Torn(6, 10, 0.4f, true), Torn(12, 12, 0.45f),
				Blast(20, 60, 1, 0.5f), Blast(40, 120, 1, 0.5f), Torn(40, 40, 0.3f, true)}},
			{TEXT("Plank"), {Cut(S::Splinter, 3, 6, 3), Cut(S::Splinter, 5, 10, 4), Cut(S::Splinter, 10, 20, 5), Cut(S::Splinter, 12, 24, 5, true), Cut(S::Rect, 10, 10, 2),
				Blast(20, 60, 2, 0.55f), Blast(40, 120, 2, 0.55f), Torn(40, 40, 0.4f, true)}},
			{TEXT("Plywood"), {Torn(1, 2, 0.3f), Torn(2, 4, 0.35f), Cut(S::Splinter, 6, 12, 3), Cut(S::Splinter, 8, 14, 3, true), Cut(S::Rect, 10, 10, 2),
				Blast(20, 60, 1.5f, 0.45f), Blast(40, 120, 1.5f, 0.45f), Torn(40, 40, 0.35f, true)}},
			{TEXT("Glass"), {Torn(0.6f, 1.2f, 0.15f), Torn(1, 2, 0.15f), Torn(2, 3, 0.2f), Shatter, Shatter, Shatter, Shatter, Shatter}},
			{TEXT("Metal"), {None, None, None, None, None, None, None, None}},
		};
		return Table;
	}

	USpallMaterial* Load(const FString& Name)
	{
		return LoadObject<USpallMaterial>(nullptr, *FString::Printf(TEXT("/Spall/Materials/PM_Spall_%s.PM_Spall_%s"), *Name, *Name));
	}
}

using namespace SpallLibraryTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallMaterialLibraryBehavesAsSpecified, "Spall.Material.LibraryBehavesAsSpecified", Flags)
bool FSpallMaterialLibraryBehavesAsSpecified::RunTest(const FString&)
{
	for (const TPair<FString, TArray<FRow>>& Entry : Library())
	{
		const USpallMaterial* M = Load(Entry.Key);
		if (!TestNotNull(*FString::Printf(TEXT("PM_Spall_%s exists (run Tools/make_content.ps1)"), *Entry.Key), M)) { continue; }
		TestEqual(*FString::Printf(TEXT("%s: valid"), *Entry.Key), M->Problems().Num(), 0);
		if (!TestEqual(*FString::Printf(TEXT("%s: rows"), *Entry.Key), M->Responses.Num(), Entry.Value.Num())) { continue; }
		for (int32 i = 0; i < Entry.Value.Num(); ++i)
		{
			const FRow& W = Entry.Value[i];
			const FSpallResponse& R = M->Responses[i];
			const FString At = FString::Printf(TEXT("%s row %d"), *Entry.Key, i);
			TestEqual(*(At + TEXT(" kind")), int32(R.Kind), int32(W.Kind));
			TestEqual(*(At + TEXT(" penetrates")), R.bPenetrates, W.bPenetrates);
			if (W.Kind != K::Cut) { continue; }
			TestEqual(*(At + TEXT(" shape")), int32(R.Shape), int32(W.Shape));
			TestEqual(*(At + TEXT(" min")), R.MinSizeCm, W.Lo);
			TestEqual(*(At + TEXT(" max")), R.MaxSizeCm, W.Hi);
			TestEqual(*(At + TEXT(" aspect")), R.Aspect, W.Aspect);
			TestEqual(*(At + TEXT(" breaks supports")), R.bBreaksSupports, W.bSupports);
			TestEqual(*(At + TEXT(" merge")), R.MergeRadiusCm, W.Merge);
			TestEqual(*(At + TEXT(" jaggedness")), R.Jaggedness, W.Jag);
		}
	}
	// The spec's own spot checks, stated as it states them.
	if (const USpallMaterial* Plank = Load(TEXT("Plank")))
	{
		TestTrue(TEXT("a pistol splinters a plank (owner, first playtest)"), Plank->IsBreakableBy(ESpallStimulus::Low));
		TestTrue(TEXT("a full hit on a plank breaks supports"), Plank->Response(ESpallStimulus::Full).bBreaksSupports);
	}
	if (const USpallMaterial* Drywall = Load(TEXT("Drywall")))
	{
		TestTrue(TEXT("drywall rims show the core"), Drywall->RimMaterial != nullptr);
		TestEqual(TEXT("low hits on drywall never merge"), Drywall->Response(ESpallStimulus::Low).MergeRadiusCm, 0.f);
	}
	// Owner (2026-10-23): blasts take the material's shape. No blast in the library is a clean circle, and wood's is longer
	// than it is tall.
	for (const TPair<FString, TArray<FRow>>& Entry : Library())
	{
		for (const ESpallStimulus Blast : {ESpallStimulus::ExplosionSmall, ESpallStimulus::ExplosionLarge})
		{
			const FRow& W = Entry.Value[int32(Blast)];
			if (W.Shape == S::Radial && W.Kind == K::Cut) { TestTrue(*(Entry.Key + TEXT(": a blast is torn")), W.Jag > 0.f); }
		}
	}
	for (const TCHAR* Wood : {TEXT("Plank"), TEXT("Plywood")})
	{
		TestTrue(*FString::Printf(TEXT("%s: a blast stretches along the boards"), Wood), Library()[Wood][int32(ESpallStimulus::ExplosionSmall)].Aspect > 1.f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallMaterialPhysMaterialResolves, "Spall.Material.PhysMaterialResolves", Flags)
bool FSpallMaterialPhysMaterialResolves::RunTest(const FString&)
{
	for (const TCHAR* Name : {TEXT("Drywall"), TEXT("Plank"), TEXT("Plywood"), TEXT("Glass"), TEXT("Metal")})
	{
		const UMaterialInterface* Look = LoadObject<UMaterialInterface>(nullptr, *FString::Printf(TEXT("/Spall/Materials/M_Spall_%s.M_Spall_%s"), Name, Name));
		if (!TestNotNull(*FString::Printf(TEXT("M_Spall_%s exists"), Name), Look)) { continue; }
		TestTrue(*FString::Printf(TEXT("M_Spall_%s -> PM_Spall_%s"), Name, Name), Look->GetPhysicalMaterial() == Load(Name));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallContentFeedbackIsWired, "Spall.Content.FeedbackIsWired", Flags)
bool FSpallContentFeedbackIsWired::RunTest(const FString&)
{
	// Every material sounds when hit; all but metal sound when they break; only glass and metal make no dust.
	for (const TCHAR* Name : {TEXT("Drywall"), TEXT("Plank"), TEXT("Plywood"), TEXT("Glass"), TEXT("Metal")})
	{
		const USpallMaterial* M = Load(Name);
		if (!TestNotNull(*FString::Printf(TEXT("PM_Spall_%s"), Name), M)) { continue; }
		const bool bClear = FString(Name) == TEXT("Glass") || FString(Name) == TEXT("Metal");
		TestEqual(*FString::Printf(TEXT("%s: two hit sounds"), Name), M->HitSounds.Num(), 2);
		TestEqual(*FString::Printf(TEXT("%s: break sounds"), Name), M->BreakSounds.Num(), FString(Name) == TEXT("Metal") ? 0 : 2);
		for (const TObjectPtr<USoundBase>& S : M->HitSounds) { TestNotNull(*FString::Printf(TEXT("%s: hit sound loads"), Name), S.Get()); }
		for (const TObjectPtr<USoundBase>& S : M->BreakSounds) { TestNotNull(*FString::Printf(TEXT("%s: break sound loads"), Name), S.Get()); }
		TestEqual(*FString::Printf(TEXT("%s: dust"), Name), M->DustColor.A > 0.f, !bClear);
		TestTrue(*FString::Printf(TEXT("%s: chunk density"), Name), M->ChunksPerSquareMetre > 0.f);
		// Edge pieces on every material that tears (metal does not) with their own look.
		const bool bEdges = FString(Name) != TEXT("Metal");
		TestEqual(*FString::Printf(TEXT("%s: edge pieces"), Name), M->EdgeMesh != nullptr, bEdges);
		if (bEdges)
		{
			TestNotNull(*FString::Printf(TEXT("%s: edge look"), Name), M->EdgeMaterial.Get());
			TestTrue(*FString::Printf(TEXT("%s: edge spacing"), Name), M->EdgeSpacingCm >= 1.f && M->EdgeSpacingCm <= 10.f);
		}
	}
	// The debris effect declares exactly the user parameters USpallDebrisSubsystem sets; Niagara ignores a name or type
	// that does not match, without a word.
	UNiagaraSystem* System = GetDefault<USpallSettings>()->DebrisSystem.LoadSynchronous();
	if (!TestNotNull(TEXT("NS_Spall_Debris loads"), System)) { return true; }
	// The names the spawn code uses (FSpallDebrisParams) with the types it sets them as, and no others (B8: the positions
	// and mesh-index arrays and the four chunk meshes included).
	const TArray<FString> Problems = USpallDebrisSubsystem::ContractProblems(*System);
	TestEqual(*FString::Printf(TEXT("NS_Spall_Debris takes every burst as Spawn sets it (%s)"), *FString::Join(Problems, TEXT(" | "))), Problems.Num(), 0);
	// The Chunks mesh renderer draws them: slot i is ChunkMesh<i>, picked per particle by Particles.MeshIndex (B8).
	const FNiagaraEmitterHandle* Chunks = System->GetEmitterHandles().FindByPredicate([](const FNiagaraEmitterHandle& H) { return H.GetName() == FName(TEXT("Chunks")); });
	const UNiagaraMeshRendererProperties* Renderer = nullptr;
	if (Chunks && Chunks->GetEmitterData())
	{
		for (const UNiagaraRendererProperties* R : Chunks->GetEmitterData()->GetRenderers()) { if ((Renderer = Cast<UNiagaraMeshRendererProperties>(R))) { break; } }
	}
	if (TestNotNull(TEXT("NS_Spall_Debris has a Chunks emitter with a mesh renderer"), Renderer))
	{
		TestEqual(TEXT("Chunks: one mesh slot per chunk mesh"), Renderer->Meshes.Num(), FSpallDebrisParams::MaxChunkMeshes);
		for (int32 i = 0; i < Renderer->Meshes.Num(); ++i)
		{
			const FNiagaraVariableBase& Bound = Renderer->Meshes[i].MeshParameterBinding.ResolvedParameter;
			const FName Want(*(TEXT("User.") + FSpallDebrisParams::ChunkMeshes[FMath::Min(i, FSpallDebrisParams::MaxChunkMeshes - 1)].ToString()));
			TestEqual(*FString::Printf(TEXT("Chunks: mesh slot %d is bound to %s"), i, *Want.ToString()), Bound.GetName(), Want);
			TestEqual(*FString::Printf(TEXT("Chunks: mesh slot %d binds a static mesh"), i), Bound.GetType(), FNiagaraTypeDefinition(UStaticMesh::StaticClass()));
		}
		TestEqual(TEXT("Chunks: the slot is picked by Particles.MeshIndex"), Renderer->MeshIndexBinding.GetParamMapBindableVariable().GetName(), FName(TEXT("Particles.MeshIndex")));
	}
	// Every shipped material throws chunks of its own kind (Tools/make_content.py CHUNKS, meshes from
	// Spall.Debris.MakeChunkMeshes): two to four, none empty; its own system, when it has one, takes the bursts too.
	const TMap<FString, FString> Kind = {{TEXT("Drywall"), TEXT("Flake")}, {TEXT("Plank"), TEXT("Splinter")}, {TEXT("Plywood"), TEXT("")}, {TEXT("Glass"), TEXT("Shard")}, {TEXT("Metal"), TEXT("Scrap")}};
	for (const TCHAR* Name : {TEXT("Drywall"), TEXT("Plank"), TEXT("Plywood"), TEXT("Glass"), TEXT("Metal")})
	{
		if (const USpallMaterial* M = Load(Name))
		{
			TestTrue(*FString::Printf(TEXT("%s: two to four chunk meshes, none empty"), Name), M->ChunkMeshes.Num() >= 2 && M->ChunkMeshes.Num() <= FSpallDebrisParams::MaxChunkMeshes && !M->ChunkMeshes.Contains(nullptr));
			for (const TObjectPtr<UStaticMesh>& Mesh : M->ChunkMeshes)
			{
				const FString Path = Mesh ? Mesh->GetPathName() : FString();
				TestTrue(*FString::Printf(TEXT("%s: chunk mesh %s is a shipped %s chunk"), Name, *Path, *Kind.FindChecked(Name)), Path.StartsWith(TEXT("/Spall/Meshes/SM_Spall_Chunk_") + Kind.FindChecked(Name)));
			}
			if (M->DebrisSystem) { TestEqual(*FString::Printf(TEXT("%s: its own debris system takes the bursts"), Name), USpallDebrisSubsystem::ContractProblems(*M->DebrisSystem).Num(), 0); }
		}
	}
	return true;
}

#if WITH_EDITORONLY_DATA  // material expressions exist only in editor builds
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallContentTexturesAreWired, "Spall.Content.TexturesAreWired", Flags)
bool FSpallContentTexturesAreWired::RunTest(const FString&)
{
	// The Studio textures (docs/art/studio_images.json, imported by make_content.py) and the look that samples each.
	const TPair<const TCHAR*, const TCHAR*> Want[] = {
		{TEXT("Drywall"), TEXT("T_Spall_Drywall_D")}, {TEXT("Drywall_Rim"), TEXT("T_Spall_Drywall_Core_D")},
		{TEXT("Plank"), TEXT("T_Spall_Plank_D")}, {TEXT("Plank_Rim"), TEXT("T_Spall_Plank_Core_D")},
		{TEXT("Plywood"), TEXT("T_Spall_Plywood_D")}, {TEXT("Plywood_Rim"), TEXT("T_Spall_Plywood_Core_D")},
		{TEXT("Metal"), TEXT("T_Spall_Metal_D")}, {TEXT("Stud"), TEXT("T_Spall_Stud_D")}};
	for (const TPair<const TCHAR*, const TCHAR*>& W : Want)
	{
		const UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, *FString::Printf(TEXT("/Spall/Textures/%s.%s"), W.Value, W.Value));
		if (!TestNotNull(*FString::Printf(TEXT("%s imported"), W.Value), Texture)) { continue; }
		const UMaterial* Look = LoadObject<UMaterial>(nullptr, *FString::Printf(TEXT("/Spall/Materials/M_Spall_%s.M_Spall_%s"), W.Key, W.Key));
		if (!TestNotNull(*FString::Printf(TEXT("M_Spall_%s"), W.Key), Look)) { continue; }
		bool bSamples = false;
		for (const UMaterialExpression* X : Look->GetExpressions())
		{
			const UMaterialExpressionTextureSample* Sample = Cast<UMaterialExpressionTextureSample>(X);
			bSamples |= Sample && Sample->Texture == Texture;
		}
		TestTrue(*FString::Printf(TEXT("M_Spall_%s samples %s"), W.Key, W.Value), bSamples);
	}
	return true;
}

#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpallContentPresetsAreComplete, "Spall.Content.PresetsAreComplete", Flags)
bool FSpallContentPresetsAreComplete::RunTest(const FString&)
{
	struct FWant { const TCHAR* Name; int32 Layers; float Thickness; int32 Supports; };
	for (const FWant& W : {FWant{TEXT("StudWall"), 3, 11.5f, 1}, FWant{TEXT("DABWall20"), 3, 20.f, 1}, FWant{TEXT("Plank"), 1, 2.5f, 0},
		FWant{TEXT("Plywood"), 1, 2.f, 0}, FWant{TEXT("Glass"), 1, 1.f, 0}, FWant{TEXT("Metal"), 1, 1.f, 0},
		FWant{TEXT("Floor"), 3, 23.25f, 1}, FWant{TEXT("SemiFloor"), 3, 23.25f, 1}})
	{
		const USpallPanelPreset* P = LoadObject<USpallPanelPreset>(nullptr, *FString::Printf(TEXT("/Spall/Presets/DA_Spall_%s.DA_Spall_%s"), W.Name, W.Name));
		if (!TestNotNull(*FString::Printf(TEXT("DA_Spall_%s exists"), W.Name), P)) { continue; }
		TestEqual(*FString::Printf(TEXT("%s layers"), W.Name), P->Layers.Num(), W.Layers);
		TestEqual(*FString::Printf(TEXT("%s thickness"), W.Name), P->TotalThicknessCm(), W.Thickness);
		int32 Supports = 0;
		for (const FSpallLayerDef& L : P->Layers)
		{
			Supports += L.Kind == ESpallLayerKind::Support ? 1 : 0;
			TestNotNull(*FString::Printf(TEXT("%s: every layer has a Spall material"), W.Name), L.Material.Get());
			TestNotNull(*FString::Printf(TEXT("%s: every layer has a render material"), W.Name), L.RenderMaterial.Get());
		}
		TestEqual(*FString::Printf(TEXT("%s support layers"), W.Name), Supports, W.Supports);
	}
	// The semi-breachable floor's joists never break; the plain floor's do.
	const USpallPanelPreset* Semi = LoadObject<USpallPanelPreset>(nullptr, TEXT("/Spall/Presets/DA_Spall_SemiFloor.DA_Spall_SemiFloor"));
	const USpallPanelPreset* Floor = LoadObject<USpallPanelPreset>(nullptr, TEXT("/Spall/Presets/DA_Spall_Floor.DA_Spall_Floor"));
	if (Semi && Floor && Semi->Layers.Num() == 3 && Floor->Layers.Num() == 3)
	{
		for (int32 k = 0; k < int32(ESpallStimulus::Count); ++k)
		{
			TestFalse(*FString::Printf(TEXT("semi-breachable joists shrug off stimulus %d"), k), Semi->Layers[1].Material->IsBreakableBy(ESpallStimulus(k)));
		}
		TestTrue(TEXT("wooden joists break in a hard breach"), Floor->Layers[1].Material->IsBreakableBy(ESpallStimulus::HardBreach));
	}
	return true;
}
} // namespace SpallTests::Library

#endif
