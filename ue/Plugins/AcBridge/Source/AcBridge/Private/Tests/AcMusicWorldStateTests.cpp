#include "AcMusicWorldState.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNameplateRoster.h"
#include "AcUiModel.h"
#include "Misc/AutomationTest.h"
#include "ac_bridge_protocol.h"

#include <limits>

static FAcUiRadarContact MakeMusicContact(int64 ObjectIid, double Distance, const TCHAR* Name)
{
	FAcUiRadarContact Contact{};
	Contact.ObjectIid = ObjectIid;
	Contact.Shape = AC_RADAR_SHAPE_DEFAULT;
	Contact.Color = FLinearColor(1.0f, 0.67f, 0.0f, 1.0f);
	Contact.Relative = FVector(Distance, 0.0, 0.0);
	Contact.Name = Name;
	return Contact;
}

static FAcMusicWorldState ResolveByName(const FAcUiRadarState& Radar, const FAcUiVitals& Vitals,
	const FAcUiActionBarState& ActionBar)
{
	const FAcMusicCreatureTable NoTable{};
	return ResolveAcMusicWorldState(Radar, FAcNameplateRoster{}, Vitals, ActionBar, NoTable, [](int64) { return 0u; }, FAcMusicWorldState{});
}

static FAcUiRadarState MakeMusicRadar()
{
	FAcUiRadarState Radar{};
	Radar.bValid = true;
	Radar.Range = 75.0f;
	Radar.PlayerIid = 1;
	return Radar;
}

// Radar contacts whose object id encodes a shipped weenie class id, so the class-id path
// (not the name) decides each family.
class FAcMusicCampFixture
{
public:
	FAcMusicCampFixture()
	{
		FString Error;
		bLoaded = Creatures.LoadShipped(Error);
	}

	void Add(uint32 WeenieClassId, double Distance)
	{
		const int64 ObjectIid = 1000 + Radar.Contacts.Num();
		Radar.Contacts.Add(MakeMusicContact(ObjectIid, Distance, TEXT("Unnamed")));
		ClassIds.Add(ObjectIid, WeenieClassId);
	}

	// A contact with its own radar pip color, for example an NPC's yellow.
	void AddColored(uint32 WeenieClassId, double Distance, const FLinearColor& Color)
	{
		Add(WeenieClassId, Distance);
		Radar.Contacts.Last().Color = Color;
	}

	// The client's relation for the last contact, as the nameplate roster publishes it.
	void SetRelation(EAcNameplateRelation Relation)
	{
		Nameplates.bValid = true;
		FAcNameplate& Plate = Nameplates.Entries.AddDefaulted_GetRef();
		Plate.ObjectIid = static_cast<uint32>(Radar.Contacts.Last().ObjectIid);
		Plate.Relation = Relation;
	}

	FAcMusicWorldState Resolve(const FAcMusicWorldState& Previous = FAcMusicWorldState{}) const
	{
		return ResolveAcMusicWorldState(Radar, Nameplates, FAcUiVitals{}, FAcUiActionBarState{}, Creatures,
			[this](int64 ObjectIid)
			{
				const uint32* ClassId = ClassIds.Find(ObjectIid);
				return ClassId ? *ClassId : 0u;
			}, Previous);
	}

	bool IsLoaded() const
	{
		return bLoaded;
	}

private:
	bool bLoaded = false;
	FAcUiRadarState Radar{MakeMusicRadar()};
	FAcNameplateRoster Nameplates{};
	FAcMusicCreatureTable Creatures{};
	TMap<int64, uint32> ClassIds{};
};

// Shipped weenie class ids, one per AC CreatureType used below.
static constexpr uint32 VirindiWcid = 23;          // Virindi Servant, type 19
static constexpr uint32 DrudgeWcid = 7;            // type 3
static constexpr uint32 BanderlingWcid = 6;        // type 2
static constexpr uint32 TuskerWcid = 11;           // type 8
static constexpr uint32 OlthoiWcid = 3;            // Olthoi Worker, type 1
static constexpr uint32 ParadoxOlthoiWcid = 35731; // paradox-touched Olthoi, type 92
static constexpr uint32 HollowMinionWcid = 8269;   // type 48
static constexpr uint32 LugianWcid = 7552;         // Gotrok Lugian, type 70
static constexpr uint32 StatueWcid = 19267;        // Bronze Statue of a Grievver, type 63
static constexpr uint32 BanditWcid = 185;          // Bandit, type 31 Human
static constexpr uint32 ChickenWcid = 24937;       // type 69
static constexpr uint32 GhostWcid = 28048;         // Specter, type 77
static constexpr uint32 ShadowWcid = 1756;         // type 22
static constexpr uint32 GrievverWcid = 7978;       // type 44
static constexpr uint32 IdolWcid = 8466;           // type 50
static constexpr uint32 MosswartWcid = 8;          // type 4
static constexpr uint32 TumerokWcid = 226;         // type 6
static constexpr uint32 AunTumerokWcid = 10950;    // type 57
static constexpr uint32 HeaTumerokWcid = 10937;    // type 58
static constexpr uint32 ShrethWcid = 4108;         // type 32
static constexpr uint32 BlightedMoarsmanWcid = 37405; // type 98
static constexpr uint32 FireElementalWcid = 5705;  // type 38
static constexpr uint32 FrostElementalWcid = 14518; // Shivver, type 61
static constexpr uint32 LightningElementalWcid = 6380; // Scintilla, type 42
static constexpr uint32 AcidElementalWcid = 14514; // Miasma, type 60
static constexpr uint32 PillarOfFireWcid = 33698;  // type 62 in ACE, re-typed 38 by its name
static constexpr uint32 GlacialKnightWcid = 31828; // type 62 in ACE, re-typed 61
static constexpr uint32 FieryTentacleWcid = 21779; // type 62 in ACE, re-typed 38
static constexpr uint32 EmissaryOfAsheronWcid = 37042; // type 62, of no single element
static constexpr uint32 SimulacrumWcid = 12129;    // type 59
static constexpr uint32 TouchedWcid = 72276;       // type 97
static constexpr uint32 GurogWcid = 43391;         // Gurog Minion, type 100
static constexpr uint32 BaktshayWcid = 44021;      // type 101 Anekshay
static constexpr uint32 SentinelTrackerWcid = 36773; // Olthoi Sentinel Tracker, type 95 Apparition
static constexpr uint32 CarcassSwarmWcid = 46409;  // type 85
static constexpr uint32 ScarecrowWcid = 8271;      // Rickety Scarecrow, type 49
static constexpr uint32 BlessedMoarWcid = 38406;   // type 86
static constexpr uint32 BaelZharonWcid = 8503;     // type 52 Hopeslayer
static constexpr uint32 AerbaxWcid = 36036;        // type 96
static constexpr uint32 AsheronWcid = 8675;        // type 51 Empyrean
static constexpr uint32 MerwartWcid = 32051;       // type 90
static constexpr uint32 LagBeastWcid = 5771;       // type 40 Unknown
static constexpr uint32 CocoonedAurochWcid = 20017; // type 11
static constexpr uint32 MukkirWcid = 31897;        // type 89
static constexpr uint32 FiunWcid = 28643;          // type 78
static constexpr uint32 GearKnightWcid = 41224;    // type 99
static constexpr uint32 DollWcid = 9242;           // type 53
static constexpr uint32 MarionetteWcid = 9249;     // type 54
static constexpr uint32 AbominableSnowmanWcid = 32483; // type 39
static constexpr uint32 SnowmanSentryWcid = 88344; // type 39
static constexpr uint32 MattekarWcid = 2580;       // type 23
static constexpr uint32 ZefirWcid = 2608;          // type 29
static constexpr uint32 ChittickWcid = 4242;       // type 33
static constexpr uint32 ReedsharkWcid = 18;        // type 16
static constexpr uint32 UrsuinWcid = 7989;         // type 46
static constexpr uint32 ViamontianKnightWcid = 28651; // type 83
static constexpr uint32 EaterWcid = 28635;         // type 79

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicWorldPresenceTest,
	"AcBridge.Music.World.Presence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcMusicWorldPresenceTest::RunTest(const FString& Parameters)
{
	FAcUiRadarState Radar = MakeMusicRadar();
	const FAcUiVitals Vitals{};
	const FAcUiActionBarState ActionBar{};
	Radar.Contacts.Add(MakeMusicContact(2, 70.0, TEXT("Drudge Prowler")));
	const FAcMusicWorldState Far = ResolveByName(Radar, Vitals, ActionBar);
	Radar.Contacts[0].Relative.X = 5.0;
	const FAcMusicWorldState Near = ResolveByName(Radar, Vitals, ActionBar);
	TestTrue(TEXT("approaching a creature raises tension"), Near.Danger > Far.Danger);
	TestTrue(TEXT("a lone creature at the radar edge is only a presence"), Far.Danger < 0.1f);
	TestTrue(TEXT("a lone creature motif plays"), Near.Creature == EAcMusicCreature::Drudge);
	Radar.Contacts.Add(MakeMusicContact(3, 2.0, TEXT("Phyntos Wasp")));
	Radar.Contacts.Add(MakeMusicContact(4, 3.0, TEXT("Phyntos Wasp")));
	const FAcMusicWorldState Crowd = ResolveByName(Radar, Vitals, ActionBar);
	TestTrue(TEXT("additional nearby creatures raise tension"), Crowd.Danger > Near.Danger);
	TestEqual(TEXT("every nearby creature is counted"), Crowd.Hostiles, 3);
	TestTrue(TEXT("the strongest presence wins the cue"), Crowd.Creature == EAcMusicCreature::Insect);
	TestTrue(TEXT("a creature without a leader has no servant"), Crowd.Servant == EAcMusicCreature::None);
	for (int32 Index = 0; Index < 20; ++Index)
	{
		Radar.Contacts.Add(MakeMusicContact(5 + Index, 1.0, TEXT("Skeleton")));
	}
	const float Mob = ResolveByName(Radar, Vitals, ActionBar).Danger;
	TestTrue(TEXT("a mob at arm's length turns the score dark"), Mob > 0.55f);
	TestTrue(TEXT("a crowd alone never saturates the escalators' headroom"), Mob < 0.7f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicWorldValidityTest,
	"AcBridge.Music.World.Validity", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcMusicWorldValidityTest::RunTest(const FString& Parameters)
{
	FAcUiRadarState Radar{};
	Radar.Range = 75.0f;
	Radar.PlayerIid = 1;
	FAcUiVitals Vitals{};
	FAcUiActionBarState ActionBar{};
	Radar.Contacts.Add(MakeMusicContact(2, 1.0, TEXT("Drudge")));
	TestEqual(TEXT("invalid radar is ignored"), ResolveByName(Radar, Vitals, ActionBar).Hostiles, 0);
	Radar.bValid = true;
	Radar.Contacts[0].Color = FLinearColor::Yellow;
	TestEqual(TEXT("NPC names do not establish hostility"), ResolveByName(Radar, Vitals, ActionBar).Hostiles, 0);
	Radar.Contacts[0].Color = FLinearColor::Green;
	TestEqual(TEXT("green player pips are ignored"), ResolveByName(Radar, Vitals, ActionBar).Hostiles, 0);
	Radar.Contacts[0] = MakeMusicContact(2, 1.0, TEXT("Drudge"));
	Radar.Contacts[0].Shape = AC_RADAR_SHAPE_THREAT;
	TestEqual(TEXT("PK players do not get monster motifs"), ResolveByName(Radar, Vitals, ActionBar).Hostiles, 0);
	Radar.Contacts[0].Shape = AC_RADAR_SHAPE_FELLOWSHIP;
	TestEqual(TEXT("fellowship players are excluded"), ResolveByName(Radar, Vitals, ActionBar).Hostiles, 0);
	Radar.Contacts[0] = MakeMusicContact(1, 1.0, TEXT("Drudge"));
	TestEqual(TEXT("self is excluded"), ResolveByName(Radar, Vitals, ActionBar).Hostiles, 0);
	Radar.Contacts[0] = MakeMusicContact(2, 74.0, TEXT("Drudge"));
	TestEqual(TEXT("retail range boundary is strict"), ResolveByName(Radar, Vitals, ActionBar).Hostiles, 0);
	Radar.Contacts[0].Relative.X = std::numeric_limits<double>::quiet_NaN();
	TestEqual(TEXT("nonfinite contact positions are ignored"), ResolveByName(Radar, Vitals, ActionBar).Hostiles, 0);
	Radar.Range = std::numeric_limits<float>::infinity();
	TestEqual(TEXT("nonfinite range cannot create tension"), ResolveByName(Radar, Vitals, ActionBar).Danger, 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicWorldCombatTest,
	"AcBridge.Music.World.Combat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcMusicWorldCombatTest::RunTest(const FString& Parameters)
{
	FAcUiRadarState Radar{};
	FAcUiVitals Vitals{};
	Vitals.bValid = true;
	Vitals.HealthMax = 100;
	Vitals.HealthCurrent = 10;
	FAcUiActionBarState ActionBar{};
	TestEqual(TEXT("low health at rest does not create danger"), ResolveByName(Radar, Vitals, ActionBar).Danger, 0.0f);
	ActionBar.Presentation = EAcUiActionBarPresentation::Melee;
	TestEqual(TEXT("invalid action bar does not create a stance"), ResolveByName(Radar, Vitals, ActionBar).Danger, 0.0f);
	ActionBar.bValid = true;
	Vitals.HealthCurrent = 100;
	const float StanceDanger = ResolveByName(Radar, Vitals, ActionBar).Danger;
	TestTrue(TEXT("stance alone adds only modest tension"), StanceDanger > 0.0f && StanceDanger < 0.2f);
	ActionBar.bCombatValid = true;
	ActionBar.Combat.bAttackInProgress = true;
	const float AttackDanger = ResolveByName(Radar, Vitals, ActionBar).Danger;
	TestTrue(TEXT("an attack increases tension beyond stance"), AttackDanger > StanceDanger);
	Vitals.HealthCurrent = 10;
	TestTrue(TEXT("low health matters during combat"), ResolveByName(Radar, Vitals, ActionBar).Danger > AttackDanger);
	Vitals.HealthMax = 0;
	TestEqual(TEXT("unknown maximum health adds no pressure"), ResolveByName(Radar, Vitals, ActionBar).Danger, AttackDanger);

	// Magic publishes no attack in progress: a caster fighting the hostile it has selected
	// counts as attacking, but a selection outside combat or of nothing hostile does not.
	FAcUiRadarState Fight = MakeMusicRadar();
	Fight.Contacts.Add(MakeMusicContact(7, 5.0, TEXT("Carpenter Wasp")));
	FAcUiActionBarState Casting{};
	Casting.bValid = true;
	Casting.Presentation = EAcUiActionBarPresentation::Spell;
	Vitals.HealthMax = 100;
	Vitals.HealthCurrent = 100;
	const float Untargeted = ResolveByName(Fight, Vitals, Casting).Danger;
	Fight.Contacts[0].bSelected = true;
	const float Targeted = ResolveByName(Fight, Vitals, Casting).Danger;
	TestTrue(TEXT("a caster targeting a hostile is fighting"), FMath::IsNearlyEqual(Targeted - Untargeted, 0.15f, 0.001f));
	FAcUiActionBarState Peace{};
	Peace.bValid = true;
	TestTrue(TEXT("selecting a hostile at peace is no fight"),
		ResolveByName(Fight, Vitals, Peace).Danger < Untargeted);
	Fight.Contacts[0].Color = FLinearColor(1.0f, 1.0f, 0.5f, 1.0f);
	TestEqual(TEXT("targeting an NPC adds nothing"), ResolveByName(Fight, Vitals, Casting).Danger, StanceDanger);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicWorldDamageTest,
	"AcBridge.Music.World.DamageRaisesTensionBriefly", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcMusicWorldDamageTest::RunTest(const FString& Parameters)
{
	const float Hit = UpdateAcMusicDamageDanger(0.0f, 300, 290, false, 0.2f);
	TestTrue(TEXT("losing health raises tension at once"), Hit > 0.15f);
	TestEqual(TEXT("unknown previous health is not a hit"), UpdateAcMusicDamageDanger(0.0f, -1, 290, false, 0.2f), 0.0f);
	TestEqual(TEXT("health becoming unknown is not a hit"), UpdateAcMusicDamageDanger(0.0f, 290, -1, false, 0.2f), 0.0f);
	TestEqual(TEXT("healing is not a hit"), UpdateAcMusicDamageDanger(0.0f, 290, 300, false, 0.2f), 0.0f);
	// An evaded attack removes no health, but the character is fighting all the same (the arena bout
	// never started while a strong character evaded every blow).
	TestEqual(TEXT("an evaded attack is a hit to the music"), UpdateAcMusicDamageDanger(0.0f, 290, 290, true, 0.2f), Hit);
	TestEqual(TEXT("and one while healing too"), UpdateAcMusicDamageDanger(0.0f, 290, 300, true, 0.2f), Hit);
	float Fading = Hit;
	for (int32 Step = 0; Step < 20; ++Step)
	{
		Fading = UpdateAcMusicDamageDanger(Fading, 290, 290, false, 0.2f);
	}
	TestTrue(TEXT("four quiet seconds leave part of the tension"), Fading > 0.0f && Fading < Hit);
	for (int32 Step = 0; Step < 25; ++Step)
	{
		Fading = UpdateAcMusicDamageDanger(Fading, 290, 290, false, 0.2f);
	}
	TestEqual(TEXT("nine quiet seconds clear it"), Fading, 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicWorldCreatureClassTest,
	"AcBridge.Music.World.CreatureClassFollowsWeenieClass", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcMusicWorldCreatureClassTest::RunTest(const FString& Parameters)
{
	FAcMusicCreatureTable Creatures{};
	FString Error;
	if (!TestTrue(TEXT("the shipped creature type table loads"), Creatures.LoadShipped(Error)))
	{
		AddError(Error);
		return false;
	}
	// WCID 7552 is a Gotrok Lugian whose display name never says Lugian.
	TestEqual(TEXT("a Lugian is recognized by its class id"),
		ResolveAcMusicCreature(Creatures, LugianWcid, TEXT("Gigas Raider")), EAcMusicCreature::Lugian);
	TestEqual(TEXT("an unknown class id falls back to the name"),
		ResolveAcMusicCreature(Creatures, 0xFFFFFF00u, TEXT("Lugian Juggernaut")), EAcMusicCreature::Lugian);
	TestEqual(TEXT("an unpublished class id falls back to the name"),
		ResolveAcMusicCreature(Creatures, 0, TEXT("Drudge Skulker")), EAcMusicCreature::Drudge);
	TestEqual(TEXT("the class id takes precedence over a misleading name"),
		ResolveAcMusicCreature(Creatures, LugianWcid, TEXT("Drudge")), EAcMusicCreature::Lugian);
	// WCID 23 is a Virindi Servant; the class id decides even under another name.
	TestEqual(TEXT("a Virindi is recognized by its class id"),
		ResolveAcMusicCreature(Creatures, VirindiWcid, TEXT("Servant")), EAcMusicCreature::Virindi);
	TestEqual(TEXT("Banderlings are their own family"),
		ResolveAcMusicCreature(Creatures, BanderlingWcid, TEXT("Scalper")), EAcMusicCreature::Banderling);
	TestEqual(TEXT("Tuskers are their own family"),
		ResolveAcMusicCreature(Creatures, TuskerWcid, TEXT("Slave")), EAcMusicCreature::Tusker);
	// WCID 194 is a Golem (CreatureType 13) whose name does not have to say so.
	TestEqual(TEXT("Golems are their own family"),
		ResolveAcMusicCreature(Creatures, 194, TEXT("Sentinel")), EAcMusicCreature::Golem);
	TestEqual(TEXT("Tumeroks are their own family"),
		ResolveAcMusicCreature(Creatures, TumerokWcid, TEXT("Warrior")), EAcMusicCreature::Tumerok);
	TestEqual(TEXT("Aun Tumeroks are Tumeroks"),
		ResolveAcMusicCreature(Creatures, AunTumerokWcid, TEXT("Warrior")), EAcMusicCreature::Tumerok);
	TestEqual(TEXT("Hea Tumeroks are Tumeroks"),
		ResolveAcMusicCreature(Creatures, HeaTumerokWcid, TEXT("Warrior")), EAcMusicCreature::Tumerok);
	TestEqual(TEXT("Idols are their own family, not silent objects"),
		ResolveAcMusicCreature(Creatures, IdolWcid, TEXT("Statue")), EAcMusicCreature::Idol);
	TestEqual(TEXT("Olthoi are their own family"),
		ResolveAcMusicCreature(Creatures, OlthoiWcid, TEXT("Worker")), EAcMusicCreature::Olthoi);
	TestEqual(TEXT("paradox-touched Olthoi stay insects"),
		ResolveAcMusicCreature(Creatures, ParadoxOlthoiWcid, TEXT("Olthoi")), EAcMusicCreature::Insect);
	TestEqual(TEXT("Shreth leave the beasts"),
		ResolveAcMusicCreature(Creatures, ShrethWcid, TEXT("Beast")), EAcMusicCreature::Shreth);
	TestEqual(TEXT("blighted Moarsmen are Moarsmen"),
		ResolveAcMusicCreature(Creatures, BlightedMoarsmanWcid, TEXT("Beast")), EAcMusicCreature::Moarsman);
	TestEqual(TEXT("fire elementals are their own family"),
		ResolveAcMusicCreature(Creatures, FireElementalWcid, TEXT("Spirit")), EAcMusicCreature::FireElemental);
	TestEqual(TEXT("frost elementals are their own family"),
		ResolveAcMusicCreature(Creatures, FrostElementalWcid, TEXT("Spirit")), EAcMusicCreature::FrostElemental);
	TestEqual(TEXT("lightning elementals are their own family"),
		ResolveAcMusicCreature(Creatures, LightningElementalWcid, TEXT("Spirit")), EAcMusicCreature::LightningElemental);
	TestEqual(TEXT("acid elementals are their own family"),
		ResolveAcMusicCreature(Creatures, AcidElementalWcid, TEXT("Spirit")), EAcMusicCreature::AcidElemental);
	TestEqual(TEXT("a plain elemental named for fire takes the fire cue"),
		ResolveAcMusicCreature(Creatures, PillarOfFireWcid, TEXT("Spirit")), EAcMusicCreature::FireElemental);
	TestEqual(TEXT("a plain elemental named for frost takes the frost cue"),
		ResolveAcMusicCreature(Creatures, GlacialKnightWcid, TEXT("Spirit")), EAcMusicCreature::FrostElemental);
	TestEqual(TEXT("the touched play as hollow minions"),
		ResolveAcMusicCreature(Creatures, TouchedWcid, TEXT("Jester")), EAcMusicCreature::HollowMinion);
	TestEqual(TEXT("an unlisted touched creature is named a hollow minion"),
		ResolveAcMusicCreature(Creatures, 0, TEXT("Touched Jester")), EAcMusicCreature::HollowMinion);
	TestEqual(TEXT("a fiery tentacle joins the fire"),
		ResolveAcMusicCreature(Creatures, FieryTentacleWcid, TEXT("Tentacle")), EAcMusicCreature::FireElemental);
	TestEqual(TEXT("an elemental of no single element stays an Elemental"),
		ResolveAcMusicCreature(Creatures, EmissaryOfAsheronWcid, TEXT("Spirit")), EAcMusicCreature::Elemental);
	TestEqual(TEXT("hollow minions are their own family"),
		ResolveAcMusicCreature(Creatures, HollowMinionWcid, TEXT("Minion")), EAcMusicCreature::HollowMinion);
	TestEqual(TEXT("Reedsharks leave the beasts"),
		ResolveAcMusicCreature(Creatures, ReedsharkWcid, TEXT("Beast")), EAcMusicCreature::Reedshark);
	TestEqual(TEXT("Ursuin leave the beasts"),
		ResolveAcMusicCreature(Creatures, UrsuinWcid, TEXT("Beast")), EAcMusicCreature::Ursuin);
	TestEqual(TEXT("Viamontian knights are their own family"),
		ResolveAcMusicCreature(Creatures, ViamontianKnightWcid, TEXT("Knight")), EAcMusicCreature::ViamontianKnight);
	TestEqual(TEXT("Eaters are their own family"),
		ResolveAcMusicCreature(Creatures, EaterWcid, TEXT("Burrower")), EAcMusicCreature::Eater);
	TestEqual(TEXT("Gurogs are their own family"),
		ResolveAcMusicCreature(Creatures, GurogWcid, TEXT("Minion")), EAcMusicCreature::Gurog);
	TestEqual(TEXT("the Bak'tshay are Anekshay"),
		ResolveAcMusicCreature(Creatures, BaktshayWcid, TEXT("Keeper")), EAcMusicCreature::Anekshay);
	TestEqual(TEXT("the spectral Sentinel Tracker is an Olthoi"),
		ResolveAcMusicCreature(Creatures, SentinelTrackerWcid, TEXT("Tracker")), EAcMusicCreature::Olthoi);
	TestEqual(TEXT("swarms are insects"), ResolveAcMusicCreature(Creatures, CarcassSwarmWcid, TEXT("Cloud")), EAcMusicCreature::Insect);
	TestEqual(TEXT("scarecrows join the harvest"),
		ResolveAcMusicCreature(Creatures, ScarecrowWcid, TEXT("Figure")), EAcMusicCreature::Harvest);
	TestEqual(TEXT("Moar are Moarsmen"), ResolveAcMusicCreature(Creatures, BlessedMoarWcid, TEXT("Crab")), EAcMusicCreature::Moarsman);
	TestEqual(TEXT("Bael'Zharon's shades are Shadows"),
		ResolveAcMusicCreature(Creatures, BaelZharonWcid, TEXT("Shade")), EAcMusicCreature::Shadow);
	TestEqual(TEXT("Aerbax is a Shadow"), ResolveAcMusicCreature(Creatures, AerbaxWcid, TEXT("Figure")), EAcMusicCreature::Shadow);
	TestEqual(TEXT("an unlisted Gurog is named"), ResolveAcMusicCreature(Creatures, 0, TEXT("Gurog Bruiser")), EAcMusicCreature::Gurog);
	TestEqual(TEXT("an unlisted A'nekshay is named"),
		ResolveAcMusicCreature(Creatures, 0, TEXT("A'nekshay Temple Guardian")), EAcMusicCreature::Anekshay);
	TestEqual(TEXT("an unlisted bandit is an outlaw"),
		ResolveAcMusicCreature(Creatures, 0, TEXT("Bandit Mana Hunter")), EAcMusicCreature::Outlaw);
	TestEqual(TEXT("a mercenary is not named an outlaw"), ResolveAcMusicCreature(Creatures, 0, TEXT("Mercenary")), EAcMusicCreature::Other);
	TestEqual(TEXT("a moar is a whole word"), ResolveAcMusicCreature(Creatures, 0, TEXT("Verdant Moar")), EAcMusicCreature::Moarsman);
	TestEqual(TEXT("a swarm is a whole word"), ResolveAcMusicCreature(Creatures, 0, TEXT("Putrid Swarm")), EAcMusicCreature::Insect);
	TestEqual(TEXT("Mukkir are their own family"),
		ResolveAcMusicCreature(Creatures, MukkirWcid, TEXT("Brute")), EAcMusicCreature::Mukkir);
	TestEqual(TEXT("Fiun are their own family"),
		ResolveAcMusicCreature(Creatures, FiunWcid, TEXT("Wanderer")), EAcMusicCreature::Fiun);
	TestEqual(TEXT("a gear knight is known by its class, not its rank"),
		ResolveAcMusicCreature(Creatures, GearKnightWcid, TEXT("Blade Captain")), EAcMusicCreature::GearKnight);
	TestEqual(TEXT("a fiun is a whole word"), ResolveAcMusicCreature(Creatures, 0, TEXT("Fiun Sentry")), EAcMusicCreature::Fiun);
	TestEqual(TEXT("not part of another word"), ResolveAcMusicCreature(Creatures, 0, TEXT("Fiuna")), EAcMusicCreature::Other);
	TestEqual(TEXT("dolls are toys"), ResolveAcMusicCreature(Creatures, DollWcid, TEXT("Figure")), EAcMusicCreature::Toys);
	TestEqual(TEXT("marionettes are toys"),
		ResolveAcMusicCreature(Creatures, MarionetteWcid, TEXT("Figure")), EAcMusicCreature::Toys);
	TestEqual(TEXT("a doll is a whole word"), ResolveAcMusicCreature(Creatures, 0, TEXT("Cursed Doll")), EAcMusicCreature::Toys);
	TestEqual(TEXT("a dollar is not a doll"), ResolveAcMusicCreature(Creatures, 0, TEXT("Dollar Thief")), EAcMusicCreature::Other);
	TestEqual(TEXT("abominable snowmen are snowmen"),
		ResolveAcMusicCreature(Creatures, AbominableSnowmanWcid, TEXT("Figure")), EAcMusicCreature::Snowman);
	TestEqual(TEXT("a snowman sentry is a snowman"),
		ResolveAcMusicCreature(Creatures, SnowmanSentryWcid, TEXT("Figure")), EAcMusicCreature::Snowman);
	TestEqual(TEXT("an unlisted abominable snowman is named"),
		ResolveAcMusicCreature(Creatures, 0, TEXT("Abominable Snowman")), EAcMusicCreature::Snowman);
	TestEqual(TEXT("an unlisted abominable is named"),
		ResolveAcMusicCreature(Creatures, 0, TEXT("Abominable Brute")), EAcMusicCreature::Snowman);
	TestEqual(TEXT("a pumpkin is a harvest creature"),
		ResolveAcMusicCreature(Creatures, 0, TEXT("Pumpkin Lord")), EAcMusicCreature::Harvest);
	TestEqual(TEXT("K'nath are named with or without the apostrophe"),
		ResolveAcMusicCreature(Creatures, 0, TEXT("K'nath Shredder")), EAcMusicCreature::Knath);
	TestEqual(TEXT("Mattekars leave the beasts"),
		ResolveAcMusicCreature(Creatures, MattekarWcid, TEXT("Beast")), EAcMusicCreature::Mattekar);
	TestEqual(TEXT("Zefirs are their own family"),
		ResolveAcMusicCreature(Creatures, ZefirWcid, TEXT("Spirit")), EAcMusicCreature::Zefir);
	TestEqual(TEXT("Chitticks are their own family"),
		ResolveAcMusicCreature(Creatures, ChittickWcid, TEXT("Scuttler")), EAcMusicCreature::Chittick);
	TestEqual(TEXT("the name rules know a mattekar"),
		ResolveAcMusicCreature(Creatures, 0, TEXT("Mattekar Elder")), EAcMusicCreature::Mattekar);
	TestEqual(TEXT("an auroch is still a beast"), ResolveAcMusicCreature(Creatures, 0, TEXT("Auroch")), EAcMusicCreature::Beast);
	TestEqual(TEXT("a mite is a whole word"), ResolveAcMusicCreature(Creatures, 0, TEXT("Giant Mite")), EAcMusicCreature::Mite);
	TestEqual(TEXT("a termite is not a mite"), ResolveAcMusicCreature(Creatures, 0, TEXT("Termite")), EAcMusicCreature::Other);
	TestEqual(TEXT("a smite is not a mite"), ResolveAcMusicCreature(Creatures, 0, TEXT("Smite")), EAcMusicCreature::Other);
	TestEqual(TEXT("the name rules tell reedsharks"),
		ResolveAcMusicCreature(Creatures, 0, TEXT("Reedshark")), EAcMusicCreature::Reedshark);
	TestEqual(TEXT("from shallows sharks"),
		ResolveAcMusicCreature(Creatures, 0, TEXT("Shallows Shark")), EAcMusicCreature::ShallowsShark);
	TestEqual(TEXT("a Viamontian knight is named"),
		ResolveAcMusicCreature(Creatures, 0, TEXT("Viamontian Knight")), EAcMusicCreature::ViamontianKnight);
	TestEqual(TEXT("any other knight is not"), ResolveAcMusicCreature(Creatures, 0, TEXT("Knight")), EAcMusicCreature::Other);
	TestEqual(TEXT("an eater is a whole word"), ResolveAcMusicCreature(Creatures, 0, TEXT("Eater")), EAcMusicCreature::Eater);
	TestEqual(TEXT("a theater is not an eater"), ResolveAcMusicCreature(Creatures, 0, TEXT("Theater Ghoul")), EAcMusicCreature::Other);
	TestEqual(TEXT("an ursuin is no longer a beast by name"),
		ResolveAcMusicCreature(Creatures, 0, TEXT("Ursuin Guardian")), EAcMusicCreature::Ursuin);
	TestEqual(TEXT("the name rules know paradox-touched Olthoi"),
		ResolveAcMusicCreature(Creatures, 0, TEXT("Paradox-touched Olthoi Soldier")), EAcMusicCreature::Insect);
	TestEqual(TEXT("the name rules know other Olthoi"),
		ResolveAcMusicCreature(Creatures, 0, TEXT("Olthoi Soldier")), EAcMusicCreature::Olthoi);
	TestEqual(TEXT("a rat is a whole word"), ResolveAcMusicCreature(Creatures, 0, TEXT("Giant Rat")), EAcMusicCreature::Rat);
	TestEqual(TEXT("a pirate is not a rat"), ResolveAcMusicCreature(Creatures, 0, TEXT("Pirate")), EAcMusicCreature::Other);
	TestEqual(TEXT("a moderator is not a rat"), ResolveAcMusicCreature(Creatures, 0, TEXT("Moderator")), EAcMusicCreature::Other);

	FAcUiRadarState Radar = MakeMusicRadar();
	Radar.Contacts.Add(MakeMusicContact(2, 5.0, TEXT("Gigas Raider")));
	const FAcMusicWorldState State = ResolveAcMusicWorldState(Radar, FAcNameplateRoster{}, FAcUiVitals{}, FAcUiActionBarState{}, Creatures,
		[](int64 ObjectIid) { return ObjectIid == 2 ? LugianWcid : 0u; }, FAcMusicWorldState{});
	TestEqual(TEXT("a radar contact uses its published class id"), State.Creature, EAcMusicCreature::Lugian);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicWorldCampTest,
	"AcBridge.Music.World.VirindiCampLeadsWithServants", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcMusicWorldCampTest::RunTest(const FString& Parameters)
{
	// The camp observed on the Obsidian Plains (59.3S 68.6W): 31 contacts at 29-45 m, the
	// nearest a Banderling with a drudge only 1.2 m further.
	FAcMusicCampFixture Camp;
	if (!TestTrue(TEXT("the shipped creature type table loads"), Camp.IsLoaded()))
	{
		return false;
	}
	for (int32 Index = 0; Index < 11; ++Index)
	{
		Camp.Add(BanderlingWcid, 28.9 + Index * 1.4);
	}
	for (int32 Index = 0; Index < 12; ++Index)
	{
		Camp.Add(DrudgeWcid, 30.1 + Index * 1.2);
	}
	for (int32 Index = 0; Index < 8; ++Index)
	{
		Camp.Add(VirindiWcid, 32.0 + Index * 1.6);
	}
	const FAcMusicWorldState State = Camp.Resolve();
	TestEqual(TEXT("all 31 contacts count"), State.Hostiles, 31);
	TestEqual(TEXT("the Virindi lead though servants and Banderlings are closer"), State.Creature, EAcMusicCreature::Virindi);
	TestEqual(TEXT("the drudges serve the Virindi"), State.Servant, EAcMusicCreature::Drudge);
	TestTrue(TEXT("a camp seen from a distance is watchful, not alarmed"), State.Danger >= 0.25f && State.Danger < 0.45f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicWorldServantTest,
	"AcBridge.Music.World.ServantsAreFixedPerLeader", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcMusicWorldServantTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("drudges can serve"), CanAcMusicCreatureServe(EAcMusicCreature::Drudge));
	TestTrue(TEXT("hollow minions, the touched among them, can serve"),
		CanAcMusicCreatureServe(EAcMusicCreature::HollowMinion));
	TestTrue(TEXT("Eaters can serve"), CanAcMusicCreatureServe(EAcMusicCreature::Eater));
	TestFalse(TEXT("Lugians never serve"), CanAcMusicCreatureServe(EAcMusicCreature::Lugian));
	TestFalse(TEXT("plain Olthoi never serve"), CanAcMusicCreatureServe(EAcMusicCreature::Olthoi));
	{
		FAcMusicCampFixture Nest;
		if (!TestTrue(TEXT("the shipped creature type table loads"), Nest.IsLoaded()))
		{
			return false;
		}
		Nest.Add(VirindiWcid, 30.0);
		Nest.Add(OlthoiWcid, 10.0);
		TestEqual(TEXT("plain Olthoi do not serve Virindi"), Nest.Resolve().Servant, EAcMusicCreature::None);
		Nest.Add(ParadoxOlthoiWcid, 20.0);
		TestEqual(TEXT("paradox-touched Olthoi serve Virindi"), Nest.Resolve().Servant, EAcMusicCreature::Insect);
	}
	{
		FAcMusicCampFixture Burrow;
		Burrow.Add(FiunWcid, 30.0);
		Burrow.Add(EaterWcid, 12.0);
		Burrow.Add(EaterWcid, 14.0);
		const FAcMusicWorldState State = Burrow.Resolve();
		TestEqual(TEXT("a Fiun leads its Eaters"), State.Creature, EAcMusicCreature::Fiun);
		TestEqual(TEXT("Eaters serve the Fiun"), State.Servant, EAcMusicCreature::Eater);
	}
	{
		FAcMusicCampFixture Herd;
		Herd.Add(VirindiWcid, 30.0);
		Herd.Add(TuskerWcid, 12.0);
		const FAcMusicWorldState State = Herd.Resolve();
		TestEqual(TEXT("a Virindi leads its tuskers"), State.Creature, EAcMusicCreature::Virindi);
		TestEqual(TEXT("tuskers serve Virindi"), State.Servant, EAcMusicCreature::Tusker);
	}
	{
		FAcMusicCampFixture Wild;
		Wild.Add(TuskerWcid, 12.0);
		Wild.Add(DrudgeWcid, 14.0);
		const FAcMusicWorldState State = Wild.Resolve();
		TestEqual(TEXT("without a leader the strongest family plays"), State.Creature, EAcMusicCreature::Tusker);
		TestEqual(TEXT("servants never take servants"), State.Servant, EAcMusicCreature::None);
	}
	{
		FAcMusicCampFixture Raid;
		Raid.Add(LugianWcid, 30.0);
		Raid.Add(DrudgeWcid, 25.0);
		Raid.Add(BanderlingWcid, 26.0);
		const FAcMusicWorldState State = Raid.Resolve();
		TestEqual(TEXT("a Lugian outranks lesser creatures"), State.Creature, EAcMusicCreature::Lugian);
		TestEqual(TEXT("Lugians take no servants"), State.Servant, EAcMusicCreature::None);
	}
	{
		FAcMusicCampFixture Retinue;
		Retinue.Add(VirindiWcid, 60.0);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			Retinue.Add(HollowMinionWcid, 20.0 + Index);
		}
		Retinue.Add(BanderlingWcid, 18.0);
		Retinue.Add(BanderlingWcid, 19.0);
		const FAcMusicWorldState State = Retinue.Resolve();
		TestEqual(TEXT("hollow minions strengthen a distant Virindi"), State.Creature, EAcMusicCreature::Virindi);
		TestEqual(TEXT("hollow minions accent a Virindi"), State.Servant, EAcMusicCreature::HollowMinion);
	}
	{
		FAcMusicCampFixture Simulacra;
		Simulacra.Add(VirindiWcid, 30.0);
		Simulacra.Add(SimulacrumWcid, 12.0);
		const FAcMusicWorldState State = Simulacra.Resolve();
		TestEqual(TEXT("a Virindi leads its simulacra"), State.Creature, EAcMusicCreature::Virindi);
		TestEqual(TEXT("simulacra serve Virindi"), State.Servant, EAcMusicCreature::Simulacrum);
	}
	{
		FAcMusicCampFixture Touched;
		Touched.Add(VirindiWcid, 30.0);
		Touched.Add(TouchedWcid, 12.0);
		const FAcMusicWorldState State = Touched.Resolve();
		TestEqual(TEXT("a Virindi leads the touched"), State.Creature, EAcMusicCreature::Virindi);
		TestEqual(TEXT("the touched serve Virindi as hollow minions"), State.Servant, EAcMusicCreature::HollowMinion);
	}
	{
		FAcMusicCampFixture Alone;
		Alone.Add(HollowMinionWcid, 12.0);
		const FAcMusicWorldState State = Alone.Resolve();
		TestEqual(TEXT("without a Virindi a hollow minion plays its own cue"), State.Creature, EAcMusicCreature::HollowMinion);
		TestEqual(TEXT("and takes no servant"), State.Servant, EAcMusicCreature::None);
	}
	{
		FAcMusicCampFixture Haunt;
		Haunt.Add(ShadowWcid, 30.0);
		Haunt.Add(GrievverWcid, 12.0);
		Haunt.Add(GrievverWcid, 14.0);
		const FAcMusicWorldState State = Haunt.Resolve();
		TestEqual(TEXT("a Shadow leads its nearer Grievvers"), State.Creature, EAcMusicCreature::Shadow);
		TestEqual(TEXT("Grievvers serve Shadows"), State.Servant, EAcMusicCreature::Grievver);
	}
	{
		FAcMusicCampFixture Shrine;
		Shrine.Add(IdolWcid, 30.0);
		Shrine.Add(MosswartWcid, 12.0);
		Shrine.Add(MosswartWcid, 15.0);
		const FAcMusicWorldState State = Shrine.Resolve();
		TestEqual(TEXT("an Idol leads its nearer Mosswarts"), State.Creature, EAcMusicCreature::Idol);
		TestEqual(TEXT("Mosswarts serve Idols"), State.Servant, EAcMusicCreature::Mosswart);
	}
	{
		FAcMusicCampFixture Mixed;
		Mixed.Add(VirindiWcid, 30.0);
		Mixed.Add(GrievverWcid, 12.0);
		Mixed.Add(MosswartWcid, 13.0);
		const FAcMusicWorldState State = Mixed.Resolve();
		TestEqual(TEXT("another leader's servants do not serve a Virindi"), State.Servant, EAcMusicCreature::None);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicWorldHysteresisTest,
	"AcBridge.Music.World.FamilyHoldsUntilClearlyOutranked", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcMusicWorldHysteresisTest::RunTest(const FString& Parameters)
{
	FAcMusicCampFixture Edge;
	if (!TestTrue(TEXT("the shipped creature type table loads"), Edge.IsLoaded()))
	{
		return false;
	}
	Edge.Add(BanderlingWcid, 30.1);
	Edge.Add(DrudgeWcid, 28.9);
	FAcMusicWorldState Playing{};
	Playing.Creature = EAcMusicCreature::Banderling;
	TestEqual(TEXT("a slightly closer family does not take over"), Edge.Resolve(Playing).Creature, EAcMusicCreature::Banderling);
	Edge.Add(DrudgeWcid, 20.0);
	TestEqual(TEXT("a clearly stronger family takes over"), Edge.Resolve(Playing).Creature, EAcMusicCreature::Drudge);
	Playing.Creature = EAcMusicCreature::Virindi;
	TestEqual(TEXT("a family that left the radar does not hold"), Edge.Resolve(Playing).Creature, EAcMusicCreature::Drudge);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicWorldSilentTypesTest,
	"AcBridge.Music.World.SilentTypesAddDangerWithoutACue", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcMusicWorldSilentTypesTest::RunTest(const FString& Parameters)
{
	FAcMusicCreatureTable Creatures{};
	FString Error;
	if (!TestTrue(TEXT("the shipped creature type table loads"), Creatures.LoadShipped(Error)))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("a statue has no cue, even under a name the rules know"),
		ResolveAcMusicCreature(Creatures, StatueWcid, TEXT("Statue of a Drudge")), EAcMusicCreature::None);
	TestEqual(TEXT("a hostile human is an outlaw"), ResolveAcMusicCreature(Creatures, BanditWcid, TEXT("Figure")), EAcMusicCreature::Outlaw);
	TestEqual(TEXT("empyreans are silent"), ResolveAcMusicCreature(Creatures, AsheronWcid, TEXT("Asheron")), EAcMusicCreature::None);
	TestEqual(TEXT("merwarts are silent"), ResolveAcMusicCreature(Creatures, MerwartWcid, TEXT("Merwart")), EAcMusicCreature::None);
	TestEqual(TEXT("the mixed Unknown type is silent"),
		ResolveAcMusicCreature(Creatures, LagBeastWcid, TEXT("Lag Beast")), EAcMusicCreature::None);
	TestEqual(TEXT("the cocooned auroch is silent"),
		ResolveAcMusicCreature(Creatures, CocoonedAurochWcid, TEXT("Cocooned Auroch")), EAcMusicCreature::None);
	TestEqual(TEXT("critters are silent"), ResolveAcMusicCreature(Creatures, ChickenWcid, TEXT("Chicken")), EAcMusicCreature::None);
	TestEqual(TEXT("ghosts are undead"), ResolveAcMusicCreature(Creatures, GhostWcid, TEXT("Specter")), EAcMusicCreature::Undead);

	// Human is one CreatureType for NPCs and outlaws alike; only a hostile radar pip plays the cue.
	FAcMusicCampFixture Road;
	Road.AddColored(BanditWcid, 5.0, FLinearColor(1.0f, 1.0f, 0.0f, 1.0f));
	const FAcMusicWorldState Townsfolk = Road.Resolve();
	TestEqual(TEXT("a human under an NPC's yellow pip plays no cue"), Townsfolk.Creature, EAcMusicCreature::None);
	TestEqual(TEXT("and is no threat"), Townsfolk.Hostiles, 0);
	Road.Add(BanditWcid, 20.0);
	TestEqual(TEXT("a human under a hostile pip plays the Outlaw cue"), Road.Resolve().Creature, EAcMusicCreature::Outlaw);

	FAcMusicCampFixture Shrine;
	Shrine.Add(StatueWcid, 5.0);
	const FAcMusicWorldState Alone = Shrine.Resolve();
	TestEqual(TEXT("a lone statue plays no cue"), Alone.Creature, EAcMusicCreature::None);
	TestEqual(TEXT("it is still counted"), Alone.Hostiles, 1);
	TestTrue(TEXT("and still raises danger"), Alone.Danger > 0.2f);
	Shrine.Add(DrudgeWcid, 40.0);
	TestEqual(TEXT("a nearer silent type never outranks a creature"), Shrine.Resolve().Creature, EAcMusicCreature::Drudge);
	Shrine.Add(VirindiWcid, 30.0);
	TestEqual(TEXT("a silent type is never an accent"), Shrine.Resolve().Servant, EAcMusicCreature::Drudge);

	// Not the nearest: a silent contact behind a creature still adds to the crowd's danger.
	FAcMusicCampFixture Patrol;
	Patrol.Add(DrudgeWcid, 5.0);
	const FAcMusicWorldState Before = Patrol.Resolve();
	Patrol.Add(StatueWcid, 8.0);
	const FAcMusicWorldState After = Patrol.Resolve();
	TestTrue(TEXT("a silent contact behind the nearest threat adds crowd danger"), After.Danger > Before.Danger + 0.02f);
	TestEqual(TEXT("without changing the cue"), After.Creature, EAcMusicCreature::Drudge);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicWorldRelationTest,
	"AcBridge.Music.World.NameplateRelationDecidesThreat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcMusicWorldRelationTest::RunTest(const FString& Parameters)
{
	// #2832: a server may colour a friendly human orange. The client's own relation wins over the pip.
	const FLinearColor RetailOrange(1.0f, 0.67f, 0.0f, 1.0f);
	const FLinearColor NpcYellow(1.0f, 1.0f, 0.5f, 1.0f);
	FAcMusicCampFixture Town;
	if (!TestTrue(TEXT("the shipped creature type table loads"), Town.IsLoaded()))
	{
		return false;
	}
	Town.AddColored(BanditWcid, 5.0, RetailOrange);
	Town.SetRelation(EAcNameplateRelation::Npc);
	const FAcMusicWorldState Friendly = Town.Resolve();
	TestEqual(TEXT("an orange-pipped human the client calls an NPC plays no cue"), Friendly.Creature, EAcMusicCreature::None);
	TestEqual(TEXT("and is no threat"), Friendly.Hostiles, 0);
	TestEqual(TEXT("and adds no danger"), Friendly.Danger, 0.0f);

	FAcMusicCampFixture Road;
	Road.AddColored(BanditWcid, 5.0, RetailOrange);
	Road.SetRelation(EAcNameplateRelation::Hostile);
	TestEqual(TEXT("an attackable human plays the Outlaw cue"), Road.Resolve().Creature, EAcMusicCreature::Outlaw);

	FAcMusicCampFixture Painted;
	Painted.AddColored(BanditWcid, 5.0, NpcYellow);
	Painted.SetRelation(EAcNameplateRelation::Hostile);
	TestEqual(TEXT("an attackable human under a yellow pip is still a threat"), Painted.Resolve().Hostiles, 1);

	FAcMusicCampFixture Unread;
	Unread.AddColored(BanditWcid, 5.0, NpcYellow);
	Unread.SetRelation(EAcNameplateRelation::Unknown);
	TestEqual(TEXT("an unread relation falls back to the pip"), Unread.Resolve().Hostiles, 0);
	Unread.AddColored(BanditWcid, 20.0, RetailOrange);
	TestEqual(TEXT("a contact missing from the roster falls back to the pip"), Unread.Resolve().Creature, EAcMusicCreature::Outlaw);
	return true;
}

#endif
