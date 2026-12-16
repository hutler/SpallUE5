#pragma once

#include "CoreMinimal.h"

namespace DABPrivate
{
	/**
	 * True while the editor imports pasted or duplicated actors (T3D). GIsImportingT3D only exists with
	 * editor-only data, so a game build reads false. The Game target build caught the unguarded use.
	 */
	inline bool IsImportingT3D()
	{
#if WITH_EDITORONLY_DATA
		return GIsImportingT3D;
#else
		return false;
#endif
	}

	/** True during an undo or redo. GIsTransacting is editor-only data as well; a game build reads false. */
	inline bool IsTransacting()
	{
#if WITH_EDITORONLY_DATA
		return GIsTransacting;
#else
		return false;
#endif
	}
}
