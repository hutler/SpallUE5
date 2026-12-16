#include "SpallStimuli.h"

#include "SpallLog.h"
#include "SpallSettings.h"

#define LOCTEXT_NAMESPACE "SpallStimuli"

TArray<FName> USpallSettings::GetProjectStimulusNames()
{
	TArray<FName> Out;
	for (const FSpallStimulusDef& Def : GetDefault<USpallSettings>()->ProjectStimuli)
	{
		if (!Def.Name.IsNone()) { Out.Add(Def.Name); }
	}
	return Out;
}

#if WITH_EDITOR
void USpallSettings::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	Super::PostEditChangeProperty(Event);
	for (const FText& Problem : SpallStimuli::Problems())
	{
		UE_LOG(LogSpall, Warning, TEXT("Spall settings, stimuli: %s"), *Problem.ToString());
	}
}
#endif

namespace
{
	const TArray<FSpallStimulusDef>& List() { return GetDefault<USpallSettings>()->ProjectStimuli; }

	FName BuiltInName(ESpallStimulus Stimulus)
	{
		static const UEnum* Enum = StaticEnum<ESpallStimulus>();
		return FName(Enum->GetNameStringByValue(int64(Stimulus)));
	}
}

int32 SpallStimuli::Num()
{
	return NumBuiltIn + FMath::Min(List().Num(), MaxProject);
}

bool SpallStimuli::IsKnown(ESpallStimulus Stimulus)
{
	return int32(Stimulus) < Num();
}

const FSpallStimulusDef* SpallStimuli::Project(ESpallStimulus Stimulus)
{
	const int32 Index = int32(Stimulus) - NumBuiltIn;
	return Index >= 0 && Index < FMath::Min(List().Num(), MaxProject) ? &List()[Index] : nullptr;
}

ESpallStimulus SpallStimuli::BuiltInFor(ESpallStimulus Stimulus)
{
	if (!IsProject(Stimulus)) { return Stimulus; }
	const FSpallStimulusDef* Def = Project(Stimulus);
	return Def && !IsProject(Def->LikeBuiltIn) ? Def->LikeBuiltIn : ESpallStimulus::Medium;
}

bool SpallStimuli::IsServerOnly(ESpallStimulus Stimulus)
{
	switch (Stimulus)
	{
	case ESpallStimulus::Melee:
	case ESpallStimulus::ExplosionSmall:
	case ESpallStimulus::ExplosionLarge:
	case ESpallStimulus::HardBreach:
		return true;
	default:
		break;
	}
	const FSpallStimulusDef* Def = Project(Stimulus);
	return IsProject(Stimulus) && (!Def || !Def->bClientMayReport);
}

FName SpallStimuli::Name(ESpallStimulus Stimulus)
{
	if (!IsProject(Stimulus)) { return BuiltInName(Stimulus); }
	const FSpallStimulusDef* Def = Project(Stimulus);
	return Def ? Def->Name : NAME_None;
}

bool SpallStimuli::Find(FName InName, ESpallStimulus& Out)
{
	for (int32 i = 0; i < Num(); ++i)
	{
		if (Name(ESpallStimulus(i)) == InName) { Out = ESpallStimulus(i); return true; }
	}
	return false;
}

uint32 SpallStimuli::ListHash()
{
	uint32 Hash = 0x53504c31;  // "SPL1": an empty list hashes to this, never to 0
	for (int32 i = 0; i < FMath::Min(List().Num(), MaxProject); ++i)
	{
		const FSpallStimulusDef& Def = List()[i];
		Hash = HashCombineFast(Hash, GetTypeHash(Def.Name.ToString().ToLower()));
		Hash = HashCombineFast(Hash, uint32(Def.LikeBuiltIn) | (Def.bClientMayReport ? 0x100u : 0u));
	}
	return Hash == 0 ? 1 : Hash;
}

TArray<FText> SpallStimuli::Problems()
{
	TArray<FText> Out;
	if (List().Num() > MaxProject)
	{
		Out.Add(FText::Format(LOCTEXT("TooMany", "{0} project stimuli; at most {1} fit (the ones after it are ignored)."), List().Num(), MaxProject));
	}
	TSet<FName> Seen;
	for (int32 i = 0; i < List().Num(); ++i)
	{
		const FSpallStimulusDef& Def = List()[i];
		const FText Which = FText::Format(LOCTEXT("Which", "Project stimulus {0}"), i);
		auto Empty = [](const TSoftObjectPtr<USoundBase>& Sound) { return Sound.IsNull(); };
		if (Def.HitSounds.ContainsByPredicate(Empty) || Def.BreakSounds.ContainsByPredicate(Empty))
		{
			Out.Add(FText::Format(LOCTEXT("EmptySound", "{0}: a sound slot is empty."), Which));
		}
		if (Def.Name.IsNone())
		{
			Out.Add(FText::Format(LOCTEXT("NoName", "{0} has no name."), Which));
			continue;
		}
		bool bBuiltIn = false;
		for (int32 b = 0; b < NumBuiltIn; ++b) { bBuiltIn |= BuiltInName(ESpallStimulus(b)) == Def.Name; }
		if (bBuiltIn) { Out.Add(FText::Format(LOCTEXT("BuiltInName", "{0} is named {1}, a built-in's name."), Which, FText::FromName(Def.Name))); }
		bool bAlreadyInSet = false;
		Seen.Add(Def.Name, &bAlreadyInSet);
		if (bAlreadyInSet) { Out.Add(FText::Format(LOCTEXT("Repeated", "{0}: the name {1} is used twice."), Which, FText::FromName(Def.Name))); }
		if (IsProject(Def.LikeBuiltIn))
		{
			Out.Add(FText::Format(LOCTEXT("LikeProject", "{0} ({1}) must be like a built-in stimulus, not another project one."), Which, FText::FromName(Def.Name)));
		}
	}
	return Out;
}

#undef LOCTEXT_NAMESPACE
