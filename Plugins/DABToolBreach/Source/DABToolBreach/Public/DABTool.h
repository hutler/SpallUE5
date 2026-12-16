#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

DABTOOLBREACH_API DECLARE_LOG_CATEGORY_EXTERN(LogDABTool, Log, All);

class FDABToolModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};
