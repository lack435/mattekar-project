#pragma once

// Engine-free. See re/wire/communication-events.md.
#include "AcCore/AcCoreApi.h"
#include "AcCore/AcGameEnvelopes.h"
#include "AcCore/AcLoginMessages.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace AcCore
{
	enum class ECommunicationEventType : uint32_t
	{
		None = 0,
		PopUpString = 0x0004,
		ChannelBroadcast = 0x0147,
		ChannelList = 0x0148,
		ChannelIndex = 0x0149,
		QueryAgeResponse = 0x01C3,
		HearEmote = 0x01E0,
		HearSoulEmote = 0x01E2,
		SetSquelchDatabase = 0x01F4,
		WeenieError = 0x028A,
		WeenieErrorWithString = 0x028B,
		ChatRoomTracker = 0x0295,
		HearSpeech = 0x02BB,
		HearRangedSpeech = 0x02BC,
		HearDirectSpeech = 0x02BD,
		PortalStormBrewing = 0x02C9,
		PortalStormImminent = 0x02CA,
		PortalStorm = 0x02CB,
		PortalStormSubsided = 0x02CC,
		TransientString = 0x02EB,
		TransientStringAlias = 0x0317,
		PopUpStringAlias = 0x0318,
		TextboxString = TextboxStringMessageType,
	};

	struct FSpeech
	{
		std::string Text;
		std::string SpeakerName;
		uint32_t SpeakerId = 0;
		uint32_t ChatType = 0;
	};

	struct FRangedSpeech
	{
		FSpeech Speech;
		float Range = 0.0f;
	};

	struct FDirectSpeech
	{
		FSpeech Speech;
		uint32_t TargetId = 0;
		uint32_t SecretFlags = 0;
	};

	struct FChannelBroadcast
	{
		uint32_t ChannelId = 0;
		std::string SpeakerName;
		std::string Text;
	};

	struct FEmote
	{
		uint32_t SpeakerId = 0;
		std::string SpeakerName;
		std::string Text;
	};

	struct FCommunicationError
	{
		uint32_t ErrorCode = 0;
		std::string Text;
	};

	struct FCharacterAge
	{
		std::string Subject;
		std::string Duration;
	};

	struct FPortalStormNotice
	{
		float Level = 0.0f;
	};

	struct FChatRoomTracker
	{
		uint32_t AllegianceRoomId = 0;
		uint32_t GeneralRoomId = 0;
		uint32_t TradeRoomId = 0;
		uint32_t LookingForGroupRoomId = 0;
		uint32_t RoleplayRoomId = 0;
		uint32_t OlthoiRoomId = 0;
		uint32_t SocietyRoomId = 0;
		uint32_t CelestialHandRoomId = 0;
		uint32_t EldrytchWebRoomId = 0;
		uint32_t RadiantBloodRoomId = 0;
	};

	struct FSquelchInfo
	{
		std::vector<uint32_t> ChatTypeMaskWords;
		std::string Name;
		uint32_t WireZoneFlag = 0;
	};

	struct FAccountSquelch
	{
		std::string Name;
		uint32_t WireValue = 0;
	};

	struct FSquelchDatabase
	{
		uint16_t WireAccountBucketCount = 0;
		uint16_t WireCharacterBucketCount = 0;
		std::vector<FAccountSquelch> Accounts;
		std::map<uint32_t, FSquelchInfo> Characters;
		FSquelchInfo Global;
	};

	// The event type distinguishes events that use the same payload layout.
	// The vector is a channel list/index and the standalone string is a popup/transient.
	using FCommunicationPayload = std::variant<std::monostate, FSpeech, FRangedSpeech, FDirectSpeech,
		FChannelBroadcast, FEmote, FTextboxString, FCommunicationError, std::vector<std::string>, std::string,
		FChatRoomTracker, FSquelchDatabase, FCharacterAge, FPortalStormNotice>;

	struct FCommunicationEvent
	{
		std::optional<FGameEventEnvelope> Envelope;
		ECommunicationEventType Type = ECommunicationEventType::None;
		FCommunicationPayload Payload;
	};

	// Accept a complete GameEvent or a bare type and payload. Wrong type or truncation clears
	// the result. Trailing bytes and the display policy for speech are left to the caller.
	AC_CORE_API bool DecodeCommunicationEvent(const uint8_t* Message, size_t Size, FCommunicationEvent& OutEvent);

	enum class ECharacterTimeQuery : uint32_t { Age = 0x01C2, Birth = 0x01C4 };
	AC_CORE_API std::vector<uint8_t> EncodeCharacterTimeQuery(uint32_t Sequence, ECharacterTimeQuery Query);

	enum class ECorpsePermissionAction : uint32_t
	{
		ClearConsent = 0x0216,
		DisplayConsent = 0x0217,
		RemoveConsent = 0x0218,
		GrantPermit = 0x0219,
		RevokePermit = 0x021A,
	};

	AC_CORE_API std::vector<uint8_t> EncodeCorpsePermissionAction(uint32_t Sequence, ECorpsePermissionAction Action,
		std::string_view PlayerName);

	// Emit a complete GameAction. Text arguments are narrow bytes without a terminator.
	AC_CORE_API std::vector<uint8_t> EncodeTalk(uint32_t Sequence, std::string_view Text);
	AC_CORE_API std::vector<uint8_t> EncodeTalkDirect(uint32_t Sequence, std::string_view Text, uint32_t TargetId);
	AC_CORE_API std::vector<uint8_t> EncodeTalkDirectByName(uint32_t Sequence, std::string_view Text, std::string_view TargetName);
	AC_CORE_API std::vector<uint8_t> EncodeAddToChannel(uint32_t Sequence, uint32_t ChannelId);
	AC_CORE_API std::vector<uint8_t> EncodeRemoveFromChannel(uint32_t Sequence, uint32_t ChannelId);
	AC_CORE_API std::vector<uint8_t> EncodeChannelBroadcast(uint32_t Sequence, uint32_t ChannelId, std::string_view Text);
	AC_CORE_API std::vector<uint8_t> EncodeChannelList(uint32_t Sequence, uint32_t ChannelId);
	AC_CORE_API std::vector<uint8_t> EncodeChannelIndex(uint32_t Sequence);
	AC_CORE_API std::vector<uint8_t> EncodeEmote(uint32_t Sequence, std::string_view Text);
	AC_CORE_API std::vector<uint8_t> EncodeSoulEmote(uint32_t Sequence, std::string_view Text);
	AC_CORE_API std::vector<uint8_t> EncodeSetAfkMode(uint32_t Sequence, uint32_t Mode);
	AC_CORE_API std::vector<uint8_t> EncodeSetAfkMessage(uint32_t Sequence, std::string_view Text);

	enum class EAfkCommand : uint8_t { On, Off, Message, Help };

	struct FAfkCommand
	{
		EAfkCommand Kind = EAfkCommand::Help;
		// For Message: the text SetAFKMessage carries, empty for the default.
		std::string Message;
	};

	/** Retail's @afk arguments (ClientCommunicationSystem::DoAFK, #5779). Nothing or "on" turns AFK on, "off"
	 *  turns it off, both only when the AFK quality differs. "msg" sets the message: the rest trimmed of spaces, at
	 *  most 192 characters, ending in a linefeed; with no text, the default message. Anything else is help. */
	AC_CORE_API FAfkCommand ParseAfkCommand(std::string_view Arguments);
	AC_CORE_API std::vector<uint8_t> EncodeModifyCharacterSquelch(uint32_t Sequence, uint32_t Add,
		uint32_t TargetId, std::string_view TargetName, uint32_t ChatType);
	AC_CORE_API std::vector<uint8_t> EncodeModifyAccountSquelch(uint32_t Sequence, uint32_t Add, std::string_view TargetName);
	AC_CORE_API std::vector<uint8_t> EncodeModifyGlobalSquelch(uint32_t Sequence, uint32_t Add, uint32_t ChatType);
}
