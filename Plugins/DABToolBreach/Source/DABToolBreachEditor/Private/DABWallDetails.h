#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"

/**
 * Details panel for DAB walls: the project's thickness presets as one-click buttons right under
 * Thickness. Each click sets the value through the property handle, so it is one undo step and applies
 * to every selected wall.
 */
class FDABWallDetails : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
};
