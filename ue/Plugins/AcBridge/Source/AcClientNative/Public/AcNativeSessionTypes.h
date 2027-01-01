#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Math/MathFwd.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

// The native session's value types: what callers pass to and read from FAcNativeSession (AcNativeSession.h). A file
// that only names these includes this header, so a change to the session's methods does not rebuild it.

enum class EAcNativeSelectionViewEvent : uint8
{
	Frame,
	WorldProbe,
	Exit,
};

class FAcNativeSessionWorker;
class FAcNativePresentationAudit;
struct FAcNativeTeleportState
{
	uint32 Sequence = 0;
	uint32 DestinationCell = 0;
	bool bActive = false;
	bool bLogoffVisualRequested = false;
};

struct FAcNativeAttackRequestSnapshot
{
	uint32 TargetId = 0;
	uint32 Sequence = 0;
	uint32 Height = 0;
	float Power = 0.0f;
	bool bMissile = false;
	double SentAtSeconds = 0.0;
};

struct FAcNativeCombatSnapshot
{
	FAcNativeAttackRequestSnapshot LastAttack;
	uint32 MoveToTarget = 0;
	bool bMoveToActive = false;
	bool bServerControlled = false;
	bool bAttackInProgress = false;
	bool bAwaitingAttackReply = false;
};

/** How one of the character's casts ended (UAcUiPlayer's OnCastEnded). */
enum class EAcNativeCastEnd : uint8
{
	Succeeded,
	Fizzled,
	/** The client did not send it, or the server turned it down or broke it off. */
	Refused,
	/** Sent, and the server never said how it ended. */
	Unanswered
};

struct FAcNativeCastResult
{
	/** Rises by one with each result of the session. */
	uint32 Sequence = 0;
	uint32 SpellId = 0;
	EAcNativeCastEnd End = EAcNativeCastEnd::Succeeded;
	/** Why it was refused, for the player. */
	FString Reason;
};

struct FAcNativeCastSnapshot
{
	/** The first of the casts asked for and not ended, 0 for none. */
	uint32 CastingSpellId = 0;
	/** The last result's Sequence, 0 before any. */
	uint32 LastSequence = 0;
	/** The latest results, oldest first. */
	TArray<FAcNativeCastResult> Results;
};

struct FAcNativeUiEvent;
struct FAcNativeAppraisal;
using FAcNativeAppraisalRef = TSharedRef<const FAcNativeAppraisal>;
struct FAcNativeOriginalViewFrame;
struct FAcNativeViewerControls;
struct AcBridgeFrame;
struct AcScriptEvents;
struct FAcNativeParticleEvent;
struct AcScriptTypeEvents;
struct AcSoundEvents;
struct AcNameplateFrame;
struct AcTranslucencyFrame;
struct AcAnimationPartFrame;
struct AcInventorySnapshot;
struct AcExternalContainerSnapshot;
struct AcCombatBar;
struct FAcNativeSpellbook;
struct FAcNativeCharacterData;
struct FAcNativeContracts;
struct FAcNativeTitleSnapshot;
struct FAcNativeCharacterAdvanceRequest;
struct FAcNativeCharacterAdvanceResult;
struct FAcNativeBookSnapshot;
struct FAcNativeBookCommand;
struct FAcNativeInscriptionCommand;
struct FAcNativeInscriptionResult;
struct FAcNativeHousingProfile;
struct FAcNativeHousingState;
struct FAcNativeHousingAccess;
struct FAcNativeHousingPayment;
struct FAcNativeHousingManagement;
struct FAcNativeHousingResult;
struct FAcNativeSpellFavorites;
struct FAcNativePlayerState;
struct FAcNativeComponentDefinition;
struct FAcNativePlayerStateCommand;
struct AcVendorSnapshot;
struct AcInventoryNode;
struct AcTradeSession;
struct AcMiniGameSession;
struct AcMiniGameRequest;
struct AcVitals;
struct AcSelectionIndicator;
struct AcLinkStatusSnapshot;
struct AcSelectionUse;
struct AcSelectionMana;
struct FAcNativeServerDialogSnapshot;
struct AcBarberRequest;
struct FAcNativeBarberState;
struct AcCraftingOperationResult;
struct FAcNativeSalvagePanel;
struct FAcNativeSalvageCommand;
struct FAcNativeCraftingPrompt;
struct FAcNativeConfirmationAnswer;
struct FAcNativeSocialCommand;
struct FAcNativeSocialSnapshot;
struct FAcNativeVendorCommand;
struct FAcNativeVendorStageView;
struct FAcNativeVendorStageEdit;
struct FAcNativeTradeCommand;
namespace AcCore { struct FInventoryIntent; struct FCharacterCreation; struct FObjectPosition; struct FTransitionPosition; }

enum class EAcNativeSessionPhase : uint8
{
	Connecting,
	CharacterList,
	Entering,
	InWorld,
	ReturningToCharacterList,
	Closing,
	Closed,
	Failed
};

enum class EAcNativeSessionError : uint8
{
	None,
	Socket,
	Authentication,
	LoginTimeout,
	DatNegotiation = 5, // Keep the diagnostic error numbers stable.
	Character,
	EnterTimeout,
	ConnectionLost,
	LogoffTimeout,
	AccountBooted,
	AccountBanned,
	NoServerResponse,
	ServerFull
};

enum class EAcNativeGameplayResult : uint8
{
	Queued,
	Unavailable,
	Unsupported,
	InvalidText,
	Busy,
	ChatRoomUnavailable,
	BusyCasting
};

/** Whether a paced native appraisal request is still queued, has gone out on the wire, or is no longer tracked. */
enum class EAcNativeAppraisalDispatch : uint8
{
	None,
	Pending,
	Sent
};

/** The metadata chat type in the Turbine envelope. The current room ID comes from the server. */
enum class EAcNativeChatRoom : uint8
{
	None = 0,
	Allegiance = 1,
	General = 2,
	Trade = 3,
	LookingForGroup = 4,
	Roleplay = 5,
	Society = 6,
	Olthoi = 10
};

enum class EAcNativeEmote : uint8
{
	None,
	Text,
	Soul,
};

/** The mark a server puts at the end of a speaker's name; SpeakerName is shown without it. */
enum class EAcNativeSpeakerMarker : uint8
{
	None,
	Olthoi, // '&': an Olthoi, whom only Olthoi understand.
	Understood, // '^': everyone understands this speaker.
};

struct FAcNativeGameplayText
{
	FString Text;
	// #8321: the line Decal plugins see, when retail printed markup Text leaves out (a channel speaker's
	// <Tell:IIDString:...> link). Empty offers Text.
	FString DecalText;
	FString SpeakerName;
	uint32 SpeakerId = 0;
	uint32 TargetId = 0;
	uint32 ChatType = 0;
	uint32 SecretFlags = 0;
	EAcNativeSpeakerMarker SpeakerMarker = EAcNativeSpeakerMarker::None;
	int32 SpeakerStart = INDEX_NONE;
	bool bSpeech = false;
	bool bDirect = false;
	bool bScreen = false;
	// #10364: this line says why the player's own item action (a use, a gift, a move) did not go through. Told by the
	// server's error code, never by the words.
	bool bRefusal = false;
	// #10470: a gift of the player's own did not go through; the Inventory's footer says why while it is open.
	bool bGiftRefusal = false;
	bool bChannelBroadcast = false;
	// TextboxString, the server's own text: only the global chat filter hides it (#9655).
	bool bServerText = false;
	// A line of the quest list only a RynthCore plugin asked for: kept out of chat (FAcNativeQuestListFilter).
	bool bPluginQuestList = false;
	// #5868: HearRangedSpeech, heard only within SpeechRange of its speaker.
	bool bRangedSpeech = false;
	float SpeechRange = 0.0f;
	EAcNativeEmote Emote = EAcNativeEmote::None;
	// The target passed to Decal's AddChatText or AddChatTextRaw. Zero uses chat filters.
	uint32 DecalChatTarget = 0;
	// A Decal plugin wrote the line (AddChatText, AddChatTextRaw or AddStatusText); its chat type is only its color.
	bool bDecalPlugin = false;
};

struct FAcNativeGameplayStatus
{
	int32 PendingCommands = 0;
	uint32 LastActionSequence = 0;
	uint32 ForceCorrections = 0;
	float LastServerDistance = 0.0f;
	float MaximumServerDistance = 0.0f;
	bool bCoreMovement = false;
};

struct FAcNativeMovementInput
{
	uint32 Buttons = 0;
	TOptional<float> Heading;
	bool bEnabled = false;
	// Keyboard input supplies the held modifier. Autopilot supplies the effective gait.
	bool bButtonsUseRunModifier = false;
	float TurnSpeed = 1.0f;
	// Physical direction presses that began and ended before the held mask was published.
	uint32 TapButtons = 0;
	bool bTapRun = false;
	// The heading follows a target by itself: a change of it alone never takes the character back from the server.
	bool bHeadingYields = false;
};

/** #5767, #5771: the movement keys that act once when pressed, as retail's command interpreter takes them. */
enum class EAcNativeMovementAction : uint8
{
	ToggleAutorun,
	Stop,
	Ready,
	Crouch,
	ToggleSit,
	Sleep,
	InHeadTurnLeft,
	InHeadTurnRight
};

/** #9506: a gamepad's use and target buttons, which the session answers from its own world and stance. */
enum class EAcNativeFocusAction : uint8
{
	Use,
	NearestTarget,
	PreviousTarget,
	NextTarget,
	// While locked on: only among targets near enough to stay locked on to.
	PreviousLockTarget,
	NextLockTarget,
	// #10029: back to the last friend or enemy selected, if the selection is on the other side and it is still there.
	ReturnToFriend,
	ReturnToEnemy
};

/** What a gamepad's use button does with an object: AcCore::EUseKind. */
enum class EAcNativeUseKind : uint8
{
	Use,
	Talk,
	Open,
	Enter,
	PickUp
};

/** What a gamepad's use button would use now (#10023). */
struct FAcNativeUseHint
{
	/** 0: the button would do nothing. */
	uint32 ObjectId = 0;
	EAcNativeUseKind Kind = EAcNativeUseKind::Use;
	FString Name;
	/** The selection markers' own color and sphere for it: in the object's frame, AC meters. */
	FLinearColor Color = FLinearColor::White;
	FVector3f SphereCenter = FVector3f::ZeroVector;
	float SphereRadius = 0.0f;
	/** Corpses the button may come to, nearest first: only those are looked at for walls. */
	TArray<uint32> Corpses;
};

/** How far off a gamepad can be locked on to a target, along the ground. */
inline constexpr float AcNativeLockOnReachMeters = 40.0f;

/** How long after its attack a monster counts as attacking the player. */
inline constexpr double AcNativeRecentAttackerSeconds = 15.0;

enum class EAcNativeCombatInputKind : uint8
{
	Toggle,
	Power,
	Press,
	Release,
	Cancel,
	/** Another height (#9506): of the attack still held, and with none held of the next one the bar shows. */
	Height,
	/** The stance CombatMode names, whatever the current one is: asking for it twice changes nothing. */
	Mode
};

/** What the native world knows of one object, for the world-name query (#5706). */
struct FAcNativeWorldName
{
	FString Name;
	uint32 ItemType = 0;
	uint32 StackSize = 0;
	uint32 MaxStackSize = 0;
	uint32 IconId = 0;
	uint32 UnderlayIconId = 0;
	uint32 OverlayIconId = 0;
	uint32 DescriptionFlags = 0;
	uint32 Wcid = 0;
};

/**
 * #8743: one named object the world frame shows near the player, for Find Target's Nearby list and watch. The offset is
 * east, north and up from the player in meters.
 */
struct FAcNativeNearbyObject
{
	uint32 ObjectId = 0;
	FString Name;
	float East = 0.0f;
	float North = 0.0f;
	float Up = 0.0f;
	float Distance = 0.0f;
	uint32 ItemType = 0;
	uint32 DescriptionFlags = 0;
	uint32 IconId = 0;
	uint32 UnderlayIconId = 0;
	uint32 OverlayIconId = 0;
	/** A pet's owner, else 0. */
	uint32 PetOwnerId = 0;
	/** Weenie class id (0 when unknown). */
	uint32 Wcid = 0;
	/** Live stack count (0 when non-stackable). */
	uint32 StackSize = 0;
	/** Physics instance stamp (Timestamps[8]), distinguishing a reused ObjectId. */
	uint16 Instance = 0;
	bool bFellow = false;
	bool bAttackable = false;
	/** True for a house hook (never a loose pickable item). */
	bool bHook = false;
};

struct FAcNativeCombatInput
{
	EAcNativeCombatInputKind Kind = EAcNativeCombatInputKind::Toggle;
	uint32 Height = 0;
	float Power = 0.0f;
	double StanceAttackPressedAt = 0.0;
	/** Power only: an attack being held goes at it, even when its charge is past it already. */
	bool bSetsHeldAttack = false;
	/** Press only: from peace, a press already let go that takes the default stance first. */
	bool bDrawsWeapon = false;
	/** With bDrawsWeapon: what it attacks, with the advanced interface too. A selection made since does not change it. */
	uint32 TargetId = 0;
	/** With bDrawsWeapon: cast on TargetId once that stance is magic. */
	uint32 OpeningSpellId = 0;
	/** Mode only: retail's combat-mode value (1 peace, 2 melee, 4 missile, 8 magic). */
	uint32 CombatMode = 0;
};

enum class EAcNativeOpenContainerCheck : uint8
{
	Ok,
	Gone,
	Refused
};

struct FAcNativeInventoryResult
{
	uint64 RequestId = 0;
	uint32 State = 0;
	uint32 Error = 0;
	uint32 ServerError = 0;
	uint32 VendorGeneration = 0;
	FString Reason;
};

struct FAcNativeInventorySplitPlacement
{
	uint64 RequestId = 0;
	uint32 ItemId = 0;
	double Deadline = 0.0;
};

struct FAcNativeCharacter
{
	uint32 Id = 0;
	FString Name;
	uint32 GreyedSeconds = 0;
	bool bDeleted = false;

	bool IsRestorable() const { return Id && !bDeleted && GreyedSeconds != 0; }
};

struct FAcNativeSessionUpdate
{
	EAcNativeSessionPhase Phase = EAcNativeSessionPhase::Connecting;
	EAcNativeSessionError Error = EAcNativeSessionError::None;
	FString ErrorText;
	FString WorldName;
	TArray<FAcNativeCharacter> Characters;
	uint32 AllowedCharacters = 0;
	uint32 ActiveCharacterId = 0;
	uint32 LastPlayedCharacterId = 0;
	// Asked to enter the world, but not in the list or on its way out of it; the session stays at the list.
	uint32 EntryRefusedCharacterId = 0;
	// Advances for each completed entry, even if the game thread misses the intermediate roster.
	uint64 WorldEntrySequence = 0;
	uint64 Revision = 0;
	// Acknowledged placements, keyed by request while the item description can still arrive.
	TArray<FAcNativeInventorySplitPlacement> InventorySplitPlacements;
	bool bLogoffConfirmed = false;
	bool bHasThroneOfDestiny = false;
	struct FCharacterMutationResult
	{
		enum class EState : uint8 { None, Pending, Succeeded, Rejected, Indeterminate };
		uint32 RequestId = 0;
		EState State = EState::None;
		uint32 ServerResult = 0;
		uint32 CharacterId = 0;
		FString Message;
	} Creation;
	FCharacterMutationResult Deletion;
	FCharacterMutationResult Restoration;
};
