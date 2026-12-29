#pragma once

#include "Components/Widget.h"

#include "AcPreWorldTownMarker.generated.h"

class UTexture2D;

/** How a start town's marker stands out on the map. */
struct FAcPreWorldTownMarkerLook
{
	bool bChosen = false;
	bool bHovered = false;
	/** The keyboard or the pad is on it. */
	bool bFocused = false;

	bool operator==(const FAcPreWorldTownMarkerLook&) const = default;
};

/**
 * A start town's marker (#10180), the content of its button: the in-game Map's painted town, larger under the pointer;
 * the chosen one on a gold medal.
 */
UCLASS(NotBlueprintable, HideDropdown)
class UAcPreWorldTownMarker final : public UWidget
{
	GENERATED_BODY()

public:
	void SetChosen(bool bChosen) { bIsChosen = bChosen; }
	/** The focus shows for the keyboard and the pad, not for a pointer that clicked. */
	void SetPointerLeads(bool bLeads) { bPointerLeads = bLeads; }
	/** As its button is now. */
	FAcPreWorldTownMarkerLook GetLook() const;

protected:
	TSharedRef<SWidget> RebuildWidget() override;

private:
	bool bIsChosen = false;
	bool bPointerLeads = true;
	/** The Map's painted symbols (AcMapAtlas::FArt). */
	UPROPERTY(Transient) TArray<TObjectPtr<UTexture2D>> Art;

	friend class SAcPreWorldTownMarker;
};
