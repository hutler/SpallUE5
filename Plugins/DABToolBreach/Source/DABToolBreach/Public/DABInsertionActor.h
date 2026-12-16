#pragma once

#include "CoreMinimal.h"
#include "DABTypes.h"
#include "UObject/Interface.h"

#include "DABInsertionActor.generated.h"

UINTERFACE(BlueprintType, MinimalAPI, meta = (DisplayName = "DAB Insertion Actor"))
class UDABInsertionActor : public UInterface
{
	GENERATED_BODY()
};

/**
 * Implement on a door or window actor (C++ or Blueprint) that an insertion preset spawns. The wall places
 * the actor at the opening's bottom centre, X out of the Outer face, and calls DAB_Configure after it spawns
 * and after every rebuild. Actors without this interface are still spawned and placed; they just get no calls.
 */
class DABTOOLBREACH_API IDABInsertionActor
{
	GENERATED_BODY()

public:
	/** The opening changed (or the actor was just spawned): fit yourself to it. */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "DAB")
	void DAB_Configure(const FDABOpeningInfo& Info);

	/**
	 * Used when the preset has "Opening Size From Actor": return true and set Width and Height (cm) to decide
	 * the hole's size yourself, for example a door Blueprint with a fixed frame. Return false to use the wall's.
	 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "DAB")
	bool DAB_GetDesiredOpening(float& Width, float& Height) const;

	virtual void DAB_Configure_Implementation(const FDABOpeningInfo& Info) {}
	virtual bool DAB_GetDesiredOpening_Implementation(float& Width, float& Height) const { return false; }
};

/**
 * Call the interface on any actor, in any world. Use these, not Execute_*: in an editor world
 * AActor::ProcessEvent silently skips events unless editor script execution is allowed, so a plain
 * Execute_DAB_Configure does nothing there - for C++ and Blueprint doors alike (found in M2 by a test).
 */
namespace DABInsertionCalls
{
	/** False when the actor is null or does not implement the interface. */
	DABTOOLBREACH_API bool Configure(AActor* Actor, const FDABOpeningInfo& Info);

	/** False when the actor does not implement the interface or does not want to decide the size. */
	DABTOOLBREACH_API bool GetDesiredOpening(AActor* Actor, float& OutWidth, float& OutHeight);
}
