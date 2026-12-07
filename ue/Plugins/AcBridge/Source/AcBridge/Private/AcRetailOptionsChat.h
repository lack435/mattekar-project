#pragma once

#include "AcCore/AcUiLayoutState.h"
#include "AcRetailOptionRows.h"
#include "Templates/Function.h"

class UAcBridgeSubsystem;

namespace AcOptionsChat
{
	inline constexpr uint32 Page = 0x1000050Cu;
	inline constexpr uint32 List = 0x1000050Du;
	inline constexpr uint32 Apply = 0x100001FCu;
	inline constexpr uint32 Reset = 0x100001FDu;
	inline constexpr uint32 Defaults = 0x100001FEu;
	inline constexpr int32 WindowCount = 5;
	/** The page's chat windows in its order: the main chat, then the floating chats 1-4. */
	inline constexpr uint32 WindowIds[WindowCount] = {0x08u, 0x02u, 0x03u, 0x04u, 0x05u};
	/** The opacity pair a window shows without saved values, and the page's Defaults. */
	inline constexpr float DefaultResting = 0.5f;
	inline constexpr float DefaultActive = 1.0f;
}

/** The Chat page's values (re/wire/ui-options-chat-config.md): each chat window's text-type filter and the opacity pair. */
struct FAcRetailChatOptionValues
{
	uint64 Filters[AcOptionsChat::WindowCount] = {};
	AcCore::FUiChatOpacity Opacity{AcOptionsChat::DefaultResting, AcOptionsChat::DefaultActive};

	bool operator==(const FAcRetailChatOptionValues& Other) const;
	/** The page's view of the player module's options: a window without a saved filter shows what it routes. */
	static FAcRetailChatOptionValues FromGameplayOptions(const AcCore::FPlayerDescriptionGameplayOptions* Options);
};

/** Where the Chat page's edits go: the native session's player module, through UAcRetailUiDomain. */
struct FAcRetailChatOptionsStore
{
	TFunction<bool(uint32 WindowId, uint64 Mask)> SetFilter;
	TFunction<bool(float Resting, float Active)> SetOpacity;
	TFunction<bool()> Save;
	TFunction<bool()> Reset;
};

/**
 * #5954: the Options window's Chat page. A flag or slider edit is written to the module at once, as retail's page writes
 * it; the session keeps it a preview until Apply, so a module save cannot carry it. Reset and leaving the page restore
 * the values from the last Apply. With the retail client the page shows the client's published values, ghosted.
 */
class FAcRetailOptionsChat final
{
public:
	void Tick(UAcBridgeSubsystem& Subsystem);
	/** This frame's session values. With a store the page edits them; without one it shows them read-only. */
	void Observe(const FAcRetailChatOptionValues& Values, FAcRetailChatOptionsStore InStore, double Now);
	void Sync(IAcOriginalViewRetailWindow& Window);
	void HandleButton(uint32 ElementId);
	void ToggleFilter(int32 WindowIndex, uint64 RowBits, bool bOn);
	void EditOpacity(bool bActive, float Value, EAcRetailOptionEdit Edit);
	void Leave();
	void ReleaseRows();
	void ClearSession();
	FAcRetailOptionRows& GetRows() { return *Rows; }
	const FAcRetailChatOptionValues& GetValues() const { return Current; }

private:
	void BuildRows(const IAcOriginalViewRetailWindow& Window);
	void Revert();
	void ExpectEcho();
	bool CanEdit() const;

	TSharedRef<FAcRetailOptionRows> Rows = MakeShared<FAcRetailOptionRows>();
	FAcRetailChatOptionsStore Store;
	FAcRetailChatOptionValues Current;
	FAcRetailChatOptionValues Baseline;
	/** What the page last wrote, until the session's copy shows it (or a second passes). */
	TOptional<FAcRetailChatOptionValues> Expected;
	double ExpectedUntil = 0.0;
	double LastObserved = 0.0;
	bool bHasSession = false;
	bool bRowsBuilt = false;
};
