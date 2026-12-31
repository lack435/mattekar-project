#pragma once

#include "AcCore/AcRoutineCallbacks.h"
#include "AcCore/AcComponentRestock.h"
#include "AcCore/AcInscription.h"
#include "AcNativeSessionTypes.h"
#include "Templates/SharedPointer.h"
#include "ac_bridge_protocol.h"

#include <variant>

struct FAcNativeAppraisal
{
	uint32 ObjectId = 0;
	FString Name;
	FString AllegianceRankTitle;
	TOptional<uint32> ItemType;
	uint32 DescriptionFlags = 0;
	uint32 ValidLocations = 0;
	uint32 ClothingPriority = 0;
	uint16 AmmoType = 0;
	int8 ItemCapacity = 0;
	int8 ContainerCapacity = 0;
	AcCore::FInscriptionAppraisal Inscription;
	AcCore::FAppraisalProfile Profile;

	bool IsCreature() const { return Profile.Creature.has_value() || (ItemType.Get(0u) & 0x10u) != 0; }
};
using FAcNativeComponentRestockRef = TSharedRef<const AcCore::FComponentRestockRequest, ESPMode::ThreadSafe>;

struct FAcNativeCombatFeedback
{
	FString Name;
	FString Text;
	/** The creature the player hit or killed, when the session knows which of its name it was; else 0. */
	uint32 OtherId = 0;
	uint32 Flags = 0;
	uint32 DamageType = 0;
	int32 Amount = 0;
	// Share of the defender's maximum health removed by this hit, clamped [0,1].
	float DamageFraction = 0.0f;
	int32 HitPart = -1;
	uint32 AttackConditions = 0;
	uint32 Vital = AC_UI_VITAL_HEALTH;
	bool bChatHidden = false;
};

/** The combat log sentence, without its terminating line break. */
ACCLIENTNATIVE_API FString AcFormatCombatLine(const FAcNativeCombatFeedback& Hit);

/** A native command accepted after the Decal offer; UE owns the renderer's FPS display. */
struct FAcNativeFrameRateToggle
{
};

/** /decal restart (#9030): the lobby owns the plugin host. */
struct FAcNativeDecalRestart
{
};

/** A chat command whose work is a file the game reads or writes, handed to the chat domain (#5983). */
enum class EAcNativeChatFileRequest : uint8
{
	/** /loadfile <name>: run each line of a text file as typed chat. */
	LoadFile,
	/** /log [name]: copy chat to a file, or stop (#5984). */
	Log,
};

struct FAcNativeChatFileRequest
{
	EAcNativeChatFileRequest Kind = EAcNativeChatFileRequest::LoadFile;
	/** LoadFile: the words after the command, rejoined with single spaces. Log: the rest of the line after the
	 * command's separating space, as typed. Empty when none were given. */
	FString Argument;
};

struct FAcNativeUiEvent
{
	// A published appraisal owns property tables. Share it with readers of the retained ring.
	std::variant<FAcNativeGameplayText, FAcNativeAppraisalRef, FAcNativeComponentRestockRef, FAcNativeCombatFeedback,
		FAcNativeFrameRateToggle, FAcNativeChatFileRequest, FAcNativeDecalRestart> Payload;
	/** A line a plugin printed: the first to go when the game falls behind (#9330). */
	bool bPluginLine = false;
	/** Its place in the session's events, set as it is added. */
	uint32 Sequence = 0;
};
