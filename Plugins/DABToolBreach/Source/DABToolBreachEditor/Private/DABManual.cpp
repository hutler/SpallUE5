#include "DABManual.h"

#include "HAL/PlatformProcess.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogDABManual, Log, All);

namespace DABManual
{
	FString GetManualPath(const FString& TwoLetterLanguage)
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("DABToolBreach"));
		const FString Docs = Plugin.IsValid() ? Plugin->GetBaseDir() / TEXT("Docs") : FString();
		const FString File = TwoLetterLanguage.Equals(TEXT("ru"), ESearchCase::IgnoreCase) ? TEXT("DABTool_Manual_RU.pdf") : TEXT("DABTool_Manual_EN.pdf");
		return FPaths::ConvertRelativePathToFull(Docs / File);
	}

	FString GetManualPathForEditor()
	{
		return GetManualPath(FInternationalization::Get().GetCurrentLanguage()->GetTwoLetterISOLanguageName());
	}

	bool Open()
	{
		const FString Path = GetManualPathForEditor();
		if (!FPaths::FileExists(Path))
		{
			UE_LOG(LogDABManual, Warning, TEXT("The DAB Tool manual is missing: %s (Tools/make_manual.py makes it)."), *Path);
			return false;
		}
		FPlatformProcess::LaunchFileInDefaultExternalApplication(*Path);
		return true;
	}
}
