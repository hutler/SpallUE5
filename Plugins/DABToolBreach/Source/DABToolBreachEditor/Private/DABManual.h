#pragma once

#include "CoreMinimal.h"

/**
 * The user manual: PDFs in the plugin's Docs folder, made by Tools/make_manual.py (English and Russian).
 * The DAB Builder panel's ? button opens the one in the editor's language.
 */
namespace DABManual
{
	/** Full path of the manual for a two-letter language code: Russian for "ru", English for anything else. */
	FString GetManualPath(const FString& TwoLetterLanguage);

	/** The manual in the editor's current language. */
	FString GetManualPathForEditor();

	/** Opens it in the system's PDF viewer. False (and a log line) when the file is missing. */
	bool Open();
}
