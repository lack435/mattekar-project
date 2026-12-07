// v102 player traits on the inventory model: heritage and aetheria are known only behind their
// snapshot flags on a valid snapshot (ADR 0017 s12: numeric zero never stands in for unknown), and
// a trait-only change is an ordinary snapshot apply.

#include "AcUiInventoryModel.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

namespace
{
	constexpr uint32 TraitFlags = AC_INVENTORY_SNAPSHOT_HERITAGE_KNOWN | AC_INVENTORY_SNAPSHOT_AETHERIA_KNOWN;
	constexpr uint32 ValidFlags = AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_COMPLETE;

	void Apply(UAcUiInventoryModel* Model, bool bValid, uint32 Flags, uint32 Heritage, uint32 Aetheria)
	{
		Model->ReplaceSnapshot(bValid, bValid, Flags, 1u, 1u, bValid ? 0x50000001u : 0u, 1u,
			0, 0, 0, 0, 0, 0, 0, 0, 0, 0, {}, Heritage, Aetheria);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryPlayerTraitsTest,
	"Mattekar.Inventory.PlayerTraits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryPlayerTraitsTest::RunTest(const FString& Parameters)
{
	UAcUiInventoryModel* Model = NewObject<UAcUiInventoryModel>();
	if (!TestNotNull(TEXT("model constructed"), Model))
	{
		return false;
	}

	TestFalse(TEXT("fresh: heritage unknown"), Model->IsHeritageKnown());
	TestFalse(TEXT("fresh: aetheria unknown"), Model->IsAetheriaKnown());
	TestEqual(TEXT("fresh: heritage Unknown"), static_cast<int32>(Model->GetHeritage()), static_cast<int32>(EAcHeritageGroup::Unknown));

	Apply(Model, true, ValidFlags | TraitFlags, 6u, 5u);
	TestTrue(TEXT("known: heritage known"), Model->IsHeritageKnown());
	TestEqual(TEXT("known: raw heritage"), Model->GetHeritageGroup(), 6);
	TestEqual(TEXT("known: GearKnight"), static_cast<int32>(Model->GetHeritage()), static_cast<int32>(EAcHeritageGroup::GearKnight));
	TestTrue(TEXT("known: aetheria known"), Model->IsAetheriaKnown());
	TestEqual(TEXT("known: aetheria bits"), Model->GetAetheriaBitfield(), 5);

	Apply(Model, true, ValidFlags, 6u, 5u);
	TestFalse(TEXT("no flags: heritage unknown"), Model->IsHeritageKnown());
	TestEqual(TEXT("no flags: heritage reads 0"), Model->GetHeritageGroup(), 0);
	TestFalse(TEXT("no flags: aetheria unknown"), Model->IsAetheriaKnown());
	TestEqual(TEXT("no flags: aetheria reads 0"), Model->GetAetheriaBitfield(), 0);

	Apply(Model, false, TraitFlags, 6u, 5u);
	TestFalse(TEXT("invalid: heritage unknown"), Model->IsHeritageKnown());
	TestFalse(TEXT("invalid: aetheria unknown"), Model->IsAetheriaKnown());
	TestEqual(TEXT("invalid: heritage reads 0"), Model->GetHeritageGroup(), 0);

	Apply(Model, true, ValidFlags | TraitFlags, 99u, 0u);
	TestEqual(TEXT("unnamed: raw heritage kept"), Model->GetHeritageGroup(), 99);
	TestEqual(TEXT("unnamed: heritage Unknown"), static_cast<int32>(Model->GetHeritage()), static_cast<int32>(EAcHeritageGroup::Unknown));
	TestTrue(TEXT("unnamed: aetheria known as none"), Model->IsAetheriaKnown());
	TestEqual(TEXT("unnamed: aetheria 0"), Model->GetAetheriaBitfield(), 0);

	Apply(Model, true, ValidFlags | TraitFlags, 1u, 1u);
	const uint64 AppliesBefore = Model->GetSnapshotApplyCount();
	Apply(Model, true, ValidFlags | TraitFlags, 1u, 7u);
	TestEqual(TEXT("aetheria-only change applies"), Model->GetSnapshotApplyCount(), AppliesBefore + 1ull);
	TestEqual(TEXT("aetheria-only change lands"), Model->GetAetheriaBitfield(), 7);
	TestEqual(TEXT("aetheria-only change keeps heritage"), static_cast<int32>(Model->GetHeritage()), static_cast<int32>(EAcHeritageGroup::Aluvian));

	Model->ResetSnapshot();
	TestFalse(TEXT("reset: heritage unknown"), Model->IsHeritageKnown());
	TestFalse(TEXT("reset: aetheria unknown"), Model->IsAetheriaKnown());
	TestEqual(TEXT("reset: aetheria reads 0"), Model->GetAetheriaBitfield(), 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
