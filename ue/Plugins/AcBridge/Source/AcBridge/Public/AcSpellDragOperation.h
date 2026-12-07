#pragma once

#include "AcCursorLeasedDragOperation.h"
#include "AcSpellDragOperation.generated.h"

/** Where a spell drag started: a learned spell's row in the Magic window, or a slot of the action bar. */
UENUM()
enum class EAcSpellDragSource : uint8
{
	Spellbook,
	ActionBar,
};

/**
 * One spell dragged onto, along, or off the action bar (ADR 0035 P1, #2191). It carries what the drop
 * needs and nothing that points into a model: the spell, its art, and, for a drag from the bar, the tab
 * and slot it came from. bDropHandled is set by whatever drop target took it, so the source slot's
 * cancellation removes the spell only for a release that nothing took.
 */
UCLASS()
class ACBRIDGE_API UAcSpellDragOperation final : public UAcCursorLeasedDragOperation
{
	GENERATED_BODY()

public:
	int64 SpellId = 0;
	int64 IconId = 0;
	int32 IconPowerLevel = 0;
	FString Name;
	EAcSpellDragSource Source = EAcSpellDragSource::Spellbook;
	/** ActionBar only: the tab and slot it was picked up from. */
	int32 SourceTab = INDEX_NONE;
	int32 SourceIndex = INDEX_NONE;
	bool bDropHandled = false;
};
