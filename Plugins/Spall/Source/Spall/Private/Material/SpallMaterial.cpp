#include "SpallMaterial.h"

#include "NiagaraSystem.h"
#include "SpallCutter.h"
#include "SpallDebris.h"
#include "SpallStimuli.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#include "SpallMaterialRules.h"
#endif

#define LOCTEXT_NAMESPACE "SpallMaterial"

bool USpallMaterial::HasValidPattern() const
{
	return FMath::IsFinite(UVScaleCm) && UVScaleCm >= 1.f && UVScaleCm <= 30000.f
		&& PatternCells.X >= 1 && PatternCells.Y >= 1 && PatternCells.X <= 128 && PatternCells.Y <= 128
		&& FMath::Max(PatternCells.X, PatternCells.Y) <= UVScaleCm
		&& (!bStaggerRows || (PatternCells.Y % 2 == 0)) && !PatternOffsetUV.ContainsNaN()
		&& FMath::Abs(PatternOffsetUV.X) <= 1.0 && FMath::Abs(PatternOffsetUV.Y) <= 1.0;
}

USpallMaterial::USpallMaterial()
{
	// Drywall-like defaults; the shipped library (Tools/make_content.py) sets every material's real table.
	Responses.SetNum(int32(ESpallStimulus::Count));
	const float Sizes[][2] = {{1.f, 2.f}, {3.f, 5.f}, {5.f, 8.f}, {6.f, 10.f}, {12.f, 12.f}, {20.f, 60.f}, {40.f, 120.f}, {40.f, 40.f}};
	for (int32 i = 0; i < Responses.Num(); ++i)
	{
		FSpallResponse& R = Responses[i];
		R.MinSizeCm = Sizes[i][0];
		R.MaxSizeCm = Sizes[i][1];
		const ESpallStimulus S = ESpallStimulus(i);
		R.Shape = (S == ESpallStimulus::ExplosionSmall || S == ESpallStimulus::ExplosionLarge) ? ESpallCutterShape::Radial : ESpallCutterShape::Ellipse;
		R.bBreaksSupports = S == ESpallStimulus::Full || S == ESpallStimulus::HardBreach;
		R.MergeRadiusCm = S == ESpallStimulus::Low ? 0.f : 1.5f;
	}
#if WITH_EDITOR
	NameRows();
#endif
}

#if WITH_EDITOR
void USpallMaterial::NameRows()
{
	const UEnum* Enum = StaticEnum<ESpallStimulus>();
	for (int32 i = 0; i < Responses.Num(); ++i) { Responses[i].Stimulus = FName(Enum->GetNameStringByValue(i)); }
}

void USpallMaterial::PostLoad()
{
	Super::PostLoad();
	NameRows();
}

void USpallMaterial::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	Super::PostEditChangeProperty(Event);
	NameRows();
}
#endif

const FSpallResponse& USpallMaterial::Response(ESpallStimulus Stimulus) const
{
	static const FSpallResponse Nothing = [] { FSpallResponse R; R.Kind = ESpallResponseKind::None; R.bPenetrates = false; return R; }();
	const int32 Index = int32(Stimulus);
	if (Index < SpallStimuli::NumBuiltIn) { return Responses.IsValidIndex(Index) ? Responses[Index] : Nothing; }
	// A project stimulus: its own row, else the row of the built-in it is like (tasks/optimization_plan.md B2).
	const FSpallStimulusDef* Def = SpallStimuli::Project(Stimulus);
	if (!Def) { return Nothing; }
	for (const FSpallProjectResponse& Row : ProjectResponses)
	{
		if (Row.Stimulus == Def->Name) { return Row.Response; }
	}
	const int32 Like = int32(SpallStimuli::BuiltInFor(Stimulus));
	return Responses.IsValidIndex(Like) ? Responses[Like] : Nothing;
}

void USpallMaterial::SetAll(const FSpallResponse& Row)
{
	Responses.Init(Row, int32(ESpallStimulus::Count));
#if WITH_EDITOR
	NameRows();
#endif
}

TArray<FText> USpallMaterial::Problems() const
{
	TArray<FText> Out;
	if (Responses.Num() != int32(ESpallStimulus::Count))
	{
		Out.Add(FText::Format(LOCTEXT("Rows", "{0} has {1} responses; it needs one per stimulus ({2})."),
			FText::FromString(GetName()), Responses.Num(), int32(ESpallStimulus::Count)));
	}
	auto CheckRow = [&Out](const FSpallResponse& R, const FText& Row)
	{
		if (R.Kind != ESpallResponseKind::Cut) { return; }
		// B4: the details panel's limits, which code and MCP tools can step past.
		if (R.MinSizeCm < 0.1f) { Out.Add(FText::Format(LOCTEXT("MinUnder", "Response {0}: the minimum size is under 0.1 cm."), Row)); }
		if (R.MergeRadiusCm < 0.f) { Out.Add(FText::Format(LOCTEXT("MergeNegative", "Response {0}: the merge radius is negative."), Row)); }
		if (R.Jaggedness < 0.f || R.Jaggedness > 0.6f)
		{
			Out.Add(FText::Format(LOCTEXT("JagRange", "Response {0}: the jaggedness {1} is outside 0 to 0.6 (a panel would clamp it)."), Row, FText::AsNumber(R.Jaggedness)));
		}
		// B3: a Custom row cuts its cutter's outline; without a usable one it would cut an ellipse.
		if (R.Shape == ESpallCutterShape::Custom && !R.Cutter)
		{
			Out.Add(FText::Format(LOCTEXT("NoCutter", "Response {0}: the shape is Custom but no cutter is set."), Row));
		}
		else if (R.Shape == ESpallCutterShape::Custom && R.Cutter->Problems().Num() > 0)
		{
			Out.Add(FText::Format(LOCTEXT("BadCutter", "Response {0}: cutter {1}: {2}"), Row, FText::FromString(R.Cutter->GetName()), R.Cutter->Problems()[0]));
		}
		if (R.MinSizeCm > R.MaxSizeCm) { Out.Add(FText::Format(LOCTEXT("MinMax", "Response {0}: the minimum size is above the maximum."), Row)); }
		if (R.MaxSizeCm <= 0.f) { Out.Add(FText::Format(LOCTEXT("Size", "Response {0}: a cut needs a size above 0."), Row)); }
		if (R.Aspect < 1.f) { Out.Add(FText::Format(LOCTEXT("Aspect", "Response {0}: the aspect must be 1 or more."), Row)); }
	};
	for (int32 i = 0; i < Responses.Num(); ++i) { CheckRow(Responses[i], RowName(i)); }
	// Project rows (B2): each names a listed project stimulus, once.
	TSet<FName> Named;
	for (const FSpallProjectResponse& Row : ProjectResponses)
	{
		ESpallStimulus S;
		if (!SpallStimuli::Find(Row.Stimulus, S) || !SpallStimuli::IsProject(S))
		{
			Out.Add(FText::Format(LOCTEXT("UnknownStimulus", "A project row names {0}, which is not in Project Settings > Spall > Stimuli."),
				FText::FromName(Row.Stimulus)));
		}
		bool bTwice = false;
		Named.Add(Row.Stimulus, &bTwice);
		if (bTwice) { Out.Add(FText::Format(LOCTEXT("RowTwice", "Two project rows answer {0}."), FText::FromName(Row.Stimulus))); }
		CheckRow(Row.Response, FText::FromName(Row.Stimulus));
	}
	// B4: the material's own limits (the details panel's ClampMin / ClampMax).
	if (PenetrationKeep < 0.f || PenetrationKeep > 1.f)
	{
		Out.Add(FText::Format(LOCTEXT("KeepRange", "PenetrationKeep {0} is outside 0 to 1."), FText::AsNumber(PenetrationKeep)));
	}
	if (SimplifyToleranceMm < 0.f) { Out.Add(LOCTEXT("SimplifyNegative", "SimplifyToleranceMm is negative.")); }
	if (MaxVerticesPerLayer < 16) { Out.Add(FText::Format(LOCTEXT("VerticesUnder", "MaxVerticesPerLayer {0} is under 16."), FText::AsNumber(MaxVerticesPerLayer))); }
	if (bCutAlongPattern && !HasValidPattern())
	{
		Out.Add(LOCTEXT("BadPattern", "Use 1 to 128 cells on each axis, each at least 1 cm wide and high, a UV repeat up to 30000 cm, and UV offsets from -1 to 1. Staggered patterns require an even row count."));
	}
	if (UVScaleCm < 1.f) { Out.Add(FText::Format(LOCTEXT("UVUnder", "UVScaleCm {0} is under 1 cm (0 would divide by zero)."), FText::AsNumber(UVScaleCm))); }
	if (EdgeSpacingCm < 1.f) { Out.Add(FText::Format(LOCTEXT("SpacingUnder", "EdgeSpacingCm {0} is under 1 cm."), FText::AsNumber(EdgeSpacingCm))); }
	if (ChunksPerSquareMetre < 0.f) { Out.Add(LOCTEXT("ChunksNegative", "ChunksPerSquareMetre is negative.")); }
	// B8: what the debris code can hand the effect.
	if (ChunkMeshes.Num() > FSpallDebrisParams::MaxChunkMeshes)
	{
		Out.Add(FText::Format(LOCTEXT("TooManyChunkMeshes", "{0} chunk meshes; the debris effect takes at most {1}."), FText::AsNumber(ChunkMeshes.Num()), FText::AsNumber(FSpallDebrisParams::MaxChunkMeshes)));
	}
	if (ChunkMeshes.Contains(nullptr)) { Out.Add(LOCTEXT("EmptyChunkMesh", "A chunk mesh slot is empty.")); }
	if (DebrisSystem)
	{
		for (const FString& Problem : USpallDebrisSubsystem::ContractProblems(*DebrisSystem))
		{
			Out.Add(FText::Format(LOCTEXT("DebrisSystem", "Debris system: {0}"), FText::FromString(Problem)));
		}
	}
	return Out;
}

FText USpallMaterial::RowName(int32 Index)
{
	return FText::FromName(SpallStimuli::Name(ESpallStimulus(Index)));
}

TArray<FText> USpallMaterial::Warnings() const
{
	TArray<FText> Out;
	TArray<FString> PenetratingRows;
	auto CheckRow = [&Out, &PenetratingRows](const FSpallResponse& R, const FText& Row, bool bBlastStimulus)
	{
		if (R.Kind != ESpallResponseKind::None && R.bPenetrates) { PenetratingRows.Add(Row.ToString()); }
		if (R.Kind == ESpallResponseKind::None && R.bPenetrates)
		{
			// The cut walk stops at a None row; TracePenetration lets a bullet through when the row penetrates.
			Out.Add(FText::Format(LOCTEXT("NonePenetrates", "Response {0}: nothing happens to this material, but Penetrates is on: wallbangs go through where holes stop."), Row));
		}
		if (R.Kind != ESpallResponseKind::Cut && R.bBreaksSupports)
		{
			Out.Add(FText::Format(LOCTEXT("BreaksWithoutCut", "Response {0}: Breaks supports works only on a Cut row; here it does nothing."), Row));
		}
		if (R.Kind != ESpallResponseKind::Cut) { return; }
		if (R.Jaggedness > 0.f && (R.Shape == ESpallCutterShape::Rect || R.Shape == ESpallCutterShape::Splinter))
		{
			Out.Add(FText::Format(LOCTEXT("JagIgnored", "Response {0}: Jaggedness tears only ellipses, blasts and jagged cutters; a {1} ignores it."),
				Row, StaticEnum<ESpallCutterShape>()->GetDisplayNameTextByValue(int64(R.Shape))));
		}
		if (R.Jaggedness > 0.f && R.Shape == ESpallCutterShape::Custom && R.Cutter && !R.Cutter->bJagged)
		{
			Out.Add(FText::Format(LOCTEXT("JagCutter", "Response {0}: cutter {1} is not jagged, so its hits ignore Jaggedness (only blasts of this stimulus use it)."),
				Row, FText::FromString(R.Cutter->GetName())));
		}
		if (bBlastStimulus && R.Shape != ESpallCutterShape::Radial)
		{
			Out.Add(FText::Format(LOCTEXT("BlastShape", "Response {0}: a blast always cuts a round hole (stretched by Aspect, torn by Jaggedness); Shape {1} applies only when this stimulus lands as a point hit."),
				Row, StaticEnum<ESpallCutterShape>()->GetDisplayNameTextByValue(int64(R.Shape))));
		}
	};
	for (int32 i = 0; i < Responses.Num(); ++i)
	{
		CheckRow(Responses[i], RowName(i), i == int32(ESpallStimulus::ExplosionSmall) || i == int32(ESpallStimulus::ExplosionLarge));
	}
	for (const FSpallProjectResponse& Row : ProjectResponses) { CheckRow(Row.Response, FText::FromName(Row.Stimulus), false); }
	if (PenetrationKeep <= 0.f && PenetratingRows.Num() > 0)
	{
		// Holes go on to the next layer, but TracePenetration stops a bullet at a material that keeps nothing.
		Out.Add(FText::Format(LOCTEXT("KeepZero", "PenetrationKeep is 0, so wallbangs stop here, but these responses let holes go on to the next layer: {0}."),
			FText::FromString(FString::Join(PenetratingRows, TEXT(", ")))));
	}
	float SmallestCm = TNumericLimits<float>::Max();
	for (const FSpallResponse& R : Responses) { if (R.Kind == ESpallResponseKind::Cut) { SmallestCm = FMath::Min(SmallestCm, R.MinSizeCm); } }
	for (const FSpallProjectResponse& Row : ProjectResponses) { if (Row.Response.Kind == ESpallResponseKind::Cut) { SmallestCm = FMath::Min(SmallestCm, Row.Response.MinSizeCm); } }
	if (SimplifyToleranceMm > 0.f && SimplifyToleranceMm / 10.f >= SmallestCm / 4.f)
	{
		Out.Add(FText::Format(LOCTEXT("SimplifyCoarse", "SimplifyToleranceMm {0} is a quarter or more of the smallest hole's radius ({1} cm): small holes would lose their shape."),
			FText::AsNumber(SimplifyToleranceMm), FText::AsNumber(SmallestCm)));
	}
	if (EdgeMesh && (EdgeScaleRange.X <= 0.0 || EdgeScaleRange.Y <= 0.0))
	{
		Out.Add(FText::Format(LOCTEXT("EdgeScale", "EdgeScaleRange {0} to {1} reaches 0 or below: some edge pieces would vanish or turn inside out."),
			FText::AsNumber(EdgeScaleRange.X), FText::AsNumber(EdgeScaleRange.Y)));
	}
	return Out;
}

#if WITH_EDITOR
EDataValidationResult USpallMaterial::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);
	for (const FText& Problem : Problems())
	{
		Context.AddError(Problem);
		Result = EDataValidationResult::Invalid;
	}
	for (const FText& Warning : Warnings()) { Context.AddWarning(Warning); }
	// Its rim and edge looks are drawn as instances (SpallMaterialRules, B5).
	if (SpallMaterialRules::AddValidationErrors(Context, SpallMaterialRules::MissingInstancedUsage(*this)) > 0)
	{
		Result = EDataValidationResult::Invalid;
	}
	return Result;
}
#endif

#undef LOCTEXT_NAMESPACE
