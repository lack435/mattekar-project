#pragma once

#include "AcNativeSessionTypes.h"
#include "AcNativePlayerState.h"
#include "AcNativeCasting.h"
#include "AcNativeBookSnapshot.h"
#include "AcNativeInscription.h"
#include "AcNativeCommerceCommands.h"
#include "AcNativeCraftingState.h"
#include "AcNativeHousingState.h"
#include "AcNativeLocalCommands.h"
#include "AcNativeSocialState.h"
#include "AcCore/AcDatChatPoses.h"
#include "AcCore/AcInventoryGameplay.h"
#include "AcCore/AcPhysicsMessages.h"
#include "AcCore/AcCommunicationEvents.h"
#include "AcCore/AcCombatGameplay.h"
#include "AcCore/AcComponentRestock.h"
#include "AcCore/AcPlayerStateActions.h"
#include "Containers/StringFwd.h"
#include "Misc/Optional.h"
#include "ac_bridge_protocol.h"

#include <variant>
#include <vector>

namespace AcCore { struct FInboundMessage; }

enum class EAcNativeTellShortcut : uint8
{
	None,
	Reply,
	Retell,
};

enum class EAcNativeGroupChatChannel : uint32
{
	None = 0,
	Fellowship = 0x00000800,
	Vassals = 0x00001000,
	Patron = 0x00002000,
	Monarch = 0x00004000,
	CoVassals = 0x01000000,
	// #5915: the other legacy channels retail's channel route broadcasts on when a channel name has text
	// (re/wire/communication-events.md, "Legacy channel speech"). The server decides who may use them.
	Abuse = 0x00000001,
	Admin = 0x00000002,
	Audit = 0x00000004,
	Advocate1 = 0x00000008,
	Advocate2 = 0x00000010,
	Advocate3 = 0x00000020,
	Sentinel = 0x00000200,
	CelestialHand = 0x08000000,
	EldrytchWeb = 0x10000000,
	RadiantBlood = 0x20000000,
	Olthoi = 0x40000000,
	// #5990: /ab's own handler (DoAllegianceBroadcast) sends here, where /a is the Turbine Chat allegiance room.
	AllegianceBroadcast = 0x02000000,
};

enum class EAcNativeChannelDirectory : uint8
{
	None,
	Index,
	List,
	// #5899: /on and /off, the legacy channel membership edits (AddToChannel, RemoveFromChannel).
	Add,
	Remove,
	WrongArity,
	UnknownName,
};

struct FAcNativeCorpsePermissionCommand
{
	std::variant<AcCore::ECorpsePermissionAction, AcCore::FPlayerOptionChange, const TCHAR*> Action;
	FString PlayerName;
};

struct FAcNativePlayerKillerCommand
{
	AcCore::EPlayerKillerAction Action = AcCore::EPlayerKillerAction::EnterLite;
	bool bHasArguments = false;
};

enum class EAcNativeLocationReadout : uint8
{
	None,
	Position,
	UnexpectedArguments,
};

enum class EAcNativeChatUsage : uint8
{
	None,
	EmptySpeech,
	TellRecipient,
	InvalidRoom,
	EmptyRoomSpeech,
	HouseList,
};

struct FAcNativeChatCommand
{
	FString Text;
	FString Recipient;
	EAcNativeChatRoom Room = EAcNativeChatRoom::None;
	EAcNativeTellShortcut TellShortcut = EAcNativeTellShortcut::None;
	uint32 RecipientId = 0;
	TOptional<AcCore::ETravelRecall> Recall{};
	TOptional<AcCore::FComponentRestockCommand> Restock{};
	TOptional<AcCore::FAfkCommand> Afk{};
	TOptional<FAcNativeCorpsePermissionCommand> CorpsePermission{};
	TOptional<FAcNativePlayerKillerCommand> PlayerKiller{};
	TOptional<AcCore::EAvailableHouseType> AvailableHouseType{};
	// #5904: a stock `@house storage` subcommand's action, or its local notice.
	TOptional<AcCore::FHouseCommand> House{};
	TOptional<AcCore::ECharacterTimeQuery> TimeQuery{};
	EAcNativeLocationReadout LocationReadout = EAcNativeLocationReadout::None;
	EAcNativeChatUsage Usage = EAcNativeChatUsage::None;
	EAcNativeGroupChatChannel GroupChannel = EAcNativeGroupChatChannel::None;
	EAcNativeChannelDirectory ChannelDirectory = EAcNativeChannelDirectory::None;
	uint32 DirectoryChannelId = 0;
	EAcNativeEmote Emote = EAcNativeEmote::None;
	bool bAllowChatPose = false;
	// A command answered in the chat window without a server action.
	TOptional<FAcNativeLocalCommand> Local{};
	// #5983: /loadfile's file name (empty when none was given), for the chat domain to run.
	TOptional<FString> LoadFile{};
	// #5984: /log's argument as typed after the command's space (empty when none), for the chat domain.
	TOptional<FString> ChatLog{};
	bool bToggleDaylight = false;
};

struct FAcNativeInventoryCommand
{
	AcCore::FInventoryIntent Intent;
	uint64 RequestId = 0;
	// The instance of an item whose use the player already confirmed (an altar, or a volatile rare).
	TOptional<uint16> ConfirmedUseInstance;
	TOptional<uint32> ToolbarSelectionRevision;
};

enum class EAcNativeClientQuestionAction : uint8
{
	Suicide,
	AbandonHouse,
	ConfirmAbandonHouse,
	UseConfirmedItem
};

struct FAcNativeServerDialogAnswer
{
	uint32 Serial = 0;
	bool bAccepted = false;
};

struct FAcNativeAppraiseCommand
{
	uint32 ObjectId = 0;
	bool bBackground = false;
};

/** #5765: a keyboard selection key, by its retail input action (AcCore::ESelectionKey). */
struct FAcNativeSelectionKeyCommand
{
	uint32 RetailAction = 0;
};

struct FAcNativeAnimationEmoteCommand
{
	uint32 Command = 0;
};

/** #5403: Abandon on retail's Contracts tab. */
struct FAcNativeAbandonContractCommand
{
	uint32 ContractId = 0;
};

using FAcNativeGameplayCommand = std::variant<FAcNativeChatCommand, FAcNativeInventoryCommand,
	FAcNativeCombatInput, FAcNativeCastCommand, FAcNativeVendorCommand, FAcNativeTradeCommand,
	AcMiniGameRequest, AcBarberRequest, FAcNativeSalvageCommand, FAcNativeConfirmationAnswer, FAcNativeSocialCommand,
	FAcNativePlayerStateCommand, FAcNativeServerDialogAnswer, EAcNativeClientQuestionAction, FAcNativeHousingPayment,
	FAcNativeHousingManagement, FAcNativeBookCommand, FAcNativeAppraiseCommand, EAcNativeMovementAction,
	FAcNativeSelectionKeyCommand, FAcNativeAnimationEmoteCommand, FAcNativeAbandonContractCommand,
	FAcNativeInscriptionCommand>;

EAcNativeGameplayResult AcParseNativeChatCommand(const FString& Command, FAcNativeChatCommand& Out);
bool AcParseNativeSocialCommand(const FString& Command, FAcNativeSocialCommand& Out);
bool AcParseNativeSquelchCommand(const FString& Verb, const FString& Arguments, FAcNativeSquelchCommand& Out);
std::vector<uint8_t> AcEncodeNativeChatCommand(uint32 Sequence, const FAcNativeChatCommand& Command);
bool AcDecodeNativeGameplayText(const uint8* Data, size_t Size, FAcNativeGameplayText& Out);
bool AcProjectNativeTradeCloseNotice(const AcCore::FInboundMessage& Message, uint32 PlayerId,
	FAcNativeGameplayText& Out);
const AcCore::FDatChatPose* AcTakeNativeChatPose(const AcCore::FDatChatPoseTable& Table, FString& InOutText,
	std::string_view& OutMotionName);

/**
 * #7488: chat text the server takes as a command that may act on its last-appraised object: an '@' command that is
 * not one of ACE's Player-level commands (@pop, @config, ...). Commands the client handles itself (@ls, @mp, @house
 * recall, ...) never reach the server as text, so they are never asked about.
 */
bool AcIsNativeAdminCommandText(FStringView Text);

/** The session serializes access and owns the lifetime of the queue. */
class FAcNativeGameplayQueue final
{
public:
	void Open();
	void Close();
	EAcNativeGameplayResult Enqueue(FAcNativeGameplayCommand Command);
	bool Dequeue(FAcNativeGameplayCommand& Out);
	bool HasCombatToggle() const;
	void NotePlayerCommand();
	double GetLastPlayerCommandSeconds() const { return LastPlayerCommandSeconds; }
	/**
	 * When the server's last-appraised object last mattered: an admin command (AcIsNativeAdminCommandText), which may
	 * act on it, or, once one has been sent in this world, a foreground appraisal, which picks it for the next one.
	 * 0 for never.
	 */
	double GetLastAdminTargetSeconds() const { return LastAdminTargetSeconds; }
	int32 Num() const { return Pending.Num(); }

private:
	static constexpr int32 Capacity = 16;
	TArray<FAcNativeGameplayCommand> Pending;
	double LastPlayerCommandSeconds = 0.0;
	double LastAdminTargetSeconds = 0.0;
	bool bAdminCommandSent = false;
	bool bOpen = false;
};
