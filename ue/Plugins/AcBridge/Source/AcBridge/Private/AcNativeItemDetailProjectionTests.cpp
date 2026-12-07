#include "AcNativeItemDetailProjection.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderTypes.h"
#include "AcNativeUiEvent.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeItemDetailProjectionTest,
	"Mattekar.UI.Inventory.NativeItemDetailProjection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeItemDetailProjectionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcNativeAppraisal Appraisal;
	Appraisal.Inscription.ItemId = 0x80000001;
	Appraisal.Inscription.Generation = 7;
	Appraisal.Profile.WireSuccess = 1;
	Appraisal.Profile.WireMask = 0x10u;
	Appraisal.Profile.Integers.Entries = {{92, 0}, {107, 0}, {108, 2000}, {174, 0}, {175, 1}};
	Appraisal.Profile.Floats.Entries = {{5, -0.025}, {144, 1.03}};
	Appraisal.Profile.Strings.Entries = {{14, {"Use to read"}}, {15, {"A book"}}, {16, {"Caf\xE9 journal"}}};
	Appraisal.Profile.Spells.resize(AC_ITEM_DETAIL_MAX_SPELLS + 1, 0x80000005u);
	Appraisal.Profile.WireBooleans.Entries = {{69, 0}};

	const FAcItemDetailRecordState Detail = AcProjectNativeItemDetail(Appraisal, 3);
	TestEqual(TEXT("Current mana zero is present"), Detail.ValuePresentMask & (1u << AC_ITEM_DETAIL_VALUE_CURRENT_MANA),
		1u << AC_ITEM_DETAIL_VALUE_CURRENT_MANA);
	TestEqual(TEXT("Absent spellcraft is not a zero"), Detail.ValuePresentMask & (1u << AC_ITEM_DETAIL_VALUE_SPELLCRAFT), 0u);
	if (TestTrue(TEXT("Mana rate has a slot"), Detail.Values.IsValidIndex(AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS)))
	{
		TestEqual(TEXT("Mana rate becomes seconds per point"), Detail.Values[AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS], 40);
	}
	TestEqual(TEXT("Appraisal spells stay bounded"), Detail.Spells.Num(), static_cast<int32>(AC_ITEM_DETAIL_MAX_SPELLS));
	if (!Detail.Spells.IsEmpty())
	{
		TestEqual(TEXT("The spell enchantment bit is preserved"), Detail.Spells[0], 0x80000005u);
	}
	TestTrue(TEXT("Spell overflow is explicit"), (Detail.Flags & AC_ITEM_DETAIL_FLAG_SPELLS_TRUNCATED) != 0);
	TestTrue(TEXT("Zero remaining uses is present"), Detail.Extras.Use.Has(AC_ITEM_USE_STRUCTURE));
	TestTrue(TEXT("An empty book has a page count"), Detail.Extras.Use.Has(AC_ITEM_USE_PAGES));
	TestFalse(TEXT("A spell book's mana does not get a mana stone line"), Detail.Extras.Use.Has(AC_ITEM_USE_STORED_MANA));
	TestEqual(TEXT("Use text reaches the item panel"), Detail.Extras.Use.UseText, FString(TEXT("Use to read")));
	TestEqual(TEXT("Long description wins and uses the retail code page"), Detail.Extras.Examine.Description,
		FString(TEXT("Caf\u00E9 journal")));
	TestTrue(TEXT("Explicit false marks the item unsellable"), Detail.Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_CANNOT_BE_SOLD));

	Appraisal.Profile.Strings.Entries.erase(16);
	const FAcItemDetailRecordState ShortDescription = AcProjectNativeItemDetail(Appraisal, 3);
	TestEqual(TEXT("Short description can supply the display description"), ShortDescription.Extras.Examine.Description,
		FString(TEXT("A book")));

	Appraisal.Profile.WireSuccess = 0;
	const FAcItemDetailRecordState Failure = AcProjectNativeItemDetail(Appraisal, 3);
	TestEqual(TEXT("A failed answer still identifies the appraisal"), Failure.DetailGeneration, 7u);
	TestTrue(TEXT("No item spells survive failure"), Failure.Spells.IsEmpty());
	TestFalse(TEXT("Failure does not publish a full use record"), Failure.Extras.Use.Has(AC_ITEM_USE_READ));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeItemRequirementProjectionTest,
	"Mattekar.UI.Inventory.NativeItemRequirementProjection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeItemRequirementProjectionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcNativeAppraisal Appraisal;
	Appraisal.ContainerCapacity = 12;
	Appraisal.Profile.WireSuccess = 1;
	Appraisal.Profile.Hook.emplace().Flags = 2u;
	Appraisal.Profile.Integers.Entries = {
		{86, 10}, {89, 2}, {90, 50}, {110, 1}, {188, 1}, {257, 1}, {258, 30},
		{259, 3}, {260, 40}, {353, 9}, {366, 14}, {367, 25}, {368, 14}, {369, 20},
	};
	Appraisal.Profile.Floats.Entries = {{100, 1.0}};
	Appraisal.Profile.WireBooleans.Entries = {{94, 1}};
	Appraisal.Profile.Strings.Entries = {{25, {"Alric"}}};

	const FAcItemDetailRecordState Detail = AcProjectNativeItemDetail(Appraisal, 3);
	const FAcItemUse& Use = Detail.Extras.Use;
	TestTrue(TEXT("All present use requirements survive projection"), Use.Has(AC_ITEM_USE_MIN_LEVEL) &&
		Use.Has(AC_ITEM_USE_LEVEL) && Use.Has(AC_ITEM_USE_SKILL) && Use.Has(AC_ITEM_USE_SPECIALIZED));
	TestFalse(TEXT("Absent maximum level has no requirement"), Use.Has(AC_ITEM_USE_MAX_LEVEL));
	TestEqual(TEXT("Required use level"), Use.UseLevel, 20);
	TestEqual(TEXT("Required skill"), Use.UseSkill, 14);
	TestEqual(TEXT("Required skill level"), Use.UseSkillLevel, 25);
	TestEqual(TEXT("Required specialization"), Use.SpecializedSkill, 14);
	TestTrue(TEXT("A hook's healer flag projects the healing fields"),
		Use.Has(AC_ITEM_USE_HEALING_BONUS) && Use.Has(AC_ITEM_USE_RESTORATION));
	TestEqual(TEXT("Healing skill bonus"), Use.BoostValue, 50);
	TestEqual(TEXT("Restoration percent"), Use.RestorationPercent, 100);
	TestFalse(TEXT("A healing bonus is not a potion boost"), Use.Has(AC_ITEM_USE_BOOST));
	TestFalse(TEXT("The hook's own capacity is hidden"), Use.Has(AC_ITEM_USE_CAPACITY));
	TestFalse(TEXT("The allowed activator is not the maker"), Use.Has(AC_ITEM_USE_CRAFTSMAN));

	const FAcItemLines& Lines = Detail.Extras.Lines;
	TestEqual(TEXT("Weapon subtype survives item appraisal projection"), Lines.WeaponType, 9);
	TestTrue(TEXT("Activation rows are present"), Lines.Has(AC_ITEM_LINES_ALLEGIANCE_RANK) &&
		Lines.Has(AC_ITEM_LINES_HERITAGE) && Lines.Has(AC_ITEM_LINES_ATTRIBUTE) && Lines.Has(AC_ITEM_LINES_VITAL) &&
		Lines.Has(AC_ITEM_LINES_ALLOWED_ACTIVATOR));
	TestEqual(TEXT("Allegiance rank"), Lines.AllegianceRank, 1);
	TestEqual(TEXT("Heritage"), Lines.HeritageName, FString(TEXT("Aluvian")));
	TestEqual(TEXT("Known attribute"), Lines.AttributeName, FString(TEXT("Strength")));
	TestEqual(TEXT("Required attribute level"), Lines.AttributeLevel, 30);
	TestEqual(TEXT("Known vital"), Lines.VitalName, FString(TEXT("Stamina")));
	TestEqual(TEXT("Required vital level"), Lines.VitalLevel, 40);
	TestEqual(TEXT("Allowed activator"), Lines.AllowedName, FString(TEXT("Alric")));

	Appraisal.Profile.Integers.Entries[257] = 999;
	Appraisal.Profile.Integers.Entries.erase(367);
	const FAcItemDetailRecordState Incomplete = AcProjectNativeItemDetail(Appraisal, 3);
	TestFalse(TEXT("An unknown attribute name has no row"), Incomplete.Extras.Lines.Has(AC_ITEM_LINES_ATTRIBUTE));
	TestFalse(TEXT("A use skill without a level has no row"), Incomplete.Extras.Use.Has(AC_ITEM_USE_SKILL));

	Appraisal.Profile.WireSuccess = 0;
	const FAcItemDetailRecordState Failure = AcProjectNativeItemDetail(Appraisal, 3);
	TestEqual(TEXT("A failed hooked healer reveals only that remaining uses are unknown"), Failure.Extras.Use.Present,
		static_cast<uint32>(AC_ITEM_USE_UNKNOWN_USES));
	TestEqual(TEXT("Failure reveals no activation requirements"), Failure.Extras.Lines.Present, 0u);
	Appraisal.Profile.Integers.Entries[92] = 0;
	const FAcItemDetailRecordState WithCount = AcProjectNativeItemDetail(Appraisal, 3);
	TestEqual(TEXT("Failure preserves a count of zero instead of marking it unknown"), WithCount.Extras.Use.Present,
		static_cast<uint32>(AC_ITEM_USE_STRUCTURE));
	TestEqual(TEXT("Remaining count"), WithCount.Extras.Use.Structure, 0);
	Appraisal.Profile.WireBooleans.Entries[63] = 1;
	const FAcItemDetailRecordState Unlimited = AcProjectNativeItemDetail(Appraisal, 3);
	TestEqual(TEXT("Unlimited uses take precedence over a count on failure"), Unlimited.Extras.Use.Present,
		static_cast<uint32>(AC_ITEM_USE_UNLIMITED));
	return true;
}

#endif
