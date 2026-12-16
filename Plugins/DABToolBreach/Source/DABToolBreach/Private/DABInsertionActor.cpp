#include "DABInsertionActor.h"

#include "GameFramework/Actor.h"
#include "UObject/Script.h"

namespace DABInsertionCalls
{
	bool Configure(AActor* Actor, const FDABOpeningInfo& Info)
	{
		if (!IsValid(Actor) || !Actor->Implements<UDABInsertionActor>())
		{
			return false;
		}
		FEditorScriptExecutionGuard AllowInEditor;
		IDABInsertionActor::Execute_DAB_Configure(Actor, Info);
		return true;
	}

	bool GetDesiredOpening(AActor* Actor, float& OutWidth, float& OutHeight)
	{
		if (!IsValid(Actor) || !Actor->Implements<UDABInsertionActor>())
		{
			return false;
		}
		FEditorScriptExecutionGuard AllowInEditor;
		return IDABInsertionActor::Execute_DAB_GetDesiredOpening(Actor, OutWidth, OutHeight);
	}
}
