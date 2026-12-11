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

	constexpr uint32 IdentityFlags = AC_INVENTORY_SNAPSHOT_GENDER_KNOWN | AC_INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN;

	void ApplyIdentity(UAcUiInventoryModel* Model, bool bValid, uint32 Flags, uint32 Gender, uint32 PlayerKillerStatus)
	{
		Model->ReplaceSnapshot(bValid, bValid, Flags, 1u, 1u, bValid ? 0x50000001u : 0u, 1u,
			0, 0, 0, 0, 0, 0, 0, 0, 0, 0, {}, 11u, 0u, Gender, PlayerKillerStatus);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryPlayerIdentityTest,
	"Mattekar.Inventory.PlayerIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryPlayerIdentityTest::RunTest(const FString& Parameters)
{
	// v199: the character sheet header's gender and PK status follow the same rule as the traits.
	UAcUiInventoryModel* Model = NewObject<UAcUiInventoryModel>();
	if (!TestNotNull(TEXT("model constructed"), Model))
	{
		return false;
	}
	const auto Status = [Model]() { return static_cast<int32>(Model->GetPlayerKillerStatus()); };

	TestFalse(TEXT("fresh: gender unknown"), Model->IsGenderKnown());
	TestEqual(TEXT("fresh: gender reads 0"), Model->GetGender(), 0);
	TestEqual(TEXT("fresh: status Unknown"), Status(), static_cast<int32>(EAcPlayerKillerStatus::Unknown));

	ApplyIdentity(Model, true, ValidFlags | TraitFlags | IdentityFlags, 1u, AC_PLAYER_KILLER_STATUS_NON_PLAYER_KILLER);
	TestTrue(TEXT("known: gender known"), Model->IsGenderKnown());
	TestEqual(TEXT("known: Male"), Model->GetGender(), 1);
	TestEqual(TEXT("known: Non-Player Killer"), Status(), static_cast<int32>(EAcPlayerKillerStatus::NonPlayerKiller));
	TestEqual(TEXT("known: heritage still known"), static_cast<int32>(Model->GetHeritage()), static_cast<int32>(EAcHeritageGroup::Undead));

	ApplyIdentity(Model, true, ValidFlags | IdentityFlags, 2u, AC_PLAYER_KILLER_STATUS_PLAYER_KILLER);
	TestEqual(TEXT("Female"), Model->GetGender(), 2);
	TestEqual(TEXT("Player Killer"), Status(), static_cast<int32>(EAcPlayerKillerStatus::PlayerKiller));
	ApplyIdentity(Model, true, ValidFlags | IdentityFlags, 2u, AC_PLAYER_KILLER_STATUS_PLAYER_KILLER_LITE);
	TestEqual(TEXT("Player Killer Lite"), Status(), static_cast<int32>(EAcPlayerKillerStatus::PlayerKillerLite));

	ApplyIdentity(Model, true, ValidFlags | AC_INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN, 2u, AC_PLAYER_KILLER_STATUS_PLAYER_KILLER);
	TestFalse(TEXT("no gender flag: gender unknown"), Model->IsGenderKnown());
	TestEqual(TEXT("no gender flag: gender reads 0"), Model->GetGender(), 0);
	TestEqual(TEXT("no gender flag: status kept"), Status(), static_cast<int32>(EAcPlayerKillerStatus::PlayerKiller));

	ApplyIdentity(Model, true, ValidFlags | AC_INVENTORY_SNAPSHOT_GENDER_KNOWN, 1u, AC_PLAYER_KILLER_STATUS_PLAYER_KILLER);
	TestTrue(TEXT("no status flag: gender known"), Model->IsGenderKnown());
	TestEqual(TEXT("no status flag: status Unknown"), Status(), static_cast<int32>(EAcPlayerKillerStatus::Unknown));

	ApplyIdentity(Model, true, ValidFlags | IdentityFlags, 1u, 9u);
	TestEqual(TEXT("unnamed status: Unknown"), Status(), static_cast<int32>(EAcPlayerKillerStatus::Unknown));

	ApplyIdentity(Model, false, IdentityFlags, 1u, AC_PLAYER_KILLER_STATUS_PLAYER_KILLER);
	TestFalse(TEXT("invalid: gender unknown"), Model->IsGenderKnown());
	TestEqual(TEXT("invalid: gender reads 0"), Model->GetGender(), 0);
	TestEqual(TEXT("invalid: status Unknown"), Status(), static_cast<int32>(EAcPlayerKillerStatus::Unknown));

	ApplyIdentity(Model, true, ValidFlags | IdentityFlags, 2u, AC_PLAYER_KILLER_STATUS_PLAYER_KILLER_LITE);
	Model->ResetSnapshot();
	TestFalse(TEXT("reset: gender unknown"), Model->IsGenderKnown());
	TestEqual(TEXT("reset: gender reads 0"), Model->GetGender(), 0);
	TestEqual(TEXT("reset: status Unknown"), Status(), static_cast<int32>(EAcPlayerKillerStatus::Unknown));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
