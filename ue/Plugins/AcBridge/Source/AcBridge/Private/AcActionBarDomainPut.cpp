#include "AcActionBarDomain.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativePlayerState.h"
#include "AcNativePlayerState.h"
#include "AcSpellBarCells.h"
#include "AcSpellBarWindows.h"
#include "AcUiModel.h"

// #9506: a spell put on one of a spell tab's keys, as a gamepad does by pressing the buttons that cast it later. The
// spell there gives way and every other one stays on its key, where a mouse's drop inserts and moves the rest along as
// retail's does. The native session's bars hold in every combat stance, so this needs none.

int32 UAcActionBarDomain::GetKeyedTab() const
{
	const FAcUiActionBarState* Bar = GetActionBarState();
	const int32 Tab = SpellBarWindows && SpellBarWindows->IsSplit() ? SpellBarWindows->GetShownTab(FString())
		: Bar ? Bar->ActiveTab : INDEX_NONE;
	return Bar && Bar->Tabs.IsValidIndex(Tab) ? Tab : INDEX_NONE;
}

int32 UAcActionBarDomain::StepKeyedTab(int32 Tab, int32 Way) const
{
	const FAcUiActionBarState* Bar = GetActionBarState();
	TArray<int32> Tabs;
	if (SpellBarWindows && SpellBarWindows->IsSplit())
	{
		// The gamepad casts from the spell bar itself, not from the windows split off it.
		Tabs = SpellBarWindows->GetWindowTabs(FString());
	}
	else
	{
		for (int32 Each = 0; Bar && Each < Bar->Tabs.Num(); ++Each)
		{
			Tabs.Add(Each);
		}
	}
	const int32 At = Tabs.IndexOfByKey(Tab);
	return At == INDEX_NONE ? Tab : Tabs[(At + (Way > 0 ? 1 : -1) + Tabs.Num()) % Tabs.Num()];
}

bool UAcActionBarDomain::GetKeyedSpells(int32 Tab, TArray<int32>& OutSpells) const
{
	OutSpells.Reset();
	const FAcUiActionBarState* Bar = GetActionBarState();
	if (!Bar || !Bar->bValid || !Bar->bSpellsValid || !Bar->Tabs.IsValidIndex(Tab))
	{
		return false;
	}
	const FAcUiActionBarTab& Held = Bar->Tabs[Tab];
	if (SpellBarWindows && SpellBarWindows->IsSplit())
	{
		return SpellBarWindows->GetTabCells(Tab, Held, OutSpells);
	}
	for (const FAcUiActionBarSpell& Spell : Held.Spells)
	{
		OutSpells.Add(static_cast<int32>(Spell.SpellId));
	}
	return Held.SourceCount == Held.Spells.Num();
}

bool UAcActionBarDomain::CanPutSpell(int64 SpellId, int32 Tab, int32 Key) const
{
	TArray<int32> Spells;
	AcSpellBarCells::FPut Put;
	return GetKeyedSpells(Tab, Spells) && AcSpellBarCells::Put(Spells, static_cast<int32>(SpellId), Key,
		SpellBarWindows && SpellBarWindows->IsSplit(), Put);
}

bool UAcActionBarDomain::PutSpell(int64 SpellId, int32 Tab, int32 Key)
{
	TArray<int32> Spells;
	AcSpellBarCells::FPut Put;
	const bool bSplit = SpellBarWindows && SpellBarWindows->IsSplit();
	if (bSplit && SpellBarWindows->AwaitsCells())
	{
		// The last one's cells are known by the order they wait for: another now would lose its gaps.
		return false;
	}
	if (!GetKeyedSpells(Tab, Spells) || !AcSpellBarCells::Put(Spells, static_cast<int32>(SpellId), Key, bSplit, Put))
	{
		return false;
	}
	if (Put.Edit.bOrderChanged)
	{
		FAcNativeFavoriteEdit Edit;
		Edit.SpellId = static_cast<uint32>(SpellId);
		Edit.Bar = Tab;
		Edit.Position = Put.Edit.Position;
		Edit.bForce = true;
		Edit.ReplacedId = static_cast<uint32>(Put.ReplacedId);
		UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
		const bool bSent = TestNativeFavoriteSender ? TestNativeFavoriteSender(Edit)
			: Lobby && Lobby->IsNativeBackend() && AcLobbyNativePlayerState::RequestPlayerState(*Lobby, {Edit});
		if (!bSent)
		{
			return false;
		}
		if (bSplit)
		{
			SpellBarWindows->ExpectTabCells(Tab, MoveTemp(Put.Edit.Cells));
		}
		UE_LOG(LogAcUi, Display, TEXT("Action bar: spell %lld put on key %d of tab %d, %s spell %d"), SpellId, Key + 1, Tab + 1,
			Put.bTrades ? TEXT("trading places with") : TEXT("in place of"), Put.ReplacedId);
	}
	else if (bSplit)
	{
		SpellBarWindows->SetTabCells(Tab, MoveTemp(Put.Edit.Cells));
	}
	return true;
}
