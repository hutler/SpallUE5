#include "SpallCutter.h"

#include "EngineUtils.h"
#include "Engine/World.h"
#include "Hash/CityHash.h"
#include "SpallLog.h"
#include "SpallMaterial.h"
#include "SpallPanel.h"
#include "SpallPanelPreset.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

#define LOCTEXT_NAMESPACE "SpallCutter"

USpallCutter::USpallCutter()
{
	// A new cutter is a square: exactly the built-in Rect until it is redrawn.
	Points = {FIntPoint(1000, -1000), FIntPoint(1000, 1000), FIntPoint(-1000, 1000), FIntPoint(-1000, -1000)};
}

TArray<Spall::Geo::FPoint> USpallCutter::GeoPoints() const
{
	TArray<Spall::Geo::FPoint> Out;
	Out.Reserve(Points.Num());
	for (const FIntPoint& P : Points) { Out.Add(Spall::Geo::FPoint{P.X, P.Y}); }
	return Out;
}

TArray<FText> USpallCutter::Problems() const
{
	TArray<FText> Out;
	for (const FString& Problem : Spall::Geo::CustomProblems(GeoPoints(), bJagged)) { Out.Add(FText::FromString(Problem)); }
	return Out;
}

TSharedPtr<const TArray<Spall::Geo::FPoint>> USpallCutter::GetOutline() const
{
	if (!bOutlineBuilt || OutlineFrom != Points || bOutlineJagged != bJagged)
	{
		bOutlineBuilt = true;
		OutlineFrom = Points;
		bOutlineJagged = bJagged;
		TArray<Spall::Geo::FPoint> Geo = GeoPoints();
		const TArray<FString> Bad = Spall::Geo::CustomProblems(Geo, bJagged);
		Outline.Reset();
		if (Bad.Num() == 0) { Outline = MakeShared<const TArray<Spall::Geo::FPoint>>(MoveTemp(Geo)); }
		if (Bad.Num() > 0 && !bWarnedUnusable)
		{
			bWarnedUnusable = true;
			UE_LOG(LogSpall, Warning, TEXT("Spall cutter %s is not usable (%s): rows using it cut an ellipse."), *GetPathName(), *Bad[0]);
		}
	}
	return Outline;
}

uint32 USpallCutter::ContentHash() const
{
	// Little-endian bytes of every coordinate, then the flag: the same on every platform.
	TArray<uint8> Bytes;
	Bytes.Reserve(Points.Num() * 8 + 1);
	auto Put = [&Bytes](int32 V) { const uint32 U = uint32(V); for (int32 b = 0; b < 4; ++b) { Bytes.Add(uint8(U >> (8 * b))); } };
	for (const FIntPoint& P : Points) { Put(P.X); Put(P.Y); }
	Bytes.Add(bJagged ? 1 : 0);
	const uint64 H = CityHash64(reinterpret_cast<const char*>(Bytes.GetData()), uint32(Bytes.Num()));
	return uint32(H ^ (H >> 32));
}

#if WITH_EDITOR
EDataValidationResult USpallCutter::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);
	for (const FText& Problem : Problems())
	{
		Context.AddError(FText::Format(LOCTEXT("Problem", "{0}: {1}"), FText::FromString(GetName()), Problem));
		Result = EDataValidationResult::Invalid;
	}
	return Result;
}
#endif

uint32 SpallCutters::HashOf(TArrayView<const USpallCutter* const> In)
{
	TMap<FString, uint32> Cutters;  // lower-case path -> content
	for (const USpallCutter* Cutter : In) { if (Cutter) { Cutters.Add(Cutter->GetPathName().ToLower(), Cutter->ContentHash()); } }
	Cutters.KeySort([](const FString& A, const FString& B) { return A < B; });
	uint32 Hash = 0x43555431;  // "CUT1"
	for (const TPair<FString, uint32>& C : Cutters)
	{
		Hash = HashCombineFast(Hash, GetTypeHash(C.Key));
		Hash = HashCombineFast(Hash, C.Value);
	}
	return Hash;
}

uint32 SpallCutters::InPlayHash(const UWorld* World)
{
	TArray<const USpallCutter*> Cutters;
	auto AddRow = [&Cutters](const FSpallResponse& Row)
	{
		if (Row.Shape == ESpallCutterShape::Custom && Row.Cutter) { Cutters.Add(Row.Cutter); }
	};
	if (World)
	{
		for (TActorIterator<ASpallPanel> It(const_cast<UWorld*>(World)); It; ++It)
		{
			if (!It->Preset) { continue; }
			for (const FSpallLayerDef& Layer : It->Preset->Layers)
			{
				if (!Layer.Material) { continue; }
				for (const FSpallResponse& Row : Layer.Material->Responses) { AddRow(Row); }
				for (const FSpallProjectResponse& Row : Layer.Material->ProjectResponses) { AddRow(Row.Response); }
			}
		}
	}
	return HashOf(Cutters);
}

#undef LOCTEXT_NAMESPACE
