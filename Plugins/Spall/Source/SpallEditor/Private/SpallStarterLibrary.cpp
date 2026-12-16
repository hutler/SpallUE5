// The starter library's page (tasks/optimization_plan.md B10): Plugins/Spall/Docs/StarterLibrary.md, made from the shipped
// assets so it cannot drift from them (Spall.Editor.Library.PageIsInStep compares the two). Tools/make_content.py runs
// Spall.Library.WriteDoc after it has written the library.

#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "SpallAuthoring.h"
#include "SpallCutter.h"
#include "SpallLog.h"
#include "SpallMaterial.h"
#include "SpallPanelPreset.h"
#include "UObject/UObjectIterator.h"

namespace
{
	FString Num(double V) { return FString::SanitizeFloat(V, 0); }

	template <class E>
	FString EnumName(E Value) { return StaticEnum<E>()->GetNameStringByValue(int64(Value)); }

	/** "PM_Spall_Drywall" -> "Drywall". */
	FString Short(const UObject* Asset)
	{
		FString Name = Asset ? Asset->GetName() : FString(TEXT("-"));
		for (const TCHAR* Prefix : {TEXT("PM_Spall_"), TEXT("DA_Spall_"), TEXT("SC_Spall_"), TEXT("SM_Spall_Chunk_"), TEXT("M_Spall_")})
		{
			if (Name.StartsWith(Prefix)) { Name.RightChopInline(FCString::Strlen(Prefix)); break; }
		}
		return Name;
	}

	/** An asset's heading and description. */
	void Heading(FString& Out, const UObject* Asset)
	{
		Out += FString::Printf(TEXT("### %s\n\n`%s`\n\n"), *Short(Asset), *Asset->GetOutermost()->GetName());
		const FString Text = SpallAuthoring::DescriptionOf(Asset).ToString().TrimStartAndEnd();
		Out += (Text.IsEmpty() ? FString(TEXT("(no description)")) : Text) + TEXT("\n\n");
	}

	void Material(FString& Out, const USpallMaterial& M)
	{
		Heading(Out, &M);
		Out += TEXT("| Stimulus | Response | Shape | Size (cm) | Aspect | Goes through | Breaks members | Jaggedness |\n");
		Out += TEXT("|---|---|---|---|---|---|---|---|\n");
		for (int32 i = 0; i < M.Responses.Num(); ++i)
		{
			const FSpallResponse& R = M.Responses[i];
			// Only a cut has a shape and a size: Shatter drops the whole piece, None does nothing.
			const bool bCut = R.Kind == ESpallResponseKind::Cut;
			const FString Shape = !bCut ? FString(TEXT("-"))
				: R.Shape == ESpallCutterShape::Custom ? FString::Printf(TEXT("Custom (%s)"), *Short(R.Cutter)) : EnumName(R.Shape);
			const FString Size = !bCut ? FString(TEXT("-"))
				: R.MinSizeCm == R.MaxSizeCm ? Num(R.MinSizeCm) : FString::Printf(TEXT("%s-%s"), *Num(R.MinSizeCm), *Num(R.MaxSizeCm));
			Out += FString::Printf(TEXT("| %s | %s | %s | %s | %s | %s | %s | %s |\n"), *EnumName(ESpallStimulus(i)), *EnumName(R.Kind), *Shape, *Size,
				bCut ? *Num(R.Aspect) : TEXT("-"), R.bPenetrates ? TEXT("yes") : TEXT("no"), R.bBreaksSupports ? TEXT("yes") : TEXT("no"),
				bCut ? *Num(R.Jaggedness) : TEXT("-"));
		}
		TArray<FString> Meshes;
		for (const TObjectPtr<UStaticMesh>& Mesh : M.ChunkMeshes) { Meshes.Add(Short(Mesh)); }
		Out += FString::Printf(TEXT("\nSounds: %d hit, %d break. Debris: %s chunks a square metre, %s, %s. Edge pieces: %s. A bullet keeps %s%% of its damage through it.\n\n"),
			M.HitSounds.Num(), M.BreakSounds.Num(), *Num(M.ChunksPerSquareMetre),
			Meshes.Num() ? *FString::Printf(TEXT("meshes %s"), *FString::Join(Meshes, TEXT(", "))) : TEXT("the engine cube"),
			M.DustColor.A > 0.f ? TEXT("dust") : TEXT("no dust"),
			M.EdgeMesh ? *FString::Printf(TEXT("every %s cm"), *Num(M.EdgeSpacingCm)) : TEXT("none"),
			*Num(FMath::RoundToDouble(M.PenetrationKeep * 100.0)));
	}

	void Preset(FString& Out, const USpallPanelPreset& P)
	{
		Heading(Out, &P);
		Out += TEXT("| Layer | Kind | Material | Thickness (cm) | Members |\n|---|---|---|---|---|\n");
		double Total = 0.0;
		for (int32 i = 0; i < P.Layers.Num(); ++i)
		{
			const FSpallLayerDef& L = P.Layers[i];
			Total += L.ThicknessCm;
			const FString Members = L.Kind == ESpallLayerKind::Support
				? FString::Printf(TEXT("%s cm wide, every %s cm from %s cm"), *Num(L.Layout.WidthCm), *Num(L.Layout.SpacingCm), *Num(L.Layout.FirstCenterCm)) : FString(TEXT("-"));
			Out += FString::Printf(TEXT("| %d | %s | %s | %s | %s |\n"), i + 1, *EnumName(L.Kind), *Short(L.Material), *Num(L.ThicknessCm), *Members);
		}
		Out += FString::Printf(TEXT("\n%s cm thick in all.\n\n"), *Num(Total));
	}

	void Cutter(FString& Out, const USpallCutter& C)
	{
		Heading(Out, &C);
		FIntPoint Lo(0, 0), Hi(0, 0);
		for (int32 i = 0; i < C.Points.Num(); ++i)
		{
			Lo = i == 0 ? C.Points[i] : FIntPoint(FMath::Min(Lo.X, C.Points[i].X), FMath::Min(Lo.Y, C.Points[i].Y));
			Hi = i == 0 ? C.Points[i] : FIntPoint(FMath::Max(Hi.X, C.Points[i].X), FMath::Max(Hi.Y, C.Points[i].Y));
		}
		Out += FString::Printf(TEXT("%d points, %s; X %d..%d, Y %d..%d (per mille of the hole's size).\n\n"), C.Points.Num(),
			C.bJagged ? TEXT("torn by the row's jaggedness") : TEXT("not torn"), Lo.X, Hi.X, Lo.Y, Hi.Y);
	}
}

FString SpallAuthoring::StarterLibraryMarkdown()
{
	FString Out = TEXT("# Spall starter library\n\n");
	Out += TEXT("Made from the plugin's own assets by the editor command `Spall.Library.WriteDoc` (`Tools/make_content.py` runs it);\n");
	Out += TEXT("do not edit it by hand. The plugin's content under `/Spall` is this library, and a plugin update replaces it: copy an\n");
	Out += TEXT("asset into your project (right-click > Duplicate as new, or create a Spall Material, Panel Preset or Cutter and pick it\n");
	Out += TEXT("as the template) and change the copy. Copies keep the description; rewrite it for your own.\n\n");
	Out += TEXT("## Materials\n\nWhat each stimulus does to the material, its sounds, debris and edge pieces.\n\n");
	for (const USpallMaterial* M : MaterialTemplates()) { Material(Out, *M); }
	Out += TEXT("## Panel presets\n\nLayer stacks, front to back.\n\n");
	for (const USpallPanelPreset* P : PresetTemplates()) { Preset(Out, *P); }
	Out += TEXT("## Cutters\n\nHole outlines for a response whose shape is Custom: X along the shot (1000 = the response's size), Y across it\n");
	Out += TEXT("(1000 = size / aspect).\n\n");
	for (const USpallCutter* C : CutterTemplates()) { Cutter(Out, *C); }
	return Out;
}

FString SpallAuthoring::StarterLibraryPath()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Spall"));
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(Plugin.IsValid() ? Plugin->GetBaseDir() : FPaths::ProjectPluginsDir() / TEXT("Spall"), TEXT("Docs"), TEXT("StarterLibrary.md")));
}

bool SpallAuthoring::WriteStarterLibrary()
{
	return FFileHelper::SaveStringToFile(StarterLibraryMarkdown(), *StarterLibraryPath(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

namespace SpallStarterLibrary
{
	FAutoConsoleCommand WriteDoc(TEXT("Spall.Library.WriteDoc"),
		TEXT("Writes Plugins/Spall/Docs/StarterLibrary.md from the shipped materials, presets and cutters."),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			const bool bOk = SpallAuthoring::WriteStarterLibrary();
			UE_LOG(LogSpall, Display, TEXT("Spall.Library.WriteDoc: %s %s (%d materials, %d presets, %d cutters)"), bOk ? TEXT("wrote") : TEXT("could NOT write"),
				*SpallAuthoring::StarterLibraryPath(), SpallAuthoring::MaterialTemplates().Num(), SpallAuthoring::PresetTemplates().Num(), SpallAuthoring::CutterTemplates().Num());
		}));
}
