#include "AcWeaponElementTable.h"
#include "AcWeaponElementRegistry.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"

#if WITH_DEV_AUTOMATION_TESTS
/** The shipped registry's element of that name: the table names its rows' elements against it. */
static EAcWeaponElement AcTestElement(const TCHAR* Name)
{
	return FAcWeaponElementRegistry::Shipped().Find(Name);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWeaponElementTableTest,
	"AcBridge.WeaponElement.Table", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWeaponElementTableTest::RunTest(const FString& Parameters)
{
	// The rule, on a small table: fire's core 0x10, companion 0x11 and glow card 0x12 (strength 0.3).
	FAcWeaponElementTable Table;
	FString Error;
	TestTrue(TEXT("a small table loads"), Table.LoadFromString(TEXT(R"({"schema": "mattekar.weapon-elements.v1",
		"emitters": [{"emitter": "0x10", "element": "fire", "role": "core"},
			{"emitter": "0x11", "element": "fire", "role": "companion"},
			{"emitter": "0x12", "element": "fire", "role": "glow", "strength": 0.3},
			{"emitter": "0x20", "element": "frost", "role": "core"}],
		"excluded_setups": [{"setup": "0x2000009"}]})"), Error));
	auto Classify = [&Table](uint32 Emitter, TArray<uint32> SetupEmitters, uint32 Setup = 0x02000001)
	{
		return Table.Classify(Emitter, Setup, SetupEmitters);
	};
	const FAcWeaponElementClaim Core = Classify(0x10, {0x10, 0x99});
	TestTrue(TEXT("a core emitter claims at full strength beside anything"),
		Core.Element == AcTestElement(TEXT("fire")) && Core.Strength == 1.0f);
	TestTrue(TEXT("a core emitter claims even when the Setup's emitters are unknown"),
		Classify(0x10, {}).Element == AcTestElement(TEXT("fire")));
	TestTrue(TEXT("a companion beside its core is claimed"), Classify(0x11, {0x10, 0x11}).Element == AcTestElement(TEXT("fire")));
	TestTrue(TEXT("a companion without its core stays retail (a creature's flame)"),
		Classify(0x11, {0x11, 0x99}).Element == EAcWeaponElement::None);
	TestTrue(TEXT("a companion beside another element's core stays retail"),
		Classify(0x11, {0x11, 0x20}).Element == EAcWeaponElement::None);
	const FAcWeaponElementClaim Beside = Classify(0x12, {0x10, 0x12, 0x99});
	TestTrue(TEXT("a glow beside its core is full strength"), Beside.Element == AcTestElement(TEXT("fire")) && Beside.Strength == 1.0f);
	const FAcWeaponElementClaim Alone = Classify(0x12, {0x12, 0x11});
	TestTrue(TEXT("a glow that is the weapon's whole effect claims at its own strength"),
		Alone.Element == AcTestElement(TEXT("fire")) && FMath::IsNearlyEqual(Alone.Strength, 0.3f));
	TestTrue(TEXT("a glow beside another effect (a gem, a sparkler) stays retail"),
		Classify(0x12, {0x12, 0x99}).Element == EAcWeaponElement::None);
	const FAcWeaponElementClaim Motes = Classify(0x11, {0x11, 0x12});
	TestTrue(TEXT("a companion beside a glow that carries the Setup takes the glow's strength (a bow's motes)"),
		Motes.Element == AcTestElement(TEXT("fire")) && FMath::IsNearlyEqual(Motes.Strength, 0.3f));
	TestTrue(TEXT("a glow on a Setup whose emitters are unknown stays retail"),
		Classify(0x12, {}).Element == EAcWeaponElement::None);
	TestTrue(TEXT("an excluded Setup keeps even its core emitters"),
		Classify(0x10, {0x10}, 0x2000009).Element == EAcWeaponElement::None);
	TestTrue(TEXT("an unnamed emitter is no element"), Classify(0x99, {0x10, 0x99}).Element == EAcWeaponElement::None);
	TestTrue(TEXT("a row without a tint leaves the system's own colour"), Core.Tint.A == 0.0f);

	// A tinted row (#3366): its claims carry the colour, sRGB to linear.
	FAcWeaponElementTable Tinted;
	TestTrue(TEXT("a table with tinted rows loads"), Tinted.LoadFromString(TEXT(R"({"schema": "mattekar.weapon-elements.v1",
		"emitters": [{"emitter": "0x30", "element": "quiddity", "role": "core", "tint": "#FF8000"},
			{"emitter": "0x31", "element": "quiddity", "role": "companion", "tint": "#0000ff"}],
		"excluded_setups": []})"), Error));
	const FAcWeaponElementClaim Orange = Tinted.Classify(0x30, 0x02000001, {0x30});
	TestTrue(TEXT("a tinted core claims in its colour"), Orange.Element == AcTestElement(TEXT("quiddity")) &&
		Orange.Tint.A == 1.0f && Orange.Tint.R == 1.0f && FMath::IsNearlyEqual(Orange.Tint.G, 0.2158f, 0.001f) &&
		Orange.Tint.B == 0.0f);
	const FAcWeaponElementClaim Blue = Tinted.Classify(0x31, 0x02000001, {0x30, 0x31});
	TestTrue(TEXT("a tinted companion beside its core claims in its own row's colour"), Blue.Tint == FLinearColor::Blue);

	FAcWeaponElementTable Refused;
	TestFalse(TEXT("an unknown element is refused"), Refused.LoadFromString(TEXT(R"({"schema": "mattekar.weapon-elements.v1",
		"emitters": [{"emitter": "0x10", "element": "void", "role": "core"}], "excluded_setups": []})"), Error));
	TestFalse(TEXT("a repeated emitter is refused"), Refused.LoadFromString(TEXT(R"({"schema": "mattekar.weapon-elements.v1",
		"emitters": [{"emitter": "0x10", "element": "fire", "role": "core"},
			{"emitter": "0x10", "element": "frost", "role": "core"}], "excluded_setups": []})"), Error));
	for (const TCHAR* Strength : {TEXT("0"), TEXT("\"low\""), TEXT("null")})
	{
		TestFalse(FString::Printf(TEXT("a glow with strength %s is refused"), Strength), Refused.LoadFromString(
			FString::Printf(TEXT(R"({"schema": "mattekar.weapon-elements.v1", "emitters": [{"emitter": "0x12", )"
				R"("element": "fire", "role": "glow", "strength": %s}], "excluded_setups": []})"), Strength), Error));
	}
	for (const TCHAR* Tint : {TEXT("\"blue\""), TEXT("\"#12345\""), TEXT("\"12345678\""), TEXT("null")})
	{
		TestFalse(FString::Printf(TEXT("a tint of %s is refused"), Tint), Refused.LoadFromString(
			FString::Printf(TEXT(R"({"schema": "mattekar.weapon-elements.v1", "emitters": [{"emitter": "0x10", )"
				R"("element": "quiddity", "role": "core", "tint": %s}], "excluded_setups": []})"), Tint), Error));
	}
	TestFalse(TEXT("a table without its exclusions is refused"), Refused.LoadFromString(TEXT(R"({"schema":
		"mattekar.weapon-elements.v1", "emitters": [{"emitter": "0x10", "element": "fire", "role": "core"}]})"), Error));

	// A claimed Setup (#3297): every emitter it runs, whatever its row, at full strength.
	FAcWeaponElementTable Claiming;
	TestTrue(TEXT("a table claiming a Setup loads"), Claiming.LoadFromString(TEXT(R"({"schema": "mattekar.weapon-elements.v1",
		"emitters": [{"emitter": "0x12", "element": "fire", "role": "glow", "strength": 0.3}], "excluded_setups": [],
		"claimed_setups": [{"setup": "0x2000007", "element": "blood"}]})"), Error));
	const FAcWeaponElementClaim Claimed = Claiming.Classify(0x12, 0x2000007, {0x12, 0x99});
	TestTrue(TEXT("another element's glow on a claimed Setup is the claim, at full strength"),
		Claimed.Element == AcTestElement(TEXT("blood")) && Claimed.Strength == 1.0f);
	TestTrue(TEXT("an unnamed emitter the claimed Setup runs is the claim"),
		Claiming.Classify(0x99, 0x2000007, {0x12, 0x99}).Element == AcTestElement(TEXT("blood")));
	TestTrue(TEXT("an emitter the claimed Setup does not run (a spell on the weapon) stays retail"),
		Claiming.Classify(0x55, 0x2000007, {0x12, 0x99}).Element == EAcWeaponElement::None);
	TestTrue(TEXT("the glow elsewhere keeps its own rule"),
		FMath::IsNearlyEqual(Claiming.Classify(0x12, 0x02000001, {0x12}).Strength, 0.3f));
	TestFalse(TEXT("a Setup both excluded and claimed is refused"), Refused.LoadFromString(TEXT(R"({"schema":
		"mattekar.weapon-elements.v1", "emitters": [], "excluded_setups": [{"setup": "0x2000007"}],
		"claimed_setups": [{"setup": "0x2000007", "element": "blood"}]})"), Error));
	TestFalse(TEXT("claimed Setups that are not an array are refused"), Refused.LoadFromString(TEXT(R"({"schema":
		"mattekar.weapon-elements.v1", "emitters": [], "excluded_setups": [], "claimed_setups": {}})"), Error));
	TestFalse(TEXT("a claim without an element is refused"), Refused.LoadFromString(TEXT(R"({"schema":
		"mattekar.weapon-elements.v1", "emitters": [], "excluded_setups": [],
		"claimed_setups": [{"setup": "0x2000007", "element": "void"}]})"), Error));
	// A claimed Setup may name a colour (#3299), handed with every emitter it claims; a bad one refuses the table.
	FAcWeaponElementTable ClaimingTinted;
	TestTrue(TEXT("a claimed Setup with a tint loads"), ClaimingTinted.LoadFromString(TEXT(R"({"schema":
		"mattekar.weapon-elements.v1", "emitters": [], "excluded_setups": [],
		"claimed_setups": [{"setup": "0x2000007", "element": "lostlight", "tint": "#00FF00"}]})"), Error));
	for (const uint32 Emitter : {0x98u, 0x99u})
	{
		const FAcWeaponElementClaim ClaimedTinted = ClaimingTinted.Classify(Emitter, 0x2000007, {0x98, 0x99});
		TestTrue(FString::Printf(TEXT("its emitter 0x%X carries the tint"), Emitter),
			ClaimedTinted.Element == AcTestElement(TEXT("lostlight")) && ClaimedTinted.Tint.A == 1.0f
			&& ClaimedTinted.Tint.G > 0.9f && ClaimedTinted.Tint.R < 0.1f);
	}
	for (const TCHAR* Tint : {TEXT("\"green\""), TEXT("\"#12345\""), TEXT("null")})
	{
		TestFalse(FString::Printf(TEXT("a claimed Setup's tint of %s is refused"), Tint), Refused.LoadFromString(
			FString::Printf(TEXT(R"({"schema": "mattekar.weapon-elements.v1", "emitters": [], "excluded_setups": [], )"
				R"("claimed_setups": [{"setup": "0x2000007", "element": "lostlight", "tint": %s}]})"), Tint), Error));
	}

	// The shipped table, on retail's own Setups.
	FAcWeaponElementTable Shipped;
	FString Json;
	if (!TestTrue(TEXT("the shipped table reads"), FFileHelper::LoadFileToString(Json, *FAcWeaponElementTable::ShippedPath())) ||
		!TestTrue(TEXT("the shipped table loads"), Shipped.LoadFromString(Json, Error)))
	{
		AddError(Error);
		return false;
	}
	TestTrue(TEXT("the Flaming Tachi's flame is fire"),
		Shipped.Classify(0x3200026E, 0x02000514, {0x3200026E, 0x32000270}).Element == AcTestElement(TEXT("fire")));
	const FAcWeaponElementClaim Minor = Shipped.Classify(0x3200046E, 0x0200074F, {0x3200046E});
	TestTrue(TEXT("a minor Shivering Atlan Axe (only the frost card) is weak frost"),
		Minor.Element == AcTestElement(TEXT("frost")) && Minor.Strength < 1.0f);
	TestTrue(TEXT("a major Stinging Atlan Axe (the card and acid's core) is full acid"),
		Shipped.Classify(0x32000470, 0x0200077F, {0x32000470, 0x32000275, 0x32000274}).Strength == 1.0f);
	const FAcWeaponElementClaim Bow = Shipped.Classify(0x320007F9, 0x020011F1, {0x320007F8, 0x320007F9});
	TestTrue(TEXT("a Fire Bow (the card at its tips and grip, and motes) is weak fire, not flames"),
		Bow.Element == AcTestElement(TEXT("fire")) && Bow.Strength < 1.0f);
	// The Soul Bound pair on a Setup that does not claim it (the Soul Bound Setups now do, #3371).
	TestTrue(TEXT("frost's card beside another effect's glow stays retail"),
		Shipped.Classify(0x3200046E, 0x02000001, {0x3200046E, 0x320009A9}).Element == EAcWeaponElement::None);
	TestTrue(TEXT("a Pyre Skeleton's flame stays retail"),
		Shipped.Classify(0x32000024, 0x020016A6, {0x32000024, 0x32000534, 0x32000536}).Element == EAcWeaponElement::None);
	TestTrue(TEXT("the Wood Stove keeps its Classic fire"),
		Shipped.Classify(0x3200026E, 0x02001766, {0x3200026E}).Element == EAcWeaponElement::None);

	// Nether (#3296).
	const FAcWeaponElementClaim Shadow = Shipped.Classify(0x3200046F, 0x02000778, {0x3200046F});
	TestTrue(TEXT("a Shadow Atlan Sword (only the nether card) is weak nether"),
		Shadow.Element == AcTestElement(TEXT("nether")) && Shadow.Strength < 1.0f);
	const FAcWeaponElementClaim BlackFire = Shipped.Classify(0x32000656, 0x02000BA3, {0x32000655, 0x32000656});
	TestTrue(TEXT("a Peerless Atlan Sword of Black Fire is full nether"),
		BlackFire.Element == AcTestElement(TEXT("nether")) && BlackFire.Strength == 1.0f);
	TestTrue(TEXT("a Superior Atlan Sword of Black Fire (the Shadow card beside its core) is full nether"),
		Shipped.Classify(0x3200046F, 0x02000B95, {0x3200046F, 0x32000653}).Strength == 1.0f);
	const FAcWeaponElementClaim Crossbow = Shipped.Classify(0x32000781, 0x0200150C, {0x32000781});
	TestTrue(TEXT("the Shadowfire Isparian Crossbow (Shadowfire's other emitter alone) is full nether"),
		Crossbow.Element == AcTestElement(TEXT("nether")) && Crossbow.Strength == 1.0f);
	TestTrue(TEXT("the Shadownether Isparian Wand's companion is nether"),
		Shipped.Classify(0x32000778, 0x02001A4D, {0x32000654, 0x320009FE, 0x32000778}).Element == AcTestElement(TEXT("nether")));
	TestTrue(TEXT("the Heart of Darkest Flame, named, keeps its Classic effect"),
		Shipped.Classify(0x320009FC, 0x02001A53, {0x320009FC, 0x32000A0C, 0x32000A0F}).Element == EAcWeaponElement::None);

	// Blood (#3297): every Weeping weapon bleeds, the elemental ones included.
	TestTrue(TEXT("the Weeping Sword's drip is blood"),
		Shipped.Classify(0x32000743, 0x02000F1A, {0x3200056C, 0x32000743}).Element == AcTestElement(TEXT("blood")));
	TestTrue(TEXT("a Frozen Weeping Axe's card, nether's emitter, bleeds"),
		Shipped.Classify(0x32000781, 0x02000FC6, {0x32000781, 0x32000786}).Element == AcTestElement(TEXT("blood")));
	TestTrue(TEXT("the Flaming Weeping Sword bleeds rather than burns"),
		Shipped.Classify(0x3200077E, 0x02000FC0, {0x3200077E, 0x32000788}).Element == AcTestElement(TEXT("blood")));
	TestTrue(TEXT("the Black Spear's drip, beside a fire card, stays retail"),
		Shipped.Classify(0x32000743, 0x02001546, {0x32000473, 0x32000743, 0x32000864}).Element == EAcWeaponElement::None);

	// The physical damage types (#3298): their motes claim the weapon, the card goes with them.
	TestTrue(TEXT("the Piercing Bow's glow card is piercing"),
		Shipped.Classify(0x32000800, 0x020011F3, {0x32000800, 0x32000801}).Element == AcTestElement(TEXT("piercing")));
	TestTrue(TEXT("the Slashing Baton's motes are slashing"),
		Shipped.Classify(0x32000802, 0x02001491, {0x32000802, 0x32000803}).Element == AcTestElement(TEXT("slashing")));
	TestTrue(TEXT("a Princely Runed Arbalest's motes are piercing"),
		Shipped.Classify(0x32000801, 0x0200153D, {0x32000801, 0x3200085F}).Element == AcTestElement(TEXT("piercing")));
	TestTrue(TEXT("a Princely Runed Arbalest keeps its own rune retail"),
		Shipped.Classify(0x3200085F, 0x0200153D, {0x32000801, 0x3200085F}).Element == EAcWeaponElement::None);

	// The Quiddity sets (#3366): one element, each set in its own colour.
	const FAcWeaponElementClaim Quiddity = Shipped.Classify(0x3200060B, 0x02000A70, {0x3200060B});
	const FAcWeaponElementClaim Chimeric = Shipped.Classify(0x320007F1, 0x02001183, {0x320007F1});
	const FAcWeaponElementClaim Assault = Shipped.Classify(0x32000619, 0x02000AD0, {0x32000619});
	TestTrue(TEXT("the Axe of the Quiddity, its Chimeric twin and the Assault Axe are quiddity"),
		Quiddity.Element == AcTestElement(TEXT("quiddity")) && Chimeric.Element == AcTestElement(TEXT("quiddity")) &&
		Assault.Element == AcTestElement(TEXT("quiddity")));
	TestTrue(TEXT("each Quiddity set has a colour of its own"), Quiddity.Tint.A == 1.0f && Chimeric.Tint.A == 1.0f &&
		Assault.Tint.A == 1.0f && Quiddity.Tint != Chimeric.Tint && Chimeric.Tint != Assault.Tint &&
		Quiddity.Tint != Assault.Tint);

	// Burun Slaying and Regal (#3368): one program in two colours, one element.
	const FAcWeaponElementClaim Burun = Shipped.Classify(0x320007F3, 0x0200118D, {0x320007F3});
	const FAcWeaponElementClaim Regal = Shipped.Classify(0x3200080A, 0x0200120B, {0x3200080A});
	TestTrue(TEXT("the Burun Slaying and Regal Morning Stars are noble, each in its own colour"),
		Burun.Element == AcTestElement(TEXT("noble")) && Regal.Element == AcTestElement(TEXT("noble")) && Burun.Tint.A == 1.0f &&
		Regal.Tint.A == 1.0f && Burun.Tint != Regal.Tint);

	// Paradox-touched (#3369): the set is claimed by Setup; its smoke elsewhere stays retail.
	TestTrue(TEXT("the Paradox-touched Olthoi Axe's smoke is paradox"),
		Shipped.Classify(0x3200046C, 0x02001711, {0x3200046C}).Element == AcTestElement(TEXT("paradox")));

	// Stormwood (#3367): the sword's swing arcs, its grip glint and falling sparks, and the bow's sparks are one look.
	const uint32 StormwoodSword[] = {0x32000A7F, 0x32000A80, 0x32000A82};
	const uint32 StormwoodBow[] = {0x32000A80, 0x32000A82};
	bool bStormwood = true;
	for (const uint32 Emitter : StormwoodSword)
	{
		bStormwood &= Shipped.Classify(Emitter, 0x02001C47, StormwoodSword).Element == AcTestElement(TEXT("stormwood"));
	}
	TestTrue(TEXT("every emitter of the Stormwood Sword is stormwood"), bStormwood);
	TestTrue(TEXT("the Stormwood Bow's sparks are stormwood"),
		Shipped.Classify(0x32000A82, 0x02001C40, StormwoodBow).Element == AcTestElement(TEXT("stormwood")));
	const FAcWeaponElementClaim Stormwood = Shipped.Classify(0x32000A80, 0x02001C47, StormwoodSword);
	TestTrue(TEXT("the Stormwood Sword draws its own gold (no tint)"), Stormwood.Tint.A == 0.0f);
	// The Silifi of Crimson Stars and Night (#3299): the same storm in crimson; Aerbax, running one of its emitters,
	// stays retail.
	const FAcWeaponElementClaim Silifi = Shipped.Classify(0x320004A1, 0x02000849, {0x320004A0, 0x320004A1});
	TestTrue(TEXT("the Silifi is stormwood, crimson"), Silifi.Element == AcTestElement(TEXT("stormwood"))
		&& Silifi.Tint.A == 1.0f && Silifi.Tint.R > 10.0f * Silifi.Tint.G);
	TestTrue(TEXT("the Silifi's other emitter is stormwood"),
		Shipped.Classify(0x320004A0, 0x02000849, {0x320004A0, 0x320004A1}).Element == AcTestElement(TEXT("stormwood")));
	TestTrue(TEXT("Aerbax keeps its Classic effect"),
		Shipped.Classify(0x320004A1, 0x02001749, {0x320004A1, 0x3200097C}).Element == EAcWeaponElement::None);
	TestTrue(TEXT("Vampire's Kiss, running the same smoke, keeps its Classic effect"),
		Shipped.Classify(0x3200046C, 0x02000735, {0x3200046C}).Element == EAcWeaponElement::None);

	// Hollow (#3370): the set is claimed by Setup; the same swarms on a creature stay retail.
	const FAcWeaponElementClaim HollowAxe = Shipped.Classify(0x320004FC, 0x020008AB, {0x320004FC, 0x320004FD});
	TestTrue(TEXT("the Hollow Axe's magenta swarm is hollow, at full strength"),
		HollowAxe.Element == AcTestElement(TEXT("hollow")) && HollowAxe.Strength == 1.0f);
	TestTrue(TEXT("the Hollow Bow's cyan swarm is hollow"),
		Shipped.Classify(0x320004FD, 0x02000E2B, {0x320004FC, 0x320004FD}).Element == AcTestElement(TEXT("hollow")));
	TestTrue(TEXT("a Hollow Minion's swarms stay retail"),
		Shipped.Classify(0x320004FC, 0x02000938, {0x320004FC, 0x320004FD}).Element == EAcWeaponElement::None);

	// Soul Bound / Spectral (#3371): claimed by Setup, so the frost card beside the shimmer goes with it.
	const FAcWeaponElementClaim SoulBoundAxe = Shipped.Classify(0x3200046E, 0x020017FA, {0x3200046E, 0x320009A9});
	TestTrue(TEXT("the Soul Bound Axe's frost card is soulbound, at full strength"),
		SoulBoundAxe.Element == AcTestElement(TEXT("soulbound")) && SoulBoundAxe.Strength == 1.0f);
	TestTrue(TEXT("the Soul Bound Claw's second shimmer is soulbound"),
		Shipped.Classify(0x320009AA, 0x020017FB, {0x3200046E, 0x320009A9, 0x320009AA}).Element == AcTestElement(TEXT("soulbound")));

	// Mouryou (#3372): claimed by Setup, both its emitters; each runs elsewhere too, where it stays retail.
	const FAcWeaponElementClaim MouryouKatana = Shipped.Classify(0x32000742, 0x02001B9F, {0x32000742, 0x320009AA});
	TestTrue(TEXT("a Mouryou Katana's guard glow is mouryou, at full strength"),
		MouryouKatana.Element == AcTestElement(TEXT("mouryou")) && MouryouKatana.Strength == 1.0f);
	TestTrue(TEXT("a Mouryou Nekode's shimmer is mouryou"),
		Shipped.Classify(0x320009AA, 0x02001BA2, {0x32000742, 0x320009AA}).Element == AcTestElement(TEXT("mouryou")));
	TestTrue(TEXT("the Sword of Frozen Fury's guard glow stays retail"),
		Shipped.Classify(0x32000742, 0x02000EF5, {0x32000723, 0x32000742}).Element == EAcWeaponElement::None);

	// Singularity (#3299): one system, each tier in its own colour.
	const FAcWeaponElementClaim BaseSword = Shipped.Classify(0x320005B7, 0x020009E9, {0x320005B7});
	TestTrue(TEXT("the Singularity Sword is singularity, blue"), BaseSword.Element == AcTestElement(TEXT("singularity"))
		&& BaseSword.Tint.A == 1.0f && BaseSword.Tint.B > BaseSword.Tint.R && BaseSword.Tint.B > BaseSword.Tint.G);
	const FAcWeaponElementClaim UltimateSword = Shipped.Classify(0x32000630, 0x02000B47, {0x32000630});
	TestTrue(TEXT("the Ultimate Singularity Sword is singularity, green"), UltimateSword.Element == AcTestElement(TEXT("singularity"))
		&& UltimateSword.Tint.G > UltimateSword.Tint.R && UltimateSword.Tint.G > UltimateSword.Tint.B);
	const FAcWeaponElementClaim BoundBow = Shipped.Classify(0x320007D6, 0x02001105, {0x320007D5, 0x320007D6});
	TestTrue(TEXT("both of the Bound Singularity Bow's emitters are singularity, magenta"),
		BoundBow.Element == AcTestElement(TEXT("singularity")) && BoundBow.Tint.R > BoundBow.Tint.G && BoundBow.Tint.B > BoundBow.Tint.G
		&& Shipped.Classify(0x320007D5, 0x02001105, {0x320007D5, 0x320007D6}).Element == AcTestElement(TEXT("singularity")));

	// Lost Light (#3299): the swords are claimed by Setup, every emitter a bane adds with them; the Prismatic ammo
	// running the same motes stays retail.
	TestTrue(TEXT("the Sword of Lost Light's motes are lostlight"),
		Shipped.Classify(0x3200002A, 0x02000F90, {0x3200002A}).Element == AcTestElement(TEXT("lostlight")));
	const FAcWeaponElementClaim Shadowfire = Shipped.Classify(0x32000851, 0x02001886, {0x3200002A, 0x32000851, 0x320009BE});
	TestTrue(TEXT("the Shadowfire Sword of Lost Light's flame goes with it, in its cyan"),
		Shadowfire.Element == AcTestElement(TEXT("lostlight")) && Shadowfire.Tint.A == 1.0f && Shadowfire.Tint.B > Shadowfire.Tint.R);
	TestTrue(TEXT("the Empowered Sword of Lost Light draws its own rose (no tint)"),
		Shipped.Classify(0x3200002A, 0x02000F90, {0x3200002A}).Tint.A == 0.0f);
	const FAcWeaponElementClaim Skeletonbane = Shipped.Classify(0x3200002A, 0x02001887, {0x3200002A, 0x3200077E, 0x32000944});
	TestTrue(TEXT("the Skeletonbane Sword of Lost Light is red"), Skeletonbane.Tint.R > 4.0f * Skeletonbane.Tint.G);
	// The named-set tail (#3299): the Star of Gharu'n blazes round its crystal, the Mattekar Claw has its own coals and
	// flames, the Assassin's Dagger keeps its glints, drawn anew.
	const FAcWeaponElementClaim Star = Shipped.Classify(0x32000730, 0x0200135A, {0x32000730, 0x32000473, 0x32000732});
	TestTrue(TEXT("the Star of Gharu'n is its own"), Star.Element == AcTestElement(TEXT("gharun")) && Star.Strength == 1.0f);
	// The Orb of Black Fire and the Banished Orb share its halo but are not the Star: their own claims make them nether
	// round the orb (the caster review, #3299).
	TestTrue(TEXT("the Orb of Black Fire, sharing its halo, is its own nether orb"),
		Shipped.Classify(0x32000730, 0x02000EE9, {0x3200072E, 0x32000730, 0x32000732}).Element == AcTestElement(TEXT("netherorb")));
	TestTrue(TEXT("the Banished Orb, sharing it too, is a nether orb"),
		Shipped.Classify(0x32000730, 0x020012D5, {0x3200072E, 0x32000730, 0x32000732}).Element == AcTestElement(TEXT("netherorb")));
	const FAcWeaponElementClaim Claw = Shipped.Classify(0x320005E1, 0x02000A18, {0x320005E0, 0x320005E1});
	TestTrue(TEXT("the Mattekar Claw is its own"), Claw.Element == AcTestElement(TEXT("mattekarclaw")) && Claw.Strength == 1.0f);
	TestTrue(TEXT("the Assassin's Dagger is assassin"),
		Shipped.Classify(0x32000748, 0x02000F35, {0x32000746, 0x32000747, 0x32000748}).Element == AcTestElement(TEXT("assassin")));
	// Read again live (ac.WeaponElementTableReload, #3571): the same shipped table, the same claims.
	FString ReloadError;
	TestTrue(TEXT("the shipped table reloads"), FAcWeaponElementTable::ReloadShipped(ReloadError));
	TestTrue(TEXT("and still claims the Sword of Lost Light"),
		FAcWeaponElementTable::Shipped().Classify(0x3200002A, 0x02000F90, {0x3200002A}).Element == AcTestElement(TEXT("lostlight")));
	TestTrue(TEXT("the Prismatic arrows keep their motes"),
		Shipped.Classify(0x3200002A, 0x02001A87, {0x3200002A, 0x32000A11}).Element == EAcWeaponElement::None);
	return true;
}
#endif
