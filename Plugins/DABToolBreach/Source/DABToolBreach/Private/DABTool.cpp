#include "DABTool.h"

#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogDABTool);

void FDABToolModule::StartupModule()
{
}

void FDABToolModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FDABToolModule, DABToolBreach)
