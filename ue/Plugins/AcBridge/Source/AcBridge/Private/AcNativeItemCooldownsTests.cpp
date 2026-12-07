#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcEnchantmentRegistry.h"
#include "AcNativeItemCooldowns.h"

namespace AcNativeItemCooldownsTests
{
	static constexpr uint32 CooldownModifier = 0x1000000u;
	static constexpr uint32 AdditiveModifier = 0x8000u;

	static void Enchant(AcCore::FEnchantmentRegistry& Registry, uint32 EnchantmentId, uint32 Type,
		double StartOffset, double Duration, double ReceivedAt)
	{
		AcCore::FPlayerDescriptionEnchantment Record;
		Record.EnchantmentId = EnchantmentId;
		Record.StatModifierType = Type;
		Record.WireStartTimeOffset = StartOffset;
		Record.Duration = Duration;
		AcCore::FMagicCombatEvent Event;
		Event.Type = AcCore::EMagicCombatEventType::UpdateEnchantment;
		Event.Payload = Record;
		Registry.Apply(Event, ReceivedAt);
	}
}

// #7100: native publishes the running item cooldown groups from the player's cooldown enchantments,
// so the Remastered tiles and the Original View overlay show an item's shared cooldown.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeItemCooldownsTest,
	"Mattekar.Native.ItemCooldowns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeItemCooldownsTest::RunTest(const FString& Parameters)
{
	using namespace AcNativeItemCooldownsTests;
	const uint32 Player = 0x50000001u;
	AcCore::FEnchantmentRegistry Registry;
	// Group 0x2A started 10 s before the event arrived at t=100, for 30 s; a newer record of it, at t=104, replaces it.
	Enchant(Registry, 0x0001802Au, CooldownModifier, -10.0, 30.0, 100.0);
	Enchant(Registry, 0x0002802Au, CooldownModifier, 0.0, 30.0, 104.0);
	// Group 7 ran out at t=105; spell 0x8000 names no group; a buff is no cooldown.
	Enchant(Registry, 0x00018007u, CooldownModifier, 0.0, 5.0, 100.0);
	Enchant(Registry, 0x00018000u, CooldownModifier, 0.0, 60.0, 100.0);
	Enchant(Registry, 0x00010010u, AdditiveModifier, 0.0, 60.0, 100.0);
	Enchant(Registry, 0x00018003u, CooldownModifier, 0.0, 60.0, 100.0);

	const FAcItemCooldownsState State = AcProjectNativeItemCooldowns(Registry, Player, 110.0);
	TestTrue(TEXT("Valid for the player"), State.bValid && State.PlayerIid == Player);
	TestEqual(TEXT("Only the running groups, in id order"), State.Cooldowns.Num(), 2);
	if (State.Cooldowns.Num() == 2)
	{
		TestEqual(TEXT("First group"), State.Cooldowns[0].CooldownId, 3u);
		TestEqual(TEXT("Its remaining"), State.Cooldowns[0].Remaining, 50.0f);
		TestEqual(TEXT("Second group"), State.Cooldowns[1].CooldownId, 0x2Au);
		TestEqual(TEXT("The newer record answers"), State.Cooldowns[1].Remaining, 24.0f);
		TestEqual(TEXT("Its duration"), State.Cooldowns[1].Duration, 30.0f);
	}
	TestNull(TEXT("A finished group is gone"), State.Find(7u));

	const FAcItemCooldownsState Later = AcProjectNativeItemCooldowns(Registry, Player, 200.0);
	TestTrue(TEXT("Every group over"), Later.bValid && Later.Cooldowns.IsEmpty());
	TestFalse(TEXT("No player, no state"), AcProjectNativeItemCooldowns(Registry, 0u, 110.0).bValid);
	return true;
}

#endif
