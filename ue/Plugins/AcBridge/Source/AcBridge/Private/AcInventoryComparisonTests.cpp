// ADR 0017 P9b2 regression coverage for the equipped-gear comparison core. Deliberately SEPARATE
// from the synthetic mirror's 2/1/8 gate: these cases exercise a FAILED appraisal, which must not
// run against the primary fixture (a failure there would break the live gate). They pin the pure
// model helpers directly -- per-channel status, presence clearing, and multi-slot occupancy.

#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "ac_bridge_protocol.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ac_bridge_protocol.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryComparisonRegressionTest,
	"Mattekar.Inventory.P9b2ComparisonRegression",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryComparisonRegressionTest::RunTest(const FString& Parameters)
{
	const int32 Known = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
	UAcUiInventoryModel* Model = NewObject<UAcUiInventoryModel>();
	TestNotNull(TEXT("model constructed"), Model);
	if (Model == nullptr)
	{
		return false;
	}

	// Case (a): a failed appraisal with NO v60 data. The appraisal channel is Failed with a clear
	// mask, the overall State is Failed, and the record offers no comparable stat -> excluded.
	{
		FAcUiInventoryDetail Detail;
		Detail.Iid = 1;
		UAcUiInventoryModel::MarkAppraisalFailed(Detail, AC_UI_DETAIL_ERR_APPRAISAL_FAILED);
		UAcUiInventoryModel::RecomputeOverallState(Detail);
		TestEqual(TEXT("(a) appraisal Failed"),
			static_cast<int32>(Detail.AppraisalState),
			static_cast<int32>(EAcUiInventoryDetailState::Failed));
		TestEqual(TEXT("(a) presence mask cleared"), Detail.AppraisalPresentMask, 0);
		TestEqual(TEXT("(a) overall Failed (no v60)"),
			static_cast<int32>(Detail.State),
			static_cast<int32>(EAcUiInventoryDetailState::Failed));
		TestFalse(TEXT("(a) no comparable stat"), Model->HasAnyDeltaStat(Detail));
	}

	// Case (b): a v60-backed record whose appraisal FAILS. The v60 half is preserved and still
	// compares (Text/TextState/ValuePresentMask untouched, overall Known); the appraisal deltas are
	// simply absent -- a weapon number that was present is cleared and no longer counts.
	{
		FAcUiInventoryDetail Detail;
		Detail.Iid = 2;
		Detail.ValuePresentMask = 1 << 0;
		Detail.Values = { 42 };
		Detail.Text = TEXT("inscription");
		Detail.TextState = Known;

		FAcUiAppraisal Weapon;
		Weapon.Iid = 2;
		Weapon.bSuccess = true;
		Weapon.bHasWeapon = true;
		Weapon.WeaponDamage = 10;
		UAcUiInventoryModel::ApplyAppraisalToDetail(Detail, Weapon);
		TestTrue(TEXT("(b) weapon present before failure"),
			Detail.HasAppraisalField(AcAppraisalField::Weapon));

		FAcUiAppraisal Failed;
		Failed.Iid = 2;
		Failed.bSuccess = false;
		UAcUiInventoryModel::ApplyAppraisalToDetail(Detail, Failed);

		TestEqual(TEXT("(b) appraisal Failed"),
			static_cast<int32>(Detail.AppraisalState),
			static_cast<int32>(EAcUiInventoryDetailState::Failed));
		TestEqual(TEXT("(b) appraisal mask cleared"), Detail.AppraisalPresentMask, 0);
		TestEqual(TEXT("(b) weapon damage cleared"), Detail.WeaponDamage, 0);
		// v60 half preserved.
		TestEqual(TEXT("(b) v60 value mask preserved"), Detail.ValuePresentMask, 1);
		TestEqual(TEXT("(b) inscription preserved"), Detail.Text, FString(TEXT("inscription")));
		TestEqual(TEXT("(b) text state preserved"), Detail.TextState, Known);
		// Overall stays Known because v60 data is present, and it still compares on the value slot;
		// the appraisal weapon delta is gone.
		TestEqual(TEXT("(b) overall Known via v60"),
			static_cast<int32>(Detail.State),
			static_cast<int32>(EAcUiInventoryDetailState::Known));
		TestTrue(TEXT("(b) comparable on v60"), Model->HasAnyDeltaStat(Detail));
		const FAcComparableStatDesc* WeaponDamage = nullptr;
		for (const FAcComparableStatDesc& Desc : UAcUiInventoryModel::GetComparableStatDescriptors())
		{
			if (Desc.StatId == EAcComparableStat::WeaponDamage) { WeaponDamage = &Desc; break; }
		}
		TestNotNull(TEXT("(b) weapon descriptor exists"), WeaponDamage);
		if (WeaponDamage != nullptr)
		{
			TestFalse(TEXT("(b) weapon delta absent"), WeaponDamage->Present(Detail));
		}
	}

	// ADR 0040 P4: prior tinker count is a presence-gated readout, not a gear-comparison delta.
	// A present zero is still authoritative, while an absent slot stays unknown and omitted.
	{
		const FAcComparableStatDesc* TinkerCount = nullptr;
		for (const FAcComparableStatDesc& Desc : UAcUiInventoryModel::GetComparableStatDescriptors())
		{
			if (Desc.StatId == EAcComparableStat::TinkerCount)
			{
				TinkerCount = &Desc;
				break;
			}
		}
		TestNotNull(TEXT("tinker-count descriptor exists"), TinkerCount);
		if (TinkerCount != nullptr)
		{
			TestEqual(TEXT("tinker-count descriptor uses the proved slot"), TinkerCount->Index,
				static_cast<int32>(AC_ITEM_DETAIL_VALUE_TINKER_COUNT));
			TestFalse(TEXT("tinker count is not a comparison delta"), TinkerCount->bIsDelta);

			FAcUiInventoryDetail Detail;
			Detail.Values.SetNumZeroed(AC_ITEM_DETAIL_VALUE_COUNT);
			TestFalse(TEXT("absent tinker count stays unknown"), TinkerCount->Present(Detail));
			Detail.ValuePresentMask |= 1 << AC_ITEM_DETAIL_VALUE_TINKER_COUNT;
			TestTrue(TEXT("present zero tinker count is rendered"), TinkerCount->Present(Detail));
			TestEqual(TEXT("present zero retains its value"), TinkerCount->Value(Detail), 0.0);
			Detail.Values[AC_ITEM_DETAIL_VALUE_TINKER_COUNT] = 7;
			TestEqual(TEXT("proved tinker count reaches the readout"),
				TinkerCount->Value(Detail), 7.0);
		}
	}

	// GetEquippedOccupants multi-slot intersection: a two-hander whose valid mask spans melee,
	// shield, and two-handed slots picks up the wielded sword and shield but not the ring.
	{
		auto MakeItem = [](int64 Iid, bool bWielded, int64 Valid, int64 Current, int32 Ordinal,
			const TCHAR* Name)
		{
			FAcUiInventoryItem Item;
			Item.Iid = Iid;
			Item.bWielded = bWielded;
			Item.ValidWieldLocations = Valid;
			Item.CurrentWieldLocation = Current;
			Item.Ordinal = Ordinal;
			Item.Name = Name;
			return Item;
		};
		TArray<FAcUiInventoryItem> Items;
		Items.Add(MakeItem(0x80000001, true, 0, 0x100000, 0x100000, TEXT("Sword")));
		Items.Add(MakeItem(0x80000005, true, 0, 0x200000, 0x200000, TEXT("Shield")));
		Items.Add(MakeItem(0x80000006, true, 0, 0x40000, 0x40000, TEXT("Ring")));
		Items.Add(MakeItem(0x80000007, false, 0x100000 | 0x200000 | 0x2000000, 0, 2,
			TEXT("Two-Hander")));
		Model->ReplaceSnapshot(true, true, 0, 1, 1, 0x50000001, 1,
			0, 1000, 0, 100, 48, 102, 8, 3, 3, 4, MoveTemp(Items));

		const TArray<FAcUiInventoryItem> Occupants = Model->GetEquippedOccupants(0x80000007);
		TestEqual(TEXT("occupants intersect two slots"), Occupants.Num(), 2);
		if (Occupants.Num() == 2)
		{
			// Sorted by (Ordinal, Iid): sword (0x100000) before shield (0x200000).
			TestEqual(TEXT("first occupant sword"), Occupants[0].Iid, static_cast<int64>(0x80000001));
			TestEqual(TEXT("second occupant shield"), Occupants[1].Iid, static_cast<int64>(0x80000005));
		}
		// A wielded item is not itself an occupant candidate.
		TestEqual(TEXT("wielded selection has no occupants"),
			Model->GetEquippedOccupants(0x80000001).Num(), 0);
	}

	return true;
}

// ADR 0046 P3-14c: the appraisal's enchantment bitfields, read with the client's own bit map. The two
// armor samples are the live ones: Impenetrability VI on a helm (0x00010001) and Brittlemail VI alone on
// another (0x00000001).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDetailEnchantBitsTest,
	"Mattekar.UI.Inventory.Detail.EnchantBits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDetailEnchantBitsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto Read = [](const FAcUiInventoryDetail& Detail, EAcComparableStat Stat)
	{
		return static_cast<int32>(UAcUiInventoryModel::GetStatEnchantment(Detail, Stat));
	};
	const int32 Unknown = static_cast<int32>(EAcStatEnchantment::Unknown);
	const int32 None = static_cast<int32>(EAcStatEnchantment::None);
	const int32 Beneficial = static_cast<int32>(EAcStatEnchantment::Beneficial);
	const int32 Harmful = static_cast<int32>(EAcStatEnchantment::Harmful);

	// A record from a producer that did not read the bitfields says nothing, even with bits set.
	FAcUiInventoryDetail Detail;
	Detail.ArmorEnchantBits = 0x00010001;
	TestEqual(TEXT("unread bitfields are unknown"), Read(Detail, EAcComparableStat::ArmorLevel), Unknown);

	Detail.EnchantState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
	TestEqual(TEXT("Impenetrability raises armor level"), Read(Detail, EAcComparableStat::ArmorLevel), Beneficial);
	TestEqual(TEXT("and leaves the protections alone"), Read(Detail, EAcComparableStat::ArmorMod0), None);
	Detail.ArmorEnchantBits = 0x00000001;
	TestEqual(TEXT("Brittlemail lowers it"), Read(Detail, EAcComparableStat::ArmorLevel), Harmful);
	Detail.ArmorEnchantBits = 0;
	TestEqual(TEXT("read and clear: not enchanted"), Read(Detail, EAcComparableStat::ArmorLevel), None);

	// The protections follow armor level: slashing is bit 1 ... nether bit 8.
	Detail.ArmorEnchantBits = (0x2 | 0x100) | (0x2 << 16);
	TestEqual(TEXT("a bane raises slashing"), Read(Detail, EAcComparableStat::ArmorMod0), Beneficial);
	TestEqual(TEXT("a lure lowers nether"), Read(Detail, EAcComparableStat::ArmorMod7), Harmful);
	TestEqual(TEXT("piercing untouched"), Read(Detail, EAcComparableStat::ArmorMod1), None);

	// Weapon stats: attack 0x1, melee defense 0x2, speed 0x4, damage 0x8, variance 0x10, modifier 0x20.
	Detail.WeaponEnchantBits = (0x1 | 0x4 | 0x8 | 0x20) | ((0x4 | 0x8) << 16);
	TestEqual(TEXT("attack lowered"), Read(Detail, EAcComparableStat::WeaponOffense), Harmful);
	TestEqual(TEXT("melee defense untouched"), Read(Detail, EAcComparableStat::WeaponDefense), None);
	TestEqual(TEXT("speed improved"), Read(Detail, EAcComparableStat::WeaponTime), Beneficial);
	TestEqual(TEXT("damage raised"), Read(Detail, EAcComparableStat::WeaponDamage), Beneficial);
	TestEqual(TEXT("variance untouched"), Read(Detail, EAcComparableStat::DamageVariance), None);
	TestEqual(TEXT("damage modifier lowered"), Read(Detail, EAcComparableStat::DamageMod), Harmful);

	// Stats the client has no bit for stay unknown.
	TestEqual(TEXT("value has no bit"), Read(Detail, EAcComparableStat::ItemValue), Unknown);
	TestEqual(TEXT("a value slot has no bit"), Read(Detail, EAcComparableStat::Value5), Unknown);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
