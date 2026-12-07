#include "AcMusicWorldState.h"

#include "AcNameplateRoster.h"
#include "AcUiModel.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "ac_bridge_protocol.h"

static bool IsMusicCreatureContact(const FAcUiRadarContact& Contact, EAcNameplateRelation Relation)
{
	// Relationship shapes identify players, including PK threats.
	if (Contact.Shape != AC_RADAR_SHAPE_DEFAULT)
	{
		return false;
	}
	// The client's own relation decides when the nameplate roster has the contact
	// (ClientCombatSystem::ObjectIsAttackable), whatever colour a server gives its pip.
	switch (Relation)
	{
	case EAcNameplateRelation::Hostile: return true;
	case EAcNameplateRelation::Npc:
	case EAcNameplateRelation::Player: return false;
	default: break;
	}
	// Otherwise (past the roster's nearest entries, or the relation unread) the warm creature
	// pip is the fallback. Retail orange is (1, 0.67, 0); custom servers may also color benign
	// actors orange. Neither is an aggro bit. Names never establish hostility, and
	// RadarBehavior is not an attacking flag.
	const FLinearColor& Color = Contact.Color;
	return FMath::IsFinite(Color.R) && FMath::IsFinite(Color.G) &&
		FMath::IsFinite(Color.B) && FMath::IsFinite(Color.A) &&
		Color.R >= 0.8f && Color.R <= 1.0f &&
		Color.G >= 0.0f && Color.G <= 0.7f &&
		Color.B >= 0.0f && Color.B <= 0.2f && Color.A > 0.0f;
}

bool FAcMusicCreatureTable::LoadShipped(FString& OutError)
{
	CreatureTypes.Reset();
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AcBridge"));
	const FString Path = Plugin ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Music"),
		TEXT("creature_types_v1.json")) : FString{};
	FString Json;
	TSharedPtr<FJsonObject> Root;
	const TArray<TSharedPtr<FJsonValue>>* Types = nullptr;
	if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Json, *Path)
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root
		|| Root->GetStringField(TEXT("schema")) != TEXT("mattekar.music.creature-types.v1")
		|| !Root->TryGetArrayField(TEXT("types"), Types))
	{
		OutError = TEXT("missing or invalid creature type table");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& TypeValue : *Types)
	{
		const TSharedPtr<FJsonObject> Type = TypeValue.IsValid() ? TypeValue->AsObject() : nullptr;
		int32 CreatureType = 0;
		const TArray<TSharedPtr<FJsonValue>>* Wcids = nullptr;
		if (!Type || !Type->TryGetNumberField(TEXT("id"), CreatureType) || CreatureType <= 0
			|| !Type->TryGetArrayField(TEXT("wcids"), Wcids))
		{
			CreatureTypes.Reset();
			OutError = TEXT("invalid creature type row");
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Wcid : *Wcids)
		{
			uint32 WeenieClassId = 0;
			if (!Wcid.IsValid() || !Wcid->TryGetNumber(WeenieClassId) || WeenieClassId == 0
				|| CreatureTypes.Contains(WeenieClassId))
			{
				CreatureTypes.Reset();
				OutError = TEXT("invalid or duplicate weenie class id");
				return false;
			}
			CreatureTypes.Add(WeenieClassId, CreatureType);
		}
	}
	return !CreatureTypes.IsEmpty();
}

int32 FAcMusicCreatureTable::FindCreatureType(uint32 WeenieClassId) const
{
	const int32* CreatureType = CreatureTypes.Find(WeenieClassId);
	return CreatureType ? *CreatureType : INDEX_NONE;
}

EAcMusicCreature MusicFamilyForCreatureType(int32 CreatureType)
{
	// AC CreatureType values. Types without a motif family fall back to the name.
	switch (CreatureType)
	{
	case 3: return EAcMusicCreature::Drudge;
	case 9: case 92: case 85: return EAcMusicCreature::Insect;               // Phyntos wasp, paradox Olthoi, swarms
	case 1: case 35: case 95: return EAcMusicCreature::Olthoi;               // Olthoi, Olthoi larvae, the spectral Sentinel Tracker
	case 14: case 30: case 77: return EAcMusicCreature::Undead;              // Undead, Skeleton, Ghost
	case 5: case 70: return EAcMusicCreature::Lugian;                        // Lugian, Gotrok Lugian
	case 19: return EAcMusicCreature::Virindi;
	case 2: return EAcMusicCreature::Banderling;
	case 8: return EAcMusicCreature::Tusker;
	case 13: return EAcMusicCreature::Golem;
	case 22: case 52: case 96: return EAcMusicCreature::Shadow;              // Shadows, Bael'Zharon's shades, Aerbax
	case 44: return EAcMusicCreature::Grievver;
	case 6: case 57: case 58: return EAcMusicCreature::Tumerok;              // Tumerok, Aun Tumerok, Hea Tumerok
	case 28: return EAcMusicCreature::Monouga;
	case 75: return EAcMusicCreature::Burun;
	case 4: return EAcMusicCreature::Mosswart;
	case 50: return EAcMusicCreature::Idol;
	case 32: return EAcMusicCreature::Shreth;
	case 17: return EAcMusicCreature::Armoredillo;
	case 20: return EAcMusicCreature::Wisp;
	case 26: return EAcMusicCreature::Sclavus;
	case 10: return EAcMusicCreature::Rat;
	case 34: case 98: case 86: return EAcMusicCreature::Moarsman;            // Moarsman, blighted Moarsman, Moar
	case 38: return EAcMusicCreature::FireElemental;
	case 61: return EAcMusicCreature::FrostElemental;
	case 42: return EAcMusicCreature::LightningElemental;
	case 60: return EAcMusicCreature::AcidElemental;
	case 62: return EAcMusicCreature::Elemental;                             // the rest; the shipped table re-types named ones
	case 48: case 97: return EAcMusicCreature::HollowMinion;              // Hollow minions and the touched
	case 59: return EAcMusicCreature::Simulacrum;
	case 45: return EAcMusicCreature::Niffis;
	case 16: return EAcMusicCreature::Reedshark;
	case 47: return EAcMusicCreature::Crystal;
	case 46: return EAcMusicCreature::Ursuin;
	case 15: return EAcMusicCreature::Gromnie;
	case 27: return EAcMusicCreature::ShallowsShark;
	case 83: return EAcMusicCreature::ViamontianKnight;
	case 36: return EAcMusicCreature::Slithis;
	case 79: return EAcMusicCreature::Eater;
	case 29: return EAcMusicCreature::Zefir;
	case 23: return EAcMusicCreature::Mattekar;
	case 55: return EAcMusicCreature::Carenzi;
	case 84: return EAcMusicCreature::Remoran;
	case 81: return EAcMusicCreature::Ruschk;
	case 7: return EAcMusicCreature::Mite;
	case 33: return EAcMusicCreature::Chittick;
	case 82: return EAcMusicCreature::Thrungus;
	case 89: return EAcMusicCreature::Mukkir;
	case 21: return EAcMusicCreature::Knath;                                 // Knathtead
	case 78: return EAcMusicCreature::Fiun;
	case 99: return EAcMusicCreature::GearKnight;
	case 71: return EAcMusicCreature::Margul;
	case 56: return EAcMusicCreature::Siraluun;
	case 93: case 49: return EAcMusicCreature::Harvest;                      // pumpkins and their kin, scarecrows
	case 53: case 54: return EAcMusicCreature::Toys;                         // Doll, Marionette
	case 39: return EAcMusicCreature::Snowman;                               // Abominable Snowman and kin
	case AcMusicHumanCreatureType: return EAcMusicCreature::Outlaw;         // hostile humans: NPC pips are yellow, outside the creature band
	case 101: return EAcMusicCreature::Anekshay;                             // Bak'tshay and the A'nekshay temple
	case 100: return EAcMusicCreature::Gurog;
	default: return EAcMusicCreature::None;
	}
}

bool IsSilentCreatureType(int32 CreatureType)
{
	// Hostile on radar but no music of their own: objects (statues, walls, devices, targets,
	// food, sarcophagi, rockslides), harmless critters, and types whose few weenies are nearly
	// all NPCs or oddities (merwarts, empyreans, the mixed Unknown type, a cocooned auroch).
	// They still raise danger; they never take the cue or an accent, and never fall back to Other.
	switch (CreatureType)
	{
	case 63: case 64: case 66: case 76: case 91: case 68: case 43:          // Statue, Wall, Device, Target, Food, DarkSarcophagus, Rockslide
	case 69: case 41: case 25: case 72: case 73: case 74: case 80:          // Chicken, Bunny, Rabbits, Penguin
	case 90: case 51: case 40: case 11:                                     // Merwart, Empyrean, Unknown, Auroch
		return true;
	default:
		return false;
	}
}

static EAcMusicCreature GetServedLeader(int32 CreatureType)
{
	// The leader family a CreatureType serves, or None. Serving is a fixed relationship by
	// CreatureType, never a chain, so each type serves at most one leader: one row per leader.
	// Virindi command drudges, tuskers, paradox-touched Olthoi (plain Olthoi do not serve),
	// hollow minions (the touched among them), simulacra (each a family of its own, heard as
	// an accent under a Virindi and as its own cue alone). Shadows command Grievvers and Idols their
	// Mosswart worshippers, and the Fiun their Eaters. Lugians lead by weight alone and take no
	// servants.
	switch (CreatureType)
	{
	case 3: case 8: case 92: case 48: case 59: case 97: return EAcMusicCreature::Virindi;
	case 44: return EAcMusicCreature::Shadow;
	case 4: return EAcMusicCreature::Idol;
	case 79: return EAcMusicCreature::Fiun;                                  // Eaters follow the Fiun
	default: return EAcMusicCreature::None;
	}
}

bool CanAcMusicCreatureServe(EAcMusicCreature Family)
{
	// CreatureType ids in the shipped table stay well under 256.
	for (int32 CreatureType = 0; CreatureType < 256; ++CreatureType)
	{
		if (GetServedLeader(CreatureType) != EAcMusicCreature::None && MusicFamilyForCreatureType(CreatureType) == Family)
		{
			return true;
		}
	}
	return false;
}

static float MusicFamilyRank(EAcMusicCreature Family)
{
	// Powerful families hold the cue over a larger crowd of lesser ones, and unrelated
	// species pooled under Other never outvote a named family.
	switch (Family)
	{
	case EAcMusicCreature::Virindi:
	case EAcMusicCreature::Shadow:
	case EAcMusicCreature::Idol:
	case EAcMusicCreature::Fiun:
	case EAcMusicCreature::Lugian: return 2.0f;
	case EAcMusicCreature::Other: return 0.5f;
	default: return 1.0f;
	}
}

// Whether Word appears in Name as a whole word (case-insensitive): "rat" matches "Giant Rat"
// but not "Pirate" or "Moderator".
static bool ContainsMusicNameWord(const FString& Name, const TCHAR* Word)
{
	const int32 Length = FCString::Strlen(Word);
	int32 From = 0;
	while (true)
	{
		const int32 Found = Name.Find(Word, ESearchCase::IgnoreCase, ESearchDir::FromStart, From);
		if (Found == INDEX_NONE)
		{
			return false;
		}
		const int32 End = Found + Length;
		const bool bStartsWord = Found == 0 || !FChar::IsAlpha(Name[Found - 1]);
		const bool bEndsWord = End >= Name.Len() || !FChar::IsAlpha(Name[End]);
		if (bStartsWord && bEndsWord)
		{
			return true;
		}
		From = Found + 1;
	}
}

static EAcMusicCreature ResolveMusicCreatureName(const FString& Name)
{
	if (Name.Contains(TEXT("drudge")))
	{
		return EAcMusicCreature::Drudge;
	}
	// Paradox-touched Olthoi stay with the insects (and serve Virindi); other Olthoi are their own.
	if (Name.Contains(TEXT("wasp")) || (Name.Contains(TEXT("paradox")) && Name.Contains(TEXT("olthoi"))) ||
		Name.Contains(TEXT("phyntos")) || Name.Contains(TEXT("beetle")) || ContainsMusicNameWord(Name, TEXT("swarm")))
	{
		return EAcMusicCreature::Insect;
	}
	if (Name.Contains(TEXT("olthoi")))
	{
		return EAcMusicCreature::Olthoi;
	}
	if (Name.Contains(TEXT("skeleton")) || Name.Contains(TEXT("zombie")) ||
		Name.Contains(TEXT("undead")) || Name.Contains(TEXT("revenant")) ||
		Name.Contains(TEXT("lich")) || Name.Contains(TEXT("mummy")))
	{
		return EAcMusicCreature::Undead;
	}
	if (Name.Contains(TEXT("auroch")))
	{
		return EAcMusicCreature::Beast;
	}
	if (Name.Contains(TEXT("lugian")))
	{
		return EAcMusicCreature::Lugian;
	}
	if (Name.Contains(TEXT("virindi")))
	{
		return EAcMusicCreature::Virindi;
	}
	if (Name.Contains(TEXT("banderling")))
	{
		return EAcMusicCreature::Banderling;
	}
	if (Name.Contains(TEXT("tusker")))
	{
		return EAcMusicCreature::Tusker;
	}
	if (Name.Contains(TEXT("golem")))
	{
		return EAcMusicCreature::Golem;
	}
	if (Name.Contains(TEXT("shadow")) || Name.Contains(TEXT("bael'zharon")) || Name.Contains(TEXT("aerbax")))
	{
		return EAcMusicCreature::Shadow;
	}
	if (Name.Contains(TEXT("grievver")))
	{
		return EAcMusicCreature::Grievver;
	}
	if (Name.Contains(TEXT("tumerok")))
	{
		return EAcMusicCreature::Tumerok;
	}
	if (Name.Contains(TEXT("monouga")))
	{
		return EAcMusicCreature::Monouga;
	}
	if (Name.Contains(TEXT("burun")))
	{
		return EAcMusicCreature::Burun;
	}
	if (Name.Contains(TEXT("mosswart")))
	{
		return EAcMusicCreature::Mosswart;
	}
	if (Name.Contains(TEXT("idol")))
	{
		return EAcMusicCreature::Idol;
	}
	if (Name.Contains(TEXT("shreth")))
	{
		return EAcMusicCreature::Shreth;
	}
	if (Name.Contains(TEXT("armoredillo")))
	{
		return EAcMusicCreature::Armoredillo;
	}
	if (Name.Contains(TEXT("wisp")))
	{
		return EAcMusicCreature::Wisp;
	}
	if (Name.Contains(TEXT("sclavus")))
	{
		return EAcMusicCreature::Sclavus;
	}
	if (ContainsMusicNameWord(Name, TEXT("rat")))
	{
		return EAcMusicCreature::Rat;
	}
	if (Name.Contains(TEXT("moarsman")) || ContainsMusicNameWord(Name, TEXT("moar")))
	{
		return EAcMusicCreature::Moarsman;
	}
	if (Name.Contains(TEXT("elemental")))
	{
		return EAcMusicCreature::Elemental;
	}
	if (Name.Contains(TEXT("hollow minion")))
	{
		return EAcMusicCreature::HollowMinion;
	}
	if (Name.Contains(TEXT("simulacrum")))
	{
		return EAcMusicCreature::Simulacrum;
	}
	// The touched play as hollow minions.
	if (ContainsMusicNameWord(Name, TEXT("touched")))
	{
		return EAcMusicCreature::HollowMinion;
	}
	if (Name.Contains(TEXT("niffis")))
	{
		return EAcMusicCreature::Niffis;
	}
	// Reedsharks before the shallows sharks: both names say "shark".
	if (Name.Contains(TEXT("reedshark")))
	{
		return EAcMusicCreature::Reedshark;
	}
	if (Name.Contains(TEXT("crystal")))
	{
		return EAcMusicCreature::Crystal;
	}
	if (Name.Contains(TEXT("ursuin")))
	{
		return EAcMusicCreature::Ursuin;
	}
	if (Name.Contains(TEXT("gromnie")))
	{
		return EAcMusicCreature::Gromnie;
	}
	if (Name.Contains(TEXT("shallows")) || Name.Contains(TEXT("shark")))
	{
		return EAcMusicCreature::ShallowsShark;
	}
	// Only "viamontian" is safe: plenty of human NPCs are knights.
	if (Name.Contains(TEXT("viamontian")))
	{
		return EAcMusicCreature::ViamontianKnight;
	}
	if (Name.Contains(TEXT("slithis")))
	{
		return EAcMusicCreature::Slithis;
	}
	if (ContainsMusicNameWord(Name, TEXT("eater")))
	{
		return EAcMusicCreature::Eater;
	}
	if (Name.Contains(TEXT("zefir")))
	{
		return EAcMusicCreature::Zefir;
	}
	if (Name.Contains(TEXT("mattekar")))
	{
		return EAcMusicCreature::Mattekar;
	}
	if (Name.Contains(TEXT("carenzi")))
	{
		return EAcMusicCreature::Carenzi;
	}
	if (Name.Contains(TEXT("remoran")))
	{
		return EAcMusicCreature::Remoran;
	}
	if (Name.Contains(TEXT("ruschk")))
	{
		return EAcMusicCreature::Ruschk;
	}
	// A whole word: not a termite, not a smite.
	if (ContainsMusicNameWord(Name, TEXT("mite")))
	{
		return EAcMusicCreature::Mite;
	}
	if (Name.Contains(TEXT("chittick")))
	{
		return EAcMusicCreature::Chittick;
	}
	if (Name.Contains(TEXT("thrungus")))
	{
		return EAcMusicCreature::Thrungus;
	}
	if (Name.Contains(TEXT("mukkir")))
	{
		return EAcMusicCreature::Mukkir;
	}
	if (Name.Contains(TEXT("k'nath")) || Name.Contains(TEXT("knath")))
	{
		return EAcMusicCreature::Knath;
	}
	if (ContainsMusicNameWord(Name, TEXT("fiun")))
	{
		return EAcMusicCreature::Fiun;
	}
	// Gear knights are usually named by rank ("Blade Captain"); the type id carries them.
	if (Name.Contains(TEXT("gear knight")) || Name.Contains(TEXT("gearknight")))
	{
		return EAcMusicCreature::GearKnight;
	}
	if (Name.Contains(TEXT("margul")))
	{
		return EAcMusicCreature::Margul;
	}
	if (Name.Contains(TEXT("siraluun")))
	{
		return EAcMusicCreature::Siraluun;
	}
	if (Name.Contains(TEXT("pumpkin")) || Name.Contains(TEXT("scarecrow")))
	{
		return EAcMusicCreature::Harvest;
	}
	// Whole words: a doll is not a dollar.
	if (ContainsMusicNameWord(Name, TEXT("doll")) || Name.Contains(TEXT("marionette"))
		|| ContainsMusicNameWord(Name, TEXT("puppet")))
	{
		return EAcMusicCreature::Toys;
	}
	if (Name.Contains(TEXT("snowman")) || Name.Contains(TEXT("abominable")))
	{
		return EAcMusicCreature::Snowman;
	}
	// Only the plainly lawless: plenty of friendly NPCs are mercenaries, soldiers and mages.
	if (ContainsMusicNameWord(Name, TEXT("bandit")) || ContainsMusicNameWord(Name, TEXT("brigand"))
		|| ContainsMusicNameWord(Name, TEXT("highwayman")) || ContainsMusicNameWord(Name, TEXT("cutthroat")))
	{
		return EAcMusicCreature::Outlaw;
	}
	if (Name.Contains(TEXT("nekshay")) || Name.Contains(TEXT("tshay")))
	{
		return EAcMusicCreature::Anekshay;
	}
	if (Name.Contains(TEXT("gurog")))
	{
		return EAcMusicCreature::Gurog;
	}
	return EAcMusicCreature::Other;
}

static EAcMusicCreature ResolveAcMusicCreatureType(int32 CreatureType, const FString& Name)
{
	if (IsSilentCreatureType(CreatureType))
	{
		return EAcMusicCreature::None;
	}
	const EAcMusicCreature Family = MusicFamilyForCreatureType(CreatureType);
	return Family != EAcMusicCreature::None ? Family : ResolveMusicCreatureName(Name);
}

EAcMusicCreature ResolveAcMusicCreature(const FAcMusicCreatureTable& Creatures, uint32 WeenieClassId, const FString& Name)
{
	return ResolveAcMusicCreatureType(WeenieClassId != 0 ? Creatures.FindCreatureType(WeenieClassId) : INDEX_NONE, Name);
}

float SmoothAcMusicDanger(float Current, float Target, float DeltaSeconds)
{
	// Rise promptly; let the score settle slowly so walking past radar edges cannot chatter.
	const float TimeConstant = Target > Current ? 1.2f : 6.0f;
	return Current + (Target - Current) * (1.0f - FMath::Exp(-DeltaSeconds / TimeConstant));
}

float SmoothAcMusicTownActivity(float Current, float Target, float DeltaSeconds)
{
	return Current + (Target - Current) * (1.0f - FMath::Exp(-DeltaSeconds / 3.0f));
}


static EAcMusicCreature PickAcMusicFamily(const float (&Scores)[AcMusicCreatureCount], EAcMusicCreature Previous)
{
	// The strongest family, unless the one already playing is still within reach: a
	// challenger must clearly outrank it, so two families at similar range cannot flicker.
	int32 Best = 0;
	for (int32 Family = 1; Family < AcMusicCreatureCount; ++Family)
	{
		if (Scores[Family] > Scores[Best])
		{
			Best = Family;
		}
	}
	const int32 Held = static_cast<int32>(Previous);
	if (Held > 0 && Held < AcMusicCreatureCount && Scores[Held] > 0.0f && Scores[Best] < Scores[Held] * 1.3f)
	{
		return Previous;
	}
	return static_cast<EAcMusicCreature>(Best);
}

FAcMusicWorldState ResolveAcMusicWorldState(const FAcUiRadarState& Radar,
	const FAcNameplateRoster& Nameplates, const FAcUiVitals& Vitals, const FAcUiActionBarState& ActionBar,
	const FAcMusicCreatureTable& Creatures, TFunctionRef<uint32(int64 ObjectIid)> FindWeenieClassId,
	const FAcMusicWorldState& Previous)
{
	FAcMusicWorldState Result{};
	TMap<int64, EAcNameplateRelation> Relations;
	if (Nameplates.bValid)
	{
		Relations.Reserve(Nameplates.Entries.Num());
		for (const FAcNameplate& Plate : Nameplates.Entries)
		{
			Relations.Add(Plate.ObjectIid, Plate.Relation);
		}
	}
	float Presence[AcMusicCreatureCount] = {};
	// Per leader family: its servants' presence by their own family, and their total.
	float ServantPresence[AcMusicCreatureCount][AcMusicCreatureCount] = {};
	float Retinue[AcMusicCreatureCount] = {};
	float NearestProximity = 0.0f;
	float CrowdWeight = 0.0f;
	bool bTargetingHostile = false;
	if (Radar.bValid && FMath::IsFinite(Radar.Range) && Radar.Range > 1.0f)
	{
		const double VisibleRange = Radar.Range - 1.0;
		for (const FAcUiRadarContact& Contact : Radar.Contacts)
		{
			const EAcNameplateRelation* Relation = Relations.Find(Contact.ObjectIid);
			if (Contact.ObjectIid <= 0 || Contact.ObjectIid == Radar.PlayerIid ||
				!IsMusicCreatureContact(Contact, Relation ? *Relation : EAcNameplateRelation::Unknown) ||
				Contact.Relative.ContainsNaN() ||
				Contact.Relative.SizeSquared2D() >= VisibleRange * VisibleRange)
			{
				continue;
			}
			const float Proximity = 1.0f - FMath::Clamp(static_cast<float>(Contact.Relative.Size() / VisibleRange), 0.0f, 1.0f);
			const uint32 WeenieClassId = FindWeenieClassId(Contact.ObjectIid);
			const int32 CreatureType = WeenieClassId != 0 ? Creatures.FindCreatureType(WeenieClassId) : INDEX_NONE;
			const int32 Family = static_cast<int32>(ResolveAcMusicCreatureType(CreatureType, Contact.Name));
			const float Weight = 0.4f + 0.6f * Proximity;
			++Result.Hostiles;
			bTargetingHostile |= Contact.bSelected;
			NearestProximity = FMath::Max(NearestProximity, Proximity);
			CrowdWeight += FMath::Square(Proximity * Proximity);
			if (Family == static_cast<int32>(EAcMusicCreature::None))
			{
				// A silent type adds danger only.
				continue;
			}
			Presence[Family] += Weight;
			const int32 Leader = static_cast<int32>(GetServedLeader(CreatureType));
			if (Leader != static_cast<int32>(EAcMusicCreature::None))
			{
				Retinue[Leader] += Weight;
				ServantPresence[Leader][Family] += Weight;
			}
		}
	}
	if (Result.Hostiles > 0)
	{
		// The nearest threat sets most of the tension. The rest of a crowd adds with
		// diminishing returns, weighted steeply by range, so a camp seen from a distance
		// stays watchful while a mob at arm's length still turns the score dark.
		const float Nearest = NearestProximity * NearestProximity;
		const float Others = FMath::Max(0.0f, CrowdWeight - Nearest * Nearest);
		Result.Danger = 0.06f + 0.24f * Nearest + 0.3f * (1.0f - FMath::Exp(-Others / 3.0f));
		for (int32 Family = 1; Family < AcMusicCreatureCount; ++Family)
		{
			if (Presence[Family] > 0.0f && Retinue[Family] > 0.0f)
			{
				// A leader's servants strengthen its claim on the cue.
				Presence[Family] += 0.5f * Retinue[Family];
			}
			Presence[Family] *= MusicFamilyRank(static_cast<EAcMusicCreature>(Family));
		}
		Result.Creature = PickAcMusicFamily(Presence, Previous.Creature);
		const int32 Leader = static_cast<int32>(Result.Creature);
		if (Retinue[Leader] > 0.0f)
		{
			// Every servant type has a family of its own (hollow minions, with the touched, and
			// simulacra each accent a Virindi); the pooled Other family never becomes an accent.
			ServantPresence[Leader][static_cast<int32>(EAcMusicCreature::Other)] = 0.0f;
			Result.Servant = PickAcMusicFamily(ServantPresence[Leader], Previous.Servant);
		}
	}

	const bool bCombatStance = ActionBar.bValid &&
		(ActionBar.Presentation == EAcUiActionBarPresentation::Melee ||
		 ActionBar.Presentation == EAcUiActionBarPresentation::Missile ||
		 ActionBar.Presentation == EAcUiActionBarPresentation::Spell);
	if (bCombatStance)
	{
		Result.Danger += 0.1f;
		// Fighting: an attack in progress, or squaring up to a selected hostile in range. Magic
		// publishes no attack-in-progress state, so a caster fighting the creature it has
		// targeted counts the same as a swing.
		if ((ActionBar.bCombatValid && ActionBar.Combat.bAttackInProgress) || bTargetingHostile)
		{
			Result.Danger += 0.15f;
		}
	}
	if ((Result.Hostiles > 0 || bCombatStance) && Vitals.bValid && Vitals.HealthMax > 0 &&
		Vitals.HealthCurrent >= 0 && Vitals.HealthCurrent <= Vitals.HealthMax &&
		(Radar.PlayerIid == 0 || Radar.PlayerIid == Vitals.PlayerIid))
	{
		const float Health = static_cast<float>(Vitals.HealthCurrent) / Vitals.HealthMax;
		Result.Danger += 0.25f * FMath::Clamp(1.0f - Health * 2.0f, 0.0f, 1.0f);
	}
	Result.Danger = FMath::Clamp(Result.Danger, 0.0f, 1.0f);
	return Result;
}

float UpdateAcMusicDamageDanger(float Current, int32 PreviousHealth, int32 Health, bool bAttacked, float DeltaSeconds)
{
	if (bAttacked || (PreviousHealth > 0 && Health >= 0 && Health < PreviousHealth))
	{
		return 0.2f;
	}
	const float Delta = FMath::IsFinite(DeltaSeconds) ? FMath::Max(DeltaSeconds, 0.0f) : 0.0f;
	return FMath::Max(0.0f, Current - 0.2f * Delta / 8.0f);
}
