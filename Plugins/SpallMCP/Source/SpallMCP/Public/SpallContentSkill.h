#pragma once

// The agent skill an LLM loads before making Spall content (tasks/optimization_plan.md B6). Its instructions are the
// plugin's Docs/SpallContentSkill.md, the same file the manual's toolset chapter is built from (B12), so the two cannot
// drift apart.

#include "CoreMinimal.h"
#include "ToolsetRegistry/AgentSkill.h"
#include "SpallContentSkill.generated.h"

UCLASS()
class SPALLMCP_API USpallContentSkill : public UAgentSkill
{
	GENERATED_BODY()

public:
	USpallContentSkill();

	/** The instructions file: <SpallMCP plugin>/Docs/SpallContentSkill.md. */
	static FString InstructionsPath();

protected:
	virtual FString GeneratePrompt_Implementation(const FString& InitialInstructions) const override;
};
