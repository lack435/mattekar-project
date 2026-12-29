#pragma once

#include "Components/Widget.h"

#include "AcCharacterCreateViewIcon.generated.h"

/** What a button of the figure's view does, or that a line is there to write on. */
enum class EAcCharacterCreateViewIcon : uint8
{
	TurnLeft,
	TurnRight,
	ZoomIn,
	ZoomOut,
	Reset,
	Write,
};

/**
 * A small drawn icon for a button that turns, zooms or resets the creator's view of its figure (#9476): the content of an
 * Icon-role button, whose foreground it takes, so it is quiet at rest and lifts under the pointer.
 */
UCLASS(NotBlueprintable, HideDropdown)
class UAcCharacterCreateViewIcon final : public UWidget
{
	GENERATED_BODY()

public:
	/** Before it is built. Size in layout units. */
	void Configure(EAcCharacterCreateViewIcon InIcon, float InSize);

protected:
	TSharedRef<SWidget> RebuildWidget() override;

private:
	EAcCharacterCreateViewIcon Icon = EAcCharacterCreateViewIcon::Reset;
	float Size = 22.0f;
};
