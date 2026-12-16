#include "SpallPanelPreset.h"

#include "Materials/MaterialInterface.h"
#include "SpallMaterial.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#include "SpallMaterialRules.h"
#endif

#define LOCTEXT_NAMESPACE "SpallPanelPreset"

namespace
{
	FText LayerName(const FSpallLayerDef& Layer, int32 Index)
	{
		return FText::Format(LOCTEXT("LayerName", "Layer {0} ({1})"), FText::AsNumber(Index),
			Layer.Kind == ESpallLayerKind::Support ? LOCTEXT("Support", "support") : LOCTEXT("Sheet", "sheet"));
	}

	/** A panel of the default size (ASpallPanel's 300 x 300 cm) is what the 16-member warning measures. */
	constexpr float DefaultSpanCm = 300.f;
}

TArray<FText> USpallPanelPreset::Problems() const
{
	TArray<FText> Out;
	TArray<FString> Supports;
	for (int32 i = 0; i < Layers.Num(); ++i)
	{
		const FSpallLayerDef& L = Layers[i];
		const FText Name = LayerName(L, i);
		if (L.Kind == ESpallLayerKind::Support) { Supports.Add(FString::FromInt(i)); }
		if (!L.Material) { Out.Add(FText::Format(LOCTEXT("NoMaterial", "{0} has no Spall material: nothing could cut or break it."), Name)); }
		if (L.ThicknessCm < 0.1f) { Out.Add(FText::Format(LOCTEXT("Thin", "{0} is {1} cm thick; at least 0.1 cm."), Name, FText::AsNumber(L.ThicknessCm))); }
		if (L.Kind == ESpallLayerKind::Sheet && !L.RenderMaterial)
		{
			Out.Add(FText::Format(LOCTEXT("NoLook", "{0} has no render material: it would draw with the engine's default material."), Name));
		}
		if (L.Kind == ESpallLayerKind::Support)
		{
			if (!L.RenderMaterial && !L.MemberMesh)
			{
				Out.Add(FText::Format(LOCTEXT("NoMemberLook", "{0} has neither a member mesh nor a render material: its members would draw with the engine's default material."), Name));
			}
			const FSpallSupportLayoutDef& Lay = L.Layout;
			if (Lay.SpacingCm < 1.f) { Out.Add(FText::Format(LOCTEXT("Spacing", "{0}: members {1} cm apart; at least 1 cm."), Name, FText::AsNumber(Lay.SpacingCm))); }
			if (Lay.WidthCm < 0.5f) { Out.Add(FText::Format(LOCTEXT("Width", "{0}: members {1} cm wide; at least 0.5 cm."), Name, FText::AsNumber(Lay.WidthCm))); }
			else if (Lay.SpacingCm >= 1.f && Lay.WidthCm >= Lay.SpacingCm)
			{
				Out.Add(FText::Format(LOCTEXT("Overlap", "{0}: members {1} cm wide every {2} cm touch or overlap; make them narrower than their spacing."), Name,
					FText::AsNumber(Lay.WidthCm), FText::AsNumber(Lay.SpacingCm)));
			}
		}
	}
	if (Supports.Num() > 1)
	{
		Out.Add(FText::Format(LOCTEXT("TwoSupports", "Layers {0} are all support layers; v1 has one support layer per panel."), FText::FromString(FString::Join(Supports, TEXT(", ")))));
	}
	return Out;
}

TArray<FText> USpallPanelPreset::Warnings() const
{
	TArray<FText> Out;
	if (!Layers.ContainsByPredicate([](const FSpallLayerDef& L) { return L.Kind == ESpallLayerKind::Sheet; }))
	{
		Out.Add(LOCTEXT("NoSheet", "No sheet layer: a panel with this preset has nothing to cut."));
	}
	for (int32 i = 0; i < Layers.Num(); ++i)
	{
		const FSpallLayerDef& L = Layers[i];
		if (L.Kind == ESpallLayerKind::Sheet && L.RenderMaterial && L.Material && L.RenderMaterial->GetPhysicalMaterial() != L.Material)
		{
			Out.Add(FText::Format(LOCTEXT("PhysMismatch", "{0}: render material {1} has a different physical material than the layer's {2}: hits on it would ask the wrong material."),
				LayerName(L, i), FText::FromString(L.RenderMaterial->GetName()), FText::FromString(L.Material->GetName())));
		}
		if (L.Kind == ESpallLayerKind::Support && L.Layout.SpacingCm >= 1.f && L.Layout.MembersFor(DefaultSpanCm) > 16)
		{
			const FSpallSupportLayoutDef& Lay = L.Layout;
			Out.Add(FText::Format(LOCTEXT("Members", "{0}: a {1} cm panel asks for {2} members and builds only 16 (an explosion carries 16); panels wider than {3} cm hit the limit. Space the members wider or use narrower panels."),
				LayerName(L, i), FText::AsNumber(DefaultSpanCm), FText::AsNumber(Lay.MembersFor(DefaultSpanCm)),
				FText::AsNumber(FMath::FloorToInt(Lay.FirstCenterCm + 16.f * Lay.SpacingCm + Lay.WidthCm * 0.5f))));
		}
	}
	return Out;
}

#if WITH_EDITOR
EDataValidationResult USpallPanelPreset::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);
	for (const FText& Problem : Problems())
	{
		Context.AddError(Problem);
		Result = EDataValidationResult::Invalid;
	}
	for (const FText& Warning : Warnings()) { Context.AddWarning(Warning); }
	if (SpallMaterialRules::AddValidationErrors(Context, SpallMaterialRules::MissingInstancedUsage(*this)) > 0)
	{
		Result = EDataValidationResult::Invalid;
	}
	return Result;
}
#endif

#undef LOCTEXT_NAMESPACE
