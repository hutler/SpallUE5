#pragma once

#include "Engine/World.h"
#include "GameFramework/Actor.h"

#if WITH_EDITOR
#include "Editor.h"
#include "Engine/Selection.h"
#endif

namespace DABPrivate
{
	inline void DestroyManagedActor(AActor* Actor)
	{
#if WITH_EDITOR
		UWorld* World = Actor->GetWorld();
		// Release the selection while the actor is valid. A later SelectNone would
		// otherwise try to deselect an actor already marked for destruction.
		if (GEditor && !World->IsGameWorld() && Actor->IsSelected())
		{
			GEditor->GetSelectedActors()->Modify();
			GEditor->SelectActor(Actor, false, true, true);
		}
		World->EditorDestroyActor(Actor, true);
#else
		Actor->Destroy();
#endif
	}
}
