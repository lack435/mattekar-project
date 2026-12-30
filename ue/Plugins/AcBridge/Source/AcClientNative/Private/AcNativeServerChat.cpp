#include "AcNativeSessionWorker.h"

#include "AcNativeCombat.h"
#include "AcNativeDecalChannel.h"
#include "AcNativeSpeakerMarker.h"
#include "AcNativeWireText.h"
#include "AcCore/AcCommunicationEvents.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcNativeServerChat, Log, All);

void FAcNativeSessionWorker::HandleGameplayText(const uint8* Data, size_t Size)
{
	FAcNativeGameplayText Text;
	if (!AcDecodeNativeGameplayText(Data, Size, Text))
	{
		return;
	}
	// An error's sentence refuses the player's item action only while one waits for its answer, and may be the spell's
	// while one of those waits too.
	Text.bRefusal &= PendingInventory.Type != AcCore::EInventoryActionType::None && !CastAwaitingDone && !SpellDeadline;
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
	if (Text.bServerText && !Text.ChatType &&
		Housing.ObserveChatLine(AcEncodeNativeWireText(Text.Text), FPlatformTime::Seconds()))
	{
		return;
	}
	const bool bFiltered = Text.bServerText && IsChatTypeFilteredLocked(Text.ChatType);
	// A plugin gets a rewritten line as retail printed it, not the message it came from.
	bool bRewritten = false;
	if (!Text.bSpeech && !Text.bChannelBroadcast && !FilterPlayerKillerDeathLocked(Text, bRewritten))
	{
		return;
	}
	if (Text.bSpeech && Text.Emote != EAcNativeEmote::Soul && Text.SpeakerId != PlayerId &&
		AcNativeSpeakerMarker::IsGarbled(Text.SpeakerMarker, WorldState.GetQualities()))
	{
		AcNativeSpeakerMarker::Garble(Text, FMath::RandHelper(AcNativeSpeakerMarker::GestureCount));
		bRewritten = true;
	}
	if (bRewritten)
	{
		if (bFiltered)
		{
			return;
		}
		PublishServerChatLocked({MoveTemp(Text)}, nullptr, 0, FPlatformTime::Seconds());
		return;
	}
	FAcNativeCombatFeedback Feedback;
	if (AcParseNativeMagicCombatFeedback(Text, Feedback))
	{
		// The filter hides the line; the floating numbers are not chat.
		Feedback.bChatHidden = bFiltered;
		PublishServerChatLocked({MoveTemp(Feedback)}, Data, Size, FPlatformTime::Seconds());
		return;
	}
	if (bFiltered)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	// Decided as the line arrives, kept out of chat once the Decal plugins have seen it.
	Text.bPluginQuestList = FAcNativeQuestListFilter::IsReply(Text) && QuestList.TakesReply(Now);
	PublishServerChatLocked({MoveTemp(Text)}, Data, Size, Now);
}

// Retail's TextboxString handler (re/wire/communication-events.md, "Player killer deaths"): a server tags its
// announcement of one player killing another. Only a player who asked to hear those sees it, without the tag.
bool FAcNativeSessionWorker::FilterPlayerKillerDeathLocked(FAcNativeGameplayText& InOutText, bool& bOutRewritten) const
{
	static const TCHAR* const Tag = TEXT("[PKDe]");
	constexpr uint32 HearPlayerKillerDeathsOptionId = 52;
	bOutRewritten = false;
	if (!InOutText.Text.Contains(Tag, ESearchCase::CaseSensitive))
	{
		return true;
	}
	if (!IsPlayerOptionEnabled(HearPlayerKillerDeathsOptionId))
	{
		return false;
	}
	InOutText.Text.ReplaceInline(Tag, TEXT(""), ESearchCase::CaseSensitive);
	InOutText.Text.TrimEndInline();
	bOutRewritten = true;
	return !InOutText.Text.IsEmpty();
}

// Retail prints a death to everyone near except the two in it, who get their own lines (re/wire/magic-combat-events.md).
void FAcNativeSessionWorker::ObserveNearbyDeathLocked(const AcCore::FInboundMessage& Message, double Now)
{
	const auto* Event = std::get_if<AcCore::FMagicCombatEvent>(&Message.Payload);
	if (!Event || Event->Type != AcCore::EMagicCombatEventType::PlayerDeath || !Event->VictimId || !Event->KillerId ||
		*Event->VictimId == PlayerId || *Event->KillerId == PlayerId ||
		Phase != EAcNativeSessionPhase::InWorld || bCloseRequested.load())
	{
		return;
	}
	if (const std::string* Text = std::get_if<std::string>(&Event->Payload); Text && !Text->empty())
	{
		FAcNativeGameplayText Line;
		Line.Text = AcDecodeNativeCombatNarrowText(*Text);
		PublishServerChatLocked({MoveTemp(Line)}, nullptr, 0, Now);
	}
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
	OutLine = Text->DecalText.IsEmpty() ? Text->Text : Text->DecalText;
	while (!OutLine.IsEmpty() && (OutLine[OutLine.Len() - 1] == TEXT('\n') || OutLine[OutLine.Len() - 1] == TEXT('\r')))
	{
		OutLine.LeftChopInline(1, EAllowShrinking::No);
	}
	OutChatType = Text->ChatType;
	return !OutLine.IsEmpty();
}

void FAcNativeSessionWorker::PublishResolvedServerChatLocked(FAcNativeUiEvent Event, double Now)
{
	if (const FAcNativeGameplayText* Text = std::get_if<FAcNativeGameplayText>(&Event.Payload);
		Text && Text->bPluginQuestList && QuestList.Hold(*Text, Now))
	{
		return;
	}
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

void FAcNativeSessionWorker::NotePlayerQuestRequestLocked(double Now)
{
	for (FAcNativeGameplayText& Line : QuestList.NotePlayerRequest(Now))
	{
		Line.bPluginQuestList = false;
		PublishResolvedServerChatLocked({MoveTemp(Line)}, Now);
	}
}

void FAcNativeSessionWorker::PublishServerChatOfferLocked(FServerChatOffer& Offer, double Now)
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
	PublishResolvedServerChatLocked(MoveTemp(Offer.Event), Now);
}

void FAcNativeSessionWorker::PublishServerChatLocked(FAcNativeUiEvent Event, const uint8* Data, size_t Size, double Now)
{
	if (const FAcNativeCombatFeedback* Feedback = std::get_if<FAcNativeCombatFeedback>(&Event.Payload);
		Feedback && Feedback->bChatHidden)
	{
		// The player's own filter hides the line, so retail never printed it for a plugin to see.
		PublishResolvedServerChatLocked(MoveTemp(Event), Now);
		return;
	}
	const bool bServerMessage = Data && HasServerChatCallback(Event, Data, Size);
	FString Line;
	uint32 ChatType = 0;
	if (!Decal || !bDecalHostActive.load() || (!bServerMessage && !FindServerChatLine(Event, Line, ChatType)))
	{
		PublishResolvedServerChatLocked(MoveTemp(Event), Now);
		return;
	}
	if (PendingServerChatOffers.Num() >= MaxServerChatOffers)
	{
		// Queue pressure falls back to normal display, never to silently losing a server line.
		PublishServerChatOfferLocked(PendingServerChatOffers[0], Now);
		PendingServerChatOffers.RemoveAt(0);
	}
	NextServerChatOfferSequence = NextServerChatOfferSequence + 1 ? NextServerChatOfferSequence + 1 : 1;
	FServerChatOffer& Offer = PendingServerChatOffers.AddDefaulted_GetRef();
	Offer.Sequence = NextServerChatOfferSequence;
	Offer.Event = MoveTemp(Event);
	Offer.Deadline = Now + GetChatPickupSeconds();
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
	const int32 Index = PendingServerChatOffers.IndexOfByPredicate([&Request](const FServerChatOffer& Candidate)
	{
		return Candidate.Sequence == Request.First && Candidate.State == EChatOfferState::Open;
	});
	if (Index == INDEX_NONE || Now >= PendingServerChatOffers[Index].Deadline)
	{
		return AcDecal::EResult::StaleConfirmation;
	}
	FServerChatOffer* Offer = &PendingServerChatOffers[Index];
	NoteChatHostAnswered();
	// The sidecar reads its offers in order, one at a time. While it is working through a burst (a startup
	// /myquests reply of hundreds of lines), each later line's pickup window runs from this answer, not from
	// its arrival: otherwise every line past the first few hundred milliseconds of work shows before its
	// plugin could eat it. A sidecar that stops answering still releases them one window later.
	for (int32 Later = Index + 1; Later < PendingServerChatOffers.Num(); ++Later)
	{
		FServerChatOffer& Waiting = PendingServerChatOffers[Later];
		if (Waiting.State == EChatOfferState::Open && !Waiting.bAcknowledged)
		{
			Waiting.Deadline = FMath::Max(Waiting.Deadline, Now + GetChatPickupSeconds());
		}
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

// What an expired line was, for the log: never its text or its speaker.
static FString DescribeServerChat(const FAcNativeUiEvent& Event)
{
	if (std::holds_alternative<FAcNativeCombatFeedback>(Event.Payload))
	{
		return TEXT("combat");
	}
	const FAcNativeGameplayText* Text = std::get_if<FAcNativeGameplayText>(&Event.Payload);
	if (!Text)
	{
		return TEXT("other");
	}
	return FString::Printf(TEXT("%s type 0x%02X"), Text->bSpeech ? TEXT("speech") : Text->bServerText ? TEXT("server text")
		: TEXT("text"), Text->ChatType);
}

void FAcNativeSessionWorker::ReleaseServerChatOffers(double Now)
{
	FScopeLock Lock(&UpdateMutex);
	bool bEarlierHeld = false;
	int32 Expired = 0;
	TMap<FString, int32> ExpiredKinds;
	const double Window = GetChatPickupSeconds();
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
			Offer.Deadline = FMath::Max(Offer.Deadline, Now + GetChatPickupSeconds());
			continue;
		}
		if (Now >= Offer.Deadline)
		{
			Offer.State = EChatOfferState::Release;
			ChatHostAnsweringGeneration = 0;
			++Expired;
			++ExpiredKinds.FindOrAdd(DescribeServerChat(Offer.Event));
			continue;
		}
		bEarlierHeld |= Offer.bAcknowledged;
	}
	if (Expired)
	{
		// A line a plugin would have eaten shows (#8419). The count and kinds only: the log never carries chat text.
		TArray<FString> Kinds;
		for (const TPair<FString, int32>& Kind : ExpiredKinds)
		{
			Kinds.Add(FString::Printf(TEXT("%d %s"), Kind.Value, *Kind.Key));
		}
		UE_LOG(LogAcNativeServerChat, Log, TEXT("%d server chat line(s) were not picked up by the Decal plugin host "
			"within %.1f s and show unfiltered: %s"), Expired, Window, *FString::Join(Kinds, TEXT(", ")));
	}
	int32 Resolved = 0;
	while (Resolved < PendingServerChatOffers.Num() && PendingServerChatOffers[Resolved].State != EChatOfferState::Open)
	{
		PublishServerChatOfferLocked(PendingServerChatOffers[Resolved++], Now);
	}
	PendingServerChatOffers.RemoveAt(0, Resolved);
}
