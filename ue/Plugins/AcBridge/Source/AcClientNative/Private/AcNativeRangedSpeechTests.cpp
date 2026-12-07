#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcCreateObject.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeLock.h"
#include "SocketSubsystem.h"

#include <cstring>
#include <initializer_list>
#include <limits>

// HearRangedSpeech on the native session (#5868), as retail's HandleRangedTalkEvent hears it: from a known speaker
// within the line's range of the player (Position::distance, no radii, the boundary included), unless the speaker is
// squelched by id.

using FAcNativeRangedSpeechTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeRangedSpeechTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeRangedSpeechTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;
	static constexpr uint32 Cell = 0x12340001;
	static constexpr uint32 SpeechType = 2;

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

	static uint32 Bits(float Value)
	{
		uint32 Word = 0;
		std::memcpy(&Word, &Value, sizeof(Word));
		return Word;
	}

	/** An object placed at (X, 10) in CellId, facing north. */
	static void Place(FAcNativeSessionWorker& Worker, uint32 Id, uint32 CellId, float X)
	{
		const std::initializer_list<uint32> Words{AcCore::CreateObjectMessageType, Id, 0x11,
			AcCore::PhysicsDescFlags::HasPosition, 0, CellId, Bits(X), Bits(10.0f), 0, Bits(1.0f), 0, 0, 0,
			0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x10};
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 5.0, true);
	}

	/** "A" from "B", the speaker, heard within Range. */
	static void Say(FAcNativeSessionWorker& Worker, uint32 Speaker, float Range)
	{
		const uint32 Packet[] = {0x02BCu, 0x00410001u, 0x00420001u, Speaker, Bits(Range), SpeechType};
		Worker.HandleGameplayText(reinterpret_cast<const uint8*>(Packet), sizeof(Packet));
	}

	static void Squelch(FAcNativeSessionWorker& Worker, AcCore::FSquelchDatabase Database)
	{
		AcCore::FCommunicationEvent Event;
		Event.Envelope.emplace().ObjectId = Player;
		Event.Type = AcCore::ECommunicationEventType::SetSquelchDatabase;
		Event.Payload = MoveTemp(Database);
		AcCore::FInboundMessage Message;
		Message.Payload = MoveTemp(Event);
		FScopeLock Lock(&Worker.UpdateMutex);
		Worker.ObserveSocial(Message);
	}

	static uint32 Heard(const FAcNativeSessionWorker& Worker)
	{
		return Worker.UiEventSequence;
	}

	static const FAcNativeGameplayText* LastLine(const FAcNativeSessionWorker& Worker)
	{
		return Worker.UiEvents.IsEmpty() ? nullptr : std::get_if<FAcNativeGameplayText>(&Worker.UiEvents.Last().Payload);
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRangedSpeechTest,
	"Mattekar.NativeCore.Gameplay.RangedSpeech", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRangedSpeechTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRangedSpeechTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	constexpr uint32 Crier = 0x80001235;
	Access::Place(*Worker, Access::Player, Access::Cell, 190.0f);
	Access::Place(*Worker, Crier, Access::Cell, 180.0f);

	Access::Say(*Worker, Crier, 15.0f);
	TestEqual(TEXT("a speaker 10 m away is heard within 15 m"), Access::Heard(*Worker), 1u);
	if (const FAcNativeGameplayText* Line = Access::LastLine(*Worker))
	{
		TestTrue(TEXT("as speech"), Line->bSpeech && Line->bRangedSpeech);
		TestEqual(TEXT("from its speaker"), Line->SpeakerId, Crier);
		TestEqual(TEXT("named"), Line->SpeakerName, FString(TEXT("B")));
		TestEqual(TEXT("saying it"), Line->Text, FString(TEXT("A")));
		TestEqual(TEXT("in its chat type"), Line->ChatType, Access::SpeechType);
	}
	Access::Say(*Worker, Crier, 5.0f);
	TestEqual(TEXT("and not beyond a 5 m range"), Access::Heard(*Worker), 1u);
	Access::Say(*Worker, Crier, 10.0f);
	TestEqual(TEXT("the range's own distance is within it"), Access::Heard(*Worker), 2u);
	Access::Say(*Worker, Crier, std::numeric_limits<float>::quiet_NaN());
	TestEqual(TEXT("a range that is not a number hears nothing"), Access::Heard(*Worker), 2u);

	// The distance runs across a landblock edge: 4 m from the player at x = 190 to x = 2 in the block east of it.
	constexpr uint32 Neighbor = 0x80001236;
	Access::Place(*Worker, Neighbor, 0x13340001, 2.0f);
	Access::Say(*Worker, Neighbor, 5.0f);
	TestEqual(TEXT("a speaker across a landblock edge is measured globally"), Access::Heard(*Worker), 3u);

	Access::Say(*Worker, 0x80001237, 1000.0f);
	TestEqual(TEXT("a speaker the world has not created is not heard"), Access::Heard(*Worker), 3u);
	Access::Say(*Worker, 0, 1000.0f);
	TestEqual(TEXT("nor a line with no speaker"), Access::Heard(*Worker), 3u);

	// Squelch: by the speaker's id; retail checks with an empty name, so an account squelch by name does not apply.
	AcCore::FSquelchDatabase ByName;
	ByName.Accounts.push_back({"b", 1});
	Access::Squelch(*Worker, MoveTemp(ByName));
	Access::Say(*Worker, Neighbor, 5.0f);
	TestEqual(TEXT("an account squelch by name does not hide a ranged line"), Access::Heard(*Worker), 4u);
	AcCore::FSquelchDatabase ById;
	ById.Characters.emplace(Neighbor, AcCore::FSquelchInfo{{1u << Access::SpeechType}, "B", 0});
	Access::Squelch(*Worker, MoveTemp(ById));
	Access::Say(*Worker, Neighbor, 5.0f);
	TestEqual(TEXT("a speaker squelched by id is not heard"), Access::Heard(*Worker), 4u);
	return true;
}

#endif
