#pragma once

// A panel's layer stack: a list of materials and thicknesses from front to back (SPEC-spall-panel). Everything about
// how a layer breaks is its material's; the preset only says what is stacked.

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "SpallTypes.h"
#include "SpallPanelPreset.generated.h"

class USpallMaterial;
class UMaterialInterface;
class UStaticMesh;

USTRUCT(BlueprintType)
struct SPALL_API FSpallSupportLayoutDef
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall", meta = (ClampMin = "1.0", Units = "cm"))
	float SpacingCm = 40.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall", meta = (ClampMin = "0.5", Units = "cm"))
	float WidthCm = 4.f;

	/** Centre of the first member from the panel's left edge (its bottom edge for horizontal members). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall", meta = (Units = "cm"))
	float FirstCenterCm = 20.f;

	/** Vertical members (studs). Off: horizontal members (joists of a floor laid along its width). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall")
	bool bAlongV = true;

	/** The members a panel this many cm across them asks for (its width for studs, its height for joists). A panel builds
	 *  at most 16 (an explosion's event carries 16 member bits). */
	int32 MembersFor(float SpanCm) const
	{
		int32 Count = 0;
		while (SpacingCm > 0.f && Count < 1000 && FirstCenterCm + Count * SpacingCm <= SpanCm - WidthCm * 0.5f) { ++Count; }
		return Count;
	}
};

USTRUCT(BlueprintType)
struct SPALL_API FSpallLayerDef
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall")
	ESpallLayerKind Kind = ESpallLayerKind::Sheet;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall")
	TObjectPtr<USpallMaterial> Material;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall", meta = (ClampMin = "0.1", Units = "cm"))
	float ThicknessCm = 1.25f;

	/** Sheet faces, and members when no member mesh is set. Its physical material should be Material. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall")
	TObjectPtr<UMaterialInterface> RenderMaterial;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall", meta = (EditCondition = "Kind == ESpallLayerKind::Support"))
	FSpallSupportLayoutDef Layout;

	/** Support members; empty: the engine's 1 m cube, scaled. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall", meta = (EditCondition = "Kind == ESpallLayerKind::Support"))
	TObjectPtr<UStaticMesh> MemberMesh;
};

UCLASS(BlueprintType)
class SPALL_API USpallPanelPreset : public UDataAsset
{
	GENERATED_BODY()

public:
#if WITH_EDITORONLY_DATA
	/** What this asset is for and what to change in a copy (tasks/optimization_plan.md B10: the starter library's notes,
	 *  shown when a new asset picks its template; a copy keeps them, so rewrite them for your own). Editor only; a plain
	 *  string, not text: notes set by script would be culture-invariant text, which the editor flags on every asset. */
	UPROPERTY(EditAnywhere, Category = "Spall", meta = (MultiLine = true))
	FString Description;
#endif

	/** Front to back. v1: at most one support layer (an explosion carries its broken members in 16 bits). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall")
	TArray<FSpallLayerDef> Layers;

	float TotalThicknessCm() const
	{
		float T = 0.f;
		for (const FSpallLayerDef& L : Layers) { T += L.ThicknessCm; }
		return T;
	}

	/** What makes the stack unusable (tasks/optimization_plan.md B7): more than one support layer, a layer without a Spall
	 *  material, a layer with nothing to draw it with, values past the details panel's limits, members as wide as their
	 *  spacing. Empty = usable. Map check repeats these for every panel using the preset. */
	TArray<FText> Problems() const;

	/** What still works but is likely a mistake (B7): no sheet to cut, a sheet's render material asking another physical
	 *  material, a layout that gives a default-size panel more than 16 members. Never invalid. */
	TArray<FText> Warnings() const;

#if WITH_EDITOR
	/** Problems as errors, warnings as warnings, and every render material a panel draws as instances must allow it
	 *  (SpallMaterialRules, B5): one error with a Fix each. */
	virtual EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;
#endif
};
