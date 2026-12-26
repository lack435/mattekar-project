#include "AcTradeDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCore/AcVendorTradeGameplay.h"
#include "AcFrameContext.h"
#include "AcHudVisibility.h"
#include "AcInventoryDomain.h"
#include "AcInventoryHelpers.h"
#include "AcLobbyDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcNotificationsDomain.h"
#include "AcTradeWidget.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "AcUiWindowManager.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"

#define LOCTEXT_NAMESPACE "MattekarTrade"

/** The registry's id for the Trade window. */
static const FName GAcTradePanelId(TEXT("Trade"));
/** A request the bridge has not answered in this long is given up. */
static constexpr float GAcTradeInFlightTimeoutSeconds = 3.0f;
/** Native responds after the server echo or the worker's response deadline. */
static constexpr float GAcNativeTradeInFlightTimeoutSeconds = 6.0f;
/** The player's close hides an open trade's window this long at most, waiting for the server to close the trade. */
static constexpr float GAcTradeCloseWaitSeconds = 5.0f;
/** Wait for both the inventory result and the new stack's authoritative placement. */
static constexpr float GAcTradePartialOfferTimeoutSeconds = 8.0f;
/** An item dropped on a player waits this long for its trade: the server walks the character there before it answers. */
static constexpr float GAcTradeDroppedOfferTimeoutSeconds = 60.0f;
/** Stock puts the fragment in the first slot of the pack before offering it. */
static constexpr int32 GAcTradePartialOfferOrdinal = 0;

void UAcTradeDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	// Both register before this domain (AcBridgeSubsystem.cpp).
	InventoryDomain = Owner.GetDomain<UAcInventoryDomain>();
	Notifications = Owner.GetDomain<UAcNotificationsDomain>();
	if (UAcUiWindowManager* WindowManager = Owner.GetDomain<UAcUiWindowManager>())
	{
		RegisterWindowHooks(*WindowManager);
	}
}

void UAcTradeDomain::Deinitialize()
{
	OnBridgeLost();
	TeardownWindow();
	InventoryDomain = nullptr;
	Notifications = nullptr;
	Subsystem = nullptr;
}

void UAcTradeDomain::OnBridgeLost()
{
	// A new bridge publishes its own session; this one's trade went with it.
	Session = FAcTradeSessionState();
	bHaveSession = false;
	LastSessionSeq = 0u;
	Pending.Reset();
	InFlight.Reset();
	PartialOffer.Reset();
	DroppedOffer.Reset();
	bWindowWanted = false;
	bPlayerClosing = false;
	PartnerName.Reset();
	SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
	PublishToModel();
	RefreshWindow();
}

void UAcTradeDomain::RegisterWindowHooks(UAcUiWindowManager& WindowManager)
{
	// Opened only by the game; the frame's close, Escape and ac_ui all close it here, at once (ac_ui: closed).
	const TWeakObjectPtr<UAcTradeDomain> Weak(this);
	FAcUiWindowHooks Hooks;
	Hooks.Close = [Weak](FAcUiControlOutcome& Outcome)
	{
		UAcTradeDomain* Domain = Weak.Get();
		if (!Domain || !Domain->Close())
		{
			return false;
		}
		Outcome.Via = TEXT("UAcTradeDomain::Close");
		return true;
	};
	WindowManager.RegisterWindowHooks(GAcTradePanelId, MoveTemp(Hooks));
}

void UAcTradeDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (!Subsystem)
	{
		return;
	}
	bInWorld = Ctx.bInWorld;
	// The session is read through the frame reader, which also maps the gallery's synthetic section; requests go
	// through the input writer, which never opens one (#2110).
	FAcTradeSessionState NewSession;
	const FAcBridgeReader* Reader = Subsystem->GetReader();
	const bool bRead = Reader && Reader->ReadTradeSession(LastSessionSeq, NewSession);
	Advance(bRead ? &NewSession : nullptr, Dt);
}

void UAcTradeDomain::Advance(const FAcTradeSessionState* InSession, float Dt)
{
	if (!bInWorld)
	{
		// Out of the world nothing can be dropped: a window kept for an ended trade goes, and does not come back.
		bWindowWanted = false;
		PartialOffer.Reset();
		DroppedOffer.Reset();
	}
	if (InSession)
	{
		ApplySession(*InSession);
	}
	AdvancePartialOffer(Dt);
	if (DroppedOffer.IsSet())
	{
		DroppedOffer->Elapsed += Dt;
		if (DroppedOffer->Elapsed >= GAcTradeDroppedOfferTimeoutSeconds)
		{
			DroppedOffer.Reset();
		}
	}
	Pump(Dt);
	if (bPlayerClosing && IsTradeOpen())
	{
		PlayerClosingSeconds += Dt;
		if (PlayerClosingSeconds >= GAcTradeCloseWaitSeconds)
		{
			// The close went (or waits) but the server never closed the trade: it is still open, so its window comes
			// back to say so, and a close still waiting for the bridge never goes after it.
			Pending.RemoveAll([](const FTradeRequest& Request) { return Request.Operation == AC_TRADE_OP_CLOSE; });
			bPlayerClosing = false;
			bWindowWanted = true;
			Say(LOCTEXT("CloseNoAnswer", "The trade didn't close. Try again."), EAcUiTone::Warning);
		}
	}
	if (IsTradeOpen() && !bWindowWanted && !bPlayerClosing)
	{
		// An open trade always shows (back in world with one still open, too) unless the player closed it.
		bWindowWanted = true;
	}
	RefreshWindow();
}

/**
 * As both accept, the server moves the items and the client drops their objects a moment before it resets the trade; the
 * bridge then lists such an item bare (its id, no name or icon). Within one trade it keeps the look it had while known.
 */
static void KeepKnownLooks(TArray<FAcInventoryNodeState>& Nodes, const TArray<FAcInventoryNodeState>& Known)
{
	for (FAcInventoryNodeState& Node : Nodes)
	{
		if (Node.MetadataFlags != 0u)
		{
			continue;
		}
		const uint32 Iid = Node.Iid;
		if (const FAcInventoryNodeState* Earlier = Known.FindByPredicate(
			[Iid](const FAcInventoryNodeState& Candidate) { return Candidate.Iid == Iid && Candidate.MetadataFlags != 0u; }))
		{
			const uint32 Ordinal = Node.Ordinal;
			Node = *Earlier;
			Node.Ordinal = Ordinal;
		}
	}
}

void UAcTradeDomain::ApplySession(const FAcTradeSessionState& InSession)
{
	const FAcTradeSessionState Previous = Session;
	const bool bHadSession = bHaveSession;
	Session = InSession;
	bHaveSession = true;
	const bool bWasOpen = bHadSession && Previous.bOpen;
	const bool bNewTrade = Session.bOpen &&
		(!bWasOpen || Session.SessionGeneration != Previous.SessionGeneration || Session.BridgeEpoch != Previous.BridgeEpoch);
	const bool bHadOffers = !Previous.SelfItems.IsEmpty() || !Previous.PartnerItems.IsEmpty();
	const bool bHasOffers = !Session.SelfItems.IsEmpty() || !Session.PartnerItems.IsEmpty();
	if (!Session.bValid || !Session.bOpen || bNewTrade || (bHadOffers && !bHasOffers) ||
		(Session.bServerClearedOffers && !Previous.bServerClearedOffers))
	{
		PartialOffer.Reset();
	}
	if (bWasOpen && Session.bOpen && !bNewTrade)
	{
		KeepKnownLooks(Session.SelfItems, Previous.SelfItems);
		KeepKnownLooks(Session.PartnerItems, Previous.PartnerItems);
	}
	if (bNewTrade)
	{
		// A new trade: its window starts with a clean footer and the Inventory to drag from beside it, and nothing
		// asked for an earlier trade goes to it (an OPEN asked for none, and the bridge answers it).
		SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
		bOwnClearSinceAcceptance = false;
		bWindowWanted = bInWorld;
		bPlayerClosing = false;
		const uint32 Epoch = Session.BridgeEpoch;
		const uint32 Generation = Session.SessionGeneration;
		Pending.RemoveAll([Epoch, Generation](const FTradeRequest& Request)
		{
			return Request.Operation != AC_TRADE_OP_OPEN &&
				(Request.BridgeEpoch != Epoch || Request.SessionGeneration != Generation);
		});
		// Remastered's convenience only: retail's trade page opens alone, the Inventory as the player left it (#6481).
		if (InventoryDomain && bInWorld && !AcHudVisibility::IsOriginalViewPresented(Subsystem ? Subsystem->GetWorld() : nullptr))
		{
			InventoryDomain->SetInventoryVisible(true);
		}
	}
	else if (bWasOpen && Session.bOpen &&
		(Session.NativeCompletionCount.IsSet()
			? Session.NativeCompletionCount.GetValue() != Previous.NativeCompletionCount.Get(0)
			: Previous.bAccepted && Previous.bPartnerAccepted && bHadOffers && !bHasOffers &&
				!bOwnClearSinceAcceptance && !Session.bServerClearedOffers))
	{
		// Native uses the server notice. The retail-backed domain recognizes a completed exchange from its list
		// and acceptance changes, except when the wire shadow says the server cleared them on a refusal.
		SetStatus(LOCTEXT("Complete", "Trade complete."), EAcUiTone::Positive);
	}
	if (Session.bAccepted && Session.bPartnerAccepted && !(Previous.bAccepted && Previous.bPartnerAccepted))
	{
		// Both sides accept anew: an earlier Clear no longer explains what follows.
		bOwnClearSinceAcceptance = false;
	}
	else if (bWasOpen && Session.bOpen && !Status.IsEmpty() && StatusTone == EAcUiTone::Positive &&
		!bHadOffers && bHasOffers)
	{
		// The next trade's first item: the last one's outcome has been read.
		SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
	}
	if (Session.bOpen)
	{
		PartnerName = Session.PartnerName;
	}
	else
	{
		// The trade ended: what waited to go with it has nowhere to go (an OPEN still waits for its answer).
		bPlayerClosing = false;
		Pending.RemoveAll([](const FTradeRequest& Request) { return Request.Operation != AC_TRADE_OP_OPEN; });
		if (bWasOpen && bWindowWanted)
		{
			// Ended by the other side or the server (a cancel, the distance check). The window stays up, as retail's
			// (gmSecureTradeUI resets on the close but stays shown): an item dragged at its slots as it vanished would
			// land on the ground for the other player to take. Only the player's own close hides it.
			SetStatus(LOCTEXT("Ended", "The trade has ended."), EAcUiTone::Warning);
		}
	}
	PublishToModel();
	if (bNewTrade && DroppedOffer.IsSet())
	{
		// Retail forgets the item whichever trade opens (Recv_RegisterTrade).
		const FDroppedOffer Offer = DroppedOffer.GetValue();
		DroppedOffer.Reset();
		if (Offer.PlayerIid == static_cast<int64>(Session.PartnerIid))
		{
			AddDraggedItems({Offer.Iid}, Offer.bPackDrag);
		}
	}
}

void UAcTradeDomain::PublishToModel()
{
	UAcUiInventoryModel* Model = InventoryDomain ? InventoryDomain->GetModel() : nullptr;
	if (!Model)
	{
		return;
	}
	FAcUiTrade Trade;
	if (IsTradeOpen())
	{
		Trade.bOpen = true;
		Trade.bInitiator = Session.bInitiator;
		Trade.bAccepted = Session.bAccepted;
		Trade.bPartnerAccepted = Session.bPartnerAccepted;
		Trade.bOverflow = Session.bSelfOverflow || Session.bPartnerOverflow;
		Trade.SessionGeneration = Session.SessionGeneration;
		Trade.PartnerIid = static_cast<int64>(Session.PartnerIid);
		Trade.PartnerName = Session.PartnerName;
		Trade.SelfItems = AcInventoryHelpers::CopyUiInventoryItems(Session.SelfItems);
		Trade.PartnerItems = AcInventoryHelpers::CopyUiInventoryItems(Session.PartnerItems);
	}
	Model->ReplaceTrade(MoveTemp(Trade));
}

bool UAcTradeDomain::IsTradeOpen() const
{
	return bInWorld && bHaveSession && Session.bValid && Session.bOpen;
}

bool UAcTradeDomain::IsWindowShown() const
{
	return bInWorld && bWindowWanted;
}

bool UAcTradeDomain::IsWindowEffectivelyShown() const
{
	return IsWindowShown() && Window && Window->IsEffectivelyShown();
}

bool UAcTradeDomain::RequestOpen(int64 PlayerIid)
{
	if (IsTradeOpen())
	{
		Say(LOCTEXT("AlreadyTrading", "You're already trading."), EAcUiTone::Warning);
		return false;
	}
	if (!bInWorld || !bHaveSession || !Session.bValid || PlayerIid <= 0 || PlayerIid > 0xFFFFFFFFll)
	{
		Say(LOCTEXT("Unavailable", "Trading isn't available right now."), EAcUiTone::Warning);
		return false;
	}
	// An item waiting for an earlier request's trade does not go into this one's.
	DroppedOffer.Reset();
	Queue(AC_TRADE_OP_OPEN, static_cast<uint32>(PlayerIid));
	return true;
}

void UAcTradeDomain::OfferDroppedItem(int64 PlayerIid, int64 Iid, bool bPackDrag)
{
	if (IsTradeOpen() && static_cast<int64>(Session.PartnerIid) == PlayerIid)
	{
		AddDraggedItems({Iid}, bPackDrag);
	}
	else if (RequestOpen(PlayerIid))
	{
		DroppedOffer = FDroppedOffer{PlayerIid, Iid, bPackDrag};
	}
}

bool UAcTradeDomain::CanAdd(int64 Iid, FText& OutReason) const
{
	OutReason = FText::GetEmpty();
	if (!IsTradeOpen())
	{
		OutReason = LOCTEXT("NotTrading", "The trade has ended.");
		return false;
	}
	if (PartialOffer.IsSet())
	{
		OutReason = LOCTEXT("PartialOfferPending", "Wait for the stack to finish splitting.");
		return false;
	}
	const UAcUiInventoryModel* Model = InventoryDomain ? InventoryDomain->GetModel() : nullptr;
	FAcUiInventoryItem Item;
	if (!Model || !Model->FindItem(Iid, Item))
	{
		// Retail's words (gmSecureTradeUI::DragItemAcceptable).
		OutReason = LOCTEXT("NotCarried", "You can only trade items you are carrying.");
		return false;
	}
	if (Model->IsTradeItem(Iid) ||
		Pending.ContainsByPredicate([Iid](const FTradeRequest& Request)
			{ return Request.Operation == AC_TRADE_OP_ADD && Request.TargetIid == static_cast<uint32>(Iid); }) ||
		(InFlight.IsSet() && InFlight->Operation == AC_TRADE_OP_ADD && InFlight->TargetIid == static_cast<uint32>(Iid)))
	{
		OutReason = LOCTEXT("AlreadyAdded", "That's already in the trade.");
		return false;
	}
	if (Item.bContainerSlot)
	{
		for (const FAcUiInventoryItem& Other : Model->GetItems())
		{
			if (Other.ParentIid == Iid)
			{
				// Retail trades a pack only once it is empty (its window would add the contents instead).
				OutReason = LOCTEXT("PackNotEmpty", "Empty the pack before trading it.");
				return false;
			}
		}
	}
	return true;
}

void UAcTradeDomain::AddItems(const TArray<int64>& Iids)
{
	FText FirstRefusal;
	for (const int64 Iid : Iids)
	{
		FText Reason;
		if (CanAdd(Iid, Reason))
		{
			Queue(AC_TRADE_OP_ADD, static_cast<uint32>(Iid));
		}
		else if (FirstRefusal.IsEmpty())
		{
			FirstRefusal = Reason;
		}
	}
	if (!FirstRefusal.IsEmpty())
	{
		Say(FirstRefusal, EAcUiTone::Warning);
	}
}

void UAcTradeDomain::AddDraggedItems(const TArray<int64>& Iids, bool bPackDrag)
{
	const UAcUiInventoryModel* Model = InventoryDomain ? InventoryDomain->GetModel() : nullptr;
	FAcUiInventoryItem Item;
	if (Model && Iids.Num() == 1 && !bPackDrag && Model->FindItem(Iids[0], Item) &&
		!Item.bWielded && !Item.bContainerSlot)
	{
		const int32 Quantity = InventoryDomain->GetDragQuantity(Item.Iid, Item.StackSize);
		if (Quantity > 0 && Quantity < Item.StackSize)
		{
			AddPartialStack(Item, Quantity);
			return;
		}
	}
	AddItems(Iids);
}

void UAcTradeDomain::AddPartialStack(const FAcUiInventoryItem& Item, int32 Quantity)
{
	FText Reason;
	if (!CanAdd(Item.Iid, Reason))
	{
		ReportPartialOffer(Reason);
		return;
	}
	if (Subsystem && !GetNativeSplitUpdate())
	{
		ReportPartialOffer(LOCTEXT("SplitBeforeOffering", "Split the stack in Inventory before offering it."));
		return;
	}
	const UAcUiInventoryModel* Model = InventoryDomain->GetModel();
	if (IsBusy() || Session.bAccepted || Item.Wcid <= 0 || Item.ParentIid <= 0)
	{
		ReportPartialOffer(LOCTEXT("PartialOfferRefused", "Cannot split the stack to trade it"));
		return;
	}
	FPartialOffer Split;
	Split.SourceIid = Item.Iid;
	Split.ContainerIid = Item.ParentIid;
	Split.WeenieClassId = Item.Wcid;
	Split.SourceRemainder = Item.StackSize - Quantity;
	Split.Quantity = Quantity;
	if (!InventoryDomain->SplitItem(Item.Iid, Split.ContainerIid, GAcTradePartialOfferOrdinal, Quantity))
	{
		ReportPartialOffer(LOCTEXT("PartialOfferRefused", "Cannot split the stack to trade it"));
		return;
	}
	Split.RequestId = Model->GetPendingRequestId();
	PartialOffer = MoveTemp(Split);
	const FString Plural = InventoryDomain->FindStackPluralName(Item.Iid);
	ReportPartialOffer(FText::Format(LOCTEXT("SplittingForTrade", "Splitting the {0} before trading them"),
		FText::FromString(Plural.IsEmpty() ? Item.Name : Plural)));
}

void UAcTradeDomain::AdvancePartialOffer(float DeltaSeconds)
{
	if (!PartialOffer.IsSet())
	{
		return;
	}
	FPartialOffer& Split = PartialOffer.GetValue();
	const UAcUiInventoryModel* Model = InventoryDomain->GetModel();
	Split.Elapsed += DeltaSeconds;
	if (!Split.bSplitConfirmed && Model->GetPendingRequestId() != Split.RequestId)
	{
		const TArray<FAcUiInventoryOperationResult> Results = Model->GetRecentOperationResults();
		const FAcUiInventoryOperationResult* Result = Results.FindByPredicate(
			[&Split](const FAcUiInventoryOperationResult& Entry)
			{
				return Entry.RequestId == Split.RequestId && Entry.Action == AC_INVENTORY_ACTION_SPLIT &&
					Entry.State >= AC_INVENTORY_OPERATION_SUCCEEDED;
			});
		if (Result && Result->State != AC_INVENTORY_OPERATION_SUCCEEDED)
		{
			PartialOffer.Reset();
			ReportPartialOffer(LOCTEXT("PartialOfferRefused", "Cannot split the stack to trade it"));
			return;
		}
		Split.bSplitConfirmed = Result != nullptr;
	}
	const uint32 FragmentIid = Split.bSplitConfirmed ? FindSplitFragment(static_cast<uint64>(Split.RequestId)) : 0;
	FAcUiInventoryItem Source;
	FAcUiInventoryItem Fragment;
	if (FragmentIid && Model->FindItem(Split.SourceIid, Source) && Source.ParentIid == Split.ContainerIid &&
		Source.StackSize == Split.SourceRemainder && Model->FindItem(FragmentIid, Fragment) &&
		Fragment.ParentIid == Split.ContainerIid && Fragment.Wcid == Split.WeenieClassId &&
		Fragment.StackSize == Split.Quantity && !Fragment.bWielded)
	{
		PartialOffer.Reset();
		AddItems({static_cast<int64>(FragmentIid)});
		return;
	}
	if (Split.Elapsed >= GAcTradePartialOfferTimeoutSeconds)
	{
		PartialOffer.Reset();
		ReportPartialOffer(LOCTEXT("PartialOfferMissing", "The split stack was not added to the trade."));
	}
}

const FAcNativeSessionUpdate* UAcTradeDomain::GetNativeSplitUpdate() const
{
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	return Lobby ? Lobby->GetNativeUpdate() : nullptr;
}

uint32 UAcTradeDomain::FindSplitFragment(uint64 RequestId) const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (SplitReaderForTesting)
	{
		return SplitReaderForTesting(RequestId);
	}
#endif
	const FAcNativeSessionUpdate* Update = GetNativeSplitUpdate();
	if (!Update)
	{
		return 0;
	}
	const double Now = FPlatformTime::Seconds();
	const FAcNativeInventorySplitPlacement* Placement = Update->InventorySplitPlacements.FindByPredicate(
		[RequestId, Now](const FAcNativeInventorySplitPlacement& Entry)
		{
			return Entry.RequestId == RequestId && Now < Entry.Deadline;
		});
	return Placement ? Placement->ItemId : 0;
}

void UAcTradeDomain::ReportPartialOffer(const FText& Text)
{
	if (UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr)
	{
		Model->ShowLocalNotice(Text.ToString());
	}
}

int32 UAcTradeDomain::GetMaxItems() const
{
	const UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	return static_cast<int32>(Input && Input->UsesNativeGameplayInput() ? AcCore::MaxTradeItems : AC_TRADE_MAX_ITEMS);
}

void UAcTradeDomain::Accept()
{
	if (!IsTradeOpen() || Session.bAccepted || PartialOffer.IsSet())
	{
		return;
	}
	if (IsOverflowing())
	{
		// Never accept what the window cannot show.
		Say(LOCTEXT("Overflow", "More items are offered than this window can show. Clear the trade to go on."),
			EAcUiTone::Warning);
		return;
	}
	if (!Session.SelfItems.IsEmpty() || !Session.PartnerItems.IsEmpty())
	{
		Queue(AC_TRADE_OP_ACCEPT);
	}
}

void UAcTradeDomain::WithdrawAcceptance()
{
	if (IsTradeOpen() && Session.bAccepted)
	{
		Queue(AC_TRADE_OP_DECLINE);
	}
}

void UAcTradeDomain::Clear()
{
	if (IsTradeOpen())
	{
		PartialOffer.Reset();
		bOwnClearSinceAcceptance = true;
		Queue(AC_TRADE_OP_RESET);
	}
}

bool UAcTradeDomain::Close()
{
	if (!IsWindowShown() && !IsTradeOpen())
	{
		return false;
	}
	// The player's own close: the window goes at once, and an open trade is ended (nothing queued behind it has a
	// trade to go to). Closing the window of a trade that has already ended is the window's alone.
	bWindowWanted = false;
	PartialOffer.Reset();
	SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
	if (IsTradeOpen())
	{
		// Hidden until the server closes the trade: it reads open until then.
		bPlayerClosing = true;
		PlayerClosingSeconds = 0.0f;
		Pending.Reset();
		Queue(AC_TRADE_OP_CLOSE);
	}
	else
	{
		RefreshWindow();
	}
	return true;
}

void UAcTradeDomain::Queue(uint32 Operation, uint32 TargetIid)
{
	FTradeRequest& Request = Pending.AddDefaulted_GetRef();
	Request.Operation = Operation;
	Request.TargetIid = TargetIid;
	Request.BridgeEpoch = Session.BridgeEpoch;
	Request.SessionGeneration = Session.SessionGeneration;
	Pump(0.0f);
	RefreshWindow();
}

void UAcTradeDomain::Pump(float Dt)
{
	if (InFlight.IsSet())
	{
		const UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
		const bool bNative = Input && Input->UsesNativeGameplayInput();
		const float Timeout = bNative ? GAcNativeTradeInFlightTimeoutSeconds : GAcTradeInFlightTimeoutSeconds;
		bool bFailed = false;
		InFlight->Seconds += Dt;
		if (bHaveSession && Session.LastRequestSeq == InFlight->Seq)
		{
			const FTradeRequest Answered = InFlight.GetValue();
			InFlight.Reset();
			bFailed = Session.LastResult == AC_TRADE_RESULT_REFUSED;
			const bool bStillWalking = bFailed && Answered.Operation == AC_TRADE_OP_OPEN && DroppedOffer.IsSet() &&
				Session.LastRefusal == static_cast<uint32>(AcCore::ETradeRefusal::ResponseTimeout);
			if (bFailed && Answered.Operation == AC_TRADE_OP_OPEN && !bStillWalking)
			{
				DroppedOffer.Reset();
			}
			if (!bStillWalking)
			{
				Resolve(Answered, Session.LastResult, Session.LastRefusal);
			}
		}
		else if (InFlight->Seconds >= Timeout)
		{
			bFailed = true;
			const uint32 Operation = InFlight->Operation;
			InFlight.Reset();
			if (Operation == AC_TRADE_OP_CLOSE && IsTradeOpen())
			{
				// The trade is still open: its window comes back to say so.
				bPlayerClosing = false;
				bWindowWanted = true;
			}
			if (Operation != AC_TRADE_OP_OPEN || !DroppedOffer.IsSet())
			{
				Say(LOCTEXT("NoAnswer", "The game didn't answer. Try again."), EAcUiTone::Warning);
			}
		}
		if (bNative && bFailed)
		{
			// Actions queued against the failed offer must not run on an offer with missing items.
			Pending.RemoveAll([](const FTradeRequest& Request) { return Request.Operation != AC_TRADE_OP_CLOSE; });
		}
	}
	while (!InFlight.IsSet() && !Pending.IsEmpty())
	{
		FTradeRequest Next = Pending[0];
		if (!Send(Next))
		{
			// The bridge has not taken the last request yet (or is gone): try again next tick.
			break;
		}
		Pending.RemoveAt(0);
		InFlight = Next;
	}
}

bool UAcTradeDomain::Send(FTradeRequest& Request)
{
	// Sent for the trade it was asked for, never the current one: the bridge refuses it as stale for any other.
#if WITH_DEV_AUTOMATION_TESTS
	if (RequestSinkForTesting)
	{
		return RequestSinkForTesting(Request.BridgeEpoch, Request.SessionGeneration, Request.Operation, Request.TargetIid,
			Request.Seq);
	}
#endif
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	if (Input && Input->UsesNativeGameplayInput())
	{
		++NativeRequestSequence;
		if (!NativeRequestSequence)
		{
			++NativeRequestSequence;
		}
		Request.Seq = NativeRequestSequence;
		return Input->RequestNativeTrade(Request.BridgeEpoch, Request.SessionGeneration, Request.Operation,
			Request.TargetIid, Request.Seq);
	}
	FAcBridgeInputWriter* Writer = Input ? Input->GetWriter() : nullptr;
	return Writer && Writer->EnsureOpen() && Writer->SubmitTradeRequest(Request.BridgeEpoch, Request.SessionGeneration,
		Request.Operation, Request.TargetIid, Request.Seq);
}

void UAcTradeDomain::Resolve(const FTradeRequest& Request, uint32 Result, uint32 Refusal)
{
	if (Result != AC_TRADE_RESULT_REFUSED)
	{
		return;
	}
	if (Request.Operation == AC_TRADE_OP_CLOSE)
	{
		if (!IsTradeOpen())
		{
			// Ended already: what the player asked for.
			return;
		}
		// The trade is still open: its window comes back to say so.
		bPlayerClosing = false;
		bWindowWanted = true;
	}
	const UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	const FText Text = Refusal == AC_TRADE_REFUSAL_NOT_PEACE && Input && Input->UsesNativeGameplayInput()
		? LOCTEXT("TradeRequiresPeace", "You need to be in peace mode to trade.")
		: RefusalText(Request.Operation, Refusal);
	if (!Text.IsEmpty())
	{
		Say(Text, EAcUiTone::Warning);
	}
}

FText UAcTradeDomain::RefusalText(uint32 Operation, uint32 Refusal)
{
	switch (Refusal)
	{
	case AC_TRADE_REFUSAL_NOT_PEACE:
		// The client says it in retail's words ("You need to be in peace mode to trade.").
		return FText::GetEmpty();
	case AC_TRADE_REFUSAL_ALREADY_TRADING:
		return LOCTEXT("AlreadyTrading", "You're already trading.");
	case AC_TRADE_REFUSAL_BAD_TARGET:
		return Operation == AC_TRADE_OP_OPEN ? LOCTEXT("NotAPlayer", "You can only trade with another player.")
			: LOCTEXT("NoSuchItem", "That item isn't there anymore.");
	case AC_TRADE_REFUSAL_NOT_CARRIED:
		return LOCTEXT("NotCarried", "You can only trade items you are carrying.");
	case AC_TRADE_REFUSAL_ALREADY_ADDED:
		return LOCTEXT("AlreadyAdded", "That's already in the trade.");
	case static_cast<uint32>(AcCore::ETradeRefusal::ContainerNotEmpty):
		return LOCTEXT("PackNotEmpty", "Empty the pack before trading it.");
	case static_cast<uint32>(AcCore::ETradeRefusal::ServerRejected):
		return Operation == AC_TRADE_OP_ADD
			? LOCTEXT("TradeAddRejected", "The server refused to add that item to the trade.")
			: LOCTEXT("TradeServerRejected", "The server refused the trade action.");
	case static_cast<uint32>(AcCore::ETradeRefusal::ResponseTimeout):
		return Operation == AC_TRADE_OP_OPEN
			? LOCTEXT("TradeOpenTimeout", "The server did not answer the trade request.")
			: LOCTEXT("TradeActionTimeout", "The server did not confirm the trade action. Close the trade before continuing.");
	case static_cast<uint32>(AcCore::ETradeRefusal::EmptyOffer):
		return LOCTEXT("EmptyOffer", "There are no items in the trade.");
	case AC_TRADE_REFUSAL_LIST_FULL:
		return LOCTEXT("ListFull", "The trade can't hold any more items.");
	case AC_TRADE_REFUSAL_OVERFLOW:
		return LOCTEXT("Overflow", "More items are offered than this window can show. Clear the trade to go on.");
	case AC_TRADE_REFUSAL_NOT_TRADING:
	case AC_TRADE_REFUSAL_STALE:
		return LOCTEXT("NotTrading", "The trade has ended.");
	default:
		return LOCTEXT("Unavailable", "Trading isn't available right now.");
	}
}

void UAcTradeDomain::Say(const FText& Text, EAcUiTone Tone)
{
	if (IsWindowShown())
	{
		SetStatus(Text, Tone);
		RefreshWindow();
	}
	else if (Notifications)
	{
		Notifications->Post(Text, EAcNotificationSeverity::Warning);
	}
}

void UAcTradeDomain::SetStatus(const FText& Text, EAcUiTone Tone)
{
	Status = Text;
	StatusTone = Tone;
}

void UAcTradeDomain::RefreshWindow()
{
	if (IsWindowShown())
	{
		EnsureWindow();
	}
	if (Window)
	{
		Window->Refresh();
	}
	if (!IsWindowShown())
	{
		TeardownWindow();
	}
}

void UAcTradeDomain::EnsureWindow()
{
	if (Window)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	Window = CreateWidget<UAcTradeWidget>(World, UAcTradeWidget::StaticClass());
	if (Window)
	{
		Window->SetTradeDomain(this);
		UAcUiWindowManager::PresentIn(Subsystem, Window);
	}
}

void UAcTradeDomain::TeardownWindow()
{
	if (Window && !bWindowInjected)
	{
		Window->RemoveFromParent();
		Window->SetTradeDomain(nullptr);
		Window = nullptr;
	}
}

#if WITH_DEV_AUTOMATION_TESTS
void UAcTradeDomain::ConnectForTesting(UAcTradeWidget* InWindow, UAcInventoryDomain* InInventory,
	UAcNotificationsDomain* InNotifications,
	TFunction<bool(uint32 BridgeEpoch, uint32 SessionGeneration, uint32 Operation, uint32 TargetIid,
		uint32& OutPublishSeq)> RequestSink,
	TFunction<uint32(uint64 RequestId)> SplitReader)
{
	Window = InWindow;
	bWindowInjected = InWindow != nullptr;
	if (Window)
	{
		Window->SetTradeDomain(this);
	}
	InventoryDomain = InInventory;
	Notifications = InNotifications;
	RequestSinkForTesting = MoveTemp(RequestSink);
	SplitReaderForTesting = MoveTemp(SplitReader);
}

void UAcTradeDomain::ApplyForTesting(const FAcTradeSessionState* InSession, bool bInWorldNow, float Dt)
{
	bInWorld = bInWorldNow;
	Advance(InSession, Dt);
}
#endif

#undef LOCTEXT_NAMESPACE
