#include "SpallLog.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogSpall);

class FSpallModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// Tools\build.ps1 and the module-load check grep for this line.
		UE_LOG(LogSpall, Log, TEXT("Spall runtime module started"));
	}
};

IMPLEMENT_MODULE(FSpallModule, Spall)
