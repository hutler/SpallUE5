#include "SpallContentSkill.h"

#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SpallContentSkill)

USpallContentSkill::USpallContentSkill()
{
	Description = TEXT("Make and test Spall destruction content with SpallToolset: materials (how each stimulus cuts a surface), "
		"panel presets, custom hole cutters, project stimuli, and panels shot in the editor. Read it before using SpallToolset.");
}

FString USpallContentSkill::InstructionsPath()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("SpallMCP"));
	return Plugin.IsValid() ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Docs"), TEXT("SpallContentSkill.md")) : FString();
}

FString USpallContentSkill::GeneratePrompt_Implementation(const FString& InitialInstructions) const
{
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *InstructionsPath()))
	{
		Text = FString::Printf(TEXT("SpallContentSkill.md is missing (looked for %s); the SpallMCP plugin's Docs folder holds it."), *InstructionsPath());
	}
	return InitialInstructions.IsEmpty() ? Text : Text + TEXT("\n\n") + InitialInstructions;
}
