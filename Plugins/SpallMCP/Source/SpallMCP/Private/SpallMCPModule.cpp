#include "Modules/ModuleManager.h"
#include "SpallToolset.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

// Registers Spall's toolset with the Toolset Registry, which hands it to the editor's MCP server. The agent skill needs
// no registration: AgentSkillToolset finds every UAgentSkill class.
class FSpallMCPModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UToolsetRegistry::RegisterToolsetClass(USpallToolset::StaticClass());
	}

	virtual void ShutdownModule() override
	{
		if (UObjectInitialized() && UToolsetRegistry::IsAvailable()) { UToolsetRegistry::UnregisterToolsetClass(USpallToolset::StaticClass()); }
	}
};

IMPLEMENT_MODULE(FSpallMCPModule, SpallMCP)
