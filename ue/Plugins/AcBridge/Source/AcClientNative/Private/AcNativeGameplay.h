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
#include "AcCore/AcClientRuleProfile.h"
#include "AcCore/AcDatChatPoses.h"
#include "AcCore/AcInventoryGameplay.h"
#include "AcCore/AcPhysicsMessages.h"
#include "AcCore/AcCommunicationEvents.h"
#include "AcCore/AcCombatGameplay.h"
#include "AcCore/AcComponentRestock.h"
#include "AcCore/AcPlayerStateActions.h"
#include "Containers/StringFwd.h"
#include "HAL/CriticalSection.h"
#include "Misc/Optional.h"
#include "Misc/ScopeLock.h"
#include "Templates/UnrealTemplate.h"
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
	/** #8754: sent by a Decal or Rynth plugin rather than typed by the player; never arms the admin-target hold. */
	bool bFromPlugin = false;
};

struct FAcNativeInventoryCommand
{
	AcCore::FInventoryIntent Intent;
	uint64 RequestId = 0;
	// The instance of an item whose use the player already confirmed (an altar, or a volatile rare).
	TOptional<uint16> ConfirmedUseInstance;
	TOptional<uint32> ToolbarSelectionRevision;
	/** The gamepad's use button (#9506). */
	bool bFocusUse = false;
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
	/** #8754: dev/MCP appraise (ac.Native.Appraise) picking a target for an upcoming admin command. */
	bool bHoldAdminTarget = false;
};

/** #5765: a keyboard selection key, by its retail input action (AcCore::ESelectionKey). */
struct FAcNativeSelectionKeyCommand
{
	uint32 RetailAction = 0;
};

/** #9506: a gamepad's use or target button; with AimSourceId, a target for that item. */
struct FAcNativeFocusCommand
{
	EAcNativeFocusAction Action = EAcNativeFocusAction::Use;
	uint32 AimSourceId = 0;
	/** The selected spell helps others: players are targets too (FindStanceTarget). */
	bool bHelpsOthers = false;
	/** AimSourceId is to be given to the target, not used on it. */
	bool bToGive = false;
	/** That spell goes on the player as well. */
	bool bTakesCaster = false;
	/** Objects near the player with a wall between (AcGamepadSight::FindBehindWalls). */
	TArray<uint32> BehindWall;
	/** All the player sees (AcGamepadSight::FindInSight); unset when nobody looked. */
	TOptional<TArray<uint32>> InSight;
	/** What the player was shown the use button uses (#10023); 0 for nothing. */
	uint32 ShownUseId = 0;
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
	FAcNativeInscriptionCommand, FAcNativeFocusCommand>;

/** /die and /house abandon open retail's confirmation questions (#8173); unset for any other line. */
TOptional<EAcNativeClientQuestionAction> AcParseNativeClientQuestion(const FString& Command);
EAcNativeGameplayResult AcParseNativeChatCommand(const FString& Command, FAcNativeChatCommand& Out);
bool AcParseNativeSocialCommand(const FString& Command, FAcNativeSocialCommand& Out);
/** The feature a typed line needs of the server (AcCore::EServerFeature), or None. */
AcCore::EServerFeature AcFindNativeCommandFeature(const FString& Command);
/** What the chat window says for a command whose feature the server does not have. */
FString AcNativeMissingFeatureNotice(AcCore::EServerFeature Feature);
bool AcParseNativeSquelchCommand(const FString& Verb, const FString& Arguments, FAcNativeSquelchCommand& Out);
/**
 * #8433: a by-name tell that names the selected object, when that object is not a player, goes to its IID (TalkDirect),
 * as retail's "Tell to <selected>" does: ACE resolves a tell by name only to an online player, so an NPC such as a
 * Professor of Magic never hears one. A player keeps the tell by name, which reaches them anywhere (#8222).
 * Matching by name is deliberate: both views and a typed line reach here as "/tell <name>, <text>". A player who shares
 * the selected NPC's exact name is reached by deselecting it first; a tell meant for them reaches the NPC selected.
 */
void AcResolveNativeSelectedTell(FAcNativeChatCommand& InOutCommand, uint32 SelectedId, uint32 PlayerId,
	const FString& SelectedName);
std::vector<uint8_t> AcEncodeNativeChatCommand(uint32 Sequence, const FAcNativeChatCommand& Command);
bool AcDecodeNativeGameplayText(const uint8* Data, size_t Size, FAcNativeGameplayText& Out);
bool AcProjectNativeTradeCloseNotice(const AcCore::FInboundMessage& Message, uint32 PlayerId,
	FAcNativeGameplayText& Out);

struct FAcNativeChatPose
{
	const AcCore::FDatChatPose* Pose = nullptr; // In the table searched.
	std::string_view MotionName; // In the table searched.
};

/** Takes the poses marked *pose* or <pose> out of the text, in the order they play. */
TArray<FAcNativeChatPose> AcTakeNativeChatPoses(const AcCore::FDatChatPoseTable& Table, FString& InOutText);

/**
 * #8754: chat text the server takes as an admin/developer command that acts on its last-appraised object
 * (@delete, @setproperty, @getinfo, ...; mirrored against mcp/ace_commands.json uses_appraisal_target).
 * Non-targeting commands (@tele, @god, @ci, @pop, typos) and client-handled commands never hold the target.
 */
bool AcIsNativeAdminCommandText(FStringView Text);

/** The session serializes access and owns the lifetime of the queue. */
class FAcNativeGameplayQueue final
{
public:
	void Open();
	void Close();
	bool IsOpen() const { return bOpen; }
	void NoteAppraise(bool bBackground, bool bHoldAdminTarget);
	EAcNativeGameplayResult Enqueue(FAcNativeGameplayCommand Command);
	bool Dequeue(FAcNativeGameplayCommand& Out);
	bool HasCombatToggle() const;
	/** The player did something: background appraisals stand back a moment. A plugin's own activity never counts (#9325). */
	void NotePlayerCommand();
	double GetLastPlayerCommandSeconds() const { return LastPlayerCommandSeconds; }
	/**
	 * When the server's last-appraised object last mattered: a player-typed target-using admin command
	 * (AcIsNativeAdminCommandText) or an explicit admin appraise (ac.Native.Appraise). 0 for never.
	 */
	double GetLastAdminTargetSeconds() const { return LastAdminTargetSeconds; }
	int32 Num() const { return Pending.Num(); }

private:
	friend class FAcNativePluginCommandScope;

	static constexpr int32 Capacity = 16;
	TArray<FAcNativeGameplayCommand> Pending;
	double LastPlayerCommandSeconds = 0.0;
	double LastAdminTargetSeconds = 0.0;
	bool bPluginCommands = false;
	bool bOpen = false;
};

/** Commands queued during the scope are a plugin's, not the player's. Holds the session's lock, which guards the queue. */
class FAcNativePluginCommandScope final
{
public:
	FAcNativePluginCommandScope(FCriticalSection& SessionMutex, FAcNativeGameplayQueue& Queue)
		: Lock(&SessionMutex), PluginCommands(Queue.bPluginCommands, true)
	{
	}

private:
	FScopeLock Lock;
	TGuardValue<bool> PluginCommands;
};
