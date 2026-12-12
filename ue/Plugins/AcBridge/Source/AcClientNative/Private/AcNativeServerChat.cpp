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

// #7502: offer the printed line when there is no raw ServerChat callback.
static bool FindServerChatLine(const FAcNativeUiEvent& UiEvent, FString& OutLine, uint32& OutChatType)
{
	if (const FAcNativeCombatFeedback* Combat = std::get_if<FAcNativeCombatFeedback>(&UiEvent.Payload))
	{
		OutLine = AcFormatCombatLine(*Combat);
		// Retail's attacker and defender notification colors (re/offsets/chat.md).
		OutChatType = (Combat->Flags & AC_UI_COMBAT_OUTGOING) ? 0x16u : 0x15u;
		return !OutLine.IsEmpty();
	}
	const FAcNativeGameplayText* Text = std::get_if<FAcNativeGameplayText>(&UiEvent.Payload);
	if (!Text || Text->bScreen || Text->Text.IsEmpty() || (Text->bSpeech && Text->Emote == EAcNativeEmote::None))
	{
		return false;
	}
	// The host adds the line's one break; a text that already ends in one (a channel list) would get two.
	OutLine = Text->Text;
	while (!OutLine.IsEmpty() && (OutLine[OutLine.Len() - 1] == TEXT('\n') || OutLine[OutLine.Len() - 1] == TEXT('\r')))
	{
		OutLine.LeftChopInline(1, EAllowShrinking::No);
	}
	OutChatType = Text->ChatType;
	return !OutLine.IsEmpty();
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

void FAcNativeSessionWorker::PublishServerChatOfferLocked(FServerChatOffer& Offer)
{
	if (Offer.State == EChatOfferState::Eaten)
	{
		FAcNativeCombatFeedback* Feedback = std::get_if<FAcNativeCombatFeedback>(&Offer.Event.Payload);
		if (!Feedback)
		{
			return;
		}
		// #7834: the filter eats only the chat line. Floating combat text, the kill skull and the other combat
		// consumers still need the event, whether the line was offered raw (an evasion, victim or killer prose,
		// a magic hit) or as the line the session prints (a weapon hit). Chat filters such as Virindi Chat
		// System eat every line they re-route.
		Feedback->bChatHidden = true;
	}
	PublishResolvedServerChatLocked(MoveTemp(Offer.Event));
}

void FAcNativeSessionWorker::PublishServerChatLocked(FAcNativeUiEvent Event, const uint8* Data, size_t Size, double Now)
{
	const bool bServerMessage = Data && HasServerChatCallback(Event, Data, Size);
	FString Line;
	uint32 ChatType = 0;
	if (!Decal || !bDecalHostActive.load() || (!bServerMessage && !FindServerChatLine(Event, Line, ChatType)))
	{
		PublishResolvedServerChatLocked(MoveTemp(Event));
		return;
	}
	if (PendingServerChatOffers.Num() >= MaxServerChatOffers)
	{
		// Queue pressure falls back to normal display, never to silently losing a server line.
		PublishServerChatOfferLocked(PendingServerChatOffers[0]);
		PendingServerChatOffers.RemoveAt(0);
	}
	NextServerChatOfferSequence = NextServerChatOfferSequence + 1 ? NextServerChatOfferSequence + 1 : 1;
	FServerChatOffer& Offer = PendingServerChatOffers.AddDefaulted_GetRef();
	Offer.Sequence = NextServerChatOfferSequence;
	Offer.Event = MoveTemp(Event);
	Offer.Deadline = Now + ChatOfferSeconds;
	const bool bRecorded = bServerMessage ? Decal->RecordServerChat(Offer.Sequence, Data, static_cast<uint32>(Size))
		: Decal->RecordServerChatLine(Offer.Sequence, ChatType, Line);
	if (!bRecorded)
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
		PublishServerChatOfferLocked(PendingServerChatOffers[Resolved++]);
	}
	PendingServerChatOffers.RemoveAt(0, Resolved);
}
