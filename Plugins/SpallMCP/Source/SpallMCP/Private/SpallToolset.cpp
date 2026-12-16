#include "SpallToolset.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Materials/MaterialInterface.h"
#include "Misc/DataValidation.h"
#include "Misc/PackageName.h"
#include "ScopedTransaction.h"
#include "SpallAuthoring.h"
#include "SpallCuts.h"
#include "SpallCutter.h"
#include "SpallGameplayLibrary.h"
#include "SpallGeometry.h"
#include "SpallMaterial.h"
#include "SpallMaterialRules.h"
#include "SpallPanel.h"
#include "SpallPanelPreset.h"
#include "SpallSettings.h"
#include "SpallStimuli.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SpallToolset)

#define LOCTEXT_NAMESPACE "SpallToolset"

bool SpallToolset::bWriteStimulusConfig = true;

namespace
{
	constexpr EObjectFlags NewAssetFlags = RF_Public | RF_Standalone | RF_Transactional;

	void Raise(const FString& Message) { UKismetSystemLibrary::RaiseScriptError(Message); }

	/** A fresh package for a new asset at AssetPath, or null (raised) when the path cannot take one. */
	UPackage* NewAssetPackage(const FString& AssetPath, FName& OutName)
	{
		FText Reason;
		if (!FPackageName::IsValidLongPackageName(AssetPath, /*bIncludeReadOnlyRoots*/ true, &Reason))
		{
			Raise(FString::Printf(TEXT("%s is not a valid asset path (%s); use a long package path such as /Game/Spall/Materials/PM_Name."), *AssetPath, *Reason.ToString()));
			return nullptr;
		}
		for (const TCHAR* Root : {TEXT("/Engine/"), TEXT("/Script/"), TEXT("/Memory/")})
		{
			if (AssetPath.StartsWith(Root))
			{
				Raise(FString::Printf(TEXT("%s is under %s, which takes no new project assets; use a folder under /Game."), *AssetPath, Root));
				return nullptr;
			}
		}
		if (AssetPath.StartsWith(TEXT("/Spall/")))
		{
			Raise(FString::Printf(TEXT("%s is in the Spall plugin's own content, which holds the templates; use a folder under /Game."), *AssetPath));
			return nullptr;
		}
		if (FindPackage(nullptr, *AssetPath) || FPackageName::DoesPackageExist(AssetPath))
		{
			Raise(FString::Printf(TEXT("%s already exists."), *AssetPath));
			return nullptr;
		}
		UPackage* Package = CreatePackage(*AssetPath);
		Package->FullyLoad();
		OutName = FName(FPackageName::GetLongPackageAssetName(AssetPath));
		return Package;
	}

	void Announce(UObject* Asset)
	{
		FAssetRegistryModule::AssetCreated(Asset);
		Asset->MarkPackageDirty();
	}

	template <class T>
	TArray<T*> AllAssets()
	{
		IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		TArray<FAssetData> Found;
		Registry.GetAssetsByClass(T::StaticClass()->GetClassPathName(), Found, /*bSearchSubClasses*/ true);
		Found.Sort([](const FAssetData& A, const FAssetData& B) { return A.GetSoftObjectPath().ToString() < B.GetSoftObjectPath().ToString(); });
		TArray<T*> Out;
		for (const FAssetData& Data : Found) { if (T* Asset = Cast<T>(Data.GetAsset())) { Out.Add(Asset); } }
		return Out;
	}

	bool FindStimulus(const FString& Name, ESpallStimulus& Out)
	{
		if (Name.IsEmpty() || !SpallStimuli::Find(FName(*Name), Out))
		{
			Raise(FString::Printf(TEXT("Unknown stimulus '%s'; ListStimuli gives the names."), *Name));
			return false;
		}
		return true;
	}

	bool ByteInRange(int32 Value, const TCHAR* What)
	{
		if (Value < 0 || Value > 255) { Raise(FString::Printf(TEXT("%s %d is outside 0-255."), What, Value)); return false; }
		return true;
	}

	FSpallStimulusInfo Describe(ESpallStimulus Stimulus)
	{
		FSpallStimulusInfo Info;
		Info.Name = SpallStimuli::Name(Stimulus).ToString();
		Info.Value = int32(Stimulus);
		Info.bBuiltIn = !SpallStimuli::IsProject(Stimulus);
		Info.bClientMayReport = !SpallStimuli::IsServerOnly(Stimulus);
		if (const FSpallStimulusDef* Def = SpallStimuli::Project(Stimulus)) { Info.LikeBuiltIn = SpallStimuli::Name(Def->LikeBuiltIn).ToString(); }
		return Info;
	}

	void WriteStimulusConfig()
	{
		if (!SpallToolset::bWriteStimulusConfig) { return; }
		USpallSettings* Settings = GetMutableDefault<USpallSettings>();
		const FProperty* List = USpallSettings::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(USpallSettings, ProjectStimuli));
		Settings->UpdateSinglePropertyInConfigFile(List, Settings->GetDefaultConfigFilename());
	}

	UWorld* EditorWorld()
	{
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!World) { Raise(TEXT("There is no editor level.")); }
		return World;
	}

	void AddIssue(TArray<FSpallIssue>& Out, UObject* Subject, bool bError, const FText& Message, UMaterialInterface* Fixable = nullptr)
	{
		FSpallIssue& Issue = Out.AddDefaulted_GetRef();
		Issue.Subject = Subject;
		Issue.bError = bError;
		Issue.Message = Message.ToString();
		Issue.FixableMaterial = Fixable;
	}

	void AddInstancedUsage(TArray<FSpallIssue>& Out, UObject* Subject, const TArray<FSpallInstancedMaterial>& Missing)
	{
		for (const TPair<UMaterialInterface*, TArray<FSpallInstancedMaterial>>& G : SpallMaterialRules::GroupByMaterial(Missing))
		{
			AddIssue(Out, Subject, true, SpallMaterialRules::Describe(G.Key, G.Value), G.Value[0].bCanFix ? G.Key : nullptr);
		}
	}
}

// ---- Materials -----------------------------------------------------------------------------------------------------

TArray<USpallMaterial*> USpallToolset::ListMaterials()
{
	return AllAssets<USpallMaterial>();
}

TArray<FSpallTemplateInfo> USpallToolset::ListTemplates()
{
	TArray<FSpallTemplateInfo> Out;
	auto Add = [&Out](UObject* Asset, const TCHAR* Kind) { Out.Add({Asset, Kind, SpallAuthoring::DescriptionOf(Asset).ToString()}); };
	for (USpallMaterial* M : SpallAuthoring::MaterialTemplates()) { Add(M, TEXT("Material")); }
	for (USpallPanelPreset* P : SpallAuthoring::PresetTemplates()) { Add(P, TEXT("Preset")); }
	for (USpallCutter* C : SpallAuthoring::CutterTemplates()) { Add(C, TEXT("Cutter")); }
	return Out;
}

USpallMaterial* USpallToolset::CreateMaterial(const FString& AssetPath, USpallMaterial* Template)
{
	FName Name;
	UPackage* Package = NewAssetPackage(AssetPath, Name);
	if (!Package) { return nullptr; }
	USpallMaterial* Material = SpallAuthoring::NewMaterial(Package, Name, NewAssetFlags, Template);
	Announce(Material);
	return Material;
}

FSpallResponse USpallToolset::GetResponse(USpallMaterial* Material, const FString& Stimulus)
{
	ESpallStimulus S;
	if (!Material) { Raise(TEXT("Material is null.")); return {}; }
	if (!FindStimulus(Stimulus, S)) { return {}; }
	return Material->Response(S);
}

void USpallToolset::SetResponse(USpallMaterial* Material, const FString& Stimulus, const FSpallResponse& Response)
{
	ESpallStimulus S;
	if (!Material) { Raise(TEXT("Material is null.")); return; }
	if (!FindStimulus(Stimulus, S)) { return; }
	const FScopedTransaction Transaction(LOCTEXT("SetResponse", "Spall: set a response"));
	Material->Modify();
	if (const FSpallStimulusDef* Def = SpallStimuli::Project(S))
	{
		FSpallProjectResponse* Row = Material->ProjectResponses.FindByPredicate([Def](const FSpallProjectResponse& R) { return R.Stimulus == Def->Name; });
		if (!Row) { Row = &Material->ProjectResponses.AddDefaulted_GetRef(); Row->Stimulus = Def->Name; }
		Row->Response = Response;
	}
	else
	{
		if (!Material->Responses.IsValidIndex(int32(S))) { Raise(FString::Printf(TEXT("%s has %d response rows; it needs one per built-in stimulus."), *Material->GetName(), Material->Responses.Num())); return; }
		Material->Responses[int32(S)] = Response;
	}
	Material->NameRows();
	Material->PostEditChange();
	Material->MarkPackageDirty();
}

void USpallToolset::ClearResponse(USpallMaterial* Material, const FString& Stimulus)
{
	ESpallStimulus S;
	if (!Material) { Raise(TEXT("Material is null.")); return; }
	if (!FindStimulus(Stimulus, S)) { return; }
	const FSpallStimulusDef* Def = SpallStimuli::Project(S);
	if (!Def) { Raise(FString::Printf(TEXT("%s is a built-in stimulus: every material keeps its row; set it instead."), *Stimulus)); return; }
	const int32 Index = Material->ProjectResponses.IndexOfByPredicate([Def](const FSpallProjectResponse& R) { return R.Stimulus == Def->Name; });
	if (Index == INDEX_NONE) { Raise(FString::Printf(TEXT("%s has no row of its own for %s."), *Material->GetName(), *Stimulus)); return; }
	const FScopedTransaction Transaction(LOCTEXT("ClearResponse", "Spall: clear a response"));
	Material->Modify();
	Material->ProjectResponses.RemoveAt(Index);
	Material->PostEditChange();
	Material->MarkPackageDirty();
}

TArray<FVector2D> USpallToolset::GetCutOutline(USpallMaterial* Material, const FString& Stimulus, int32 HitSize, int32 Direction)
{
	ESpallStimulus S;
	if (!Material) { Raise(TEXT("Material is null.")); return {}; }
	if (!FindStimulus(Stimulus, S) || !ByteInRange(HitSize, TEXT("HitSize")) || !ByteInRange(Direction, TEXT("Direction"))) { return {}; }
	const FSpallResponse& R = Material->Response(S);
	if (R.Kind != ESpallResponseKind::Cut)
	{
		Raise(FString::Printf(TEXT("%s's response to %s does not cut (Kind %s)."), *Material->GetName(), *Stimulus,
			*StaticEnum<ESpallResponseKind>()->GetNameStringByValue(int64(R.Kind))));
		return {};
	}
	bool bJagged = false;
	const TSharedPtr<const TArray<Spall::Geo::FPoint>> Outline = SpallCuts::Outline(R, bJagged);
	const Spall::Geo::FPolygon Cut = Spall::Geo::MakeCutter(SpallCuts::PointRequest(R, Outline, bJagged, {0, 0}, uint8(HitSize), uint8(Direction), 1));
	TArray<FVector2D> Out;
	for (const Spall::Geo::FPoint& P : Cut.Outer.Pts) { Out.Add(FVector2D(P.X, P.Y) / double(Spall::Geo::UnitsPerCm)); }
	return Out;
}

// ---- Panel presets -------------------------------------------------------------------------------------------------

TArray<USpallPanelPreset*> USpallToolset::ListPresets()
{
	return AllAssets<USpallPanelPreset>();
}

USpallPanelPreset* USpallToolset::CreatePreset(const FString& AssetPath, const TArray<FSpallLayerDef>& Layers)
{
	FName Name;
	UPackage* Package = NewAssetPackage(AssetPath, Name);
	if (!Package) { return nullptr; }
	USpallPanelPreset* Preset = SpallAuthoring::NewPreset(Package, Name, NewAssetFlags, nullptr);
	Preset->Layers = Layers;
	Announce(Preset);
	return Preset;
}

TArray<FSpallLayerDef> USpallToolset::GetLayers(USpallPanelPreset* Preset)
{
	if (!Preset) { Raise(TEXT("Preset is null.")); return {}; }
	return Preset->Layers;
}

void USpallToolset::SetLayers(USpallPanelPreset* Preset, const TArray<FSpallLayerDef>& Layers)
{
	if (!Preset) { Raise(TEXT("Preset is null.")); return; }
	const FScopedTransaction Transaction(LOCTEXT("SetLayers", "Spall: set a preset's layers"));
	Preset->Modify();
	Preset->Layers = Layers;
	Preset->PostEditChange();
	Preset->MarkPackageDirty();
	if (UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr)
	{
		for (TActorIterator<ASpallPanel> It(World); It; ++It) { if (It->Preset == Preset) { It->Rebuild(); } }
	}
}

// ---- Cutters -------------------------------------------------------------------------------------------------------

TArray<USpallCutter*> USpallToolset::ListCutters()
{
	return AllAssets<USpallCutter>();
}

USpallCutter* USpallToolset::CreateCutter(const FString& AssetPath, const TArray<FIntPoint>& Points, bool bJagged)
{
	TArray<Spall::Geo::FPoint> Geo;
	for (const FIntPoint& P : Points) { Geo.Add(Spall::Geo::FPoint{P.X, P.Y}); }
	const TArray<FString> Problems = Spall::Geo::CustomProblems(Geo, bJagged);
	if (Problems.Num() > 0) { Raise(FString::Printf(TEXT("The outline is not usable: %s"), *FString::Join(Problems, TEXT(" ")))); return nullptr; }
	FName Name;
	UPackage* Package = NewAssetPackage(AssetPath, Name);
	if (!Package) { return nullptr; }
	USpallCutter* Cutter = NewObject<USpallCutter>(Package, Name, NewAssetFlags);
	Cutter->Points = Points;
	Cutter->bJagged = bJagged;
	Announce(Cutter);
	return Cutter;
}

// ---- Stimuli -------------------------------------------------------------------------------------------------------

TArray<FSpallStimulusInfo> USpallToolset::ListStimuli()
{
	TArray<FSpallStimulusInfo> Out;
	for (int32 v = 0; v < SpallStimuli::Num(); ++v) { Out.Add(Describe(ESpallStimulus(v))); }
	return Out;
}

FSpallStimulusInfo USpallToolset::AddStimulus(const FString& Name, const FString& LikeBuiltIn, bool bClientMayReport)
{
	ESpallStimulus Existing, Like;
	if (Name.IsEmpty()) { Raise(TEXT("A stimulus needs a name.")); return {}; }
	if (SpallStimuli::Find(FName(*Name), Existing)) { Raise(FString::Printf(TEXT("%s is already a stimulus."), *Name)); return {}; }
	if (LikeBuiltIn.IsEmpty() || !SpallStimuli::Find(FName(*LikeBuiltIn), Like) || SpallStimuli::IsProject(Like))
	{
		Raise(FString::Printf(TEXT("LikeBuiltIn '%s' is not a built-in stimulus (Low, Medium, High, Full, Melee, ExplosionSmall, ExplosionLarge, HardBreach)."), *LikeBuiltIn));
		return {};
	}
	USpallSettings* Settings = GetMutableDefault<USpallSettings>();
	if (Settings->ProjectStimuli.Num() >= SpallStimuli::MaxProject)
	{
		Raise(FString::Printf(TEXT("The project already has %d stimuli, the most the wire format can carry."), SpallStimuli::MaxProject));
		return {};
	}
	FSpallStimulusDef Def;
	Def.Name = FName(*Name);
	Def.LikeBuiltIn = Like;
	Def.bClientMayReport = bClientMayReport;
	Settings->ProjectStimuli.Add(Def);
	const TArray<FText> Problems = SpallStimuli::Problems();
	if (Problems.Num() > 0)
	{
		Settings->ProjectStimuli.Pop();
		Raise(Problems[0].ToString());
		return {};
	}
	WriteStimulusConfig();
	return Describe(ESpallStimulus(SpallStimuli::NumBuiltIn + Settings->ProjectStimuli.Num() - 1));
}

void USpallToolset::RemoveStimulus(const FString& Name)
{
	ESpallStimulus S;
	if (!FindStimulus(Name, S)) { return; }
	if (!SpallStimuli::IsProject(S)) { Raise(FString::Printf(TEXT("%s is a built-in stimulus and cannot be removed."), *Name)); return; }
	GetMutableDefault<USpallSettings>()->ProjectStimuli.RemoveAt(int32(S) - SpallStimuli::NumBuiltIn);
	WriteStimulusConfig();
}

// ---- Panels --------------------------------------------------------------------------------------------------------

TArray<ASpallPanel*> USpallToolset::ListPanels()
{
	TArray<ASpallPanel*> Out;
	UWorld* World = EditorWorld();
	if (!World) { return Out; }
	for (TActorIterator<ASpallPanel> It(World); It; ++It) { Out.Add(*It); }
	return Out;
}

ASpallPanel* USpallToolset::PlacePanel(USpallPanelPreset* Preset, const FTransform& Transform, float WidthCm, float HeightCm)
{
	if (!Preset) { Raise(TEXT("Preset is null.")); return nullptr; }
	if (WidthCm < 1.f || HeightCm < 1.f) { Raise(FString::Printf(TEXT("A panel needs a width and height of at least 1 cm (got %g x %g)."), WidthCm, HeightCm)); return nullptr; }
	UWorld* World = EditorWorld();
	if (!World) { return nullptr; }
	const FScopedTransaction Transaction(LOCTEXT("PlacePanel", "Spall: place a panel"));
	World->GetCurrentLevel()->Modify();
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transactional;
	Params.bDeferConstruction = true;
	ASpallPanel* Panel = World->SpawnActor<ASpallPanel>(ASpallPanel::StaticClass(), Transform, Params);
	if (!Panel) { Raise(TEXT("The editor level would not take a panel.")); return nullptr; }
	Panel->WidthCm = WidthCm;
	Panel->HeightCm = HeightCm;
	Panel->Preset = Preset;
	Panel->FinishSpawning(Transform);
	World->MarkPackageDirty();
	return Panel;
}

void USpallToolset::Shoot(ASpallPanel* Panel, const FString& Stimulus, FVector2D PointCm, int32 HitSize, int32 Direction, bool bFromBack)
{
	ESpallStimulus S;
	if (!Panel) { Raise(TEXT("Panel is null.")); return; }
	if (!FindStimulus(Stimulus, S) || !ByteInRange(HitSize, TEXT("HitSize")) || !ByteInRange(Direction, TEXT("Direction"))) { return; }
	if (PointCm.X < 0.0 || PointCm.Y < 0.0 || PointCm.X > Panel->WidthCm || PointCm.Y > Panel->HeightCm)
	{
		Raise(FString::Printf(TEXT("(%g, %g) cm is off the panel (%g x %g cm)."), PointCm.X, PointCm.Y, Panel->WidthCm, Panel->HeightCm));
		return;
	}
	FSpallEvent E;
	E.PanelId = Panel->PanelId;
	E.Type = ESpallEventType::Point;
	E.Stimulus = S;
	E.Pos = FIntPoint(FMath::RoundToInt(PointCm.X * 2.0), FMath::RoundToInt(PointCm.Y * 2.0));  // 0.5 cm steps
	E.Size = uint8(HitSize);
	E.Dir = uint8(Direction);
	E.Flags = bFromBack ? 1 : 0;
	Panel->ApplyPreviewEvent(E, LOCTEXT("Shoot", "Spall: preview hit"));
}

void USpallToolset::Blast(ASpallPanel* Panel, FVector2D CentreCm, float StandoffCm, float RadiusCm, const FString& Stimulus)
{
	ESpallStimulus S;
	if (!Panel) { Raise(TEXT("Panel is null.")); return; }
	if (!FindStimulus(Stimulus, S)) { return; }
	if (RadiusCm <= 0.f) { Raise(FString::Printf(TEXT("A blast needs a radius above 0 (got %g)."), RadiusCm)); return; }
	const FIntPoint UV(FMath::RoundToInt(CentreCm.X * 2.0), FMath::RoundToInt(CentreCm.Y * 2.0));
	const FVector Origin = Panel->PanelUVToWorld(UV, 0.f) + Panel->PanelNormal() * double(StandoffCm);
	FSpallEvent E;
	if (!USpallGameplayLibrary::ResolveExplosion(*Panel, Origin, RadiusCm, S, E))
	{
		Raise(FString::Printf(TEXT("A %g cm blast %g cm in front of (%g, %g) cm does not reach the panel."), RadiusCm, StandoffCm, CentreCm.X, CentreCm.Y));
		return;
	}
	Panel->ApplyPreviewEvent(E, LOCTEXT("Blast", "Spall: preview blast"));
}

void USpallToolset::ResetPanel(ASpallPanel* Panel)
{
	if (!Panel) { Raise(TEXT("Panel is null.")); return; }
	Panel->ResetPreview();
}

FSpallPanelInfo USpallToolset::GetPanelInfo(ASpallPanel* Panel)
{
	FSpallPanelInfo Info;
	if (!Panel) { Raise(TEXT("Panel is null.")); return Info; }
	Info.PanelId = Panel->PanelId;
	Info.Preset = Panel->Preset;
	Info.WidthCm = Panel->WidthCm;
	Info.HeightCm = Panel->HeightCm;
	Info.StateHash = FString::Printf(TEXT("%016llx"), Panel->GetStateHash());
	for (int32 s = 0; s < Panel->NumSheetLayers(); ++s)
	{
		const Spall::Geo::FLayerState& State = Panel->GetSheetState(s);
		FSpallSheetInfo& Sheet = Info.Sheets.AddDefaulted_GetRef();
		Sheet.LayerIndex = Panel->GetSheetLayerIndex(s);
		Sheet.Material = Panel->GetLayerMaterial(Sheet.LayerIndex);
		Sheet.AreaCm2 = double(Spall::Geo::Area(State)) / 1e4;
		Sheet.PristineAreaCm2 = double(Spall::Geo::Area(Panel->GetSheetPristine(s))) / 1e4;
		Sheet.Pieces = State.Components.Num();
		for (const Spall::Geo::FPolygon& P : State.Components) { Sheet.Holes += P.Holes.Num(); }
		Sheet.Vertices = Spall::Geo::VertexCount(State);
	}
	Info.NumMembers = Panel->NumMembers();
	for (int32 m = 0; m < Info.NumMembers; ++m) { if (Panel->IsMemberBroken(m)) { Info.BrokenMembers.Add(m); } }
	Info.PreviewEvents = Panel->EditorPreviewEvents.Num();
	return Info;
}

// ---- Checks --------------------------------------------------------------------------------------------------------

TArray<FSpallIssue> USpallToolset::CheckPanels(const TArray<ASpallPanel*>& Panels)
{
	TArray<FSpallIssue> Out;
	for (int32 i = 0; i < Panels.Num(); ++i)
	{
		if (!Panels[i]) { Raise(FString::Printf(TEXT("Panels[%d] is null."), i)); return {}; }
		for (const ASpallPanel::FProblem& P : Panels[i]->FindProblems()) { AddIssue(Out, Panels[i], P.bError, P.Text, P.FixUsage.Get()); }
	}
	return Out;
}

TArray<FSpallIssue> USpallToolset::CheckAssets(const TArray<UObject*>& Assets)
{
	TArray<FSpallIssue> Out;
	for (int32 i = 0; i < Assets.Num(); ++i)
	{
		UObject* Asset = Assets[i];
		if (!Asset) { Raise(FString::Printf(TEXT("Assets[%d] is null."), i)); return {}; }
		if (USpallMaterial* Material = Cast<USpallMaterial>(Asset))
		{
			for (const FText& T : Material->Problems()) { AddIssue(Out, Asset, true, T); }
			for (const FText& T : Material->Warnings()) { AddIssue(Out, Asset, false, T); }
			AddInstancedUsage(Out, Asset, SpallMaterialRules::MissingInstancedUsage(*Material));
		}
		else if (USpallPanelPreset* Preset = Cast<USpallPanelPreset>(Asset))
		{
			for (const FText& T : Preset->Problems()) { AddIssue(Out, Asset, true, T); }
			for (const FText& T : Preset->Warnings()) { AddIssue(Out, Asset, false, T); }
			AddInstancedUsage(Out, Asset, SpallMaterialRules::MissingInstancedUsage(*Preset));
		}
		else if (USpallCutter* Cutter = Cast<USpallCutter>(Asset))
		{
			for (const FText& T : Cutter->Problems()) { AddIssue(Out, Asset, true, T); }
		}
		else
		{
			FDataValidationContext Context;
			Asset->IsDataValid(Context);
			for (const FDataValidationContext::FIssue& Issue : Context.GetIssues())
			{
				if (Issue.Severity == EMessageSeverity::Error || Issue.Severity == EMessageSeverity::Warning)
				{
					AddIssue(Out, Asset, Issue.Severity == EMessageSeverity::Error, Issue.Message);
				}
			}
		}
	}
	return Out;
}

void USpallToolset::FixRenderMaterial(UMaterialInterface* Material)
{
	if (!Material) { Raise(TEXT("Material is null.")); return; }
	FText Why;
	if (!SpallMaterialRules::FixInstancedUsage(Material, &Why)) { Raise(Why.ToString()); }
}

#undef LOCTEXT_NAMESPACE
