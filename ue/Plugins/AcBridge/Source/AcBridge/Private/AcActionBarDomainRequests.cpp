#include "AcActionBarDomain.h"

#include "AcActionBar.h"
#include "AcActionBarSpellDrop.h"
#include "AcBridgeInput.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativePlayerState.h"
#include "AcNativePlayerState.h"
#include "AcNotificationsDomain.h"
#include "AcPlayerOptionCatalog.h"
#include "AcSettingsDomain.h"
#include "AcSpellBarWindows.h"
#include "AcUiModel.h"
#include "HAL/PlatformTime.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// ADR 0035 P1, #2227, #2196, #2536: the action bar's requests to the client (spell-favorite edits, tab switches,
// spell selection and favorite casts) and how their answers settle, moved out of AcActionBarDomain.cpp unchanged.
// #2590: the split spell bar's dispatch (UAcSpellBarWindows) sequences them for a tab that is not retail's open tab.

bool UAcActionBarDomain::StepSpellTab(EAcSpellTabStep Step)
{
	if (SpellBarWindows != nullptr && SpellBarWindows->IsSplit())
	{
		// #2590: retail's open tab is a cursor in Split mode; the keys step what the spell bar itself shows.
		return SpellBarWindows->StepShownTab(FString(), Step);
	}
	const FAcUiActionBarState* Bar = GetActionBarState();
	return Bar != nullptr && RequestSelectSpellTab(AcActionBarSpellTabTarget(Bar->ActiveTab, Bar->Tabs.Num(), Step));
}

int32 UAcActionBarDomain::StepSpellSelection(TFunctionRef<int32(int32 SelectedIndex, int32 Count)> PickTarget)
{
	const FAcUiActionBarState* Bar = GetActionBarState();
	if (Bar == nullptr || !Bar->bValid || !Bar->bSpellsValid || Bar->Presentation != EAcUiActionBarPresentation::Spell ||
		!Bar->Tabs.IsValidIndex(Bar->ActiveTab))
	{
		return INDEX_NONE;
	}
	const FAcUiActionBarTab& Tab = Bar->Tabs[Bar->ActiveTab];
	const int32 Selected = Tab.Spells.IndexOfByPredicate([&Tab](const FAcUiActionBarSpell& Spell)
	{
		return Spell.SpellId > 0 && Spell.SpellId == Tab.SelectedSpellId;
	});
	const int32 Target = PickTarget(Selected, Tab.Spells.Num());
	if (!Tab.Spells.IsValidIndex(Target))
	{
		return INDEX_NONE;
	}
	return SendSpellSelection(Tab.Spells[Target].SpellId) ? Target : INDEX_NONE;
}

void UAcActionBarDomain::SetInputForTesting(const UAcBridgeInput* Input)
{
	TestInput = Input;
}

bool UAcActionBarDomain::CastSpellBarSlotKey(int32 Tab, int32 Slot)
{
	return EnsureSpellBarWindows().CastSlotKey(Tab, Slot);
}

UAcActionBarWidget* UAcActionBarDomain::GetLastUsedSpellBarWindow() const
{
	if (SpellBarWindows != nullptr)
	{
		if (UAcActionBarWidget* Window = SpellBarWindows->FindWindow(SpellBarWindows->GetLastUsedWindow()))
		{
			return Window;
		}
	}
	return ActionBarWidget;
}

void UAcActionBarDomain::StepSpellSelectionByKey(bool bNext)
{
	if (UAcActionBarWidget* Window = GetLastUsedSpellBarWindow())
	{
		Window->StepSpellSelection(bNext);
	}
}

void UAcActionBarDomain::SelectEndSpellByKey(bool bLast)
{
	if (UAcActionBarWidget* Window = GetLastUsedSpellBarWindow())
	{
		Window->SelectEndSpell(bLast);
	}
}

bool UAcActionBarDomain::CastSelectedSpellByKey()
{
	UAcActionBarWidget* Window = GetLastUsedSpellBarWindow();
	return Window != nullptr && Window->CastSelectedSpell();
}

bool UAcActionBarDomain::SendSpellSelection(int64 SpellId)
{
	return TestSpellSelectionSender ? TestSpellSelectionSender(SpellId)
		: Subsystem != nullptr && Subsystem->RequestSpellSelection(SpellId);
}

bool UAcActionBarDomain::SendFavoriteSpellCast(int64 SpellId)
{
	return TestSpellCastSender ? TestSpellCastSender(SpellId)
		: Subsystem != nullptr && Subsystem->RequestFavoriteSpellCast(SpellId);
}

static bool AcSendEndowmentRequest(UAcBridgeSubsystem* Subsystem, uint32 Operation, int32 Tab, int64 ItemIid)
{
	const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
	FAcBridgeInputWriter* Writer = Subsystem && Subsystem->GetInputSource() ? Subsystem->GetInputSource()->GetWriter() : nullptr;
	uint32 PublishSeq = 0u;
	return Model != nullptr && Writer != nullptr && Writer->EnsureOpen() &&
		Writer->SubmitSpellEndowmentRequest(Model->GetSpellEndowmentBridgeEpoch(), Operation, static_cast<uint32>(Tab),
			static_cast<uint32>(ItemIid), PublishSeq);
}

bool UAcActionBarDomain::SendEndowmentSelection(int32 Tab)
{
	const FAcUiActionBarState* Bar = GetActionBarState();
	if (Bar == nullptr || !Bar->Endowment.bPresent || Tab < 0 || Tab >= AC_ACTION_BAR_TAB_COUNT)
	{
		return false;
	}
	const int64 ItemIid = Bar->Endowment.ItemIid;
	if (TestEndowmentSender)
	{
		return TestEndowmentSender(AC_SPELL_ENDOWMENT_OP_SELECT, Tab, ItemIid);
	}
	if (FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr; Reader && Reader->IsNative())
	{
		return Reader->SelectNativeSpellEndowment(static_cast<uint32>(Tab), static_cast<uint32>(ItemIid));
	}
	return QueueEndowmentRequest(AC_SPELL_ENDOWMENT_OP_SELECT, Tab, ItemIid);
}

bool UAcActionBarDomain::SendEndowmentCast()
{
	const FAcUiActionBarState* Bar = GetActionBarState();
	if (Bar == nullptr || !Bar->Endowment.bPresent)
	{
		return false;
	}
	const int64 ItemIid = Bar->Endowment.ItemIid;
	if (TestEndowmentSender)
	{
		return TestEndowmentSender(AC_SPELL_ENDOWMENT_OP_CAST, INDEX_NONE, ItemIid);
	}
	if (UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr; Input && Input->UsesNativeGameplayInput())
	{
		return Input->RequestNativeEndowmentCast(static_cast<uint32>(ItemIid), static_cast<uint32>(Bar->Endowment.Spell.SpellId));
	}
	return QueueEndowmentRequest(AC_SPELL_ENDOWMENT_OP_CAST, 0, ItemIid);
}

bool UAcActionBarDomain::QueueEndowmentRequest(uint32 Operation, int32 Tab, int64 ItemIid)
{
	// A few deep: a double-click's two, and a key held through a slow frame; more is a backlog no one meant.
	constexpr int32 MaxQueued = 4;
	if (Subsystem == nullptr || QueuedEndowmentRequests.Num() >= MaxQueued)
	{
		return false;
	}
	QueuedEndowmentRequests.Add(FAcEndowmentRequest{Operation, Tab, ItemIid});
	FlushEndowmentRequests();
	return true;
}

void UAcActionBarDomain::FlushEndowmentRequests()
{
	// The writer refuses while the bridge has not taken the last one, so this sends at most one per bridge frame.
	while (!QueuedEndowmentRequests.IsEmpty())
	{
		const FAcEndowmentRequest& Next = QueuedEndowmentRequests[0];
		if (!AcSendEndowmentRequest(Subsystem, Next.Operation, Next.Tab, Next.ItemIid))
		{
			return;
		}
		QueuedEndowmentRequests.RemoveAt(0);
	}
}

const FAcUiActionBarState* UAcActionBarDomain::GetActionBarState() const
{
	if (TestActionBar != nullptr)
	{
		return &AsShown(*TestActionBar);
	}
	const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
	const FAcUiActionBarState* Bar = Model ? &Model->GetActionBar() : nullptr;
	if (!Bar || !bShownForPlacing)
	{
		return Bar;
	}
	// One copy a frame: a caller may still read the last one.
	return PlacingBar && PlacingFrame == GFrameCounter ? PlacingBar.Get() : &AsShown(*Bar);
}

TOptional<bool> UAcActionBarDomain::SendNativeFavorite(const FAcNativeFavoriteEdit& Edit) const
{
	if (TestNativeFavoriteSender)
	{
		return TestNativeFavoriteSender(Edit);
	}
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	return Lobby && Lobby->IsNativeBackend() ? AcLobbyNativePlayerState::RequestPlayerState(*Lobby, {Edit}) : TOptional<bool>();
}

int32 UAcActionBarDomain::GetSpellLearnedState(int64 SpellId) const
{
	const UAcMagicDomain* Magic = Subsystem ? Subsystem->GetDomain<UAcMagicDomain>() : nullptr;
	const UAcMagicModel* Model = Magic ? Magic->GetModel() : nullptr;
	if (Model == nullptr || !Model->IsValid())
	{
		return -1;
	}
	const FAcMagicSpellValue* Spell = Model->FindSpell(SpellId);
	return Spell != nullptr && Spell->bLearned ? 1 : 0;
}

bool UAcActionBarDomain::RequestPlaceFavorite(int64 SpellId, int32 Position)
{
	return PublishFavoriteEdit(AC_SPELL_FAVORITE_OP_PLACE, SpellId, Position);
}

bool UAcActionBarDomain::RequestRemoveFavorite(int64 SpellId)
{
	return PublishFavoriteEdit(AC_SPELL_FAVORITE_OP_REMOVE, SpellId, 0);
}

bool UAcActionBarDomain::PublishFavoriteEdit(uint32 Op, int64 SpellId, int32 Position)
{
	const FAcUiActionBarState* Bar = GetActionBarState();
	if (FavoriteEdit.IsPending() || Bar == nullptr || SpellId <= 0 || SpellId > MAX_uint32 ||
		!Bar->bValid || !Bar->bSpellsValid || Bar->Presentation != EAcUiActionBarPresentation::Spell ||
		!Bar->Tabs.IsValidIndex(Bar->ActiveTab))
	{
		return false;
	}
	const FAcUiActionBarTab& Tab = Bar->Tabs[Bar->ActiveTab];
	const int32 Count = Tab.Spells.Num();
	if (Bar->bTruncated || Tab.SourceCount != Count || Position < 0 || Position > Count)
	{
		return false;
	}
	if (Op == AC_SPELL_FAVORITE_OP_REMOVE)
	{
		if (UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
			Lobby && Lobby->IsNativeBackend())
		{
			return AcLobbyNativePlayerState::RequestPlayerState(*Lobby,
				{AcCore::FRemoveSpellFavorite{static_cast<uint32>(SpellId), Bar->ActiveTab}});
		}
	}
	else if (const TOptional<bool> bSent = SendNativeFavorite({static_cast<uint32>(SpellId), Bar->ActiveTab, Position,
		INDEX_NONE, true}))
	{
		return *bSent;
	}
	const uint32 Seq = SendFavoriteRequest(Op, static_cast<uint32>(SpellId), static_cast<uint32>(Bar->ActiveTab),
		static_cast<uint32>(Position), static_cast<uint32>(Count), 0u);
	if (Seq == 0u)
	{
		return false;
	}
	FavoriteEdit.Begin(Seq, FPlatformTime::Seconds());
	PendingOp = Op;
	PendingMoveSpellId = 0;
	UE_LOG(LogAcUi, Display, TEXT("Action bar: spell favorite %s of spell %lld at %d on tab %d (seq %u)"),
		Op == AC_SPELL_FAVORITE_OP_PLACE ? TEXT("place") : TEXT("remove"), SpellId, Position,
		Bar->ActiveTab, Seq);
	return true;
}

uint32 UAcActionBarDomain::SendFavoriteRequest(uint32 Op, uint32 SpellId, uint32 Tab, uint32 Position, uint32 Count,
	uint32 SourceTabPlusOne)
{
	if (TestFavoriteSender)
	{
		return TestFavoriteSender(Op, SpellId, Tab, Position, Count, SourceTabPlusOne);
	}
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	FAcBridgeInputWriter* Writer = Input ? Input->GetWriter() : nullptr;
	return Writer != nullptr ? Writer->RequestSpellFavorite(Op, SpellId, Tab, Position, Count, SourceTabPlusOne) : 0u;
}

bool UAcActionBarDomain::RequestAppendToTab(int64 SpellId, int32 Tab, bool bMoveFromOpenTab)
{
	const FAcUiActionBarState* Bar = GetActionBarState();
	if (FavoriteEdit.IsPending() || Bar == nullptr || SpellId <= 0 || SpellId > MAX_uint32 ||
		!Bar->bValid || !Bar->bSpellsValid || Bar->Presentation != EAcUiActionBarPresentation::Spell ||
		!Bar->Tabs.IsValidIndex(Bar->ActiveTab) || !Bar->Tabs.IsValidIndex(Tab) || Tab >= AC_ACTION_BAR_TAB_COUNT ||
		Tab == Bar->ActiveTab)
	{
		return false;
	}
	// The target tab's own count decides (the bar's TRUNCATED flag covers every tab's transport).
	const FAcUiActionBarTab& Target = Bar->Tabs[Tab];
	const int32 Count = Target.Spells.Num();
	if (Target.SourceCount != Count)
	{
		return false;
	}
	if (const TOptional<bool> bSent = SendNativeFavorite({static_cast<uint32>(SpellId), Tab, INDEX_NONE,
		bMoveFromOpenTab ? Bar->ActiveTab : INDEX_NONE}))
	{
		return *bSent;
	}
	const uint32 Seq = SendFavoriteRequest(AC_SPELL_FAVORITE_OP_APPEND_TO_TAB, static_cast<uint32>(SpellId),
		static_cast<uint32>(Tab), 0u, static_cast<uint32>(Count), 0u);
	if (Seq == 0u)
	{
		return false;
	}
	FavoriteEdit.Begin(Seq, FPlatformTime::Seconds());
	PendingOp = AC_SPELL_FAVORITE_OP_APPEND_TO_TAB;
	PendingMoveSpellId = bMoveFromOpenTab ? SpellId : 0;
	UE_LOG(LogAcUi, Display, TEXT("Action bar: append spell %lld to tab %d (count %d) from open tab %d%s (seq %u)"),
		SpellId, Tab, Count, Bar->ActiveTab, bMoveFromOpenTab ? TEXT(", moving it") : TEXT(""), Seq);
	return true;
}

bool UAcActionBarDomain::RequestPlaceInTab(int64 SpellId, int32 Tab, int32 Position, int32 SourceTab)
{
	const FAcUiActionBarState* Bar = GetActionBarState();
	if (FavoriteEdit.IsPending() || Bar == nullptr || SpellId <= 0 || SpellId > MAX_uint32 || !Bar->bValid ||
		!Bar->bSpellsValid || Bar->bTruncated || Bar->Presentation != EAcUiActionBarPresentation::Spell ||
		!Bar->Tabs.IsValidIndex(Tab) || Tab >= AC_ACTION_BAR_TAB_COUNT || Position < INDEX_NONE ||
		(SourceTab != INDEX_NONE && (!Bar->Tabs.IsValidIndex(SourceTab) || SourceTab >= AC_ACTION_BAR_TAB_COUNT ||
			SourceTab == Tab)))
	{
		return false;
	}
	// The target tab's own count decides; past its end is an append (the bridge clamps the same way).
	const FAcUiActionBarTab& Target = Bar->Tabs[Tab];
	const int32 Count = Target.Spells.Num();
	if (Target.SourceCount != Count)
	{
		return false;
	}
	if (const TOptional<bool> bSent = SendNativeFavorite({static_cast<uint32>(SpellId), Tab, Position, SourceTab, true}))
	{
		return *bSent;
	}
	const int32 Insert = Position == INDEX_NONE || Position > Count ? Count : Position;
	const uint32 SourceTabPlusOne = SourceTab == INDEX_NONE ? 0u : static_cast<uint32>(SourceTab) + 1u;
	const uint32 Seq = SendFavoriteRequest(AC_SPELL_FAVORITE_OP_PLACE_IN_TAB, static_cast<uint32>(SpellId),
		static_cast<uint32>(Tab), static_cast<uint32>(Insert), static_cast<uint32>(Count), SourceTabPlusOne);
	if (Seq == 0u)
	{
		return false;
	}
	FavoriteEdit.Begin(Seq, FPlatformTime::Seconds());
	PendingOp = AC_SPELL_FAVORITE_OP_PLACE_IN_TAB;
	PendingMoveSpellId = 0;
	UE_LOG(LogAcUi, Display, TEXT("Action bar: place spell %lld at %d on tab %d (count %d)%s from open tab %d (seq %u)"),
		SpellId, Insert, Tab, Count, SourceTab == INDEX_NONE ? TEXT("")
			: *FString::Printf(TEXT(", moving it off tab %d,"), SourceTab), Bar->ActiveTab, Seq);
	return true;
}

bool UAcActionBarDomain::RequestSelectSpellTab(int32 Tab)
{
	const FAcUiActionBarState* Bar = GetActionBarState();
	if (Bar == nullptr || !Bar->bValid || !Bar->bSpellsValid ||
		Bar->Presentation != EAcUiActionBarPresentation::Spell || !Bar->Tabs.IsValidIndex(Tab) ||
		Tab >= AC_ACTION_BAR_TAB_COUNT)
	{
		return false;
	}
	if (FavoriteEdit.IsPending())
	{
		// #2272: one request stays in flight; the newest tab asked for meanwhile goes once it settles. A
		// click on the tab already on its way, or on the open tab, takes a queued one back.
		const bool bOnItsWay = PendingOp == AC_SPELL_FAVORITE_OP_SELECT_TAB && Tab == PendingSelectTab;
		QueuedSpellTab = bOnItsWay || Tab == Bar->ActiveTab ? INDEX_NONE : Tab;
		UE_LOG(LogAcUi, Display, TEXT("Action bar: spell tab %d asked for while a request is in flight; %s"), Tab,
			QueuedSpellTab == INDEX_NONE ? TEXT("nothing to queue") : TEXT("queued"));
		return false;
	}
	QueuedSpellTab = INDEX_NONE;
	if (Tab == Bar->ActiveTab)
	{
		return false;
	}
	if (FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr; Reader && Reader->IsNative())
	{
		Reader->SetNativeSpellTab(static_cast<uint32>(Tab));
		return true;
	}
	const uint32 Seq = SendSpellTabRequest(static_cast<uint32>(Tab));
	if (Seq == 0u)
	{
		return false;
	}
	FavoriteEdit.Begin(Seq, FPlatformTime::Seconds());
	PendingOp = AC_SPELL_FAVORITE_OP_SELECT_TAB;
	PendingSelectTab = Tab;
	UE_LOG(LogAcUi, Display, TEXT("Action bar: open spell tab %d from tab %d (seq %u)"), Tab, Bar->ActiveTab, Seq);
	return true;
}

bool UAcActionBarDomain::IsSpellTabSwitchPending() const
{
	return FavoriteEdit.IsPending() && PendingOp == AC_SPELL_FAVORITE_OP_SELECT_TAB;
}

uint32 UAcActionBarDomain::SendSpellTabRequest(uint32 Tab)
{
	if (TestSpellTabSender)
	{
		return TestSpellTabSender(Tab);
	}
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	FAcBridgeInputWriter* Writer = Input ? Input->GetWriter() : nullptr;
	return Writer != nullptr ? Writer->RequestSpellFavorite(AC_SPELL_FAVORITE_OP_SELECT_TAB, 0u, Tab, 0u, 0u, 0u)
		: 0u;
}

void UAcActionBarDomain::TickFavoriteEdit(double Now)
{
	if (FavoriteEdit.IsPending())
	{
		FAcSpellFavoriteAckState Ack;
		UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
		FAcBridgeInputWriter* Writer = Input ? Input->GetWriter() : nullptr;
		const bool bAck = Writer != nullptr && Writer->ReadSpellFavoriteAck(Ack);
		SettleFavoriteEdit(bAck, Ack, Now);
	}
}

void UAcActionBarDomain::SettleFavoriteEdit(bool bAck, const FAcSpellFavoriteAckState& Ack, double Now)
{
	uint32 Result = AC_SPELL_FAVORITE_RESULT_NONE;
	bool bTimedOut = false;
	const uint32 Seq = FavoriteEdit.GetPendingSeq();
	if (!FavoriteEdit.Settle(bAck, Ack.RequestSeq, Ack.Result, Now, Result, bTimedOut))
	{
		return;
	}
	// #2590: the split spell bar's dispatch reads which request settled and how before its next step.
	LastSettledSeq = Seq;
	LastSettledResult = bTimedOut ? static_cast<uint32>(AC_SPELL_FAVORITE_RESULT_NONE) : Result;
	SettleFavoriteOutcome(Ack, Result, bTimedOut);
	PendingSelectTab = INDEX_NONE;
	// #2272: a tab asked for while that request was in flight goes now, unless the settle started another
	// request (a move's second step), which it then waits behind in turn.
	if (QueuedSpellTab != INDEX_NONE && !FavoriteEdit.IsPending())
	{
		const int32 Tab = QueuedSpellTab;
		QueuedSpellTab = INDEX_NONE;
		RequestSelectSpellTab(Tab);
	}
}

void UAcActionBarDomain::SettleFavoriteOutcome(const FAcSpellFavoriteAckState& Ack, uint32 Result, bool bTimedOut)
{
	if (PendingOp == AC_SPELL_FAVORITE_OP_SELECT_TAB)
	{
		UE_LOG(LogAcUi, Display, TEXT("Action bar: spell tab switch answered %u%s (open tab %d)"),
			Result, bTimedOut ? TEXT(" (no answer)") : TEXT(""), Ack.ObservedIndex);
		PendingOp = 0u;
		PostSpellTabOutcome(Result, bTimedOut);
		return;
	}
	if (PendingOp == AC_SPELL_FAVORITE_OP_PLACE_IN_TAB)
	{
		UE_LOG(LogAcUi, Display, TEXT("Action bar: place on a tab answered %u%s (index %d, count %u)"),
			Result, bTimedOut ? TEXT(" (no answer)") : TEXT(""), Ack.ObservedIndex, Ack.ObservedCount);
		PendingOp = 0u;
		PostTabDropOutcome(Result, bTimedOut);
		return;
	}
	if (PendingOp == AC_SPELL_FAVORITE_OP_APPEND_TO_TAB)
	{
		UE_LOG(LogAcUi, Display, TEXT("Action bar: append to another tab answered %u%s (index %d, count %u)"),
			Result, bTimedOut ? TEXT(" (no answer)") : TEXT(""), Ack.ObservedIndex, Ack.ObservedCount);
		PendingOp = 0u;
		const int64 MoveSpellId = PendingMoveSpellId;
		PendingMoveSpellId = 0;
		PostTabDropOutcome(Result, bTimedOut);
		// A spell dragged off the open tab leaves it once it landed on the other, as retail's drag lifts it
		// off the list (gmSpellcastingUI::RecvNotice_ItemListBeginDrag).
		if (!bTimedOut && Result == AC_SPELL_FAVORITE_RESULT_APPLIED && MoveSpellId > 0 &&
			!RequestRemoveFavorite(MoveSpellId))
		{
			UE_LOG(LogAcUi, Warning, TEXT("Action bar: spell %lld was added to the other tab but could not be taken "
				"off the open one"), MoveSpellId);
			PostFavoriteRefusal(NSLOCTEXT("MattekarActionBar", "TabDropMoveIncomplete",
				"The spell was added to the other tab but is still on this one."));
		}
		return;
	}
	UE_LOG(LogAcUi, Display, TEXT("Action bar: spell favorite edit answered %u%s (index %d, count %u)"),
		Result, bTimedOut ? TEXT(" (no answer)") : TEXT(""), Ack.ObservedIndex, Ack.ObservedCount);
	PendingOp = 0u;
	PostFavoriteOutcome(Result, bTimedOut);
}

void UAcActionBarDomain::PostFavoriteRefusal(const FText& Text) const
{
	// P4-4 (#2217): the bar has no footer; a refusal is a centre-screen line (the red marker showed where).
	if (Notifications != nullptr && !Text.IsEmpty())
	{
		Notifications->Post(Text, EAcNotificationSeverity::Warning);
	}
}

FText UAcActionBarDomain::PostFavoriteOutcome(uint32 Result, bool bTimedOut) const
{
	const FText Text = AcActionBarSpellFeedback(Result, bTimedOut);
	PostFavoriteRefusal(Text);
	return Text;
}

FText UAcActionBarDomain::PostTabDropOutcome(uint32 Result, bool bTimedOut) const
{
	const FText Text = AcActionBarSpellTabDropFeedback(Result, bTimedOut);
	PostFavoriteRefusal(Text);
	return Text;
}

FText UAcActionBarDomain::PostSpellTabOutcome(uint32 Result, bool bTimedOut) const
{
	const FText Text = AcActionBarSpellTabFeedback(Result, bTimedOut);
	PostFavoriteRefusal(Text);
	return Text;
}

bool UAcActionBarDomain::ReadCombatOption(uint32 OptionId, bool& bOutEnabled) const
{
	if (TestCombatOptionReader)
	{
		return TestCombatOptionReader(OptionId, bOutEnabled);
	}
	const UAcSettingsDomain* Settings = Subsystem ? Subsystem->GetDomain<UAcSettingsDomain>() : nullptr;
	return Settings && Settings->ReadPlayerOption(OptionId, bOutEnabled);
}

bool UAcActionBarDomain::RequestCombatOption(uint32 OptionId, bool bEnabled)
{
	if (TestCombatOptionSender)
	{
		return TestCombatOptionSender(OptionId, bEnabled);
	}
	// The options screen's own writer, so the screen, the server and this bar agree (as retail's combat panel does).
	UAcSettingsDomain* Settings = Subsystem ? Subsystem->GetDomain<UAcSettingsDomain>() : nullptr;
	const FAcPlayerOptionDefinition* Option = AcPlayerOptionCatalog::FindNative(OptionId);
	return Settings && Option && Settings->RequestGameplayOption(Option->Id, bEnabled);
}
