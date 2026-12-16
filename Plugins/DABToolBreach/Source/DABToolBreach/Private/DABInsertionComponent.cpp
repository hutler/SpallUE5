#include "DABInsertionComponent.h"

#include "DABWall.h"

UDABInsertionComponent::UDABInsertionComponent()
{
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetGenerateOverlapEvents(false);
	SetCanEverAffectNavigation(false);
	bHiddenInGame = true;
	bIsEditorOnly = true;
	ShapeColor = FColor(255, 196, 0);
	LineThickness = 1.5f;
	// Not SetBoxExtent: that builds a body setup with NewObject, which is fatal inside a constructor
	// ("NewObject with empty name can't be used to create default subobjects"). The wall sizes it later.
	BoxExtent = FVector(45.0, 11.0, 105.0);
}

#if WITH_EDITOR
void UDABInsertionComponent::PostEditComponentMove(bool bFinished)
{
	Super::PostEditComponentMove(bFinished);
	if (ADABWall* Wall = Cast<ADABWall>(GetOwner()))
	{
		Wall->OnInsertionHandleMoved(GetRelativeLocation());
	}
}
#endif
