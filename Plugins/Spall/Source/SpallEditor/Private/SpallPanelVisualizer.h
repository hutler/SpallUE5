#pragma once

// The panel drawn over itself when selected (SPEC-spall-editor "FSpallPanelVisualizer"). Drawing goes through a line
// callback, so a test can count what would be drawn without a viewport.

#include "ComponentVisualizer.h"

class ASpallPanel;

namespace SpallPanelDraw
{
	using FLine = TFunctionRef<void(const FVector& A, const FVector& B, const FLinearColor& Color)>;

	inline const FLinearColor Breakable(0.15f, 0.75f, 0.25f);   // a layer a Medium hit cuts
	inline const FLinearColor Shatters(0.10f, 0.80f, 0.90f);    // a layer a Medium hit shatters
	inline const FLinearColor Untouched(0.50f, 0.50f, 0.50f);   // a layer a Medium hit does nothing to
	inline const FLinearColor Member(0.85f, 0.65f, 0.30f);
	inline const FLinearColor Broken(0.90f, 0.30f, 0.10f);
	inline const FLinearColor Held(0.10f, 1.00f, 0.10f);
	inline const FLinearColor Free(1.00f, 0.10f, 0.10f);

	/** Every layer's outline at its depth, coloured by what a Medium hit does to it; the support members as strips (a
	 *  broken one crossed out); the four edges 1 cm in front, green where held, red where free. */
	void Draw(const ASpallPanel& Panel, FLine Line);
}

class FSpallPanelVisualizer : public FComponentVisualizer
{
public:
	virtual void DrawVisualization(const UActorComponent* Component, const FSceneView* View, FPrimitiveDrawInterface* PDI) override;
};
