#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"

#include <initializer_list>
#include <vector>

// The AFK quality on the native session (#5779): the server's PrivateUpdateBool for boolean 110 reaches the player's
// qualities, which @afk reads, and the chat says so as retail's OnQualityChanged does.

using FAcNativeAfkTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeAfkTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeAfkTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		return Worker;
	}

	static void Inbound(FAcNativeSessionWorker& Worker, const std::vector<uint8>& Bytes)
	{
		Worker.HandleMessage(Bytes.data(), Bytes.size(), 0, 5.0);
	}

	static int32 AfkQuality(const FAcNativeSessionWorker& Worker)
	{
		const std::optional<AcCore::FPlayerDescriptionQualities>& Qualities = Worker.WorldState.GetQualities();
		if (!Qualities)
		{
			return -1;
		}
		const auto Found = Qualities->Properties.WireBooleans.Entries.find(110);
		return Found == Qualities->Properties.WireBooleans.Entries.end() ? -1 : Found->second;
	}

	static int32 CountLines(const FAcNativeSessionWorker& Worker, const TCHAR* Text)
	{
		int32 Count = 0;
		for (const FAcNativeUiEvent& Event : Worker.UiEvents)
		{
			const FAcNativeGameplayText* Line = std::get_if<FAcNativeGameplayText>(&Event.Payload);
			Count += Line && Line->Text == Text ? 1 : 0;
		}
		return Count;
	}
};

static std::vector<uint8> AfkWords(std::initializer_list<uint32> Words)
{
	std::vector<uint8> Bytes;
	for (const uint32 Word : Words)
	{
		for (uint32 Shift = 0; Shift < 32; Shift += 8)
		{
			Bytes.push_back(static_cast<uint8>(Word >> Shift));
		}
	}
	return Bytes;
}

static std::vector<uint8> PrivateUpdateBool(uint8 Stamp, uint32 Key, uint32 Value)
{
	std::vector<uint8> Bytes = AfkWords({0x02D1u});
	Bytes.push_back(Stamp);
	const std::vector<uint8> Tail = AfkWords({Key, Value});
	Bytes.insert(Bytes.end(), Tail.begin(), Tail.end());
	return Bytes;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeAfkQualityTest,
	"Mattekar.NativeCore.Gameplay.AfkQuality", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeAfkQualityTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeAfkTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::Inbound(*Worker, AfkWords({0xF7B0u, Access::Player, 1, 0x0013, 0, 1, 0, Access::Player, 0, 0, 0, 0, 0}));
	TestEqual(TEXT("the player description has no AFK quality"), Access::AfkQuality(*Worker), -1);

	Access::Inbound(*Worker, PrivateUpdateBool(1, 110, 1));
	TestEqual(TEXT("PrivateUpdateBool sets the AFK quality"), Access::AfkQuality(*Worker), 1);
	TestEqual(TEXT("and the chat says so"), Access::CountLines(*Worker, TEXT("You are now set to away-from-keyboard.")), 1);

	Access::Inbound(*Worker, PrivateUpdateBool(2, 110, 0));
	TestEqual(TEXT("clearing it reaches the qualities"), Access::AfkQuality(*Worker), 0);
	TestEqual(TEXT("and the chat says so"),
		Access::CountLines(*Worker, TEXT("You are no longer set to away-from-keyboard.")), 1);

	// A stale update the shadow state ignores says nothing (the quality stays clear).
	Access::Inbound(*Worker, PrivateUpdateBool(1, 110, 1));
	TestEqual(TEXT("a stale update leaves the quality"), Access::AfkQuality(*Worker), 0);
	TestEqual(TEXT("and says nothing"), Access::CountLines(*Worker, TEXT("You are now set to away-from-keyboard.")), 1);

	Access::Inbound(*Worker, PrivateUpdateBool(3, 109, 1));
	TestEqual(TEXT("another boolean says nothing"), Access::CountLines(*Worker, TEXT("You are now set to away-from-keyboard.")), 1);
	return true;
}

#endif
