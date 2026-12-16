#include "SpallMaterialRules.h"

#include "Engine/StaticMesh.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "SpallMaterial.h"
#include "SpallPanelPreset.h"
#include "UObject/Package.h"

#if WITH_EDITOR
#include "Logging/MessageLog.h"
#include "Logging/TokenizedMessage.h"
#include "Misc/DataValidation.h"
#endif

#define LOCTEXT_NAMESPACE "SpallMaterialRules"

namespace
{
	void Add(TArray<FSpallInstancedMaterial>& Out, UMaterialInterface* Material, ESpallInstancedPart Part, int32 LayerIndex)
	{
		if (!Material) { return; }
		for (const FSpallInstancedMaterial& E : Out)
		{
			if (E.Material == Material && E.Part == Part && E.LayerIndex == LayerIndex) { return; }
		}
		Out.Add({Material, Part, LayerIndex});
	}

	/** A mesh's own materials from slot First on (the slots the panel does not override). */
	void AddMeshSlots(TArray<FSpallInstancedMaterial>& Out, const UStaticMesh* Mesh, int32 First, ESpallInstancedPart Part, int32 LayerIndex)
	{
		if (!Mesh) { return; }
		const TArray<FStaticMaterial>& Slots = Mesh->GetStaticMaterials();
		for (int32 s = First; s < Slots.Num(); ++s) { Add(Out, Slots[s].MaterialInterface, Part, LayerIndex); }
	}

	/** A sheet's rim (ASpallPanel::EnsureInstances: the Spall material's, else the face) and its edge pieces
	 *  (ASpallPanel::UploadDecor: slot 0 the edge material, else the rim material, else the mesh's own). */
	void AddSheetLooks(TArray<FSpallInstancedMaterial>& Out, const USpallMaterial* Material, UMaterialInterface* Face, int32 LayerIndex)
	{
		UMaterialInterface* Rim = Material && Material->RimMaterial ? Material->RimMaterial.Get() : Face;
		Add(Out, Rim, ESpallInstancedPart::TileRims, LayerIndex);
		if (!Material || !Material->EdgeMesh) { return; }
		UMaterialInterface* Edge = Material->EdgeMaterial ? Material->EdgeMaterial.Get() : Material->RimMaterial.Get();
		Add(Out, Edge, ESpallInstancedPart::EdgePieces, LayerIndex);
		AddMeshSlots(Out, Material->EdgeMesh, Edge ? 1 : 0, ESpallInstancedPart::EdgePieces, LayerIndex);
	}

	TArray<FSpallInstancedMaterial> Missing(const TArray<FSpallInstancedMaterial>& All)
	{
		TArray<FSpallInstancedMaterial> Out;
		for (const FSpallInstancedMaterial& E : All)
		{
			if (SpallMaterialRules::AllowsInstanced(E.Material)) { continue; }
			FSpallInstancedMaterial& M = Out.Add_GetRef(E);
			M.bCanFix = SpallMaterialRules::CanFixInstancedUsage(E.Material);
		}
		return Out;
	}

	FText PartName(ESpallInstancedPart Part)
	{
		switch (Part)
		{
		case ESpallInstancedPart::TileFaces: return LOCTEXT("TileFaces", "untouched tiles' faces");
		case ESpallInstancedPart::TileRims: return LOCTEXT("TileRims", "untouched tiles' rims");
		case ESpallInstancedPart::Members: return LOCTEXT("Members", "support members");
		case ESpallInstancedPart::EdgePieces: return LOCTEXT("EdgePieces", "edge pieces");
		}
		return FText::GetEmpty();
	}

	/** Content under /Engine/ is read-only for a project. The transient package is /Engine/Transient too: it is not. */
	bool IsEngineContent(const UObject* Object)
	{
		const UPackage* Package = Object ? Object->GetOutermost() : nullptr;
		return Package && Package != GetTransientPackage() && Package->GetName().StartsWith(TEXT("/Engine/"));
	}
}

TArray<FSpallInstancedMaterial> SpallMaterialRules::InstancedMaterials(const USpallPanelPreset& Preset)
{
	TArray<FSpallInstancedMaterial> Out;
	for (int32 i = 0; i < Preset.Layers.Num(); ++i)
	{
		const FSpallLayerDef& L = Preset.Layers[i];
		if (L.Kind == ESpallLayerKind::Sheet)
		{
			// The face: an empty one is the engine's default material, which allows every usage.
			Add(Out, L.RenderMaterial, ESpallInstancedPart::TileFaces, i);
			AddSheetLooks(Out, L.Material, L.RenderMaterial, i);
		}
		else if (L.Kind == ESpallLayerKind::Support)
		{
			// ASpallPanel::Rebuild: the member mesh (the engine cube when empty), the layer's render material on slot 0.
			const UStaticMesh* Mesh = L.MemberMesh ? L.MemberMesh.Get() : LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
			Add(Out, L.RenderMaterial, ESpallInstancedPart::Members, i);
			AddMeshSlots(Out, Mesh, L.RenderMaterial ? 1 : 0, ESpallInstancedPart::Members, i);
		}
	}
	return Out;
}

TArray<FSpallInstancedMaterial> SpallMaterialRules::InstancedMaterials(const USpallMaterial& Material)
{
	TArray<FSpallInstancedMaterial> Out;
	AddSheetLooks(Out, &Material, nullptr, INDEX_NONE);
	return Out;
}

bool SpallMaterialRules::AllowsInstanced(const UMaterialInterface* Material)
{
	if (!Material) { return true; }
	const UMaterial* Base = Material->GetMaterial_Concurrent();
	if (!Base) { return true; }
	const EMaterialDomain Domain = Base->MaterialDomain;
	if (Domain != MD_Surface && Domain != MD_DeferredDecal && Domain != MD_Volume && Domain != MD_UI) { return true; }
	return Material->GetUsageByFlag(MATUSAGE_InstancedStaticMeshes) || Base->bUsedAsSpecialEngineMaterial;
}

bool SpallMaterialRules::CanFixInstancedUsage(const UMaterialInterface* Material)
{
	return Material && !IsEngineContent(Material);
}

TArray<FSpallInstancedMaterial> SpallMaterialRules::MissingInstancedUsage(const USpallPanelPreset& Preset)
{
	return Missing(InstancedMaterials(Preset));
}

TArray<FSpallInstancedMaterial> SpallMaterialRules::MissingInstancedUsage(const USpallMaterial& Material)
{
	return Missing(InstancedMaterials(Material));
}

TArray<TPair<UMaterialInterface*, TArray<FSpallInstancedMaterial>>> SpallMaterialRules::GroupByMaterial(const TArray<FSpallInstancedMaterial>& Entries)
{
	TArray<TPair<UMaterialInterface*, TArray<FSpallInstancedMaterial>>> Out;
	for (const FSpallInstancedMaterial& E : Entries)
	{
		TPair<UMaterialInterface*, TArray<FSpallInstancedMaterial>>* Group = Out.FindByPredicate([&E](const auto& G) { return G.Key == E.Material; });
		if (!Group) { Group = &Out.Emplace_GetRef(E.Material, TArray<FSpallInstancedMaterial>()); }
		Group->Value.Add(E);
	}
	return Out;
}

FText SpallMaterialRules::Describe(const UMaterialInterface* Material, const TArray<FSpallInstancedMaterial>& Uses)
{
	TArray<FText> Parts;
	for (const FSpallInstancedMaterial& U : Uses)
	{
		Parts.Add(U.LayerIndex == INDEX_NONE ? PartName(U.Part)
			: FText::Format(LOCTEXT("PartOfLayer", "{0} (layer {1})"), PartName(U.Part), FText::AsNumber(U.LayerIndex)));
	}
	const bool bCanFix = CanFixInstancedUsage(Material);
	return FText::Format(LOCTEXT("Missing", "Render material {0} draws {1} as instances but is not marked 'Used with Instanced Static Meshes': a cooked game draws them with the engine's default material. {2}"),
		FText::FromString(Material ? Material->GetName() : TEXT("?")), FText::Join(FText::FromString(TEXT(", ")), Parts),
		bCanFix ? LOCTEXT("HowFix", "Fix sets the flag; save the material afterwards.")
			: LOCTEXT("HowCopy", "It is engine content, which cannot be changed: give the layer a copy of it, or a material of the project."));
}

#if WITH_EDITOR
bool SpallMaterialRules::FixInstancedUsage(UMaterialInterface* Material, FText* OutWhyNot)
{
	auto Fail = [OutWhyNot](const FText& Why) { if (OutWhyNot) { *OutWhyNot = Why; } return false; };
	if (!Material) { return Fail(LOCTEXT("NoMaterial", "No material to fix.")); }
	if (AllowsInstanced(Material)) { return true; }
	if (!CanFixInstancedUsage(Material))
	{
		return Fail(FText::Format(LOCTEXT("Engine", "{0} is engine content and cannot be changed: give the layer a copy of it, or a material of the project."),
			FText::FromString(Material->GetName())));
	}
	// The engine's own fix: it sets the flag on the material or the instance, recompiles, and marks the package dirty. It
	// acts only when the base material lets the editor set usages and nothing is playing.
	Material->Modify();
	Material->SetMaterialUsage(MATUSAGE_InstancedStaticMeshes);
	UMaterial* Base = Material->GetMaterial();
	if (!AllowsInstanced(Material) && Base && !IsEngineContent(Base))
	{
		// Otherwise set it on the base material: an instance takes its parent's flags.
		Base->Modify();
		Base->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);
		Base->PostEditChange();
		Base->MarkPackageDirty();
		if (Material != Base) { Material->PostEditChange(); }
	}
	if (!AllowsInstanced(Material))
	{
		return Fail(FText::Format(LOCTEXT("NotSet", "The flag could not be set on {0}: open its base material and tick Usage > Used with Instanced Static Meshes."),
			FText::FromString(Material->GetName())));
	}
	return true;
}

TSharedRef<FActionToken> SpallMaterialRules::FixToken(UMaterialInterface* Material)
{
	const TWeakObjectPtr<UMaterialInterface> Weak(Material);
	return FActionToken::Create(LOCTEXT("Fix", "Fix"),
		LOCTEXT("FixTip", "Mark the material 'Used with Instanced Static Meshes' (save it afterwards)."),
		FOnActionTokenExecuted::CreateLambda([Weak]()
		{
			FText Why;
			if (!FixInstancedUsage(Weak.Get(), &Why)) { FMessageLog("MapCheck").Warning(Why); }
		}));
}

int32 SpallMaterialRules::AddValidationErrors(FDataValidationContext& Context, const TArray<FSpallInstancedMaterial>& Entries)
{
	const TArray<TPair<UMaterialInterface*, TArray<FSpallInstancedMaterial>>> Groups = GroupByMaterial(Entries);
	for (const TPair<UMaterialInterface*, TArray<FSpallInstancedMaterial>>& G : Groups)
	{
		const TSharedRef<FTokenizedMessage> Message = Context.AddMessage(EMessageSeverity::Error, Describe(G.Key, G.Value));
		if (G.Value[0].bCanFix) { Message->AddToken(FixToken(G.Key)); }
	}
	return Groups.Num();
}
#endif

#undef LOCTEXT_NAMESPACE
