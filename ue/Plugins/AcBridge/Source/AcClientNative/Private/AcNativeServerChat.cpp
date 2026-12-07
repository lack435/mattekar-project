#include "AcNativeSessionWorker.h"

#include "AcNativeDecalChannel.h"
#include "AcCore/AcCommunicationEvents.h"
#include "Misc/ScopeLock.h"

void FAcNativeSessionWorker::HandleGameplayText(const uint8* Data, size_t Size)
{
	FAcNativeGameplayText Text;
	if (!AcDecodeNativeGameplayText(Data, Size, Text))
	{
		return;
	}
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load() || (Text.Emote == EAcNativeEmote::Soul && Text.SpeakerId == PlayerId))
	{
		return;
	}
	if (Text.bRangedSpeech)
	{
		if (!IsRangedSpeechHeardLocked(Text))
		{
			return;
		}
	}
	// Retail's legacy channel handler checks with an empty sender, even when it displays a name.
	else if ((Text.bSpeech || Text.bChannelBroadcast) && IsChatSquelchedLocked(Text, Text.bSpeech))
	{
		return;
	}
	ObserveTellLocked(Text);
	FAcNativeCombatFeedback Feedback;
	if (AcParseNativeMagicCombatFeedback(Text, Feedback))
	{
		PublishServerChatLocked({MoveTemp(Feedback)}, Data, Size, FPlatformTime::Seconds());
		return;
	}
	PublishServerChatLocked({MoveTemp(Text)}, Data, Size, FPlatformTime::Seconds());
}

// Only the observed server text forms the host projects through ChatBoxMessage.
static bool HasServerChatCallback(const FAcNativeUiEvent& UiEvent, const uint8* Data, size_t Size)
{
	if (const FAcNativeCombatFeedback* Combat = std::get_if<FAcNativeCombatFeedback>(&UiEvent.Payload);
		Combat && ((Combat->Flags & AC_UI_COMBAT_TEXT)
			|| ((Combat->Flags & AC_UI_COMBAT_EVASION) && !(Combat->Flags & AC_UI_COMBAT_OUTGOING))))
	{
		return true;
	}
	AcCore::FCommunicationEvent Event;
	if (!AcCore::DecodeCommunicationEvent(Data, Size, Event))
	{
		return false;
	}
	using AcCore::ECommunicationEventType;
	return Event.Type == ECommunicationEventType::TextboxString || Event.Type == ECommunicationEventType::HearSpeech
		|| Event.Type == ECommunicationEventType::HearRangedSpeech || Event.Type == ECommunicationEventType::HearDirectSpeech;
}

void FAcNativeSessionWorker::PublishResolvedServerChatLocked(FAcNativeUiEvent Event)
{
	if (Phase == EAcNativeSessionPhase::Entering)
	{
		if (FAcNativeGameplayText* Text = std::get_if<FAcNativeGameplayText>(&Event.Payload);
			Text && EntryText.Num() < MaxEntryText)
		{
			EntryText.Add(MoveTemp(*Text));
		}
	}
	else if (Phase == EAcNativeSessionPhase::InWorld && !bCloseRequested.load())
	{
		AppendUiEvent(MoveTemp(Event));
	}
}

void FAcNativeSessionWorker::PublishServerChatLocked(FAcNativeUiEvent Event, const uint8* Data, size_t Size, double Now)
{
	if (!Decal || !bDecalHostActive.load() || !HasServerChatCallback(Event, Data, Size))
	{
		PublishResolvedServerChatLocked(MoveTemp(Event));
		return;
	}
	if (PendingServerChatOffers.Num() >= MaxServerChatOffers)
	{
		// Queue pressure falls back to normal display, never to silently losing a server line.
		FServerChatOffer& Oldest = PendingServerChatOffers[0];
		if (Oldest.State != EChatOfferState::Eaten)
		{
			PublishResolvedServerChatLocked(MoveTemp(Oldest.Event));
		}
		PendingServerChatOffers.RemoveAt(0);
	}
	NextServerChatOfferSequence = NextServerChatOfferSequence + 1 ? NextServerChatOfferSequence + 1 : 1;
	FServerChatOffer& Offer = PendingServerChatOffers.AddDefaulted_GetRef();
	Offer.Sequence = NextServerChatOfferSequence;
	Offer.Event = MoveTemp(Event);
	Offer.Deadline = Now + ChatOfferSeconds;
	if (!Decal->RecordServerChat(Offer.Sequence, Data, static_cast<uint32>(Size)))
	{
		Offer.State = EChatOfferState::Release;
	}
}

AcDecal::EResult FAcNativeSessionWorker::AnswerServerChatOffer(const AcDecal::FRequest& Request, double Now)
{
	if (!Request.First || Request.Second > AcDecal::ChatCommandHandling || Request.Third
		|| Request.ConfirmationRecord || Request.Quantity || Request.AutoStack)
	{
		return AcDecal::EResult::InvalidArgument;
	}
	FScopeLock Lock(&UpdateMutex);
	FServerChatOffer* Offer = PendingServerChatOffers.FindByPredicate([&Request](const FServerChatOffer& Candidate)
	{
		return Candidate.Sequence == Request.First && Candidate.State == EChatOfferState::Open;
	});
	if (!Offer || Now >= Offer->Deadline)
	{
		return AcDecal::EResult::StaleConfirmation;
	}
	if (Request.Second == AcDecal::ChatCommandHandling)
	{
		if (!Offer->bAcknowledged)
		{
			Offer->Deadline = Now + ChatAnswerSeconds;
			Offer->bAcknowledged = true;
		}
	}
	else
	{
		Offer->State = Request.Second ? EChatOfferState::Eaten : EChatOfferState::Release;
	}
	return AcDecal::EResult::Succeeded;
}

void FAcNativeSessionWorker::ReleaseServerChatOffers(double Now)
{
	FScopeLock Lock(&UpdateMutex);
	bool bEarlierHeld = false;
	for (FServerChatOffer& Offer : PendingServerChatOffers)
	{
		if (Offer.State != EChatOfferState::Open)
		{
			continue;
		}
		if (!bDecalHostActive.load())
		{
			Offer.State = EChatOfferState::Release;
			continue;
		}
		if (bEarlierHeld && !Offer.bAcknowledged)
		{
			Offer.Deadline = FMath::Max(Offer.Deadline, Now + ChatOfferSeconds);
			continue;
		}
		if (Now >= Offer.Deadline)
		{
			Offer.State = EChatOfferState::Release;
			continue;
		}
		bEarlierHeld |= Offer.bAcknowledged;
	}
	int32 Resolved = 0;
	while (Resolved < PendingServerChatOffers.Num() && PendingServerChatOffers[Resolved].State != EChatOfferState::Open)
	{
		FServerChatOffer& Offer = PendingServerChatOffers[Resolved++];
		if (Offer.State == EChatOfferState::Release)
		{
			PublishResolvedServerChatLocked(MoveTemp(Offer.Event));
		}
	}
	PendingServerChatOffers.RemoveAt(0, Resolved);
}
