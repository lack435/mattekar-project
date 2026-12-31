#pragma once

/**
 * The copied-out semantic UI events (the protocol AcUiEvents ring, ADR 0013) FAcBridgeReader::ReadUiEvents
 * returns. Split out of AcBridgeReaderTypes.h, which re-includes this, so every consumer sees them unchanged.
 */

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Templates/SharedPointer.h"

namespace AcCore { struct FComponentRestockRequest; }

/** A copied-out semantic combat event (one AC_UI_EVENT_COMBAT record from the protocol v28
 * AcUiEvents ring, ADR 0013): the structured { source/target, magnitude, damage-type } tuple the
 * client composes its combat-log line from, decoded upstream of that string. bOutgoing = you hit
 * them (else they hit you); bEvasion = the attack was evaded (no damage). OtherIid is the creature
 * you hit or killed when the source knows which one it was, else 0: the wire carries only a NAME. */
struct FAcUiCombatEvent
{
	bool    bOutgoing = false;
	bool    bCritical = false;
	bool    bEvasion = false;
	bool    bText = false;
	bool    bChatHidden = false;
	uint32  OtherIid = 0;
	uint32  DamageType = 0;   // DAMAGE_TYPE mask (0 for evasion)
	int32   Amount = 0;       // hp removed (0 for evasion)
	float   DamageFraction = 0.0f; // php: fraction of the other party's MAX health removed [0,1]
	int32   HitPart = -1;     // struck body part (defender path); -1 if absent
	uint32  AttackConditions = 0; // AcUiCombatConditions bits (v110); 0 = none
	FString Name;             // the other party's name (display only)
	FString Text;             // verbatim retail prose when bText (victim/death; a resisted spell with bEvasion)
	/** v126 (#2376): the AcUiVital the amount came out of -- stamina or mana for a magic drain line, else health (1). */
	uint32  Vital = 1;
};

/**
 * v126 (#2341 S3): a copied-out vital change (one AC_UI_EVENT_VITAL_CHANGE record): a heal, restore or
 * periodic tick ACE reports only as text, parsed by the bridge at TextboxString. Never a combat hit.
 */
struct FAcUiVitalChangeEvent
{
	/** AcUiVital: 1 health, 2 stamina, 3 mana. */
	uint32 Vital = 0;
	/** Magnitude (>= 0); bRestore says which way. */
	int32 Amount = 0;
	/** You changed the other party's vital (Name is theirs); else your own changed. */
	bool bOutgoing = false;
	/** The vital went up (a heal); else down. */
	bool bRestore = false;
	/** A periodic tick (a DoT or a HoT). */
	bool bPeriodic = false;
	/** A healing kit's critical heal. */
	bool bCritical = false;
	/** The other party: the target when bOutgoing, else the healer or caster (often empty). Display only. */
	FString Name;
};

/** v156 (#3804): one entry of retail's player or creature examine panel, as the appraisal carries it. Kind is
 * AcUiExamineEntryKind, Tone AcUiExamineTone; Label is empty for a headline kind. Display only. */
struct FAcUiExamineTextEntry
{
	uint8 Kind = 0;
	uint8 Tone = 0;
	FString Label;
	FString Value;
};

/** A copied-out structured appraisal receive (one AC_UI_EVENT_APPRAISAL record from the protocol
 * v29 AcUiEvents ring, ADR 0013). Flags is AcUiAppraisalFlags: every optional value is presence-
 * gated because zero is a legitimate property value. */
struct FAcUiAppraisalEvent
{
	uint32 Iid = 0;
	uint32 Flags = 0;
	uint32 ItemType = 0;
	int32 Value = 0;
	int32 Encumbrance = 0;
	int32 Workmanship = 0;
	int32 ArmorLevel = 0;
	uint32 DamageType = 0;
	uint32 WeaponSkill = 0;
	int32 WeaponDamage = 0;
	int32 WeaponTime = 0;
	float DamageVariance = 0.0f;
	float DamageMod = 0.0f;
	float WeaponOffense = 0.0f;
	float WeaponDefense = 0.0f;
	uint32 CreatureHealth = 0;
	uint32 CreatureHealthMax = 0;
	uint32 CreatureStamina = 0;
	uint32 CreatureStaminaMax = 0;
	uint32 CreatureMana = 0;
	uint32 CreatureManaMax = 0;
	uint32 CreatureStrength = 0;
	uint32 CreatureEndurance = 0;
	uint32 CreatureCoordination = 0;
	uint32 CreatureQuickness = 0;
	uint32 CreatureFocus = 0;
	uint32 CreatureSelf = 0;
	/** v145: PropertyInt::Level, valid with AC_APPRAISAL_HAS_LEVEL. */
	int32 CreatureLevel = 0;
	float ArmorMods[8] = {};
	FString Name;
	/** v156 (#3804): the examine panel's words, in its order (AC_APPRAISAL_HAS_EXAMINE_TEXT). */
	TArray<FAcUiExamineTextEntry> Examine;
	/** #5403, native backend only: the appraisal carries string 5 or int 261, retail's mark of a character. */
	bool bCharacterTitle = false;
};

struct FAcUiChatEvent
{
	bool bDirect = false;
	bool bSecret = false;
	uint32 SenderIid = 0;
	uint32 TargetIid = 0;
	uint32 ChatType = 0;
	uint32 SecretFlags = 0;
	FString SenderName;
	FString Text;
};

/** v105: a line the game itself showed (AddTextToScroll), in its own words. Display only. */
struct FAcUiSystemTextEvent
{
	/** Retail's chat type (0x1A is the transient, centre-screen type). */
	uint32 ChatType = 0;
	/** Retail also showed it centre-screen (AC_UI_SYSTEM_TEXT_SCREEN). */
	bool bScreen = false;
	/** #10364: why the player's own item action did not go through (the native session knows it by its error code). */
	bool bRefusal = false;
	/** #10470: a gift of the player's own did not go through; the Inventory's footer says why while it is open. */
	bool bGiftRefusal = false;
	FString Text;
	/**
	 * v118 (AC_UI_SYSTEM_TEXT_SPEAKER): the speaker a room line names -- the shown name's span in Text, in
	 * TCHARs (a length of 0 is none), the speaker's object id (v120: the real sender id when the link carries 0; 0 when unknown) and its name.
	 */
	int32 SpeakerStart = 0;
	int32 SpeakerLength = 0;
	uint32 SpeakerIid = 0;
	FString SpeakerName;
	uint32 DecalChatTarget = 0;
	/** A Decal plugin wrote the line: its chat type is only its color. */
	bool bDecalPlugin = false;
};

/** Discriminant for one copied-out semantic UI event. */
enum class EAcUiEventKind : uint8
{
	Combat,
	Appraisal,
	Chat,
	SystemText,
	VitalChange, // v126
	ComponentRestock, // Native local command; never a shared-memory record.
	FrameRateToggle, // Native presentation request; never a shared-memory record.
	DecalRestart, // Native /decal restart; never a shared-memory record.
	ChatFileRequest, // Native /loadfile or /log (#5983, #5984); never a shared-memory record.
};

/** What a native chat file request asks for. */
enum class EAcUiChatFileRequest : uint8
{
	/** /loadfile <name>: run each line of a text file as typed chat (#5983). */
	LoadFile,
	/** /log [name]: copy chat to a file, or stop (#5984). */
	Log,
};

/** A chat command whose work is a file the chat domain reads or writes. */
struct FAcUiChatFileRequest
{
	EAcUiChatFileRequest Kind = EAcUiChatFileRequest::LoadFile;
	/** LoadFile: the file name as typed (words rejoined with single spaces). Log: the rest of the line after the
	 * command's separating space, as typed. Empty when none was given. */
	FString Argument;
};

/**
 * One copied-out semantic UI event. A single discriminated array preserves the shared ring's
 * chronology when different event kinds are interleaved; consumers inspect Kind and read only the
 * matching payload.
 */
struct FAcUiEvent
{
	EAcUiEventKind Kind = EAcUiEventKind::Combat;
	FAcUiCombatEvent Combat;
	FAcUiAppraisalEvent Appraisal;
	FAcUiChatEvent Chat;
	FAcUiSystemTextEvent SystemText;
	FAcUiVitalChangeEvent VitalChange;
	TOptional<uint32> RetailSequence;
	TSharedPtr<const AcCore::FComponentRestockRequest, ESPMode::ThreadSafe> ComponentRestock;
	FAcUiChatFileRequest ChatFileRequest;
};
