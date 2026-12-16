#pragma once

// A custom hole shape (tasks/optimization_plan.md B3): a material row whose shape is Custom cuts this outline, scaled by the
// row's size and aspect and turned by the event's direction exactly as the built-in Rect is (Spall::Geo::MakeCutter). The
// points are integers, so every machine cuts the same hole; server and clients must have the same cutters, which the
// join-time content hash checks (ASpallNetState::ContentHash).

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "SpallGeometry.h"
#include "SpallCutter.generated.h"

class UWorld;

UCLASS(BlueprintType)
class SPALL_API USpallCutter : public UDataAsset
{
	GENERATED_BODY()

public:
	USpallCutter();

#if WITH_EDITORONLY_DATA
	/** What this asset is for and what to change in a copy (tasks/optimization_plan.md B10: the starter library's notes,
	 *  shown when a new asset picks its template; a copy keeps them, so rewrite them for your own). Editor only; a plain
	 *  string, not text: notes set by script would be culture-invariant text, which the editor flags on every asset. */
	UPROPERTY(EditAnywhere, Category = "Spall", meta = (MultiLine = true))
	FString Description;
#endif

	/** The outline in per mille of the hole's size: X along the shot's direction (1000 = the row's size), Y across it
	 *  (1000 = size / aspect). One simple ring of 3 to 64 points, either winding, within +-1000. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall")
	TArray<FIntPoint> Points;

	/** The row's jaggedness tears this outline too, pulling each point in or out from the origin. Only for outlines the
	 *  origin sees whole (every edge turning the same way round it). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spall")
	bool bJagged = false;

	/** What is wrong with the outline (Spall::Geo::CustomProblems); empty = usable. */
	TArray<FText> Problems() const;

	/** The outline as the geometry core takes it, shared with the panel's jobs; null when Problems() is not empty (a row
	 *  then cuts an ellipse, and the first time says so in the log). Game thread. */
	TSharedPtr<const TArray<Spall::Geo::FPoint>> GetOutline() const;

	/** The outline and bJagged, the same bytes on every machine: part of the join-time content hash. */
	uint32 ContentHash() const;

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;
#endif

private:
	TArray<Spall::Geo::FPoint> GeoPoints() const;

	// GetOutline's cache: rebuilt whenever Points or bJagged no longer match what it was built from.
	mutable TSharedPtr<const TArray<Spall::Geo::FPoint>> Outline;
	mutable TArray<FIntPoint> OutlineFrom;
	mutable bool bOutlineJagged = false;
	mutable bool bOutlineBuilt = false;
	mutable bool bWarnedUnusable = false;
};

namespace SpallCutters
{
	/** These cutters, each by its path and content, combined in path order: the same in any order, duplicates and nulls
	 *  ignored, a fixed value for none. */
	SPALL_API uint32 HashOf(TArrayView<const USpallCutter* const> Cutters);

	/** HashOf the cutters the world's panels can cut with (every Custom row of every material of their presets): what
	 *  server and clients must share. Game thread. */
	SPALL_API uint32 InPlayHash(const UWorld* World);
}
