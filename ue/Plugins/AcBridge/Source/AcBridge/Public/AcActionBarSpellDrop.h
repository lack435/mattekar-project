#pragma once

#include "Containers/ArrayView.h"
#include "Internationalization/Text.h"
#include "Kit/AcUiItemSlot.h"
#include "Math/Vector2D.h"

struct FAcUiActionBarState;
class UAcSpellDragOperation;
class UObject;
class UTexture2D;
class UWorld;

/**
 * ADR 0035 P1 (#2191): editing the action bar's spell favorites by drag and drop, the parts that are
 * pure over their arguments. Retail has no in-place replace: a drop inserts before a slot, a spell the
 * tab already holds moves, and a drop past the last slot appends (re/offsets/action-bar.md "Editing
 * favorites"). The bridge makes the edit; UE never changes its own copy of the bar and waits for the
 * next AcActionBar snapshot.
 */

/**
 * What dropping Drag at InsertIndex (0..the tab's spell count; the count appends) of the open tab would
 * do. Accept: the edit would change the bar. Reject: the bar is not the spell bar (or is invalid), the
 * tab is truncated (not every favorite is shown, so an index would be wrong), an edit is under way, or
 * the spell is not learned (Learned 0; 1 learned, -1 unknown, which leaves the bridge to decide).
 * None: no spell drag, or a bar spell dropped back on its own place.
 */
ACBRIDGE_API EAcUiItemSlotDrop AcActionBarSpellDropVerdict(const FAcUiActionBarState& Bar, int32 InsertIndex,
	const UAcSpellDragOperation* Drag, bool bEditPending, int32 Learned);

/**
 * Why the bar refused a drop locally (AcActionBarSpellDropVerdict said Reject, so nothing was sent and
 * no answer will come), for its feedback line: a pending edit, an unlearned spell, a truncated tab, or
 * a bar that is not the spell bar.
 */
ACBRIDGE_API FText AcActionBarSpellDropRefusal(const FAcUiActionBarState& Bar, bool bEditPending, int32 Learned);

/**
 * #2196 (v119): what dropping Drag on tab number Tab (0..7) would do. Retail's drop on a tab's number
 * appends the spell to that tab and leaves the open tab open (re/offsets/action-bar.md "Dropping on a
 * tab number"). Accept: it would append. Reject: not the spell bar, the open tab (a drop on the bar
 * itself places there), a truncated target (its spells are not all known here), a spell the target
 * already holds, an edit under way, or an unlearned spell (Learned 0). None: no spell drag, or no such tab.
 */
ACBRIDGE_API EAcUiItemSlotDrop AcActionBarSpellTabDropVerdict(const FAcUiActionBarState& Bar, int32 Tab,
	const UAcSpellDragOperation* Drag, bool bEditPending, int32 Learned);

/** Why the bar refused a drop on tab number Tab locally (the verdict said Reject; nothing was sent). */
ACBRIDGE_API FText AcActionBarSpellTabDropRefusal(const FAcUiActionBarState& Bar, int32 Tab,
	const UAcSpellDragOperation* Drag, bool bEditPending, int32 Learned);

/**
 * #2196: the line for one answered append to another tab (APPEND_TO_TAB), or for no answer (bTimedOut).
 * Empty when it landed (the tab shows it once opened).
 */
ACBRIDGE_API FText AcActionBarSpellTabDropFeedback(uint32 Result, bool bTimedOut);

/**
 * The bar's feedback line for one answered edit (an AcSpellFavoriteResult), or for no answer at all
 * (bTimedOut). Empty for an edit that worked (the bar itself shows it) or changed nothing.
 */
ACBRIDGE_API FText AcActionBarSpellFeedback(uint32 Result, bool bTimedOut);

/**
 * #2227 (v116): the line for one answered spell-tab switch (SELECT_TAB), or for no answer (bTimedOut).
 * Empty when the tab opened, or was already open (the bar shows it).
 */
ACBRIDGE_API FText AcActionBarSpellTabFeedback(uint32 Result, bool bTimedOut);

/**
 * #2227: the tab a spell-tab key opens from ActiveTab, as retail's tab notices do (next wraps 7 -> 0,
 * previous 0 -> 7; first is 0, last 7). INDEX_NONE for an ActiveTab outside 0..TabCount-1.
 */
enum class EAcSpellTabStep : uint8
{
	Next,
	Previous,
	First,
	Last,
};
ACBRIDGE_API int32 AcActionBarSpellTabTarget(int32 ActiveTab, int32 TabCount, EAcSpellTabStep Step);

/**
 * The one spell-favorite edit in flight (UAcActionBarDomain's): begun with the sequence the writer
 * published, settled by the bridge's ack for that sequence or by the timeout.
 */
struct ACBRIDGE_API FAcSpellFavoriteEditTracker
{
	/** How long an edit waits for the bridge's answer before the bar says it got none. */
	static constexpr double TimeoutSeconds = 2.0;

	bool IsPending() const { return PendingSeq != 0u; }
	uint32 GetPendingSeq() const { return PendingSeq; }

	/** Start tracking Seq (nonzero) at Now; false (nothing changes) while another edit is pending. */
	bool Begin(uint32 Seq, double Now);

	/**
	 * Settle the pending edit: true when it is over, with OutResult the bridge's answer when AckSeq names
	 * it (bAckValid), or bOutTimedOut once TimeoutSeconds have passed without one.
	 */
	bool Settle(bool bAckValid, uint32 AckSeq, uint32 AckResult, double Now, uint32& OutResult, bool& bOutTimedOut);

	void Reset() { PendingSeq = 0u; StartedSeconds = 0.0; }

private:
	uint32 PendingSeq = 0u;
	double StartedSeconds = 0.0;
};

namespace AcSpellDrag
{
	/** The size a spell's drag picture is drawn at: the action bar's icon (the slot's art, inset). */
	inline constexpr float PictureSize = 46.0f;

	/**
	 * A spell drag (the Magic window's row, an action-bar slot): the operation, outered to Outer, with
	 * the spell's composed art (AcSpellIconArt, #2334; no picture while its icon is not resident) as its
	 * picture, mostly up-left of the pointer as an item drag's picture is, and the drag's cursor lease
	 * begun when World has the cursor subsystem.
	 */
	ACBRIDGE_API UAcSpellDragOperation* MakeOperation(UObject& Outer, const UWorld* World, int64 SpellId,
		int64 IconId, int32 IconPowerLevel, const FString& Name, const struct FAcUiItemArt& Art);
}
