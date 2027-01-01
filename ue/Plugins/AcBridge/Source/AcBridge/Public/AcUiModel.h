#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcNameplateRoster.h"
#include "Containers/ArrayView.h"
#include "Kit/AcUiKitTypes.h" // EAcUiVital
#include "AcUiModel.generated.h"

class UAcBridgeSubsystem;
class UAcUiAppraisals;
class UAcUiChat;
class UAcUiInventory;
class UAcUiModHotkeys;
class UAcUiModLogic;
class UAcUiModStorage;
class UAcUiNearby;
class UAcUiPlayer;
struct FAcSelectionState;
struct FAcUiEvent;

/** Player vitals snapshot (protocol v23), exposed through the versioned mod API in v11. */
USTRUCT(BlueprintType)
struct FAcUiVitals
{
	GENERATED_BODY()

	/** False means unknown (pre-world/fault), not zero. Presentation must hide. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Vitals") bool bValid = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Vitals") int64 PlayerIid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Vitals") int32 HealthCurrent = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Vitals") int32 HealthMax = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Vitals") int32 StaminaCurrent = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Vitals") int32 StaminaMax = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Vitals") int32 ManaCurrent = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Vitals") int32 ManaMax = 0;
};

/**
 * UE-native mirror of the bridge's target-selection snapshot (protocol v28 AcSelection),
 * in Blueprint types so this UHT-parsed header never includes the protocol header (ADR 0010).
 * bValid mirrors AC_SEL_VALID: false = UNKNOWN (pre-world / fault), present nothing -- NOT
 * "nothing selected". bHasTarget distinguishes a real target from a deliberate empty selection;
 * bHealthValid gates HealthFraction (no bar until the client pushes a health response).
 */
USTRUCT(BlueprintType)
struct FAcUiSelection
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bValid = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bHasTarget = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bHealthValid = false;

	/** AC object id of the selected target (0 = none). int64 because AC iids are uint32. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int64 SelectedIid = 0;

	/** Last-known target health as a fill fraction [0,1]; meaningful only when bHealthValid. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	float HealthFraction = 0.0f;

	/** Selected object's display name (empty if unresolved). Display only. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	FString Name;

	bool bUseMetadataValid = false;
	uint32 ItemType = 0;
	uint32 Useability = 0;
	uint32 CombatUse = 0;
	uint32 CastFlags = 0;

	/**
	 * v186 (#5403): the selected item's mana as a fill fraction [0,1], from the client's own item-mana query (retail's
	 * toolbar mana meter). bItemManaValid only while the last answer about this selection succeeded.
	 */
	bool bItemManaValid = false;
	float ItemManaFraction = 0.0f;
};

/**
 * UE-native mirror of one semantic combat event (protocol v28 AcUiEvents, AC_UI_EVENT_COMBAT):
 * the structured { source/target, magnitude, damage-type } tuple decoded upstream of the client's
 * combat-log string. bOutgoing = you hit them; bEvasion = evaded (no damage). OtherIid is the creature
 * you hit or killed when the source knows which one it was, else 0 (the wire carries only a NAME: pair
 * it with the selection).
 */
USTRUCT(BlueprintType)
struct FAcUiCombatHit
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bOutgoing = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bCritical = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bEvasion = false;

	/** The record carries retail-composed victim/death prose instead of structured damage. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bText = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int64 OtherIid = 0;

	/** DAMAGE_TYPE mask (0 for evasion). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 DamageType = 0;

	/** Hit points removed by this hit (0 for evasion). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 Amount = 0;

	/** php: fraction of the other party's MAX health this hit removed, [0,1]. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	float HealthFraction = 0.0f;

	/** Struck body-part index (defender path only); -1 if absent. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 HitPart = -1;

	/** The hit's attack conditions (protocol v110 AcUiCombatConditions): 1 the defender's critical
	 * protection avoided a critical hit, 2 recklessness, 4 sneak attack, 8 overpower; 0 = none. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 AttackConditions = 0;

	/** The other party's name (target if bOutgoing, else attacker). Display only. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	FString Name;

	/** Verbatim combat prose when bText, or the base sentence of a structured weapon hit. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	FString Text;

	/** v14 (#2376): the vital the amount came out of -- Stamina or Mana for a magic drain, else Health. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	EAcUiVital Vital = EAcUiVital::Health;

	/** Decal consumed the chat line. Combat listeners still receive the hit. */
	bool bChatHidden = false;
};

/** v16 (#3804): what an examine-panel entry is (protocol AcUiExamineEntryKind). */
UENUM(BlueprintType)
enum class EAcUiExamineKind : uint8
{
	None,
	/** The panel title: the rank title and name. */
	Title,
	/** "Male Sho". */
	Heritage,
	/** The character title ("Life Caster"), or an NPC's profession. */
	Profession,
	/** "Non-Player Killer", "Player Killer", "Player Killer Lite". */
	PkStatus,
	/** The allegiance name, for a sworn character. */
	Allegiance,
	/** A creature's type ("Drudge"). */
	Species,
	/** One misc-info row: Label and Value (both empty: retail's blank spacer). */
	Line,
};

/** v16 (#3804): the color retail gives an examine row; set only on the Society row. */
UENUM(BlueprintType)
enum class EAcUiExamineTone : uint8
{
	Plain,
	/** The examined character is in your society. */
	OwnSociety,
	/** The examined character is in a rival society. */
	RivalSociety,
};

/** v16 (#3804): one entry of retail's player or creature examine panel, in the client's own words. Display only. */
USTRUCT(BlueprintType)
struct FAcUiExamineEntry
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	EAcUiExamineKind Kind = EAcUiExamineKind::None;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	EAcUiExamineTone Tone = EAcUiExamineTone::Plain;

	/** Empty for every kind but Line. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	FString Label;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	FString Value;
};

/**
 * UE-native structured appraisal (protocol v29 AcUiEvents, AC_UI_EVENT_APPRAISAL). Optional values
 * have explicit presence booleans because zero is a legitimate property value. ArmorMods uses the
 * protocol order: slash, pierce, bludgeon, cold, fire, acid, electric, nether.
 */
USTRUCT(BlueprintType)
struct FAcUiAppraisal
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int64 Iid = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 Flags = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bSuccess = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bHasName = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bHasItemType = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bHasValue = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bHasEncumbrance = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bHasWorkmanship = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bHasArmorLevel = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bHasArmor = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bHasWeapon = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bHasCreature = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bHasCreatureAttributes = false;

	/** v145: the server sent the creature's or player's level (Level). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bHasLevel = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bHasWeaponDefense = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int64 ItemType = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 Value = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 Encumbrance = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 Workmanship = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 ArmorLevel = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 DamageType = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 WeaponSkill = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 WeaponDamage = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 WeaponTime = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	float DamageVariance = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	float DamageMod = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	float WeaponOffense = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	float WeaponDefense = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 CreatureHealth = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 CreatureHealthMax = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 CreatureStamina = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 CreatureStaminaMax = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 CreatureMana = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 CreatureManaMax = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int64 CreatureStrength = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int64 CreatureEndurance = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int64 CreatureCoordination = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int64 CreatureQuickness = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int64 CreatureFocus = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int64 CreatureSelf = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	int32 Level = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	TArray<float> ArmorMods;

	/**
	 * v16 (#3804): what retail's player or creature examine panel showed for this appraisal, in its order: the
	 * headlines (title, heritage, profession, PK status, allegiance; a creature's type) and the misc-info rows
	 * (society, allegiance, armor levels, ratings, birth, age, deaths, titles, ...). Empty for an item.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	TArray<FAcUiExamineEntry> Examine;

	/** v16: the panel had more than the bridge could carry; Examine is its first part. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI")
	bool bExamineTruncated = false;

	/**
	 * #5403: a creature profile that is a character's, as retail's examination window picks its character page: the
	 * appraisal carries string 5 or int 261 (the native backend reads them), or the client's own character page filled
	 * Examine (the bridge). Otherwise a creature profile is a creature's.
	 */
	bool bCharacter = false;
};

USTRUCT(BlueprintType)
struct FAcUiChatMessage
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI") bool bDirect = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI") bool bSecret = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI") int64 SenderIid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI") int64 TargetIid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI") int32 ChatType = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI") int32 SecretFlags = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI") FString SenderName;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI") FString Text;
};

/**
 * v12: a line the game itself showed (refusals, notices, a server's system text), in the game's own
 * words. Display only: never parse it for meaning (two labelled exceptions, both the player's own Magic lines, type 7:
 * #2345's estimated effects read what their casts landed, and #7374's floating combat text reads "X resists your
 * spell", the only record of the target's resist). bScreen marks the lines retail also shows
 * centre-screen (chat type 0x1A). v13: a room line's speaker (SpeakerLength > 0), as retail's own
 * link in the line named them.
 */
USTRUCT(BlueprintType)
struct FAcUiSystemMessage
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI") FString Text;
	/** Retail's chat type (ACE ChatMessageType numbering; 0x1A = transient). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI") int32 ChatType = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI") bool bScreen = false;
	/** v13: the speaker's name in Text: its first character and length (0 = the line names no one). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI") int32 SpeakerStart = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI") int32 SpeakerLength = 0;
	/** v13: the speaker's object id, or 0 when unknown (protocol v120: a room line's real sender id). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI") int64 SpeakerIid = 0;
	/** v13: the name a tell to the speaker goes to. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI") FString SpeakerName;
	/**
	 * #5980: the client made the line itself (a local command's refusal, as retail's client prints its own), not the
	 * session; it is shown as a line of its chat type all the same.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI") bool bLocal = false;
	/** #10364, v19 (#10581): why the player's own item action did not go through; centre-screen too while Chat does not show it. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI") bool bRefusal = false;
	/** #10470: a gift of the player's own did not go through; the Inventory's footer says why while it is open. */
	bool bGiftRefusal = false;
	/** Decal's chat target. Zero uses the Original View text-type filters. */
	uint32 DecalChatTarget = 0;
	/**
	 * A Decal plugin wrote the line (AddChatText, AddChatTextRaw). Decal's color is a retail chat type used only
	 * for its color: a broadcast (target 0) or a line for the main window (target 1) reads in chat whatever that
	 * type; one for a floating window (2-5) reads only in a tab that selects that window.
	 */
	bool bDecalPlugin = false;
};

/** One client-authored radar contact (protocol v32 AcRadarContact), copied into UHT-safe types. */
USTRUCT(BlueprintType)
struct FAcUiRadarContact
{
	GENERATED_BODY()

	/** AC object id. int64 keeps the full uint32 iid range Blueprint-safe. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Radar")
	int64 ObjectIid = 0;

	/** Retail RadarBlipShape value; unknown values render as the default plus. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Radar")
	int32 Shape = 0;

	/** Raw server-authored PublicWeenieDesc RadarEnum, retained for diagnostics/mods. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Radar")
	int32 RadarBehavior = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Radar")
	bool bSelected = false;

	/** Client player-space offset in AC meters: +X right, +Y forward/up-screen, +Z up. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Radar")
	FVector Relative = FVector::ZeroVector;

	/** Client-resolved semantic color, including its source alpha. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Radar")
	FLinearColor Color = FLinearColor::White;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Radar")
	FString Name;
};

/** Current semantic radar snapshot, copied from the parent frame's v32 side table each tick. */
USTRUCT(BlueprintType)
struct FAcUiRadarState
{
	GENERATED_BODY()

	/** False means the client radar source failed validation; presentation must hide. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Radar")
	bool bValid = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Radar")
	bool bTruncated = false;

	/** Admin Environs 6 hides radar contacts while leaving the player mark. */
	bool bBlankBlips = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Radar")
	int64 PlayerIid = 0;

	/** Full validated gmRadarUI list count before retail's strict range filter. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Radar")
	int32 SourceCount = 0;

	/** Retail display radius in AC meters (normally 75 outdoors and 25 indoors). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Radar")
	float Range = 0.0f;

	/** Live player physics heading in degrees, used to rotate the cardinal labels. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Radar")
	float HeadingDegrees = 0.0f;

	/** True when the retail CoordinatesOnRadar player option is enabled. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Radar")
	bool bCoordinatesEnabled = false;

	/** True when the client returned finite coordinates for this frame. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Radar")
	bool bCoordinatesValid = false;

	/** Signed client east/west coordinate; positive is east and negative is west. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Radar")
	float CoordinateEastWest = 0.0f;

	/** Signed client north/south coordinate; positive is north and negative is south. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Radar")
	float CoordinateNorthSouth = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Radar")
	TArray<FAcUiRadarContact> Contacts;

	/**
	 * #8743: contacts past Range that the native session adds for a zoomed-out Compass (none on retail). Only the
	 * Compass draws them; everything else reads Contacts, inside the game's own range.
	 */
	TArray<FAcUiRadarContact> CompassContacts;

	/** Contacts available for drawing and pointer selection. */
	TConstArrayView<FAcUiRadarContact> GetVisibleContacts() const
	{
		return bBlankBlips ? TConstArrayView<FAcUiRadarContact>() : MakeArrayView(Contacts);
	}
};

/** Mutually exclusive retail action-bar presentation (protocol v35). */
UENUM(BlueprintType)
enum class EAcUiActionBarPresentation : uint8
{
	None = 0,
	Melee = 1,
	Missile = 2,
	Spell = 3,
};

USTRUCT(BlueprintType)
struct FAcUiActionBarSpell
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") int64 SpellId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") int64 IconId = 0;
	/** Exact retail spell-formula power component used for the icon background. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") int32 IconPowerLevel = 0;
	/** Retail self-target marker condition (spell bitfield 0x8). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") bool bSelfTargeted = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") bool bMetadataValid = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") bool bCooldownActive = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") bool bNameTruncated = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") bool bDescriptionTruncated = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") int32 School = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") int32 Category = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") int32 Bitfield = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") int32 TargetType = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") int32 BaseMana = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") int32 Power = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") int32 DisplayOrder = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") float RecoveryInterval = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") float CooldownDuration = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") float CooldownRemaining = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") FString Description;
};

USTRUCT(BlueprintType)
struct FAcUiActionBarTab
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") int32 SourceCount = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") int64 SelectedSpellId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") TArray<FAcUiActionBarSpell> Spells;
};

USTRUCT(BlueprintType)
struct FAcUiCombatBarState
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") bool bBuilding = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") bool bAttackInProgress = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") bool bServerPending = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") bool bRequestHeld = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") bool bRepeating = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") bool bAutomatic = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") bool bQueued = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") bool bAutoRepeatOption = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") bool bUseChargeOption = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") int32 AttackHeight = 2;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") int32 PowerBarMode = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") float DesiredPower = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") float ChargePower = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") float RequestedPower = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") float QueuedPower = 0.0f;
};

/**
 * v146 (#3209): retail's spell-bar endowment, a wielded caster's built-in spell, shown in a fixed slot at the
 * left of the spell bar and cast like a spell (the caster's Use, which leaves it wielded).
 */
USTRUCT(BlueprintType)
struct FAcUiSpellEndowment
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") bool bPresent = false;
	/** The caster whose spell it is. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") int64 ItemIid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") FAcUiActionBarSpell Spell;
	/** Bit n: tab n's selection is the endowment (retail keeps one selection per tab). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") int32 SelectedTabs = 0;

	bool IsSelectedOn(int32 Tab) const
	{
		return bPresent && Tab >= 0 && Tab < 32 && (SelectedTabs & (1 << Tab)) != 0;
	}
};

/** Generic action-bar container state with mutually exclusive combat/spell children. */
USTRUCT(BlueprintType)
struct FAcUiActionBarState
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") bool bValid = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") bool bTruncated = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") bool bSpellsValid = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") bool bCombatValid = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") int32 CombatMode = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") EAcUiActionBarPresentation Presentation = EAcUiActionBarPresentation::None;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") int32 ActiveTab = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") int32 SourceSpellCount = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") FAcUiCombatBarState Combat;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") TArray<FAcUiActionBarTab> Tabs;
	/** v146 (#3209): the wielded caster's spell (its own channel, folded in so the bar reads one state). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|ActionBar") FAcUiSpellEndowment Endowment;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FAcOnSelectionChanged, const FAcUiSelection&, Selection);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FAcOnVitalsChanged, const FAcUiVitals&, Vitals);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FAcOnCombatHit, const FAcUiCombatHit&, Hit);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FAcOnAppraisal, const FAcUiAppraisal&, Appraisal);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FAcOnChatMessage, const FAcUiChatMessage&, Message);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FAcOnSystemMessage, const FAcUiSystemMessage&, Message);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
	FAcOnActionBarChanged, const FAcUiActionBarState&, ActionBar);

/**
 * v14 (protocol v126, #2341 S3): a heal, restore or periodic tick ACE reports only as text (the bridge's
 * narrow parse, ADR 0013). Native only: the floating combat text is its one consumer.
 */
struct FAcUiVitalChange
{
	EAcUiVital Vital = EAcUiVital::Health;
	/** Magnitude (>= 0); bRestore says which way. */
	int32 Amount = 0;
	/** You changed the other party's vital (Name is theirs); else your own changed. */
	bool bOutgoing = false;
	/** The vital went up (a heal); else down. */
	bool bRestore = false;
	/** A periodic tick (a DoT or a HoT). */
	bool bPeriodic = false;
	/** A healing kit's critical heal ("You expertly heal ..."). */
	bool bCritical = false;
	/** The other party: the target when bOutgoing, else the healer or caster (often empty). Display only. */
	FString Name;
};

DECLARE_MULTICAST_DELEGATE_OneParam(FAcOnVitalChange, const FAcUiVitalChange&);

/**
 * The UI data model domain (ADR 0013 Phase 7): consumes the bridge's semantic UI channels
 * (AcSelection snapshot + AcUiEvents ring) and re-exposes them as a stable, versioned,
 * Blueprint-visible surface -- the SAME surface downloadable UI mods bind to, so it doubles as
 * the mod API. Events are BlueprintAssignable multicast delegates carrying UHT-safe structs;
 * state is BlueprintPure getters; actions are BlueprintCallable wrappers over the EXISTING gated
 * one-shot input channels (never a raw memory or protocol surface). The API is versioned from day
 * one (UiModelVersion + additive-only delegates/getters/actions) because mods make it a
 * compatibility surface.
 *
 * Presentation stays in UMG assets that bind to this; this domain holds NO widgets. Registered
 * after the world-mirror domains (it reads its own channels, so it has no backward dependency).
 * Out of world it presents nothing: the subsystem's one-time teardown on leaving the world
 * (OnBridgeLost) clears and broadcasts the selection, vitals and action bar, and later
 * out-of-world ticks only drain and drop UI events, leaving the snapshot cursors for the first
 * in-world frame to read fresh.
 */
UCLASS()
class ACBRIDGE_API UAcUiModel : public UAcDomain
{
	GENERATED_BODY()

public:
	/** Additive-only API version (ADR 0013). Bump when a delegate/getter/action is ADDED; never
	 *  renumber or remove -- downloadable mods gate on this. v11 adds player vitals; v12 the game's
	 *  own system lines (OnSystemMessage); v13 a system line's speaker (FAcUiSystemMessage::Speaker*);
	 *  v14 a combat hit's drained vital (FAcUiCombatHit::Vital) and the native OnVitalChange; v15 the spell
	 *  bar's endowment, a wielded caster's spell (FAcUiActionBarState::Endowment); v16 the examine panel's words
	 *  on an appraisal (FAcUiAppraisal::Examine); v17 the player's effects, spells, stats, items and casts (GetPlayer);
	 *  v18 nearby world objects (GetNearby); v19 mod slash commands, local chat lines and recent system messages
	 *  (GetChat, FAcUiSystemMessage::bRefusal); v20 background object appraisal (GetAppraisals); v21 world
	 *  containers, contents, events and taking items (GetInventory); v22 inventory item actions (move, split,
	 *  merge, use, use on target, drop, give, protected-item gate on GetInventory); v23 a mod's logic with no panel
	 *  (UAcUiModLogic, GetModLogic), saved settings (GetModStorage) and hotkeys (GetModHotkeys). */
	static constexpr int32 UiModelVersion = 23;

	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	/** The versioned mod-API surface version (see UiModelVersion). */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI")
	int32 GetUiModelVersion() const { return UiModelVersion; }

	/** The player's own effects, spells, stats, items and casts (v17). Null only when the game is shutting down. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Player")
	UAcUiPlayer* GetPlayer() const;

	/** The named objects around the character that the session knows (v18). Null only when the game is shutting down. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Nearby")
	UAcUiNearby* GetNearby() const;

	/** Mod slash commands, local mod chat lines and recent system messages (v19). Null only when the game is shutting down. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Chat")
	UAcUiChat* GetChat() const;

	/** Background object appraisal queue and full appraisal results without changing target (v20). Null only on shutdown. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Appraisal")
	UAcUiAppraisals* GetAppraisals() const;

	/** World containers (open, close, contents, events, take) and queued item actions (v21). Null only on shutdown. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Inventory")
	UAcUiInventory* GetInventory() const;

	/** A mod's saved settings (v23). Null only on shutdown. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Storage")
	UAcUiModStorage* GetModStorage() const;

	/** A mod's hotkeys (v23). Null only on shutdown. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Hotkeys")
	UAcUiModHotkeys* GetModHotkeys() const;

	/** The running logic object of LogicClass, for the mod's panel to work with (v23); null while it is not running. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Logic", meta = (DeterminesOutputType = "LogicClass"))
	UAcUiModLogic* GetModLogic(TSubclassOf<UAcUiModLogic> LogicClass) const;

	/** Drop every command, request and hotkey Object bound through this API: a panel removed, a mod's logic stopped. */
	void ReleaseModObject(UObject& Object);

	/** The current target selection (last consumed snapshot). Present nothing when !bValid. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI")
	const FAcUiSelection& GetSelection() const { return Selection; }

	/** Current player health/stamina/mana. Present nothing when !bValid. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Vitals")
	const FAcUiVitals& GetVitals() const { return Vitals; }

	/** Bridge ring identity while synchronously broadcasting a retail event. */
	TOptional<uint32> GetDispatchRetailSequence() const { return DispatchRetailSequence; }

	/** Last appraisal received for the current selection; Iid 0 means no cached appraisal. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI")
	const FAcUiAppraisal& GetLastAppraisal() const { return LastAppraisal; }
	/**
	 * #8646: the selected creature or character whose appraisal the target's open Details show (0 for none), which the
	 * background appraisal queue keeps current during a fight as retail's examination panel does.
	 */
	void SetLiveAppraisalIid(int64 Iid) { LiveAppraisalIid = Iid; }
	/**
	 * #8650: the creature or character Original View's examination window shows on its creature or character page (0
	 * for none), kept current the same way (gmExaminationUI::UseTime re-appraises current_appraisal_ID). The window
	 * clears it when it hides; it need not be the selection.
	 */
	void SetExaminationLiveAppraisalIid(int64 Iid) { ExaminationLiveAppraisalIid = Iid; }
	int64 GetExaminationLiveAppraisalIid() const { return ExaminationLiveAppraisalIid; }
	/** The target Details' live appraisal object while it is still the selection's, else 0. */
	int64 GetLiveAppraisalIid() const
	{
		return LiveAppraisalIid != 0 && Selection.bValid && Selection.bHasTarget && Selection.SelectedIid == LiveAppraisalIid
			? LiveAppraisalIid : 0;
	}
	/** The level an appraisal gave this creature or player, 0 when none has (or it had none). */
	int32 FindKnownLevel(int64 Iid) const;
	/** A creature appraisal of Iid came in this session, with or without a level (a failed Assess has none). */
	bool IsCreatureLevelKnown(int64 Iid) const { return KnownCreatureLevels.Contains(Iid); }
	/** v163: an appraisal of the portal Iid came in this session (failed ones too), whoever asked. */
	bool IsPortalAppraised(int64 Iid) const { return AppraisedPortals.Contains(Iid); }

	/** Recent combat events in arrival order, oldest first (bounded to 100 records). */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI")
	TArray<FAcUiCombatHit> GetRecentCombatHits() const { return RecentCombatHits; }

	UFUNCTION(BlueprintPure, Category = "Mattekar|UI")
	TArray<FAcUiChatMessage> GetRecentChatMessages() const { return RecentChatMessages; }

	/** #10582: internal hook registered by UAcUiAppraisals so mod-only replies never disturb Target Details. */
	void SetAppraisalsInterceptor(UAcUiAppraisals* InAppraisals);

	/** Current client-authored radar snapshot. Present nothing when !bValid. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Radar")
	const FAcUiRadarState& GetRadar() const { return Radar; }

	/**
	 * #2209: the radar's pip colour for Iid (the client's semantic colour, opaque), the accent the world
	 * tooltip draws by a name, so it reads as the pip does; false when Iid is not a radar contact.
	 */
	bool FindContactAccent(int64 Iid, FLinearColor& OutColor) const;

	/**
	 * ADR 0046 P4: a radar contact's accent, its pip's hue made opaque (the radar dims a pip by its source
	 * alpha and height; an accent never). The radar's selected ring, the world tooltip and the target frame
	 * all draw it, so the three read as one colour.
	 */
	static FLinearColor ContactAccentColor(const FAcUiRadarContact& Contact);

	/** v128 nameplate roster (#2340): creatures past the radar's range with the client's relation. */
	const FAcNameplateRoster& GetNameplates() const { return Nameplates; }

	/** Whether the active client recognizes this object as another player. */
	bool IsOtherPlayer(uint32 ObjectId) const;

	/** Current client-authored mutually exclusive action bar. Hide when !bValid or None. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|ActionBar")
	const FAcUiActionBarState& GetActionBar() const { return ActionBar; }
	/** v146 (#3209): the bridge epoch the endowment was published under (its requests name it). */
	uint32 GetSpellEndowmentBridgeEpoch() const { return SpellEndowmentBridgeEpoch; }

	/** Send a native chat command. Plain text is sent as local speech; slash commands pass through. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI")
	bool SendChat(const FString& Text);

	/** A focus-menu tell carries its recipient IID through native chat dispatch. Zero uses the command's normal route. */
	bool SendChatWithRecipient(const FString& Text, uint32 RecipientId);

	/** The command SendChat sends for an entry's text (trimmed; "/say " ahead of plain text); empty
	 * when there is nothing to send. */
	static FString MakeChatCommand(const FString& Text);

	/** True while the command SendChat would build from Text fits the bridge's chat channel
	 * (AC_CHAT_COMMAND_MAX - 1 UTF-8 bytes, #2096). Text with nothing to send fits. */
	static bool ChatCommandFits(const FString& Text);

	/**
	 * #5964: a line for a command handled here, never sent (retail's local UI commands): shown as the session's own
	 * transient lines are, chat type 0x1A centre-screen and in chat, through OnSystemMessage.
	 */
	void ShowLocalNotice(const FString& Text);

	/** Select an AC object (id 0 = deselect). Routes through the client's own SetSelectedObject. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI")
	void Select(int64 ObjectId);

	/** Examine (appraise) an AC object. Routes through the client's own ExamineObject. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI")
	void Examine(int64 ObjectId);

	/** Examine the currently selected target (no-op if nothing is selected). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI")
	void ExamineSelected();

	/** Cast a spell through the existing client-owned v26 path. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|ActionBar")
	bool CastSpell(int64 SpellId);

	/** Cast one populated favorite from the mirrored active tab. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|ActionBar")
	bool CastActionBarSlot(int32 SlotIndex);

	/** Select one populated favorite through the client's retail submenu handler. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|ActionBar")
	bool SelectActionBarSlot(int32 SlotIndex);

	/** Cast the active tab's client-authoritative selected spell. Intentionally unbound. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|ActionBar")
	bool CastSelectedSpell();

	/** Request a desired melee/missile power slider value; client snapshot confirms it. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|ActionBar")
	bool SetCombatPower(float Power);

	/** Press/release one retail attack-height control (1 high, 2 medium, 3 low). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|ActionBar")
	void SetCombatHeightHeld(int32 Height, bool bHeld);

	/** Fired when the selection snapshot changes (new target, health push, deselect, logout). */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI")
	FAcOnSelectionChanged OnSelectionChanged;

	/** Fired when player vitals change or are invalidated on bridge loss/logout. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI|Vitals")
	FAcOnVitalsChanged OnVitalsChanged;

	/** Fired once per structured combat event drained from the ring (hit / evasion, in/out). */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI")
	FAcOnCombatHit OnCombatHit;

	/** Fired when an examine/appraise response arrives (per appraised iid). */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI")
	FAcOnAppraisal OnAppraisal;

	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI")
	FAcOnChatMessage OnChatMessage;

	/** v12: fired, in ring order, once per line the game itself showed (see FAcUiSystemMessage).
	 *  Separate from OnChatMessage: these have no speaker. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI")
	FAcOnSystemMessage OnSystemMessage;

	/** v14: fired, in ring order, once per heal, restore or periodic tick (see FAcUiVitalChange). Native only. */
	FAcOnVitalChange OnVitalChange;

	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI|ActionBar")
	FAcOnActionBarChanged OnActionBarChanged;

private:
	/** Automation tests supply snapshots and events without a bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;

	/** Owner subsystem, cached at Initialize (ADR 0010): channels are read through its Reader,
	 *  and actions route through its input forwarder. */
	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;

	/** Present a selection snapshot the channel delivered (OnSelectionChanged fires). */
	void ApplySelection(FAcSelectionState&& Sel);
	void DispatchUiEvents(TConstArrayView<FAcUiEvent> Events);
	/** Reports lost events in the log, at most every few seconds. */
	void NoteDroppedUiEvents(uint32 Dropped);

	/** Last selection-channel seq consumed (dirty check). */
	uint32 SelectionLastSeq = 0;
	/** Last vitals-channel seq consumed (dirty check). */
	uint32 VitalsLastSeq = 0;
	/** Last ui-event ring cursor consumed (~0u = baseline-on-first-read, like script events). */
	uint32 UiEventsLastSeq = ~0u;
	uint32 UnreportedUiEventDrops = 0;
	double NextUiEventDropReport = 0.0;
	TOptional<uint32> DispatchRetailSequence;
	/** Last independently seqlocked action-bar snapshot consumed. */
	uint32 ActionBarLastSeq = 0;
	/** v146 (#3209): the last endowment snapshot consumed, and its bridge epoch. */
	uint32 SpellEndowmentLastSeq = 0;
	uint32 SpellEndowmentBridgeEpoch = 0;
	/** The selection currently presented (UE-native copy). */
	FAcUiSelection Selection;
	FAcUiVitals Vitals;
	/** Last structured appraisal, cleared whenever selection identity changes or the bridge is lost. */
	FAcUiAppraisal LastAppraisal;
	int64 LiveAppraisalIid = 0;
	int64 ExaminationLiveAppraisalIid = 0;
	/** Each appraised creature's level (0: its appraisal had none or failed), whoever asked; cleared with the session. */
	TMap<int64, int32> KnownCreatureLevels;
	/** v163: each portal an appraisal answered for (its item type says portal), so it is asked about once. */
	TSet<int64> AppraisedPortals;
	/** #10582: UAcUiAppraisals domain intercepting mod-only replies before LastAppraisal / OnAppraisal. */
	TWeakObjectPtr<UAcUiAppraisals> AppraisalsDomain;
	/** One appraisal off the ring: the creature-level cache, the selection's cache, then OnAppraisal. */
	void IngestAppraisal(const FAcUiAppraisal& Appraisal);
	/** Bounded presentation history used to seed Chat Combat tabs/windows created after events arrive. */
	TArray<FAcUiCombatHit> RecentCombatHits;
	TArray<FAcUiChatMessage> RecentChatMessages;
	/** Double-buffered frame radar copied into UE-native/UHT-safe types for panels and mods. */
	FAcUiRadarState Radar;
	/** The roster paired with the latest frame read (not a UPROPERTY: plain C++ for the nameplate domain). */
	FAcNameplateRoster Nameplates;
	FAcUiActionBarState ActionBar;
	/** #3209: the bar and the endowment as read, before ActionBar reconciles their selections. */
	FAcUiActionBarState BridgeActionBar;
};
