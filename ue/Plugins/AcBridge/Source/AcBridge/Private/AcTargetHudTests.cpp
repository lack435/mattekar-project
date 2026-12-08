#include "AcTargetHud.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderHelpers.h"
#include "AcMagicModel.h"
#include "AcTargetAppraisalContent.h"
#include "AcTargetHudDomain.h"
#include "AcTextStyle.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "AcUiModelTestAccess.h"
#include "AcVitalsDomain.h"
#include "AcVitalsHud.h"
#include "AcWorldNameQuery.h"
#include "AcUiWindowManager.h"
#include "Blueprint/WidgetTree.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "ac_bridge_protocol.h"

#include "AcHudLayoutTestViewport.h"
#include "AcTargetHudTestAccess.h"
#include "AcUiSettleTestHelpers.h"

// ADR 0046 P4 (#2211): the native target frame's accent, its Details lines and when they open, and the
// retired skins (both HUD domains build the native widget unless a mod sets a class that loads).

struct FAcHudSkinTestAccess
{
	static TSubclassOf<UAcTargetHudWidget> Resolve(UAcTargetHudDomain& Domain, const FString& Path)
	{
		Domain.HudWidgetClass = Path.IsEmpty() ? TSoftClassPtr<UAcTargetHudWidget>()
			: TSoftClassPtr<UAcTargetHudWidget>(FSoftObjectPath(Path));
		Domain.bHudClassResolved = false;
		return Domain.ResolveHudClass();
	}

	static TSubclassOf<UAcVitalsWidget> Resolve(UAcVitalsDomain& Domain, const FString& Path)
	{
		Domain.HudWidgetClass = Path.IsEmpty() ? TSoftClassPtr<UAcVitalsWidget>()
			: TSoftClassPtr<UAcVitalsWidget>(FSoftObjectPath(Path));
		Domain.bHudClassResolved = false;
		return Domain.ResolveHudClass();
	}

	static bool IsDefaultNull(const UAcTargetHudDomain& Domain) { return Domain.HudWidgetClass.IsNull(); }
	static bool IsDefaultNull(const UAcVitalsDomain& Domain) { return Domain.HudWidgetClass.IsNull(); }
};

namespace AcTargetHudTests
{
	/** A row's value by its label, or nullptr when no row has it. */
	const FAcUiRichTooltipLine* FindRow(const FAcUiRichTooltipContent& Content, const FString& Label)
	{
		return Content.Lines.FindByPredicate([&Label](const FAcUiRichTooltipLine& Line)
		{
			return Line.Kind == EAcUiRichTooltipLineKind::Row && Line.Text.ToString() == Label;
		});
	}

	bool HasSection(const FAcUiRichTooltipContent& Content, const FString& Heading)
	{
		return Content.Lines.ContainsByPredicate([&Heading](const FAcUiRichTooltipLine& Line)
		{
			return Line.Kind == EAcUiRichTooltipLineKind::Section && Line.Text.ToString() == Heading;
		});
	}

	FAcUiSelection Selected(int64 Iid)
	{
		FAcUiSelection Selection;
		Selection.bValid = true;
		Selection.bHasTarget = true;
		Selection.SelectedIid = Iid;
		Selection.Name = TEXT("Drudge Skulker");
		return Selection;
	}

	FAcUiAppraisal Appraised(int64 Iid)
	{
		FAcUiAppraisal Appraisal;
		Appraisal.Iid = Iid;
		Appraisal.bSuccess = true;
		return Appraisal;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetHudAccentTest,
	"Mattekar.UI.TargetHud.Accent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetHudAccentTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTargetHudTests;
	UAcUiModel* Model = NewObject<UAcUiModel>();
	TestFalse(TEXT("no selection, no accent"), AcTargetHud::ResolveAccent(*Model, 0x80001234).IsSet());

	FAcUiModelTestAccess::SetSelection(*Model, Selected(0x80001234));
	TOptional<FLinearColor> Accent = AcTargetHud::ResolveAccent(*Model, 0x80001234);
	TestTrue(TEXT("off the radar, horn gold"), Accent.IsSet() && Accent->Equals(AcTextStyle::Accent()));
	TestFalse(TEXT("an object that is not the selection has none"), AcTargetHud::ResolveAccent(*Model, 0x80005678).IsSet());
	TestFalse(TEXT("nor does id 0"), AcTargetHud::ResolveAccent(*Model, 0).IsSet());

	FAcUiRadarState Radar;
	Radar.bValid = true;
	FAcUiRadarContact Contact;
	Contact.ObjectIid = 0x80001234;
	Contact.Color = FLinearColor(1.0f, 0.2f, 0.2f, 0.5f);
	Radar.Contacts.Add(Contact);
	FAcUiModelTestAccess::SetRadar(*Model, Radar);
	Accent = AcTargetHud::ResolveAccent(*Model, 0x80001234);
	TestTrue(TEXT("on the radar, its pip's colour, opaque"), Accent.IsSet() && Accent->Equals(FLinearColor(1.0f, 0.2f, 0.2f, 1.0f)));
	TestTrue(TEXT("the radar ring's colour is the same accent"),
		UAcUiModel::ContactAccentColor(Contact).Equals(FLinearColor(1.0f, 0.2f, 0.2f, 1.0f)));

	FAcUiSelection Invalid = Selected(0x80001234);
	Invalid.bValid = false;
	FAcUiModelTestAccess::SetSelection(*Model, Invalid);
	TestFalse(TEXT("an invalid selection shows none"), AcTargetHud::ResolveAccent(*Model, 0x80001234).IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetHudAppraisalContentTest,
	"Mattekar.UI.TargetHud.AppraisalContent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetHudAppraisalContentTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTargetHudTests;
	TestTrue(TEXT("no appraisal, no lines"), AcTargetAppraisalContent::Build(FAcUiAppraisal(), nullptr, nullptr).IsEmpty());

	FAcUiAppraisal Failed = Appraised(0x80000010);
	Failed.bSuccess = false;
	const FAcUiRichTooltipContent FailedLines = AcTargetAppraisalContent::Build(Failed, nullptr, nullptr);
	TestEqual(TEXT("a failed appraisal says so, alone"), FailedLines.ToText().ToString(), FString(TEXT("Appraisal failed.")));
	// #3832: a failed appraisal of a healer or lockpick still says its uses are unknown, as retail does.
	FAcUiInventoryDetail FailedKit;
	FailedKit.Iid = Failed.Iid;
	FailedKit.Extras.Use.Present = AC_ITEM_USE_READ | AC_ITEM_USE_UNKNOWN_USES;
	TestEqual(TEXT("a failed healer's uses are unknown"), AcTargetAppraisalContent::Build(Failed, &FailedKit, nullptr).ToText().ToString(),
		FString(TEXT("Appraisal failed.\nUses remaining: Unknown")));
	FailedKit.Extras.Use.Present = AC_ITEM_USE_STRUCTURE;
	TestEqual(TEXT("a failed healer can report zero uses"), AcTargetAppraisalContent::Build(Failed, &FailedKit, nullptr).ToText().ToString(),
		FString(TEXT("Appraisal failed.\nUses remaining: 0")));
	FailedKit.Extras.Use.Present = AC_ITEM_USE_UNLIMITED;
	TestEqual(TEXT("a failed healer can report unlimited uses"), AcTargetAppraisalContent::Build(Failed, &FailedKit, nullptr).ToText().ToString(),
		FString(TEXT("Appraisal failed.\nUses remaining: Unlimited")));

	// A weapon: value, burden and make, then its weapon lines in the item tooltip's words.
	FAcUiAppraisal Sword = Appraised(0x80000011);
	Sword.bHasName = true;
	Sword.Name = TEXT("Longsword");
	Sword.bHasItemType = true;
	Sword.ItemType = 0x1;
	Sword.bHasValue = true;
	Sword.Value = 1500;
	Sword.bHasEncumbrance = true;
	Sword.Encumbrance = 250;
	Sword.bHasWorkmanship = true;
	Sword.Workmanship = 7;
	Sword.bHasWeapon = true;
	Sword.WeaponDamage = 20;
	Sword.DamageVariance = 0.5f;
	Sword.DamageType = 0x1;
	Sword.WeaponTime = 40;
	Sword.WeaponOffense = 1.1f;
	Sword.bHasWeaponDefense = true;
	Sword.WeaponDefense = 1.05f;
	const FAcUiRichTooltipContent SwordLines = AcTargetAppraisalContent::Build(Sword, nullptr, nullptr);
	const FString SwordText = SwordLines.ToText().ToString();
	TestTrue(TEXT("its value, grouped"), SwordText.Contains(TEXT("Value: 1,500")));
	TestTrue(TEXT("its burden"), SwordText.Contains(TEXT("Burden: 250")));
	TestNotNull(TEXT("its workmanship"), FindRow(SwordLines, TEXT("Workmanship")));
	TestTrue(TEXT("a Weapon section"), HasSection(SwordLines, TEXT("Weapon")));
	const FAcUiRichTooltipLine* Damage = FindRow(SwordLines, TEXT("Damage"));
	TestTrue(TEXT("its damage range and type"), Damage != nullptr && Damage->Value.ToString() == TEXT("10-20, slashing"));
	TestNotNull(TEXT("its attack bonus"), FindRow(SwordLines, TEXT("Attack bonus")));
	TestNotNull(TEXT("its defense bonus"), FindRow(SwordLines, TEXT("Melee defense bonus")));
	TestFalse(TEXT("no name line (the frame's title says it)"), SwordText.Contains(TEXT("Name:")));
	TestFalse(TEXT("no raw ids or types"), SwordText.Contains(TEXT("0x")));
	TestFalse(TEXT("not armor"), HasSection(SwordLines, TEXT("Armor")));

	// Armor: its level and a protection per damage type, fire before cold.
	FAcUiAppraisal Coat = Appraised(0x80000012);
	Coat.bHasArmorLevel = true;
	Coat.ArmorLevel = 100;
	Coat.bHasArmor = true;
	Coat.ArmorMods = {1.0f, 1.0f, 1.0f, 0.5f, 1.5f, 1.0f, 1.0f, -0.5f};
	const FAcUiRichTooltipContent CoatLines = AcTargetAppraisalContent::Build(Coat, nullptr, nullptr);
	TestTrue(TEXT("an Armor section"), HasSection(CoatLines, TEXT("Armor")));
	const FAcUiRichTooltipLine* Level = FindRow(CoatLines, TEXT("Armor level"));
	TestTrue(TEXT("its armor level"), Level != nullptr && Level->Value.ToString() == TEXT("100"));
	const int32 FireIndex = CoatLines.Lines.IndexOfByPredicate([](const FAcUiRichTooltipLine& Line) { return Line.Text.ToString() == TEXT("Fire"); });
	const int32 ColdIndex = CoatLines.Lines.IndexOfByPredicate([](const FAcUiRichTooltipLine& Line) { return Line.Text.ToString() == TEXT("Cold"); });
	TestTrue(TEXT("eight protections, fire before cold"), FireIndex != INDEX_NONE && ColdIndex == FireIndex + 1);
	const FAcUiRichTooltipLine* Nether = FindRow(CoatLines, TEXT("Nether"));
	TestTrue(TEXT("a harmful protection in the negative tone"), Nether != nullptr && Nether->Tone == EAcUiTone::Negative);

	// A creature: health, stamina and mana as current / max.
	FAcUiAppraisal Drudge = Appraised(0x80000013);
	Drudge.bHasCreature = true;
	Drudge.CreatureHealth = 42;
	Drudge.CreatureHealthMax = 55;
	Drudge.CreatureStamina = 30;
	Drudge.CreatureStaminaMax = 40;
	Drudge.CreatureMana = 10;
	Drudge.CreatureManaMax = 20;
	const FAcUiRichTooltipContent DrudgeLines = AcTargetAppraisalContent::Build(Drudge, nullptr, nullptr);
	TestTrue(TEXT("a Creature section"), HasSection(DrudgeLines, TEXT("Creature")));
	const FAcUiRichTooltipLine* Health = FindRow(DrudgeLines, TEXT("Health"));
	TestTrue(TEXT("health as current / max"), Health != nullptr && Health->Value.ToString() == TEXT("42 / 55"));
	TestNotNull(TEXT("stamina"), FindRow(DrudgeLines, TEXT("Stamina")));
	TestNotNull(TEXT("mana"), FindRow(DrudgeLines, TEXT("Mana")));
	TestNull(TEXT("attributes unavailable, no invented zero"), FindRow(DrudgeLines, TEXT("Strength")));
	Drudge.bHasCreatureAttributes = true;
	Drudge.CreatureStrength = 212;
	Drudge.CreatureEndurance = 170;
	Drudge.CreatureCoordination = 195;
	Drudge.CreatureQuickness = 120;
	Drudge.CreatureFocus = 220;
	Drudge.CreatureSelf = 230;
	const FAcUiRichTooltipContent Attributes = AcTargetAppraisalContent::Build(Drudge, nullptr, nullptr);
	const FString AttributeText = Attributes.ToText().ToString();
	TestTrue(TEXT("the Creature section lists all six attributes in display order"),
		AttributeText.Contains(TEXT("Creature\nStrength: 212\nEndurance: 170\nCoordination: 195\nQuickness: 120\nFocus: 220\nSelf: 230\nHealth: 42 / 55")));
	Drudge.CreatureStrength = 0;
	const FAcUiRichTooltipContent Partial = AcTargetAppraisalContent::Build(Drudge, nullptr, nullptr);
	const FAcUiRichTooltipLine* UnknownAttribute = FindRow(Partial, TEXT("Strength"));
	TestTrue(TEXT("an unknown attribute keeps its row as retail's ??? (#2283), muted"), UnknownAttribute != nullptr &&
		UnknownAttribute->Value.ToString() == TEXT("???") && UnknownAttribute->Tone == EAcUiTone::Muted);
	TestTrue(TEXT("and the order holds"), Partial.ToText().ToString().Contains(
		TEXT("Creature\nStrength: ???\nEndurance: 170\nCoordination: 195")));
	TestNotNull(TEXT("other available attributes stay visible"), FindRow(Partial, TEXT("Endurance")));
	Drudge.bSuccess = false;
	const FString FailedCreatureText = AcTargetAppraisalContent::Build(Drudge, nullptr, nullptr).ToText().ToString();
	TestTrue(TEXT("the failure keeps the reported health share without publishing exact health"),
		FailedCreatureText.Contains(TEXT("Appraisal failed.")) && FailedCreatureText.Contains(TEXT("Health: 76%")) &&
		!FailedCreatureText.Contains(TEXT("42 / 55")));
	TestTrue(TEXT("even populated attributes and other vitals are unknown on failure"),
		FailedCreatureText.Contains(TEXT("Endurance: ???")) && FailedCreatureText.Contains(TEXT("Stamina: ???")) &&
		FailedCreatureText.Contains(TEXT("Mana: ???")));
	Drudge.CreatureHealthMax = 0;
	TestTrue(TEXT("no denominator leaves health unknown"),
		AcTargetAppraisalContent::Build(Drudge, nullptr, nullptr).ToText().ToString().Contains(TEXT("Health: ???")));

	// Spells (named by the Magic model) and an inscription come from the object's detail record.
	UAcMagicDomain* MagicDomain = FAcUiModelTestAccess::MakeMagicDomain();
	FAcMagicSpellValue Bane;
	Bane.SpellId = 0x0301;
	Bane.Name = TEXT("Blade Bane IV");
	FAcUiModelTestAccess::SetMagic(*MagicDomain->GetModel(), {Bane});
	FAcUiInventoryDetail Detail;
	Detail.Iid = Coat.Iid;
	Detail.MagicState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
	Detail.Spells = {0x0301, 0x0999};
	Detail.TextState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
	Detail.Text = TEXT("For my brother.");
	const FAcUiRichTooltipContent Enchanted = AcTargetAppraisalContent::Build(Coat, &Detail, MagicDomain->GetModel());
	TestTrue(TEXT("a Spells section"), HasSection(Enchanted, TEXT("Spells")));
	TestNotNull(TEXT("a known spell by its name"), FindRow(Enchanted, TEXT("Blade Bane IV")));
	const FAcUiRichTooltipLine* Unknown = FindRow(Enchanted, TEXT("Unknown spell"));
	TestTrue(TEXT("an unnamed one, muted"), Unknown != nullptr && Unknown->Tone == EAcUiTone::Muted);
	TestTrue(TEXT("an Inscription section"), HasSection(Enchanted, TEXT("Inscription")));
	TestTrue(TEXT("the inscription's words"), Enchanted.ToText().ToString().Contains(TEXT("For my brother.")));

	// A detail record for another object, or none, adds no spells or inscription.
	FAcUiInventoryDetail Other = Detail;
	Other.Iid = 0x80000099;
	const FAcUiRichTooltipContent Mismatched = AcTargetAppraisalContent::Build(Coat, &Other, MagicDomain->GetModel());
	TestFalse(TEXT("another object's spells are not this one's"), HasSection(Mismatched, TEXT("Spells")));
	TestFalse(TEXT("nor its inscription"), HasSection(Mismatched, TEXT("Inscription")));
	TestTrue(TEXT("a missing record shows the appraisal's lines alone"),
		AcTargetAppraisalContent::Build(Coat, nullptr, nullptr) == CoatLines);

	const FAcUiRichTooltipContent Bare = AcTargetAppraisalContent::Build(Appraised(0x80000014), nullptr, nullptr);
	TestEqual(TEXT("an appraisal with nothing to tell says so"), Bare.ToText().ToString(), FString(TEXT("Nothing more to tell.")));

	// #3173: the lines while the player's Examine waits.
	TestTrue(TEXT("not waiting, no lines"), AcTargetAppraisalContent::BuildWait(AcTargetHud::EDetailsWait::None).IsEmpty());
	TestEqual(TEXT("waiting reads Appraising..."),
		AcTargetAppraisalContent::BuildWait(AcTargetHud::EDetailsWait::Appraising).ToText().ToString(), FString(TEXT("Appraising...")));
	const FAcUiRichTooltipContent NoAnswer = AcTargetAppraisalContent::BuildWait(AcTargetHud::EDetailsWait::NoAnswer);
	TestTrue(TEXT("no answer says so, in the warning tone"), NoAnswer.Lines.Num() == 1 &&
		NoAnswer.Lines[0].Tone == EAcUiTone::Warning && NoAnswer.ToText().ToString().Contains(TEXT("didn't come back")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailExamineMagicOrderTest,
	"Mattekar.UI.TargetHud.RetailExamineMagicOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailExamineMagicOrderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTargetHudTests;
	UAcMagicDomain* MagicDomain = FAcUiModelTestAccess::MakeMagicDomain();
	FAcMagicSpellValue Impenetrability;
	Impenetrability.SpellId = 1485;
	Impenetrability.Name = TEXT("Impenetrability V");
	Impenetrability.Description = TEXT("Raises armor.");
	FAcMagicSpellValue PiercingBane;
	PiercingBane.SpellId = 1573;
	PiercingBane.Name = TEXT("Piercing Bane V");
	FAcMagicSpellValue AcidLure;
	AcidLure.SpellId = 1504;
	AcidLure.Name = TEXT("Acid Lure VI");
	AcidLure.Description = TEXT("Weakens acid protection.");
	const int64 AppliedAcidLure = 0x80000000u | static_cast<uint32>(AcidLure.SpellId);
	FAcUiModelTestAccess::SetMagic(*MagicDomain->GetModel(), {Impenetrability, PiercingBane, AcidLure});

	FAcUiAppraisal Appraisal = Appraised(0x80000015);
	Appraisal.bHasArmorLevel = true;
	Appraisal.ArmorLevel = 150;
	FAcUiInventoryDetail Detail;
	Detail.Iid = Appraisal.Iid;
	Detail.State = EAcUiInventoryDetailState::Known;
	Detail.MagicState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
	Detail.Spells = {Impenetrability.SpellId, AppliedAcidLure, PiercingBane.SpellId};
	Detail.Extras.PresentMask = AC_ITEM_DETAIL_EXTRA_READ;
	Detail.Extras.ItemFlags = AC_ITEM_DETAIL_ITEM_DYEABLE;
	Detail.Values.SetNumZeroed(AC_ITEM_DETAIL_VALUE_COUNT);
	Detail.ValuePresentMask |= 1u << AC_ITEM_DETAIL_VALUE_SPELLCRAFT;
	Detail.Values[AC_ITEM_DETAIL_VALUE_SPELLCRAFT] = 260;
	const auto BuildRetail = [&]()
	{
		return AcTargetAppraisalContent::Build(Appraisal, &Detail, MagicDomain->GetModel(), nullptr, nullptr,
			AcTargetAppraisalContent::EStyle::RetailExamination).ToText().ToString();
	};
	const FString Mixed = BuildRetail();
	const int32 Summary = Mixed.Find(TEXT("Spells: Impenetrability V, Piercing Bane V"));
	const int32 Properties = Mixed.Find(TEXT("Properties: Dyeable"));
	const int32 Spellcraft = Mixed.Find(TEXT("Spellcraft: 260"));
	const int32 Descriptions = Mixed.Find(TEXT("Spell Descriptions:"));
	const int32 OwnDescription = Mixed.Find(TEXT("Raises armor."));
	const int32 Enchantments = Mixed.Find(TEXT("Enchantments:"));
	const int32 EnchantmentDescription = Mixed.Find(TEXT("Weakens acid protection."));
	TestTrue(TEXT("the short summary lists only intrinsic spells, in order, before Properties"),
		Summary != INDEX_NONE && Summary < Properties);
	TestTrue(TEXT("item facts precede the spell descriptions and applied enchantments"),
		Properties != INDEX_NONE && Properties < Spellcraft && Spellcraft < Descriptions
		&& Descriptions < OwnDescription && OwnDescription < Enchantments && Enchantments < EnchantmentDescription);

	Detail.Spells = {AppliedAcidLure};
	Detail.ValuePresentMask = 0;
	const FString EnchantmentOnly = BuildRetail();
	const int32 TunicProperties = EnchantmentOnly.Find(TEXT("Properties: Dyeable"));
	TestTrue(TEXT("an enchantment-only item keeps Properties above its enchantments"),
		TunicProperties != INDEX_NONE && TunicProperties < EnchantmentOnly.Find(TEXT("Enchantments:")));
	TestFalse(TEXT("an enchantment-only item has no intrinsic spell summary"), EnchantmentOnly.Contains(TEXT("Spells:")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetHudRetailBookPageCountTest,
	"Mattekar.UI.TargetHud.RetailBookPageCount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetHudRetailBookPageCountTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FAcUiAppraisal Appraisal = AcTargetHudTests::Appraised(0x80000014);
	FAcUiInventoryDetail Book{};
	Book.Iid = Appraisal.Iid;
	Book.State = EAcUiInventoryDetailState::Known;
	Book.Extras.PresentMask = AC_ITEM_DETAIL_EXTRA_BONDED;
	Book.Extras.Bonded = 1;
	Book.Extras.Use.Present = AC_ITEM_USE_PAGES;
	Book.Extras.Use.PagesUsed = 2;
	Book.Extras.Use.PagesMax = 50;

	using namespace AcTargetAppraisalContent;
	const FString RetailText = Build(Appraisal, &Book, nullptr, nullptr, nullptr, EStyle::RetailExamination).ToText().ToString();
	TestEqual(TEXT("Retail puts an unlabelled page count after properties"),
		RetailText, FString(TEXT("Properties: Bonded\n2 of 50 pages full.")));
	const FString TargetText = Build(Appraisal, &Book, nullptr).ToText().ToString();
	TestEqual(TEXT("Target details keep their labelled row"),
		TargetText, FString(TEXT("Pages: 2 of 50 full\nProperties: Bonded.")));
	Book.Extras.Use.PagesUsed = 0;
	TestTrue(TEXT("Retail shows the count of a blank book"),
		Build(Appraisal, &Book, nullptr, nullptr, nullptr, EStyle::RetailExamination).ToText().ToString().EndsWith(TEXT("0 of 50 pages full.")));
	Book.Extras.Use.Present = 0;
	TestEqual(TEXT("Retail omits an absent count"),
		Build(Appraisal, &Book, nullptr, nullptr, nullptr, EStyle::RetailExamination).ToText().ToString(),
		FString(TEXT("Properties: Bonded")));
	return true;
}

// #3804: retail's player and creature examine panels -- the words the bridge packs on the appraisal (v156) and
// the Details lines they become.
namespace AcTargetHudTests
{
	/** Pack one examine entry as the bridge does: kind, tone, label NUL, value NUL. */
	void PackExamine(AcUiAppraisal& Wire, uint8 Kind, uint8 Tone, const char* Label, const char* Value)
	{
		char* Write = Wire.examine_text + Wire.examine_bytes;
		*Write++ = static_cast<char>(Kind);
		*Write++ = static_cast<char>(Tone);
		const int32 LabelBytes = FCStringAnsi::Strlen(Label) + 1;
		const int32 ValueBytes = FCStringAnsi::Strlen(Value) + 1;
		FMemory::Memcpy(Write, Label, LabelBytes);
		FMemory::Memcpy(Write + LabelBytes, Value, ValueBytes);
		Wire.examine_bytes += 2 + LabelBytes + ValueBytes;
		++Wire.examine_count;
	}

	FAcUiExamineEntry Examine(EAcUiExamineKind Kind, const TCHAR* Value, const TCHAR* Label = TEXT(""),
		EAcUiExamineTone Tone = EAcUiExamineTone::Plain)
	{
		FAcUiExamineEntry Entry;
		Entry.Kind = Kind;
		Entry.Tone = Tone;
		Entry.Label = Label;
		Entry.Value = Value;
		return Entry;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetHudPlayerExamineTest,
	"Mattekar.UI.TargetHud.PlayerExamine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetHudPlayerExamineTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTargetHudTests;

	// The reader decodes the packed entries in order; one that runs past the bytes in use ends the list.
	AcUiAppraisal Wire{};
	PackExamine(Wire, AC_UI_EXAMINE_HERITAGE, AC_UI_EXAMINE_TONE_PLAIN, "", "Male Sho");
	PackExamine(Wire, AC_UI_EXAMINE_LINE, AC_UI_EXAMINE_TONE_RIVAL_SOCIETY, "Society:", "Eldrytch Web ~ Adept");
	PackExamine(Wire, AC_UI_EXAMINE_LINE, AC_UI_EXAMINE_TONE_PLAIN, "", "");
	TArray<FAcUiExamineTextEntry> Decoded;
	AcDecodeExamineText(Wire.examine_text, Wire.examine_bytes, Wire.examine_count, Decoded);
	TestEqual(TEXT("every entry decodes"), Decoded.Num(), 3);
	TestTrue(TEXT("a headline: its kind and value, no label"), Decoded.Num() == 3 &&
		Decoded[0].Kind == AC_UI_EXAMINE_HERITAGE && Decoded[0].Label.IsEmpty() && Decoded[0].Value == TEXT("Male Sho"));
	TestTrue(TEXT("a row: its label, value and tone"), Decoded.Num() == 3 && Decoded[1].Kind == AC_UI_EXAMINE_LINE &&
		Decoded[1].Tone == AC_UI_EXAMINE_TONE_RIVAL_SOCIETY && Decoded[1].Label == TEXT("Society:") &&
		Decoded[1].Value == TEXT("Eldrytch Web ~ Adept"));
	TestTrue(TEXT("a spacer row"), Decoded.Num() == 3 && Decoded[2].Label.IsEmpty() && Decoded[2].Value.IsEmpty());
	TArray<FAcUiExamineTextEntry> Cut;
	AcDecodeExamineText(Wire.examine_text, Wire.examine_bytes - 3, Wire.examine_count, Cut);
	TestEqual(TEXT("an entry past the bytes in use is not read"), Cut.Num(), 2);

	// A player: the headlines under the name in retail's order, then Creature, then the misc rows.
	FAcUiAppraisal Player = Appraised(0x50000036);
	Player.bHasName = true;
	Player.Name = TEXT("+Kaito Ren");
	Player.bHasCreature = true;
	Player.CreatureHealth = 100;
	Player.CreatureHealthMax = 100;
	Player.Examine = {
		Examine(EAcUiExamineKind::Line, TEXT("")),
		Examine(EAcUiExamineKind::Line, TEXT("Eldrytch Web ~ Adept"), TEXT("Society:"), EAcUiExamineTone::RivalSociety),
		Examine(EAcUiExamineKind::Line, TEXT("")),
		Examine(EAcUiExamineKind::Line, TEXT("AL: 0/100/100"), TEXT("Head/Chest/Groin")),
		Examine(EAcUiExamineKind::Line, TEXT(""), TEXT("* = Unenchantable")),
		Examine(EAcUiExamineKind::Title, TEXT("+Kaito Ren")),
		Examine(EAcUiExamineKind::Heritage, TEXT("Male Sho")),
		Examine(EAcUiExamineKind::Profession, TEXT("Life Caster")),
		Examine(EAcUiExamineKind::PkStatus, TEXT("Non-Player Killer")),
	};
	const FAcUiRichTooltipContent Lines = AcTargetAppraisalContent::Build(Player, nullptr, nullptr);
	const FString Text = Lines.ToText().ToString();
	TestTrue(TEXT("heritage, profession and PK status lead, in retail's words"),
		Text.StartsWith(TEXT("Male Sho\nLife Caster\nNon-Player Killer\nCreature\n")));
	TestFalse(TEXT("a title that is only the name is not repeated"), Text.Contains(TEXT("+Kaito Ren")));
	TestTrue(TEXT("the rows follow the Creature lines, in order"),
		Text.EndsWith(TEXT("Health: 100 / 100\nStamina: 0 / 0\nMana: 0 / 0\nSociety: Eldrytch Web ~ Adept\n"
			"Head/Chest/Groin: AL: 0/100/100\n* = Unenchantable")));
	const FAcUiRichTooltipLine* Society = FindRow(Lines, TEXT("Society"));
	TestTrue(TEXT("a rival society in the negative tone, its label without the colon"),
		Society != nullptr && Society->Tone == EAcUiTone::Negative);
	const int32 SocietyIndex = Lines.Lines.IndexOfByPredicate([](const FAcUiRichTooltipLine& Line)
	{
		return Line.Text.ToString() == TEXT("Society");
	});
	TestTrue(TEXT("a rule before the rows, none doubled by the leading spacer"), SocietyIndex > 0 &&
		Lines.Lines[SocietyIndex - 1].Kind == EAcUiRichTooltipLineKind::Separator &&
		Lines.Lines[SocietyIndex - 2].Kind != EAcUiRichTooltipLineKind::Separator);
	TestTrue(TEXT("a spacer between rows is a rule"), Lines.Lines.IsValidIndex(SocietyIndex + 2) &&
		Lines.Lines[SocietyIndex + 1].Kind == EAcUiRichTooltipLineKind::Separator);

	// An allegiance rank title is more than the name: it shows. A truncated panel says so.
	Player.Examine[5].Value = TEXT("Knight +Kaito Ren");
	Player.bExamineTruncated = true;
	const FString Ranked = AcTargetAppraisalContent::Build(Player, nullptr, nullptr).ToText().ToString();
	TestTrue(TEXT("the rank title first"), Ranked.StartsWith(TEXT("Knight +Kaito Ren\nMale Sho\n")));
	TestTrue(TEXT("a cut panel ends with And more."), Ranked.EndsWith(TEXT("* = Unenchantable\nAnd more.")));

	// A creature: its type under the name.
	FAcUiAppraisal Drudge = Appraised(0x80000E75);
	Drudge.bHasCreature = true;
	Drudge.Examine = {Examine(EAcUiExamineKind::Species, TEXT("Drudge"))};
	TestTrue(TEXT("a creature's type leads"),
		AcTargetAppraisalContent::Build(Drudge, nullptr, nullptr).ToText().ToString().StartsWith(TEXT("Drudge\nCreature\n")));
	return true;
}

// An item with a known detail record: the Details show everything retail's examine panel does, in the item
// tooltip's full-detail lines (AcItemExamineLines), whether or not the player holds it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetHudItemExamineLinesTest,
	"Mattekar.UI.TargetHud.ItemExamineLines",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetHudItemExamineLinesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTargetHudTests;
	// A ground item: the Inventory keeps only the record's detail half; the appraisal's numbers come with it.
	FAcUiAppraisal Axe = Appraised(0x80000021);
	Axe.bHasValue = true;
	Axe.Value = 1500;
	Axe.bHasEncumbrance = true;
	Axe.Encumbrance = 350;
	Axe.bHasWorkmanship = true;
	Axe.Workmanship = 7;
	Axe.bHasWeapon = true;
	Axe.WeaponDamage = 30;
	Axe.DamageVariance = 0.5f;
	Axe.DamageType = 0x1;
	Axe.WeaponTime = 40;

	FAcUiInventoryDetail Record;
	Record.Iid = Axe.Iid;
	Record.Values.SetNumZeroed(AC_ITEM_DETAIL_VALUE_COUNT);
	Record.State = EAcUiInventoryDetailState::Known;
	Record.MagicState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
	const auto SetValue = [&Record](int32 Slot, int32 Value)
	{
		Record.Values[Slot] = Value;
		Record.ValuePresentMask |= 1 << Slot;
	};
	SetValue(AC_ITEM_DETAIL_VALUE_MATERIAL_TYPE, 64);
	SetValue(AC_ITEM_DETAIL_VALUE_TINKER_COUNT, 3);
	SetValue(AC_ITEM_DETAIL_VALUE_EQUIPMENT_SET, 17);
	SetValue(AC_ITEM_DETAIL_VALUE_WIELD_REQUIREMENTS, 7);
	SetValue(AC_ITEM_DETAIL_VALUE_WIELD_DIFFICULTY, 100);
	SetValue(AC_ITEM_DETAIL_VALUE_CURRENT_MANA, 1200);
	SetValue(AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA, 2000);
	Record.Extras.PresentMask = AC_ITEM_DETAIL_EXTRA_READ;
	Record.Extras.ItemFlags = AC_ITEM_DETAIL_ITEM_RETAINED;
	Record.Extras.Examine.Present = AC_ITEM_EXAMINE_DESCRIPTION | AC_ITEM_EXAMINE_TINKER;
	Record.Extras.Examine.Description = TEXT("Forged in the deep halls.");
	Record.Extras.Examine.LastTinkeredBy = TEXT("TinkerOne");
	Record.Spells = {0x0301};

	UAcMagicDomain* MagicDomain = FAcUiModelTestAccess::MakeMagicDomain();
	FAcMagicSpellValue Bane;
	Bane.SpellId = 0x0301;
	Bane.Name = TEXT("Blood Drinker VI");
	Bane.Description = TEXT("Increases a weapon's damage.");
	FAcUiModelTestAccess::SetMagic(*MagicDomain->GetModel(), {Bane});

	const FAcUiRichTooltipContent Lines = AcTargetAppraisalContent::Build(Axe, &Record, MagicDomain->GetModel());
	const FString Text = Lines.ToText().ToString();
	TestTrue(TEXT("its value, from the appraisal"), Text.Contains(TEXT("Value: 1,500")));
	TestTrue(TEXT("its burden, from the appraisal"), Text.Contains(TEXT("Burden: 350")));
	TestNotNull(TEXT("its material"), FindRow(Lines, TEXT("Material")));
	TestNotNull(TEXT("its tinkering"), FindRow(Lines, TEXT("Tinkered")));
	TestTrue(TEXT("who last tinkered it"), Text.Contains(TEXT("Last tinkered by TinkerOne.")));
	TestNotNull(TEXT("its set"), FindRow(Lines, TEXT("Set")));
	TestTrue(TEXT("a Weapon section"), HasSection(Lines, TEXT("Weapon")));
	const FAcUiRichTooltipLine* Damage = FindRow(Lines, TEXT("Damage"));
	TestTrue(TEXT("its damage range and type"), Damage != nullptr && Damage->Value.ToString() == TEXT("15-30, slashing"));
	TestFalse(TEXT("no armor at armor level 0"), HasSection(Lines, TEXT("Armor")));
	TestTrue(TEXT("a Spells section"), HasSection(Lines, TEXT("Spells")));
	TestTrue(TEXT("each spell's description under it (full detail)"), Text.Contains(TEXT("Increases a weapon's damage.")));
	const FAcUiRichTooltipLine* Mana = FindRow(Lines, TEXT("Mana"));
	TestTrue(TEXT("its mana"), Mana != nullptr && Mana->Value.ToString() == TEXT("1,200 / 2,000"));
	TestTrue(TEXT("a Requirements section"), HasSection(Lines, TEXT("Requirements")));
	const FAcUiRichTooltipLine* Wield = FindRow(Lines, TEXT("Wield"));
	TestTrue(TEXT("its wield requirement"), Wield != nullptr && Wield->Value.ToString() == TEXT("Level 100"));
	TestTrue(TEXT("its rarer properties"), Text.Contains(TEXT("Retained")));
	TestTrue(TEXT("its description, last"), Text.EndsWith(TEXT("Forged in the deep halls.")));
	TestFalse(TEXT("no name line (the frame's title says it)"), Text.Contains(TEXT("Name:")));

	// A creature's record never reads as an item's: its Creature section stays.
	FAcUiAppraisal Drudge = Appraised(0x80000022);
	Drudge.bHasCreature = true;
	Drudge.CreatureHealth = 42;
	Drudge.CreatureHealthMax = 55;
	FAcUiInventoryDetail CreatureRecord = Record;
	CreatureRecord.Iid = Drudge.Iid;
	const FAcUiRichTooltipContent CreatureLines = AcTargetAppraisalContent::Build(Drudge, &CreatureRecord, MagicDomain->GetModel());
	TestTrue(TEXT("a creature keeps its Creature section"), HasSection(CreatureLines, TEXT("Creature")));
	TestNull(TEXT("and shows no item requirements"), FindRow(CreatureLines, TEXT("Wield")));
	// A stale record (the item left the Inventory mid-request) stays on the appraisal's lines: no old detail shown.
	FAcUiInventoryDetail Stale = Record;
	Stale.State = EAcUiInventoryDetailState::Stale;
	const FAcUiRichTooltipContent StaleLines = AcTargetAppraisalContent::Build(Axe, &Stale, MagicDomain->GetModel());
	TestTrue(TEXT("a stale record still shows the appraisal's value"), StaleLines.ToText().ToString().Contains(TEXT("Value: 1,500")));
	TestNull(TEXT("but not its old material"), FindRow(StaleLines, TEXT("Material")));
	// Nor does one known only by its item type (the client had no creature to read).
	FAcUiAppraisal Typed = Appraised(Drudge.Iid);
	Typed.bHasItemType = true;
	Typed.ItemType = 0x10;
	TestNull(TEXT("a creature by its item type shows no item lines"),
		FindRow(AcTargetAppraisalContent::Build(Typed, &CreatureRecord, MagicDomain->GetModel()), TEXT("Wield")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetHudExpanderTest,
	"Mattekar.UI.TargetHud.Expander",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetHudExpanderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcTargetHud::EDetailsWait;
	AcTargetHud::FDetailsState State;
	State.OnSelection(0x80000002);
	TestFalse(TEXT("collapsed at first"), State.IsExpanded());
	TestFalse(TEXT("an appraisal nobody asked for here does not open it"), State.OnAppraisal(0x80000002));
	TestFalse(TEXT("so it stays collapsed"), State.IsExpanded());

	// #3173: the click opens it at once and waits for the answer.
	TestTrue(TEXT("Examine of the selection opens it"), State.OnExamine(0x80000002, 100.0));
	TestTrue(TEXT("expanded on the click"), State.IsExpanded());
	TestTrue(TEXT("waiting for the answer"), State.GetWait() == EDetailsWait::Appraising);
	TestFalse(TEXT("another object's appraisal is not the answer"), State.OnAppraisal(0x80000003));
	TestTrue(TEXT("still waiting"), State.GetWait() == EDetailsWait::Appraising);
	TestTrue(TEXT("the answer to Examine ends the wait"), State.OnAppraisal(0x80000002));
	TestTrue(TEXT("no longer waiting"), State.GetWait() == EDetailsWait::None);
	TestTrue(TEXT("and it stays open"), State.IsExpanded());
	TestFalse(TEXT("a deadline past an answered Examine changes nothing"), State.OnTick(1000.0));

	State.OnCloseClicked();
	TestFalse(TEXT("the player's close click closes it"), State.IsExpanded());
	TestFalse(TEXT("a repeat of the answer does not reopen it"), State.OnAppraisal(0x80000002));
	TestFalse(TEXT("still collapsed"), State.IsExpanded());

	// No answer in time: the wait says so, and a late answer still ends it.
	State.OnExamine(0x80000002, 200.0);
	State.OnCloseClicked();
	TestFalse(TEXT("before the deadline nothing changes"), State.OnTick(201.0));
	TestTrue(TEXT("the deadline passing changes the wait"), State.OnTick(210.0));
	TestTrue(TEXT("to no answer"), State.GetWait() == EDetailsWait::NoAnswer);
	TestFalse(TEXT("only once"), State.OnTick(211.0));
	TestFalse(TEXT("the player's collapse during the wait holds"), State.IsExpanded());
	TestTrue(TEXT("a late answer is still the answer"), State.OnAppraisal(0x80000002));
	TestTrue(TEXT("and ends the wait"), State.GetWait() == EDetailsWait::None);
	TestFalse(TEXT("without reopening what the player collapsed"), State.IsExpanded());

	State.OnExamine(0x80000002, 300.0);
	State.OnSelection(0x80000003);
	TestTrue(TEXT("a new selection ends the wait"), State.GetWait() == EDetailsWait::None);
	TestFalse(TEXT("an Examine of the last selection is no longer answered"), State.OnAppraisal(0x80000002));
	TestFalse(TEXT("nor is the new selection's own appraisal an answer"), State.OnAppraisal(0x80000003));
	TestFalse(TEXT("and no deadline passes for it"), State.OnTick(1000.0));
	TestTrue(TEXT("the click had opened it"), State.IsExpanded());

	State.OnCloseClicked();
	State.OnSelection(0x80000004);
	TestFalse(TEXT("the player's close holds across selections"), State.IsExpanded());
	State.OnExamine(0x80000004, 350.0);
	State.OnSelection(0x80000005);
	TestTrue(TEXT("so does their opening it (for the session)"), State.IsExpanded());

	State.OnCloseClicked();
	TestFalse(TEXT("an Examine of something not shown does nothing"), State.OnExamine(0x80000099, 400.0));
	TestFalse(TEXT("it stays collapsed"), State.IsExpanded());
	TestTrue(TEXT("and waits for nothing"), State.GetWait() == EDetailsWait::None);
	TestFalse(TEXT("nor with nothing selected"), State.OnExamine(0, 400.0));
	return true;
}

// #3173: clicking Examine opens the frame's Details on the click, with the selection's known appraisal at once or
// "Appraising..." until the answer lands; the answer then shows its lines.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetHudExamineOpensDetailsTest,
	"Mattekar.UI.TargetHud.ExamineOpensDetails",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetHudExamineOpensDetailsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTargetHudTests;
	constexpr int64 DrudgeIid = 0x80000031;
	constexpr int64 SwordIid = 0x80000032;
	FHudLayoutTestViewport Viewport;
	UAcUiModel* Model = NewObject<UAcUiModel>();
	UAcUiInventoryModel* Inventory = NewObject<UAcUiInventoryModel>();
	UAcMagicDomain* MagicDomain = FAcUiModelTestAccess::MakeMagicDomain();
	UAcTargetHudWidget* Hud = CreateWidget<UAcTargetHudWidget>(Viewport.World, UAcTargetHudWidget::StaticClass());
	if (!TestNotNull(TEXT("the target frame is created"), Hud))
	{
		return false;
	}
	ON_SCOPE_EXIT { Hud->RemoveFromParent(); };
	NewObject<UAcUiWindowManager>()->Present(Hud);
	FAcTargetHudWidgetTestAccess::BindModels(*Hud, *Model, *Inventory, *MagicDomain->GetModel());
	UWidget* Details = Hud->WidgetTree->FindWidget(TEXT("TargetDetailsPlate"));
	if (!TestNotNull(TEXT("the frame has its Details plate"), Details))
	{
		return false;
	}
	auto Shown = [Details]() { return Details->GetVisibility() != ESlateVisibility::Collapsed; };

	// The background appraisal already answered for the selection: the click shows its lines at once.
	FAcUiModelTestAccess::ChangeSelection(*Model, Selected(DrudgeIid));
	FAcUiAppraisal Drudge = Appraised(DrudgeIid);
	Drudge.bHasCreature = true;
	Drudge.CreatureHealth = 42;
	Drudge.CreatureHealthMax = 55;
	FAcUiModelTestAccess::ReceiveAppraisal(*Model, Drudge);
	TestFalse(TEXT("a background appraisal opens nothing"), Shown());
	FAcTargetHudWidgetTestAccess::ClickExamine(*Hud);
	TestTrue(TEXT("the click shows the Details"), Shown());
	TestTrue(TEXT("with the known appraisal's lines"), Hud->GetDetailsContent().ToText().ToString().Contains(TEXT("42 / 55")));
	// #7487: a second Examine with them open never folds them (it refreshes them).
	FAcTargetHudWidgetTestAccess::ClickExamine(*Hud);
	TestTrue(TEXT("Examine again keeps them shown"), Shown());

	// Nothing known yet: the click opens them waiting, and the answer fills them.
	FAcTargetHudWidgetTestAccess::ClickCloseDetails(*Hud);
	TestFalse(TEXT("the close glyph hides them"), Shown());
	FAcUiModelTestAccess::ReceiveAppraisal(*Model, Drudge);
	TestFalse(TEXT("and an appraisal does not bring them back"), Shown());
	FAcUiModelTestAccess::ChangeSelection(*Model, Selected(SwordIid));
	TestFalse(TEXT("a selection with no appraisal shows no Details"), Shown());
	FAcTargetHudWidgetTestAccess::ClickExamine(*Hud);
	TestTrue(TEXT("the click shows them anyway"), Shown());
	TestEqual(TEXT("waiting for the answer"), Hud->GetDetailsContent().ToText().ToString(), FString(TEXT("Appraising...")));
	FAcUiAppraisal Sword = Appraised(SwordIid);
	Sword.bHasValue = true;
	Sword.Value = 1500;
	FAcUiModelTestAccess::ReceiveAppraisal(*Model, Sword);
	TestTrue(TEXT("the answer's lines replace the wait"), Hud->GetDetailsContent().ToText().ToString().Contains(TEXT("Value")));
	TestTrue(TEXT("still shown"), Shown());

	// #7487: open, they stay open and follow the selection: the new target is examined at once.
	FAcUiModelTestAccess::ChangeSelection(*Model, Selected(DrudgeIid + 10));
	TestTrue(TEXT("another selection keeps them shown"), Shown());
	TestEqual(TEXT("waiting for the new target's answer"), Hud->GetDetailsContent().ToText().ToString(),
		FString(TEXT("Appraising...")));
	FAcUiAppraisal Other = Appraised(DrudgeIid + 10);
	Other.bHasValue = true;
	Other.Value = 25;
	FAcUiModelTestAccess::ReceiveAppraisal(*Model, Other);
	TestTrue(TEXT("whose lines replace the wait"), Hud->GetDetailsContent().ToText().ToString().Contains(TEXT("Value")));

	// Closed, a new selection leaves them closed.
	FAcTargetHudWidgetTestAccess::ClickCloseDetails(*Hud);
	FAcUiModelTestAccess::ChangeSelection(*Model, Selected(DrudgeIid));
	TestFalse(TEXT("a selection after the close opens nothing"), Shown());
	return true;
}

// #2299: a stack's title is its count and the client's plural name ("25 Pyreals"), as retail's toolbar
// names its selection; anything else, or a stack whose client name has not arrived, keeps the selection's.
// #7487: the Details stop above the world tooltip's zone only when they would run into it, run to the viewport's bottom
// margin otherwise, and never shrink under a few lines (they overlap what is below, the tooltip drawing over them).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetHudDetailsRoomTest,
	"Mattekar.UI.TargetHud.DetailsRoom",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetHudDetailsRoomTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcTargetHud::ComputeDetailsRoom;
	using AcTargetHud::MinimumDetailsHeight;
	// A 1280x720 layout's bottom-right tooltip zone.
	const FBox2D Tooltip(FVector2D(900.0, 520.0), FVector2D(1272.0, 712.0));
	const FBox2D NoTooltip(ForceInit);

	TestEqual(TEXT("Details over the tooltip's columns stop above it"),
		ComputeDetailsRoom(200.0, 1000.0, 1250.0, 720.0, Tooltip), 520.0f - 8.0f - 200.0f);
	TestEqual(TEXT("Details beside it run to the bottom margin"),
		ComputeDetailsRoom(200.0, 40.0, 380.0, 720.0, Tooltip), 720.0f - 8.0f - 200.0f);
	TestEqual(TEXT("one unit of shared column is enough to stop"),
		ComputeDetailsRoom(200.0, 600.0, 901.0, 720.0, Tooltip), 520.0f - 8.0f - 200.0f);
	TestEqual(TEXT("Details already below its top do not stop at it"),
		ComputeDetailsRoom(560.0, 1000.0, 1250.0, 720.0, Tooltip), 720.0f - 8.0f - 560.0f);
	TestEqual(TEXT("with no tooltip zone (another anchor) they run to the bottom margin"),
		ComputeDetailsRoom(200.0, 1000.0, 1250.0, 720.0, NoTooltip), 720.0f - 8.0f - 200.0f);
	TestEqual(TEXT("a frame low on the screen over the tooltip keeps a few lines"),
		ComputeDetailsRoom(500.0, 1000.0, 1250.0, 720.0, Tooltip), MinimumDetailsHeight);
	TestTrue(TEXT("a few lines is more than one"), MinimumDetailsHeight >= 100.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetHudStackTitleTest,
	"Mattekar.UI.TargetHud.StackTitle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetHudStackTitleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestEqual(TEXT("a stack of 25 reads its count and plural"),
		AcTargetHud::MakeTitle(TEXT("Pyreal"), TEXT("Pyreals"), 25, 0).ToString(), FString(TEXT("25 Pyreals")));
	TestEqual(TEXT("a single one keeps the selection's name"),
		AcTargetHud::MakeTitle(TEXT("Pyreal"), TEXT("Pyreal"), 1, 0).ToString(), FString(TEXT("Pyreal")));
	TestEqual(TEXT("so does an object with no count"),
		AcTargetHud::MakeTitle(TEXT("Drudge Skulker"), TEXT("Drudge Skulker"), 0, 0).ToString(), FString(TEXT("Drudge Skulker")));
	TestEqual(TEXT("and a stack whose client name has not arrived"),
		AcTargetHud::MakeTitle(TEXT("Pyreal"), FString(), 25, 0).ToString(), FString(TEXT("Pyreal")));
	TestEqual(TEXT("a large stack groups its digits"),
		AcTargetHud::MakeTitle(TEXT("Pyreal"), TEXT("Pyreals"), 2420, 0).ToString(), FText::Format(FText::FromString(TEXT("{0} Pyreals")),
			FText::AsNumber(2420)).ToString());
	// #6566: retail's toolbar writes "%d", so the Original View toolbar's 1,000 arrows read "1000 Arrows".
	TestEqual(TEXT("plain digits do not group a large stack"),
		AcTargetHud::MakeTitle(TEXT("Arrow"), TEXT("Arrows"), 1000, 0, AcTargetHud::ETitleDigits::Plain).ToString(),
		FString(TEXT("1000 Arrows")));
	return true;
}

// #2301: a coin stack the player owns reads retail's "%d %hs (of %d)" (gmToolbarUI::HandleSelectionChanged, RVA
// 0x3B58B8), the third number the player's coin total: every Pyreal stack held, in any pack. The count is the
// pack's; one coin reads the singular; a stack of more waits for the client's plural; a stack on the ground or
// in a chest, or another stack the player owns, reads as before.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetHudOwnedCoinTitleTest,
	"Mattekar.UI.TargetHud.OwnedCoinTitle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetHudOwnedCoinTitleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr uint32 PlayerIid = 0x50000001u;
	constexpr int64 PackIid = 0x80000010;
	constexpr int64 Purse = 0x80000201;
	constexpr int64 Spare = 0x80000202;
	constexpr int64 Single = 0x80000203;
	constexpr int64 Arrows = 0x80000204;
	constexpr int64 Ground = 0x8000320D;
	auto Item = [](int64 Iid, const TCHAR* Name, int64 Parent, int32 Ordinal, int32 Stack, int64 Wcid)
	{
		FAcUiInventoryItem Out;
		Out.Iid = Iid;
		Out.Wcid = Wcid;
		Out.Name = Name;
		Out.ParentIid = Parent;
		Out.Ordinal = Ordinal;
		Out.StackSize = Stack;
		Out.MaxStackSize = 25000;
		return Out;
	};
	FAcUiInventoryItem Pack = Item(PackIid, TEXT("Pack"), PlayerIid, 0, 1, 136);
	Pack.bContainerSlot = true;
	TArray<FAcUiInventoryItem> Items = {Pack, Item(Purse, TEXT("Pyreal"), PlayerIid, 0, 2370, 273),
		Item(Spare, TEXT("Pyreal"), PackIid, 0, 2749, 273), Item(Single, TEXT("Pyreal"), PackIid, 1, 1, 273),
		Item(Arrows, TEXT("Arrow"), PlayerIid, 1, 40, 300)};
	UAcUiInventoryModel* Inventory = NewObject<UAcUiInventoryModel>();
	TestEqual(TEXT("no snapshot, no coins"), Inventory->CountHeld(273), int64(0));
	const int32 Count = Items.Num();
	Inventory->ReplaceSnapshot(true, true, 0, 1, 1, PlayerIid, 7, 500, 10000, 0, 100, 6, 102, 7, Count, 0, Count,
		MoveTemp(Items));
	TestEqual(TEXT("the coin total counts every Pyreal held, in any pack"), Inventory->CountHeld(273), int64(5120));

	auto Named = [](const TCHAR* Name, uint32 Stack)
	{
		FAcWorldNameEntry Entry;
		Entry.Name = Name;
		Entry.StackSize = Stack;
		Entry.MaxStackSize = 25000u;
		return Entry;
	};
	auto Grouped = [](const TCHAR* Format, int64 First, int64 Second)
	{
		return FText::Format(FText::FromString(Format), FText::AsNumber(First), FText::AsNumber(Second)).ToString();
	};
	const FAcWorldNameEntry Pyreals = Named(TEXT("Pyreals"), 2370u);
	TestEqual(TEXT("an owned stack reads its count, plural and the coin total"),
		AcTargetHud::MakeSelectionTitle(TEXT("Pyreal"), &Pyreals, Inventory, Purse).ToString(),
		Grouped(TEXT("{0} Pyreals (of {1})"), 2370, 5120));
	TestEqual(TEXT("with plain digits, as retail's toolbar writes both numbers (#6566)"),
		AcTargetHud::MakeSelectionTitle(TEXT("Pyreal"), &Pyreals, Inventory, Purse, AcTargetHud::ETitleDigits::Plain)
			.ToString(), FString(TEXT("2370 Pyreals (of 5120)")));
	const FAcWorldNameEntry Stale = Named(TEXT("Pyreals"), 2000u);
	TestEqual(TEXT("its count is the pack's, though the query heard another"),
		AcTargetHud::MakeSelectionTitle(TEXT("Pyreal"), &Stale, Inventory, Purse).ToString(),
		Grouped(TEXT("{0} Pyreals (of {1})"), 2370, 5120));
	TestEqual(TEXT("one coin reads the singular, as retail's"),
		AcTargetHud::MakeSelectionTitle(TEXT("Pyreal"), nullptr, Inventory, Single).ToString(),
		Grouped(TEXT("{0} Pyreal (of {1})"), 1, 5120));
	TestEqual(TEXT("a stack whose plural has not arrived keeps the selection's name"),
		AcTargetHud::MakeSelectionTitle(TEXT("Pyreal"), nullptr, Inventory, Spare).ToString(), FString(TEXT("Pyreal")));
	const FAcWorldNameEntry One = Named(TEXT("Pyreal"), 1u);
	TestEqual(TEXT("nor does an answer from when it was one"),
		AcTargetHud::MakeSelectionTitle(TEXT("Pyreal"), &One, Inventory, Spare).ToString(), FString(TEXT("Pyreal")));
	const FAcWorldNameEntry Ground25 = Named(TEXT("Pyreals"), 25u);
	TestEqual(TEXT("a stack the player does not own has no total"),
		AcTargetHud::MakeSelectionTitle(TEXT("Pyreal"), &Ground25, Inventory, Ground).ToString(), FString(TEXT("25 Pyreals")));
	const FAcWorldNameEntry ArrowNames = Named(TEXT("Arrows"), 40u);
	TestEqual(TEXT("nor does an owned stack of anything else"),
		AcTargetHud::MakeSelectionTitle(TEXT("Arrow"), &ArrowNames, Inventory, Arrows).ToString(), FString(TEXT("40 Arrows")));
	TArray<FAcUiInventoryItem> Partial = {Item(Purse, TEXT("Pyreal"), PlayerIid, 0, 2370, 273)};
	Inventory->ReplaceSnapshot(true, false, 0, 1, 1, PlayerIid, 8, 500, 10000, 0, 100, 6, 102, 7, 1, 0, 1,
		MoveTemp(Partial));
	TestEqual(TEXT("a partial snapshot gives no total"), Inventory->CountHeld(273), int64(0));
	TestEqual(TEXT("so the title leaves it out rather than say part of it"),
		AcTargetHud::MakeSelectionTitle(TEXT("Pyreal"), &Pyreals, Inventory, Purse).ToString(),
		FText::Format(FText::FromString(TEXT("{0} Pyreals")), FText::AsNumber(2370)).ToString());
	TestEqual(TEXT("without the Inventory, the query's title"),
		AcTargetHud::MakeSelectionTitle(TEXT("Pyreal"), &Pyreals, nullptr, Purse).ToString(),
		FText::Format(FText::FromString(TEXT("{0} Pyreals")), FText::AsNumber(2370)).ToString());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetHudDefaultIsNativeTest,
	"Mattekar.UI.TargetHud.DefaultIsNative",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetHudDefaultIsNativeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcTargetHudDomain* Target = NewObject<UAcTargetHudDomain>(GetTransientPackage());
	UAcVitalsDomain* Vitals = NewObject<UAcVitalsDomain>(GetTransientPackage());
	TestTrue(TEXT("the target HUD ships no skin"), FAcHudSkinTestAccess::IsDefaultNull(*GetDefault<UAcTargetHudDomain>()));
	TestTrue(TEXT("nor do the vitals"), FAcHudSkinTestAccess::IsDefaultNull(*GetDefault<UAcVitalsDomain>()));
	TestTrue(TEXT("the target HUD resolves native"),
		FAcHudSkinTestAccess::Resolve(*Target, FString()) == UAcTargetHudWidget::StaticClass());
	TestTrue(TEXT("the vitals resolve native"),
		FAcHudSkinTestAccess::Resolve(*Vitals, FString()) == UAcVitalsWidget::StaticClass());

	// A config still naming a retired skin falls back to native, with a warning.
	AddExpectedMessage(TEXT("did not load as a UAcTargetHudWidget"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1, false);
	AddExpectedMessage(TEXT("did not load as a UAcVitalsWidget"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1, false);
	// The soft class load reports the missing asset itself, but only the first time a process asks for a path
	// (#2282): each run names the retired skins under a folder of its own, so a re-run in the same editor
	// session meets the engine's warning again rather than its silence.
	AddExpectedMessage(TEXT("Failed to find object"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0,
		false);
	const FString RunFolder = FString::Printf(TEXT("/AcBridge/UI/RetiredSkinTest%s"),
		*FGuid::NewGuid().ToString(EGuidFormats::Digits));
	TestTrue(TEXT("a target skin that does not load falls back"),
		FAcHudSkinTestAccess::Resolve(*Target, RunFolder + TEXT("/WBP_AcTargetHud.WBP_AcTargetHud_C")) ==
		UAcTargetHudWidget::StaticClass());
	TestTrue(TEXT("a vitals skin that does not load falls back"),
		FAcHudSkinTestAccess::Resolve(*Vitals, RunFolder + TEXT("/WBP_AcVitals.WBP_AcVitals_C")) ==
		UAcVitalsWidget::StaticClass());
	return true;
}

// #2475: the target frame lays out on its first paint: shown with a target, its Details opened on an appraisal
// whose spell and inscription lines wrap, another target selected (the Details rebuilt), and closed again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSettleTargetHudTest,
	"Mattekar.UI.Settle.TargetHud",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSettleTargetHudTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTargetHudTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted settle checks are skipped"));
		return true;
	}
	constexpr int64 CoatIid = 0x80000012;
	const int64 DrudgeIid = 0x80000013;
	FHudLayoutTestViewport Viewport;
	UAcUiModel* Model = NewObject<UAcUiModel>();
	UAcUiInventoryModel* Inventory = NewObject<UAcUiInventoryModel>();
	UAcMagicDomain* MagicDomain = FAcUiModelTestAccess::MakeMagicDomain();
	FAcMagicSpellValue Spell;
	Spell.SpellId = 0x0301;
	Spell.Name = TEXT("Legendary Blade Bane of the Ancient Armorers, Woven Deep Into the Weave of the Coat");
	FAcUiModelTestAccess::SetMagic(*MagicDomain->GetModel(), {Spell});
	UAcTargetHudWidget* Hud = CreateWidget<UAcTargetHudWidget>(Viewport.World, UAcTargetHudWidget::StaticClass());
	if (!TestNotNull(TEXT("the target frame is created"), Hud))
	{
		return false;
	}
	ON_SCOPE_EXIT { Hud->RemoveFromParent(); };
	NewObject<UAcUiWindowManager>()->Present(Hud);
	FAcTargetHudWidgetTestAccess::BindModels(*Hud, *Model, *Inventory, *MagicDomain->GetModel());

	// Shown with no paint between: a coat with a long name, appraised, its spell and inscription known.
	FAcUiSelection Coat = Selected(CoatIid);
	Coat.Name = TEXT("Ornate Chainmail Coat of the Northern Wardens, Reforged in the Ashes of Old Mountain");
	FAcUiModelTestAccess::ChangeSelection(*Model, Coat);
	FAcUiInventoryDetail Detail;
	Detail.Iid = CoatIid;
	Detail.MagicState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
	Detail.Spells = {0x0301, 0x0999};
	Detail.TextState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
	Detail.Text = TEXT("For my brother, who held the pass at the Direlands gate until the last of the caravans ")
		TEXT("had gone through, and who did not come home to see the spring.");
	Inventory->SetItemDetail(Detail);
	FAcUiAppraisal CoatAppraisal = Appraised(CoatIid);
	CoatAppraisal.bHasArmorLevel = true;
	CoatAppraisal.ArmorLevel = 100;
	CoatAppraisal.bHasArmor = true;
	CoatAppraisal.ArmorMods = {1.0f, 1.0f, 1.0f, 0.5f, 1.5f, 1.0f, 1.0f, -0.5f};
	FAcUiModelTestAccess::ReceiveAppraisal(*Model, CoatAppraisal);

	TestTrue(TEXT("the coat's spell and inscription reach the Details"),
		Hud->GetDetailsContent().ToText().ToString().Contains(TEXT("Direlands gate")));
	TArray<AcUiSettleTests::FStep> Steps;
	Steps.Add({TEXT("open with a target selected"), []() {}});
	Steps.Add({TEXT("open the Details"), [Hud]() { FAcTargetHudWidgetTestAccess::ClickExamine(*Hud); }});
	Steps.Add({TEXT("select another target"), [Model, DrudgeIid]()
	{
		FAcUiModelTestAccess::ChangeSelection(*Model, Selected(DrudgeIid));
		FAcUiAppraisal Drudge = Appraised(DrudgeIid);
		Drudge.bHasCreature = true;
		Drudge.CreatureHealth = 42;
		Drudge.CreatureHealthMax = 55;
		Drudge.CreatureStamina = 30;
		Drudge.CreatureStaminaMax = 40;
		Drudge.CreatureMana = 10;
		Drudge.CreatureManaMax = 20;
		Drudge.bHasLevel = true;
		Drudge.Level = 12;
		FAcUiModelTestAccess::ReceiveAppraisal(*Model, Drudge);
	}});
	Steps.Add({TEXT("close the Details"), [Hud]() { FAcTargetHudWidgetTestAccess::ClickCloseDetails(*Hud); }});
	AcUiSettleTests::CheckSteps(*this, *Hud, [&]()
	{
		PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	}, Steps);
	// A health push for the same target changes no lines: it asks for no settle pass.
	const int32 Settles = Hud->GetLayoutSettleCountForVerification();
	FAcUiSelection Hurt = Selected(DrudgeIid);
	Hurt.bHealthValid = true;
	Hurt.HealthFraction = 0.25f;
	FAcUiModelTestAccess::ChangeSelection(*Model, Hurt);
	PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	TestEqual(TEXT("a health push runs no settle pass"), Hud->GetLayoutSettleCountForVerification(), Settles);
	return true;
}

// The header frames the selection's level as retail's examine panel does, for a creature or a player: from any
// appraisal of it (the Inventory's background one, or Examine), never an item's or another object's, kept across a
// reselection, and gone with the selection.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetHudLevelFrameTest,
	"Mattekar.UI.TargetHud.LevelFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetHudLevelFrameTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTargetHudTests;
	constexpr int64 DrudgeIid = 0x80000021;
	constexpr int64 SwordIid = 0x80000022;
	constexpr int64 OtherIid = 0x80000023;
	FHudLayoutTestViewport Viewport;
	UAcUiModel* Model = NewObject<UAcUiModel>();
	UAcUiInventoryModel* Inventory = NewObject<UAcUiInventoryModel>();
	UAcMagicDomain* MagicDomain = FAcUiModelTestAccess::MakeMagicDomain();
	UAcTargetHudWidget* Hud = CreateWidget<UAcTargetHudWidget>(Viewport.World, UAcTargetHudWidget::StaticClass());
	if (!TestNotNull(TEXT("the target frame is created"), Hud))
	{
		return false;
	}
	ON_SCOPE_EXIT { Hud->RemoveFromParent(); };
	NewObject<UAcUiWindowManager>()->Present(Hud);
	FAcTargetHudWidgetTestAccess::BindModels(*Hud, *Model, *Inventory, *MagicDomain->GetModel());
	TestNotNull(TEXT("the header has its level frame"), Hud->WidgetTree->FindWidget(TEXT("TargetLevel")));

	FAcUiModelTestAccess::ChangeSelection(*Model, Selected(DrudgeIid));
	TestEqual(TEXT("no level before an appraisal says"), Hud->GetShownLevel(), 0);
	FAcUiAppraisal Drudge = Appraised(DrudgeIid);
	Drudge.bHasCreature = true;
	Drudge.bHasLevel = true;
	Drudge.Level = 275;
	FAcUiModelTestAccess::ReceiveAppraisal(*Model, Drudge);
	TestEqual(TEXT("the creature's appraisal frames its level"), Hud->GetShownLevel(), 275);

	FAcUiAppraisal Other = Appraised(OtherIid);
	Other.bHasCreature = true;
	Other.bHasLevel = true;
	Other.Level = 3;
	FAcUiModelTestAccess::ReceiveAppraisal(*Model, Other);
	TestEqual(TEXT("another creature's appraisal leaves it"), Hud->GetShownLevel(), 275);

	FAcUiModelTestAccess::ChangeSelection(*Model, Selected(OtherIid));
	TestEqual(TEXT("a creature appraised before it was selected frames its level at once"), Hud->GetShownLevel(), 3);

	FAcUiModelTestAccess::ChangeSelection(*Model, Selected(SwordIid));
	FAcUiAppraisal Sword = Appraised(SwordIid);
	Sword.bHasLevel = true;
	Sword.Level = 40;
	FAcUiModelTestAccess::ReceiveAppraisal(*Model, Sword);
	TestEqual(TEXT("an item frames no level"), Hud->GetShownLevel(), 0);

	FAcUiModelTestAccess::ChangeSelection(*Model, Selected(DrudgeIid));
	TestEqual(TEXT("the drudge's level is kept across a reselection"), Hud->GetShownLevel(), 275);

	FAcUiModelTestAccess::ChangeSelection(*Model, FAcUiSelection());
	TestEqual(TEXT("and leaves with the selection"), Hud->GetShownLevel(), 0);

	// A failed Assess still answers for a creature (its item type says so): known, with no level, so the background
	// appraisal does not ask again; an item's answer is not a creature's.
	FAcUiAppraisal Failed;
	Failed.Iid = 0x80000024;
	Failed.bHasItemType = true;
	Failed.ItemType = 0x10;
	FAcUiModelTestAccess::ReceiveAppraisal(*Model, Failed);
	TestTrue(TEXT("a failed creature appraisal is an answer"), Model->IsCreatureLevelKnown(0x80000024));
	TestEqual(TEXT("with no level"), Model->FindKnownLevel(0x80000024), 0);
	FAcUiModelTestAccess::ChangeSelection(*Model, Selected(Failed.Iid));
	Failed.bHasCreature = true;
	Failed.bHasLevel = true;
	Failed.Level = 135;
	FAcUiModelTestAccess::ReceiveAppraisal(*Model, Failed);
	TestEqual(TEXT("a failed appraisal still frames the level disclosed in the response"), Hud->GetShownLevel(), 135);
	TestFalse(TEXT("an item's appraisal is no creature's"), Model->IsCreatureLevelKnown(SwordIid));

	// v163: a portal's answer, a failed one too, is remembered, so the world tooltip asks about it once.
	FAcUiAppraisal Portal;
	Portal.Iid = 0x7808F00D;
	Portal.bHasItemType = true;
	Portal.ItemType = 0x10000;
	FAcUiModelTestAccess::ReceiveAppraisal(*Model, Portal);
	TestTrue(TEXT("a failed portal appraisal is an answer"), Model->IsPortalAppraised(0x7808F00D));
	TestFalse(TEXT("a creature's is not a portal's"), Model->IsPortalAppraised(0x80000024));
	return true;
}

#endif
