#include "SpallPanelVisualizer.h"

#include "SceneManagement.h"
#include "SpallGeometry.h"
#include "SpallMaterial.h"
#include "SpallPanel.h"
#include "SpallPanelPreset.h"

void SpallPanelDraw::Draw(const ASpallPanel& Panel, FLine Line)
{
	const FTransform T = Panel.GetActorTransform();
	auto At = [&T](double U, double V, double Depth) { return T.TransformPosition(FVector(U, -Depth, V)); };  // panel cm: x = u, z = v, depth along -y
	const double W = Panel.WidthCm, H = Panel.HeightCm;
	const TArray<FVector2D> Outline = Panel.OutlineCm.Num() >= 3 ? Panel.OutlineCm : TArray<FVector2D>{{0.0, 0.0}, {W, 0.0}, {W, H}, {0.0, H}};
	auto Ring = [&](double Depth, const FLinearColor& Color)
	{
		for (int32 i = 0; i < Outline.Num(); ++i)
		{
			const FVector2D& A = Outline[i];
			const FVector2D& B = Outline[(i + 1) % Outline.Num()];
			Line(At(A.X, A.Y, Depth), At(B.X, B.Y, Depth), Color);
		}
	};
	if (Panel.Preset)
	{
		double Depth = 0.0, SupportMid = 0.0;
		for (const FSpallLayerDef& L : Panel.Preset->Layers)
		{
			const ESpallResponseKind Kind = L.Material ? L.Material->Response(ESpallStimulus::Medium).Kind : ESpallResponseKind::None;
			Ring(Depth, Kind == ESpallResponseKind::Cut ? Breakable : Kind == ESpallResponseKind::Shatter ? Shatters : Untouched);
			if (L.Kind == ESpallLayerKind::Support) { SupportMid = Depth + 0.5 * L.ThicknessCm; }
			Depth += L.ThicknessCm;
		}
		const Spall::Geo::FSupportLayout& Layout = Panel.GetSupportLayout();
		if (Layout.Count > 0)
		{
			const TArray<Spall::Geo::FRect> Strips = Spall::Geo::MemberRects(Layout, Spall::Geo::PanelRect(Spall::Geo::FCoord(W * 100.0), Spall::Geo::FCoord(H * 100.0)));
			for (int32 m = 0; m < Strips.Num(); ++m)
			{
				const double X0 = Strips[m].X0 * 0.01, X1 = Strips[m].X1 * 0.01, Y0 = Strips[m].Y0 * 0.01, Y1 = Strips[m].Y1 * 0.01;
				const bool bBroken = Panel.IsMemberBroken(m);
				const FLinearColor& C = bBroken ? Broken : Member;
				const FVector P00 = At(X0, Y0, SupportMid), P10 = At(X1, Y0, SupportMid), P11 = At(X1, Y1, SupportMid), P01 = At(X0, Y1, SupportMid);
				Line(P00, P10, C);
				Line(P10, P11, C);
				Line(P11, P01, C);
				Line(P01, P00, C);
				if (bBroken)
				{
					Line(P00, P11, C);
					Line(P10, P01, C);
				}
			}
		}
	}
	// The edges, just in front of the panel: bottom (MinV, the floor), right (MaxU), top (MaxV), left (MinU).
	const FVector A = At(0.0, 0.0, -1.0), B = At(W, 0.0, -1.0), C = At(W, H, -1.0), D = At(0.0, H, -1.0);
	Line(A, B, Panel.Anchors.bMinV ? Held : Free);
	Line(B, C, Panel.Anchors.bMaxU ? Held : Free);
	Line(C, D, Panel.Anchors.bMaxV ? Held : Free);
	Line(D, A, Panel.Anchors.bMinU ? Held : Free);
}

void FSpallPanelVisualizer::DrawVisualization(const UActorComponent* Component, const FSceneView* View, FPrimitiveDrawInterface* PDI)
{
	// A sheet is drawn by tile meshes, a whole-sheet box or tile instances (O2), each registered here: draw the panel once,
	// from whatever draws the first sheet's lower-left corner.
	const UPrimitiveComponent* Part = Cast<UPrimitiveComponent>(Component);
	const ASpallPanel* Panel = ASpallPanel::FromSheetComponent(Part);
	if (!Panel || !PDI || Panel->NumSheetLayers() == 0 || Panel->GetSheetComponentAt(0, FIntPoint(0, 0)) != Part) { return; }
	SpallPanelDraw::Draw(*Panel, [PDI](const FVector& A, const FVector& B, const FLinearColor& C) { PDI->DrawLine(A, B, C, SDPG_Foreground, 1.5f); });
}
