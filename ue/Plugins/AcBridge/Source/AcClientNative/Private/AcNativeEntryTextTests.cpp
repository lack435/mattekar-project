#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"

// The server text that arrives while a character enters the world (the MOTD, #5871): retail prints it whenever it
// arrives; the native session holds it until the entry finishes and gives it to the chat's first read, in order, once.

using FAcNativeEntryTextTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeEntryTextTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeEntryTextTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		return Worker;
	}

	static void SetPhase(FAcNativeSessionWorker& Worker, EAcNativeSessionPhase Phase)
	{
		Worker.Publish(Phase);
	}

	/** A TextboxString of two letters (a packed string's length word and its letters) in chat type 0. */
	static void Textbox(FAcNativeSessionWorker& Worker, uint32 PackedTwoLetters)
	{
		const uint32 Packet[] = {AcCore::TextboxStringMessageType, PackedTwoLetters, 0u};
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Packet), sizeof(Packet), 0, 5.0, true);
	}

	static TArray<FString> Read(const FAcNativeSessionWorker& Worker, uint32& InOutCursor)
	{
		TArray<FAcNativeUiEvent> Events;
		uint32 Dropped = 0;
		Worker.ReadUiEvents(InOutCursor, Events, Dropped);
		TArray<FString> Lines;
		for (const FAcNativeUiEvent& Event : Events)
		{
			if (const FAcNativeGameplayText* Text = std::get_if<FAcNativeGameplayText>(&Event.Payload))
			{
				Lines.Add(Text->Text);
			}
		}
		return Lines;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeEntryTextTest,
	"Mattekar.NativeCore.Gameplay.EntryText", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeEntryTextTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeEntryTextTestAccess;
	using Phase = EAcNativeSessionPhase;
	constexpr uint32 Hi = 0x69480002;
	constexpr uint32 Yo = 0x6F590002;
	constexpr uint32 Ok = 0x6B4F0002;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	uint32 Cursor = ~0u;

	// A failed attempt drops what it held.
	Access::SetPhase(*Worker, Phase::Entering);
	Access::Textbox(*Worker, Ok);
	Access::SetPhase(*Worker, Phase::CharacterList);
	TestEqual(TEXT("nothing reaches the chat outside the world"), Access::Read(*Worker, Cursor).Num(), 0);

	// The next attempt's early text reaches the chat's first in-world read, in order.
	Access::SetPhase(*Worker, Phase::Entering);
	Access::Textbox(*Worker, Hi);
	Access::Textbox(*Worker, Yo);
	Access::SetPhase(*Worker, Phase::InWorld);
	const TArray<FString> Entry = Access::Read(*Worker, Cursor);
	TestEqual(TEXT("both lines held while entering, and not the failed attempt's"), Entry.Num(), 2);
	if (Entry.Num() == 2)
	{
		TestEqual(TEXT("in the order they came"), Entry[0], FString(TEXT("Hi")));
		TestEqual(TEXT("then the second"), Entry[1], FString(TEXT("Yo")));
	}
	TestEqual(TEXT("once"), Access::Read(*Worker, Cursor).Num(), 0);
	Access::Textbox(*Worker, Ok);
	const TArray<FString> InWorld = Access::Read(*Worker, Cursor);
	TestTrue(TEXT("in-world text still reaches the chat as it comes"), InWorld.Num() == 1 && InWorld[0] == TEXT("Ok"));

	// Logging out to the list and entering again: the reader keeps its cursor from the last entry, and sees only the
	// new entry's text.
	Access::Textbox(*Worker, Hi);
	Access::SetPhase(*Worker, Phase::CharacterList);
	Access::SetPhase(*Worker, Phase::Entering);
	Access::Textbox(*Worker, Yo);
	Access::SetPhase(*Worker, Phase::InWorld);
	const TArray<FString> Again = Access::Read(*Worker, Cursor);
	TestTrue(TEXT("a re-entry shows its own early text, nothing before it"), Again.Num() == 1 && Again[0] == TEXT("Yo"));

	// A fresh login with a different message.
	Access::SetPhase(*Worker, Phase::Closing);
	TUniquePtr<FAcNativeSessionWorker> Next = Access::MakeWorker();
	uint32 NextCursor = ~0u;
	Access::SetPhase(*Next, Phase::Entering);
	Access::Textbox(*Next, Ok);
	Access::SetPhase(*Next, Phase::InWorld);
	const TArray<FString> Fresh = Access::Read(*Next, NextCursor);
	TestTrue(TEXT("a new login shows its own message"), Fresh.Num() == 1 && Fresh[0] == TEXT("Ok"));
	return true;
}

#endif
