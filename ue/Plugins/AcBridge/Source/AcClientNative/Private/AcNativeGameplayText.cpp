#include "AcNativeGameplay.h"
#include "AcNativeCombat.h"
#include "AcNativeSpeakerMarker.h"
#include "AcNativeWeenieErrorText.h"

#include "AcCore/AcCommunicationEvents.h"
#include "AcCore/AcInboundMessages.h"
#include "Containers/StringConv.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcNativeGameplayText, Log, All);

static FString DecodeNativeText(const std::string& Text)
{
	const FUTF8ToTCHAR Decoded(Text.data(), static_cast<int32>(Text.size()));
	return FString(Decoded.Length(), Decoded.Get());
}

static void DecodeEmote(const AcCore::FEmote& Emote, bool bSoul, FAcNativeGameplayText& Out)
{
	Out.Emote = bSoul ? EAcNativeEmote::Soul : EAcNativeEmote::Text;
	Out.bSpeech = true;
	Out.SpeakerId = Emote.SpeakerId;
	Out.SpeakerName = DecodeNativeText(Emote.SpeakerName);
	if (!bSoul)
	{
		Out.SpeakerMarker = AcNativeSpeakerMarker::Take(Out.SpeakerName);
	}
	else
	{
		while (Out.SpeakerName.RemoveFromEnd(TEXT("^")))
		{
		}
	}
	Out.ChatType = 0x0C;
	Out.SpeakerStart = Out.SpeakerName.IsEmpty() ? INDEX_NONE : 0;
	const FString Body = DecodeNativeText(Emote.Text);
	Out.Text = Out.SpeakerName;
	if (!Out.Text.IsEmpty() && !Body.IsEmpty() && Body[0] != TEXT('\''))
	{
		Out.Text += TEXT(' ');
	}
	Out.Text += Body;
}

/** Retail's ChannelSystem::GetChannelName (re/wire/communication-events.md, "Legacy channel speech"). */
static const TCHAR* LegacyChannelName(uint32 ChannelId)
{
	switch (ChannelId)
	{
	case 0x00000001: return TEXT("Abuse");
	case 0x00000002: return TEXT("Admin");
	case 0x00000004: return TEXT("Audit");
	case 0x00000008: return TEXT("Advocate 1");
	case 0x00000010: return TEXT("Advocate 2");
	case 0x00000020: return TEXT("Advocate 3");
	case 0x00000200: return TEXT("Sentinel");
	case 0x00000400: return TEXT("Help");
	case 0x00000800: return TEXT("Fellowship");
	case 0x00001000: return TEXT("Vassals");
	case 0x00002000: return TEXT("Patron");
	case 0x00004000: return TEXT("Monarch");
	case 0x01000000: return TEXT("Co-vassals");
	case 0x02000000: return TEXT("Allegiance");
	case 0x04000000: return TEXT("FellowBroadcast");
	case 0x08000000: return TEXT("Celestial Hand");
	case 0x10000000: return TEXT("Eldrytch Web");
	case 0x20000000: return TEXT("Radiant Blood");
	case 0x40000000: return TEXT("Olthoi");
	default: return TEXT("<unknown>");
	}
}

/** #5915: retail's generic ChannelBroadcast lines, for every channel without its own presentation. */
static bool DecodeNamedChannelBroadcast(const AcCore::FChannelBroadcast& Broadcast, FAcNativeGameplayText& Out)
{
	constexpr uint32 AbuseChannel = 0x1;
	constexpr uint32 HelpChannel = 0x400;
	constexpr uint32 FellowBroadcastChannel = 0x04000000;
	const FString Text = DecodeNativeText(Broadcast.Text);
	const FString Quoted = FString::Printf(TEXT("\"%s\""), *Text);
	const TCHAR* Channel = LegacyChannelName(Broadcast.ChannelId);
	const uint32 SupportType = Broadcast.ChannelId == HelpChannel ? 0x0F : Broadcast.ChannelId == AbuseChannel ? 0x0E : 0;
	if (Broadcast.SpeakerName.empty())
	{
		if (Broadcast.ChannelId == FellowBroadcastChannel)
		{
			// Retail prints the body alone, as Fellowship, with no quotes.
			Out.ChatType = 0x13;
			Out.Text = Text;
		}
		else
		{
			Out.ChatType = SupportType ? SupportType : 0x09;
			Out.Text = FString::Printf(TEXT("You say on the %s channel, %s"), Channel, *Quoted);
		}
	}
	else
	{
		Out.ChatType = SupportType ? SupportType : 0x08;
		Out.SpeakerName = DecodeNativeText(Broadcast.SpeakerName);
		Out.SpeakerStart = 0;
		Out.Text = FString::Printf(TEXT("%s says on the %s channel, %s"), *Out.SpeakerName, Channel, *Quoted);
		// Retail appends this link's format string unformatted, so its id is a literal %s.
		Out.DecalText = FString::Printf(TEXT("<Tell:IIDString:0:%%s>%s<\\Tell> says on the %s channel, %s"),
			*Out.SpeakerName, Channel, *Quoted);
	}
	Out.bChannelBroadcast = true;
	return true;
}

static bool DecodeGroupChat(const AcCore::FChannelBroadcast& Broadcast, FAcNativeGameplayText& Out)
{
	struct FChannelPresentation
	{
		uint32 ChannelId;
		const TCHAR* EchoPrefix;
		const TCHAR* IncomingPrefix;
		const TCHAR* IncomingSuffix;
		uint32 EchoType;
		uint32 IncomingType;
	};
	static constexpr const TCHAR* Says = TEXT(" says, ");
	static constexpr const TCHAR* SaysToYou = TEXT(" says to you, ");
	using Channel = EAcNativeGroupChatChannel;
	static constexpr FChannelPresentation Presentations[] = {
		{uint32(Channel::Fellowship), TEXT("[Fellowship] You say, "), TEXT("[Fellowship] "), Says, 0x13, 0x13},
		{uint32(Channel::Vassals), TEXT("You say to your Vassals, "), TEXT("Your patron "), SaysToYou, 0x0B, 0x0A},
		{uint32(Channel::Patron), TEXT("You say to your Patron, "), TEXT("Your vassal "), SaysToYou, 0x0B, 0x0A},
		{uint32(Channel::Monarch), TEXT("You say to your Monarch, "), TEXT("Your follower "), SaysToYou, 0x0B, 0x0A},
		{uint32(Channel::CoVassals), TEXT("[Co-Vassals] You say, "), TEXT("[Co-Vassals] "), Says, 0x0A, 0x0A},
		{0x02000000u, TEXT("[Allegiance Broadcast] You say, "), TEXT("[Allegiance Broadcast] "), Says, 0x0A, 0x0A},
	};
	for (const FChannelPresentation& Presentation : Presentations)
	{
		if (Presentation.ChannelId != Broadcast.ChannelId)
		{
			continue;
		}
		const FString Quoted = FString::Printf(TEXT("\"%s\""), *DecodeNativeText(Broadcast.Text));
		if (Broadcast.SpeakerName.empty())
		{
			Out.ChatType = Presentation.EchoType;
			Out.Text = Presentation.EchoPrefix + Quoted;
		}
		else
		{
			Out.ChatType = Presentation.IncomingType;
			Out.SpeakerName = DecodeNativeText(Broadcast.SpeakerName);
			Out.SpeakerStart = FCString::Strlen(Presentation.IncomingPrefix);
			Out.Text = Presentation.IncomingPrefix + Out.SpeakerName + Presentation.IncomingSuffix + Quoted;
			// #8321: plugins see retail's sender link; follower metas match their leader's name in it.
			Out.DecalText = FString::Printf(TEXT("%s<Tell:IIDString:0:%s>%s<\\Tell>%s%s"), Presentation.IncomingPrefix,
				*Out.SpeakerName, *Out.SpeakerName, Presentation.IncomingSuffix, *Quoted);
		}
		Out.bChannelBroadcast = true;
		return true;
	}
	return DecodeNamedChannelBroadcast(Broadcast, Out);
}

bool AcDecodeNativeGameplayText(const uint8* Data, size_t Size, FAcNativeGameplayText& Out)
{
	Out = {};
	AcCore::FCommunicationEvent Event;
	if (!AcCore::DecodeCommunicationEvent(Data, Size, Event))
	{
		return false;
	}
	const AcCore::FSpeech* Speech = std::get_if<AcCore::FSpeech>(&Event.Payload);
	if (const AcCore::FDirectSpeech* Direct = std::get_if<AcCore::FDirectSpeech>(&Event.Payload))
	{
		Speech = &Direct->Speech;
		Out.bDirect = true;
		Out.TargetId = Direct->TargetId;
		Out.SecretFlags = Direct->SecretFlags;
	}
	else if (const AcCore::FRangedSpeech* Ranged = std::get_if<AcCore::FRangedSpeech>(&Event.Payload))
	{
		// The session hears it only within range of its speaker (#5868).
		Speech = &Ranged->Speech;
		Out.bRangedSpeech = true;
		Out.SpeechRange = Ranged->Range;
	}
	if (Speech)
	{
		Out.bSpeech = true;
		Out.SpeakerId = Speech->SpeakerId;
		Out.SpeakerName = DecodeNativeText(Speech->SpeakerName);
		Out.SpeakerMarker = AcNativeSpeakerMarker::Take(Out.SpeakerName);
		Out.ChatType = Speech->ChatType;
		Out.Text = DecodeNativeText(Speech->Text);
	}
	else if (const AcCore::FEmote* Emote = std::get_if<AcCore::FEmote>(&Event.Payload))
	{
		DecodeEmote(*Emote, Event.Type == AcCore::ECommunicationEventType::HearSoulEmote, Out);
	}
	else if (const AcCore::FTextboxString* Text = std::get_if<AcCore::FTextboxString>(&Event.Payload))
	{
		Out.bServerText = true;
		Out.ChatType = Text->ChatType;
		Out.Text = Text->ChatType == AcNativeMagicChatType
			? AcDecodeNativeCombatNarrowText(Text->Text) : DecodeNativeText(Text->Text);
	}
	else if (const AcCore::FChannelBroadcast* Broadcast = std::get_if<AcCore::FChannelBroadcast>(&Event.Payload))
	{
		return DecodeGroupChat(*Broadcast, Out);
	}
	else if (const std::vector<std::string>* Entries = std::get_if<std::vector<std::string>>(&Event.Payload))
	{
		Out.Text = Event.Type == AcCore::ECommunicationEventType::ChannelIndex
			? TEXT("The following channels are available to you:\n")
			: TEXT("The following characters are currently listening on the channel:\n");
		for (const std::string& Entry : *Entries)
		{
			Out.Text += TEXT("   ");
			Out.Text += DecodeNativeText(Entry);
			Out.Text += TEXT('\n');
		}
	}
	else if (const AcCore::FCommunicationError* Error = std::get_if<AcCore::FCommunicationError>(&Event.Payload))
	{
		// Retail's sentence uses the wire argument, including repeated slots and known non-chat notices.
		const FString Argument = DecodeNativeText(Error->Text);
		if (AcFormatNativeWeenieError(Error->ErrorCode, Argument, Out.Text, Out.ChatType))
		{
			Out.bScreen = Out.ChatType == 0x1A;
			return !Out.Text.IsEmpty();
		}
		// The complete stock switch has no sentence for this code, in either event form.
		UE_LOG(LogAcNativeGameplayText, Log, TEXT("Ignored uncased WeenieError code=0x%08X text=\"%s\""),
			Error->ErrorCode, *Argument);
		return false;
	}
	else if (const AcCore::FCharacterAge* Age = std::get_if<AcCore::FCharacterAge>(&Event.Payload))
	{
		Out.Text = Age->Subject.empty()
			? FString::Printf(TEXT("You have played for %s.\n"), *DecodeNativeText(Age->Duration))
			: FString::Printf(TEXT("%s has played for %s.\n"), *DecodeNativeText(Age->Subject), *DecodeNativeText(Age->Duration));
	}
	else if (std::holds_alternative<AcCore::FPortalStormNotice>(Event.Payload))
	{
		switch (Event.Type)
		{
		case AcCore::ECommunicationEventType::PortalStormBrewing:
			Out.Text = TEXT("This area is getting too crowded - a Portal Storm is brewing.");
			break;
		case AcCore::ECommunicationEventType::PortalStormImminent:
			Out.Text = TEXT("A Portal Storm is imminent - leave this crowded area!");
			break;
		case AcCore::ECommunicationEventType::PortalStorm:
			Out.Text = TEXT("The Portal Storm has teleported you away from the crowded area!\n");
			break;
		case AcCore::ECommunicationEventType::PortalStormSubsided:
			Out.Text = TEXT("The Portal Storm has subsided");
			break;
		default:
			return false;
		}
		Out.bScreen = Event.Type != AcCore::ECommunicationEventType::PortalStorm;
		Out.ChatType = Out.bScreen ? 0x1A : 0;
	}
	else if (Event.Type == AcCore::ECommunicationEventType::TransientString ||
		Event.Type == AcCore::ECommunicationEventType::TransientStringAlias)
	{
		Out.Text = DecodeNativeText(std::get<std::string>(Event.Payload));
		Out.ChatType = 0x1A;
		Out.bScreen = true;
	}
	return !Out.Text.IsEmpty();
}

bool AcProjectNativeTradeCloseNotice(const AcCore::FInboundMessage& Message, uint32 PlayerId,
	FAcNativeGameplayText& Out)
{
	const AcCore::FInventoryEvent* Trade = std::get_if<AcCore::FInventoryEvent>(&Message.Payload);
	if (!PlayerId || !Trade || Trade->Type != AcCore::EInventoryEventType::CloseTrade ||
		Trade->Envelope.ObjectId != PlayerId)
	{
		return false;
	}
	Out = {};
	Out.Text = TEXT("The trade has been cancelled.");
	Out.ChatType = 0x1A;
	Out.bScreen = true;
	return true;
}
