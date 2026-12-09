#include "AcCoreCharacterProjection.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcShadowState.h"
#include "AcNativeCharacterData.h"
#include "Misc/AutomationTest.h"

#include <bit>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeVitaeRecoveryTest,
	"Mattekar.UI.OriginalView.CharacterSheet.NativeVitaeRecovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeVitaeRecoveryTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Player = 0x50001234;
	FAcNativeCharacterData Source{};
	Source.PlayerId = Player;
	Source.Qualities.Attributes.WireMask = 0x1FF;
	auto& Integers = Source.Qualities.Properties.Integers.Entries;
	Integers[0x19] = 12;
	FAcCoreCharacterTables Tables{};
	for (size_t Index = 0; Index < Tables.Qualities.VitalFormulas.size(); ++Index)
	{
		Tables.Qualities.VitalFormulas[Index].Divisor = 1;
	}

	AcCore::FShadowState State{};
	AcCore::FInboundMessage Decoded{};
	uint32 Sequence = 0;
	const uint32 PlayerDescription[] = {0xF7B0, Player, ++Sequence, 0x0013, 0, 1, 0, Player, 0, 0, 0, 0, 0};
	if (!TestTrue(TEXT("Player description initializes the enchantment state"),
		State.Consume(reinterpret_cast<const uint8*>(PlayerDescription), sizeof(PlayerDescription), Decoded) ==
			AcCore::EInboundDecode::Decoded))
	{
		return false;
	}
	const auto SetVitae = [&](float Multiplier)
	{
		const uint32 Bytes[] = {0xF7B0, Player, ++Sequence, 0x02C2, 666, 0, 1, 0, 0, 0, 0x403E0000,
			Player, 0, 0, 0, 0, 0x00804000, 0, std::bit_cast<uint32>(Multiplier)};
		TestTrue(TEXT("Vitae enchantment update decodes"),
			State.Consume(reinterpret_cast<const uint8*>(Bytes), sizeof(Bytes), Decoded) == AcCore::EInboundDecode::Decoded);
		Source.Enchantments = State.GetEnchantmentRegistry();
	};
	FAcCharacterSnapshotState Projected{};
	FAcCharacterBuffSplitState Split{};
	const auto VerifyQuote = [&](int32 Percent, int64 Xp,
		const AcCore::FClientVitaeCurve& Curve = AcCore::RetailClientRules.Vitae)
	{
		if (TestTrue(TEXT("Native character projection is available"),
			AcProjectNativeCharacter(Source, Tables, 1, Sequence, Projected, Split, Curve)))
		{
			TestEqual(TEXT("Vitae penalty"), Projected.Vitae.PercentLost, Percent);
			TestEqual(TEXT("Recovery XP remaining"), Projected.Vitae.XpToNextPercent, Xp);
		}
	};

	SetVitae(0.8f);
	VerifyQuote(20, 415);
	const AcCore::FClientVitaeCurve& DarkDestiny = AcCore::FindClientRuleProfile("darkdestiny.xyz", 9000).Vitae;
	VerifyQuote(20, 242, DarkDestiny);
	Integers[0x81] = 100;
	VerifyQuote(20, 315);
	Integers[0x81] = 500;
	VerifyQuote(20, 0);

	SetVitae(0.95f);
	Integers[0x8B] = 275;
	Integers[0x81] = 1000000;
	VerifyQuote(5, 1426010);
	Integers[0x81] = 1000;
	VerifyQuote(5, 11500, DarkDestiny);
	Source.Enchantments = {};
	VerifyQuote(0, 0);
	TestFalse(TEXT("The Vitae pane stays hidden without the enchantment"), Projected.Vitae.bPresent);
	return true;
}

#endif
