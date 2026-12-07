#include "AcInscriptionDomain.h"

#include "AcBookCodePage.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcInventoryDomain.h"
#include "AcLobbyDomain.h"
#include "AcNativeInscription.h"
#include "AcNotificationsDomain.h"
#include "AcUiInventoryModel.h"

#define LOCTEXT_NAMESPACE "MattekarInscription"

/** An inscription the bridge has not answered in this long is said to be slow (it stays in flight). */
static constexpr float GAcInscriptionInFlightTimeoutSeconds = 3.0f;
/** The item is appraised again within this long of the send, or not at all (its tooltip then waits for a hover). */
static constexpr float GAcInscriptionRefreshWaitSeconds = 5.0f;

void UAcInscriptionDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	// Both registered before this domain (AcBridgeSubsystem.cpp).
	Inventory = Owner.GetDomain<UAcInventoryDomain>();
	Notifications = Owner.GetDomain<UAcNotificationsDomain>();
	if (Inventory)
	{
		Inventory->SetInscription(this);
	}
}

void UAcInscriptionDomain::Deinitialize()
{
	OnBridgeLost();
	if (Inventory)
	{
		Inventory->SetInscription(nullptr);
	}
	Inventory = nullptr;
	Notifications = nullptr;
	Subsystem = nullptr;
}

void UAcInscriptionDomain::OnBridgeLost()
{
	// The bridge that would have answered is gone; a new one answers a request it finds as stale.
	InFlight.Reset();
	RefreshIid = 0u;
	RefreshSeconds = 0.0f;
}

void UAcInscriptionDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Ctx;
	if (!Subsystem)
	{
		return;
	}
	FAcInscriptionAnswer Answer;
	const FAcBridgeReader* Reader = Subsystem->GetReader();
	const bool bRead = Reader && Reader->ReadInscriptionAnswer(Answer);
	Advance(bRead ? &Answer : nullptr, Dt);
}

EAcInscriptionAvailability UAcInscriptionDomain::GetAvailability(int64 Iid) const
{
	const UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	FAcUiInventoryDetail Detail;
	if (!Model || !Model->GetItemDetail(Iid, Detail))
	{
		return EAcInscriptionAvailability::None;
	}
	const FAcItemInscription& Inscription = Detail.Extras.Inscription;
	if (!Inscription.Has(AC_ITEM_INSCRIPTION_READ) || !Inscription.Has(AC_ITEM_INSCRIPTION_INSCRIBABLE))
	{
		return EAcInscriptionAvailability::None;
	}
	FAcUiInventoryItem Item;
	if (!Model->FindItem(Iid, Item))
	{
		return EAcInscriptionAvailability::NotCarried;
	}
	// Carried now, so only someone else's name keeps it from the player. EDITABLE also needed the item carried when
	// it was appraised, so the scribe's own bit decides (an item the player inscribed, appraised before pickup).
	if (!Inscription.ScribeName.IsEmpty() && !Inscription.Has(AC_ITEM_INSCRIPTION_SCRIBE_IS_PLAYER))
	{
		return EAcInscriptionAvailability::OtherScribe;
	}
	if ((Detail.Flags & AC_ITEM_DETAIL_FLAG_TEXT_TRUNCATED) != 0)
	{
		return EAcInscriptionAvailability::TooLong;
	}
	return InFlight.IsSet() ? EAcInscriptionAvailability::Busy : EAcInscriptionAvailability::Available;
}

FString UAcInscriptionDomain::GetInscription(int64 Iid) const
{
	const UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	FAcUiInventoryDetail Detail;
	return Model && Model->GetItemDetail(Iid, Detail) && Detail.TextState == AC_ITEM_DETAIL_KNOWN ? Detail.Text : FString();
}

FString UAcInscriptionDomain::GetScribeName(int64 Iid) const
{
	const UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	FAcUiInventoryDetail Detail;
	return Model && Model->GetItemDetail(Iid, Detail) ? Detail.Extras.Inscription.ScribeName : FString();
}

FString UAcInscriptionDomain::FilterText(const FString& Typed)
{
	// One byte a character in Windows-1252; the detail reads it back as UTF-8, so the limit is that length.
	const int32 Limit = static_cast<int32>(AC_INSCRIPTION_TEXT_MAX) - 1;
	FString Text = AcBookCodePage::FilterPageText(Typed, Limit);
	while (!Text.IsEmpty() && FTCHARToUTF8(*Text, Text.Len()).Length() > Limit)
	{
		Text.LeftChopInline(1, EAllowShrinking::No);
	}
	return Text;
}

bool UAcInscriptionDomain::Inscribe(int64 Iid, const FString& Text)
{
	if (GetAvailability(Iid) != EAcInscriptionAvailability::Available || !Inventory || !Inventory->GetModel())
	{
		return false;
	}
	const FString Filtered = FilterText(Text);
	// Retail sends only a change (ItemExamineUI::HandleInscriptionLosingFocus): erasing needs an inscription to erase.
	if (Filtered.Equals(GetInscription(Iid), ESearchCase::CaseSensitive) ||
		(Filtered.IsEmpty() && GetScribeName(Iid).IsEmpty()))
	{
		return false;
	}
	FInscriptionRequest Request;
	Request.Iid = static_cast<uint32>(Iid);
	Request.Text = Filtered;
	if (!Send(Request))
	{
		Say(FText::Format(LOCTEXT("NotSent", "Couldn't inscribe {0}. Try again."), ItemName(Request.Iid)), true);
		return false;
	}
	InFlight = Request;
	return true;
}

bool UAcInscriptionDomain::Send(FInscriptionRequest& Request)
{
	const uint32 BridgeEpoch = Inventory->GetModel()->GetBridgeEpoch();
#if WITH_DEV_AUTOMATION_TESTS
	if (RequestSinkForTesting)
	{
		return RequestSinkForTesting(BridgeEpoch, Request.Iid, Request.Text, Request.Seq);
	}
#endif
	if (Subsystem && Subsystem->GetReader() && Subsystem->GetReader()->IsNative())
	{
		UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>();
		FAcUiInventoryDetail Detail;
		if (!Lobby || !Inventory->GetModel()->GetItemDetail(Request.Iid, Detail))
		{
			return false;
		}
		FAcNativeInscriptionCommand Command;
		Command.PlayerId = Inventory->GetModel()->GetPlayerIid();
		Command.ItemId = Request.Iid;
		Command.AppraisalGeneration = static_cast<uint32>(Detail.SourceGeneration);
		char Bytes[AC_INSCRIPTION_TEXT_MAX];
		int32 Length = 0;
		if (!AcBookCodePage::Encode(Request.Text, Bytes, UE_ARRAY_COUNT(Bytes), Length))
		{
			return false;
		}
		Command.Text.assign(Bytes, Length);
		return Lobby->RequestNativeInscription(BridgeEpoch, MoveTemp(Command), Request.Seq);
	}
	FAcBridgeInputWriter* Writer = Subsystem ? Subsystem->GetInputWriter() : nullptr;
	if (!Writer || !Writer->EnsureOpen())
	{
		return false;
	}
	return Writer->SubmitInscription(BridgeEpoch, Request.Iid, Request.Text, Request.Seq);
}

void UAcInscriptionDomain::Advance(const FAcInscriptionAnswer* Answer, float Dt)
{
	if (InFlight.IsSet())
	{
		InFlight->Seconds += Dt;
		if (Answer && Answer->Seq == InFlight->Seq)
		{
			const FInscriptionRequest Answered = InFlight.GetValue();
			InFlight.Reset();
			Resolve(Answered, *Answer);
		}
		else if (InFlight->Seconds >= GAcInscriptionInFlightTimeoutSeconds && !InFlight->bSaidLate)
		{
			// Published, so the bridge may still send it: it stays in flight until the bridge answers or goes away.
			InFlight->bSaidLate = true;
			Say(LOCTEXT("NoAnswer", "The inscription hasn't gone yet."), true);
		}
	}
	PumpRefresh(Dt);
}

void UAcInscriptionDomain::Resolve(const FInscriptionRequest& Request, const FAcInscriptionAnswer& Answer)
{
	const FText Name = ItemName(Request.Iid);
	if (Answer.Result == AC_INSCRIPTION_RESULT_SENT || Answer.Refusal == AC_INSCRIPTION_REFUSAL_STALE)
	{
		// The server answers nothing, and may still refuse it: the item's next appraisal (its tooltip) says what it kept.
		// A stale refusal also refreshes authority after native cache eviction; the player explicitly retries the write.
		RefreshIid = Request.Iid;
		RefreshSeconds = 0.0f;
		PumpRefresh(0.0f);
		if (Answer.Result == AC_INSCRIPTION_RESULT_SENT)
		{
			return;
		}
	}
	switch (Answer.Refusal)
	{
	case AC_INSCRIPTION_REFUSAL_NO_ITEM:
	case AC_INSCRIPTION_REFUSAL_NOT_OWNED:
		Say(FText::Format(LOCTEXT("NotCarried", "You need to carry {0} to inscribe it."), Name), true);
		break;
	case AC_INSCRIPTION_REFUSAL_NOT_INSCRIBABLE:
		Say(FText::Format(LOCTEXT("NotInscribable", "{0} can't be inscribed."), Name), true);
		break;
	case AC_INSCRIPTION_REFUSAL_OTHER_SCRIBE:
		Say(FText::Format(LOCTEXT("OtherScribe", "Someone else inscribed {0}."), Name), true);
		break;
	default:
		Say(FText::Format(LOCTEXT("NotSent", "Couldn't inscribe {0}. Try again."), Name), true);
		break;
	}
}

void UAcInscriptionDomain::PumpRefresh(float Dt)
{
	if (RefreshIid == 0u || !Inventory)
	{
		return;
	}
	RefreshSeconds += Dt;
	if (Inventory->RequestItemDetails(RefreshIid) || RefreshSeconds >= GAcInscriptionRefreshWaitSeconds)
	{
		RefreshIid = 0u;
		RefreshSeconds = 0.0f;
	}
}

FText UAcInscriptionDomain::ItemName(uint32 Iid) const
{
	const UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	FAcUiInventoryItem Item;
	return Model && Model->FindItem(Iid, Item) && !Item.Name.IsEmpty() ? FText::FromString(Item.Name)
		: LOCTEXT("ThatItem", "that item");
}

void UAcInscriptionDomain::Say(const FText& Text, bool bWarning) const
{
	if (Notifications)
	{
		Notifications->Post(Text, bWarning ? EAcNotificationSeverity::Warning : EAcNotificationSeverity::Info);
	}
}

#if WITH_DEV_AUTOMATION_TESTS
void UAcInscriptionDomain::ConnectForTesting(UAcInventoryDomain* InInventory, UAcNotificationsDomain* InNotifications,
	TFunction<bool(uint32, uint32, const FString&, uint32&)> RequestSink)
{
	Inventory = InInventory;
	Notifications = InNotifications;
	RequestSinkForTesting = MoveTemp(RequestSink);
}

void UAcInscriptionDomain::ApplyAnswerForTesting(const FAcInscriptionAnswer* Answer, float Dt)
{
	Advance(Answer, Dt);
}
#endif

#undef LOCTEXT_NAMESPACE
