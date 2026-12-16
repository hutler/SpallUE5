#include "SpallCuts.h"

#include "SpallCutter.h"

using namespace Spall::Geo;

ECutterShape SpallCuts::ToGeo(ESpallCutterShape Shape)
{
	switch (Shape)
	{
	case ESpallCutterShape::Rect: return ECutterShape::Rect;
	case ESpallCutterShape::Splinter: return ECutterShape::Splinter;
	case ESpallCutterShape::Radial: return ECutterShape::Radial;
	case ESpallCutterShape::Custom: return ECutterShape::Custom;
	default: return ECutterShape::Ellipse;
	}
}

TSharedPtr<const TArray<FPoint>> SpallCuts::Outline(const FSpallResponse& Response, bool& bOutJagged)
{
	bOutJagged = false;
	if (Response.Shape != ESpallCutterShape::Custom || !Response.Cutter) { return nullptr; }
	TSharedPtr<const TArray<FPoint>> Points = Response.Cutter->GetOutline();
	bOutJagged = Points.IsValid() && Response.Cutter->bJagged;
	return Points;
}

FCutRequest SpallCuts::PointRequest(const FSpallResponse& R, const TSharedPtr<const TArray<FPoint>>& Outline, bool bOutlineJagged,
	FPoint Pos, uint8 Size, uint8 Dir, uint32 Seed)
{
	FCutRequest Q;
	Q.Shape = ToGeo(R.Shape);
	if (Q.Shape == ECutterShape::Custom && !Outline.IsValid()) { Q.Shape = ECutterShape::Ellipse; }  // no usable cutter: an ellipse
	if (Q.Shape == ECutterShape::Custom) { Q.Custom = Outline; }
	Q.Pos = Pos;
	Q.Size = FCoord(FMath::Lerp(R.MinSizeCm, R.MaxSizeCm, float(Size) / 255.f) * 100.f);
	Q.Aspect16 = uint16(FMath::Clamp(FMath::RoundToInt(R.Aspect * 16.f), 16, 4096));
	Q.Dir = Dir;
	Q.Seed = Seed;
	Q.MergeRadius = FCoord(R.MergeRadiusCm * 100.f);
	Q.Jag = uint16(FMath::Clamp(FMath::RoundToInt(R.Jaggedness * 1000.f), 0, 600));
	// A cutter that is not jagged keeps its outline (only star-shaped ones may be torn; a blast still is).
	if (Q.Shape == ECutterShape::Custom && !bOutlineJagged) { Q.Jag = 0; }
	return Q;
}
