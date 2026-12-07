#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeSpellbook.h"
#include "Misc/AutomationTest.h"
#include "Sockets.h"

#include <initializer_list>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeMagicExpiryNoticeTest,
	"Mattekar.NativeCore.Gameplay.MagicExpiryNotice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeMagicExpiryNoticeTest>
{
	static bool Run(FAcNativeMagicExpiryNoticeTest& Test, const FString& Parameters);
};

bool FAcNativeMagicExpiryNoticeTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeMagicExpiryNoticeTest>::Run(*this, Parameters);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeMagicExpiryNoticeTest>::Run(FAcNativeMagicExpiryNoticeTest& Test, const FString& Parameters)
{
	(void)Parameters;
	static constexpr uint32 Player = 0x50001234u;
	constexpr uint32 TimedId = 0x00010025u;
	constexpr uint32 SustainedId = 0x00020026u;
	constexpr uint32 SixtySeconds = 0x404E0000u;
	constexpr uint32 SustainedDuration = 0xBFF00000u;
	constexpr uint32 Multiplicative = 0x4000u;
	constexpr uint32 Additive = 0x8000u;
	FString Password;
	TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
		*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
		TEXT("fixture"), Password, FString());
	Worker->PlayerId = Player;
	Worker->Publish(EAcNativeSessionPhase::InWorld);
	const auto Inbound = [&Worker](std::initializer_list<uint32> Words)
	{
		Worker->HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 5.0);
	};
	const auto AddEnchant = [&Inbound](uint32 Sequence, uint32 Id, uint32 DurationHigh, uint32 ModifierType)
	{
		Inbound({0xF7B0u, Player, Sequence, 0x02C2u, Id, 0, 1, 0, 0, 0, DurationHigh, Player,
			0, 0, 0, 0, ModifierType, 0, 0x3F800000u});
	};
	Inbound({0xF7B0u, Player, 1, AcCore::PlayerDescriptionEventType, 0, 1, 0, Player, 0, 0, 0, 0, 0});
	AcCore::FSpellBase Timed;
	Timed.Name = "Timed buff";
	Worker->SpellDat.Spells.emplace(TimedId & 0xFFFFu, MoveTemp(Timed));
	AcCore::FSpellBase Sustained;
	Sustained.Name = "Sustained effect";
	Worker->SpellDat.Spells.emplace(SustainedId & 0xFFFFu, MoveTemp(Sustained));
	Worker->bSpellDatReady = true;
	AddEnchant(2, TimedId, SixtySeconds, Multiplicative);
	AddEnchant(3, SustainedId, SustainedDuration, Additive);
	const auto& Enchantments = Worker->WorldState.GetEnchantments();
	if (!Test.TestTrue(TEXT("both enchantments are present before removal"),
		Enchantments.count(TimedId) == 1 && Enchantments.count(SustainedId) == 1))
	{
		return false;
	}

	uint32 Cursor = ~0u;
	uint32 Dropped = 0;
	TArray<FAcNativeUiEvent> Events;
	Worker->ReadUiEvents(Cursor, Events, Dropped);
	Inbound({0xF7B0u, Player, 4, 0x02C3u, SustainedId});
	Inbound({0xF7B0u, Player, 5, 0x02C3u, SustainedId});
	Inbound({0xF7B0u, Player, 6, 0x02C3u, TimedId});
	Inbound({0xF7B0u, Player, 7, 0x02C3u, TimedId});
	AddEnchant(8, TimedId, SixtySeconds, Multiplicative);
	Inbound({0xF7B0u, Player, 9, 0x02C7u, TimedId});
	AddEnchant(10, SustainedId, SustainedDuration, Additive);
	Inbound({0xF7B0u, Player, 11, 0x02C7u, SustainedId});
	AddEnchant(12, SustainedId, SustainedDuration, Additive);
	Inbound({0xF7B0u, Player, 13, 0x02C8u, 1, SustainedId});
	Worker->ReadUiEvents(Cursor, Events, Dropped);
	if (Test.TestEqual(TEXT("timed and exhausted sustained removals each emit once; dispels stay silent"), Events.Num(), 2))
	{
		const FAcNativeGameplayText* SustainedLine = std::get_if<FAcNativeGameplayText>(&Events[0].Payload);
		Test.TestTrue(TEXT("exhausted item expiry names the spell in magic chat"),
			SustainedLine && SustainedLine->Text == TEXT("Sustained effect has expired.") &&
			SustainedLine->ChatType == AcNativeMagicChatType && !SustainedLine->bScreen);
		const FAcNativeGameplayText* TimedLine = std::get_if<FAcNativeGameplayText>(&Events[1].Payload);
		Test.TestTrue(TEXT("timed expiry still names the spell in magic chat"),
			TimedLine && TimedLine->Text == TEXT("Timed buff has expired.") &&
			TimedLine->ChatType == AcNativeMagicChatType && !TimedLine->bScreen);
	}
	Test.TestTrue(TEXT("both effects are removed from the registry"), Enchantments.empty());
	return true;
}

#endif
