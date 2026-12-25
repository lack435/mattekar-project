#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeSpeakerMarker.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"

// #9637: chat lines retail composes itself from an inbound message.
using FAcNativeRetailLineTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeRetailLineTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeRetailLineTestAccessTag>
{
	static constexpr uint32 Player = 0x50001001;
	static constexpr uint32 Speaker = 0x50001002;
	static constexpr uint32 Stranger = 0x50001003;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker(EAcNativeSessionPhase Phase = EAcNativeSessionPhase::InWorld)
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		Worker->Publish(Phase);
		return Worker;
	}

	static void EnterWorld(FAcNativeSessionWorker& Worker)
	{
		Worker.Publish(EAcNativeSessionPhase::InWorld);
	}

	static void Word(TArray<uint8>& Bytes, uint32 Value)
	{
		Bytes.Append(reinterpret_cast<const uint8*>(&Value), sizeof(Value));
	}

	static void Text(TArray<uint8>& Bytes, const char* Value)
	{
		const uint16 Length = static_cast<uint16>(FCStringAnsi::Strlen(Value));
		Bytes.Append(reinterpret_cast<const uint8*>(&Length), sizeof(Length));
		Bytes.Append(reinterpret_cast<const uint8*>(Value), Length);
		while (Bytes.Num() % 4)
		{
			Bytes.Add(0);
		}
	}

	static void Send(FAcNativeSessionWorker& Worker, const TArray<uint8>& Bytes)
	{
		Worker.HandleMessage(Bytes.GetData(), Bytes.Num(), 0, 5.0);
	}

	static void Send(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 5.0);
	}

	static void Speech(FAcNativeSessionWorker& Worker, const char* Name, uint32 SpeakerId = Speaker)
	{
		TArray<uint8> Bytes;
		Word(Bytes, 0x02BB);
		Text(Bytes, "Secret words");
		Text(Bytes, Name);
		Word(Bytes, SpeakerId);
		Word(Bytes, 2);
		Send(Worker, Bytes);
	}

	static void Tell(FAcNativeSessionWorker& Worker, const char* Name)
	{
		TArray<uint8> Bytes;
		for (const uint32 Value : {0xF7B0u, Player, 1u, 0x02BDu})
		{
			Word(Bytes, Value);
		}
		Text(Bytes, "Secret words");
		Text(Bytes, Name);
		for (const uint32 Value : {Speaker, Player, 3u, 0u})
		{
			Word(Bytes, Value);
		}
		Send(Worker, Bytes);
	}

	static void Emote(FAcNativeSessionWorker& Worker, const char* Name)
	{
		TArray<uint8> Bytes;
		Word(Bytes, 0x01E0);
		Word(Bytes, Speaker);
		Text(Bytes, Name);
		Text(Bytes, "whispers a secret");
		Send(Worker, Bytes);
	}

	static void ServerText(FAcNativeSessionWorker& Worker, const char* Value)
	{
		TArray<uint8> Bytes;
		Word(Bytes, 0xF7E0);
		Text(Bytes, Value);
		Word(Bytes, 0);
		Send(Worker, Bytes);
	}

	static void Death(FAcNativeSessionWorker& Worker, uint32 VictimId, uint32 KillerId)
	{
		TArray<uint8> Bytes;
		Word(Bytes, 0x019E);
		Text(Bytes, "Drudge eats Bob!");
		Word(Bytes, VictimId);
		Word(Bytes, KillerId);
		Send(Worker, Bytes);
	}

	static void HearPlayerKillerDeaths(FAcNativeSessionWorker& Worker, bool bHear)
	{
		AcCore::FPlayerDescriptionOptions Options;
		constexpr uint32 HearPlayerKillerDeathsBit = 1u << (57 - 32);
		Options.SecondaryOptions = bHear ? HearPlayerKillerDeathsBit : 0;
		Worker.PlayerState.emplace(Options);
	}

	static void AddSpell(FAcNativeSessionWorker& Worker, uint32 Id, const char* Name)
	{
		AcCore::FSpellBase Spell;
		Spell.Name = Name;
		Worker.SpellDat.Spells.emplace(Id, MoveTemp(Spell));
		Worker.bSpellDatReady = true;
	}

	/** The lines published since the last call. */
	static TArray<FAcNativeGameplayText> TakeLines(FAcNativeSessionWorker& Worker)
	{
		TArray<FAcNativeGameplayText> Lines;
		for (const FAcNativeUiEvent& Event : Worker.UiEvents)
		{
			if (const FAcNativeGameplayText* Line = std::get_if<FAcNativeGameplayText>(&Event.Payload))
			{
				Lines.Add(*Line);
			}
		}
		Worker.UiEvents.Reset();
		return Lines;
	}

	static FString TakeText(FAcNativeSessionWorker& Worker)
	{
		return FString::JoinBy(TakeLines(Worker), TEXT("|"), [](const FAcNativeGameplayText& Line) { return Line.Text; });
	}
};

static bool IsGesture(const FString& Line, const TCHAR* Name, bool bOlthoiSpeaker)
{
	for (uint32 Index = 0; Index < AcNativeSpeakerMarker::GestureCount; ++Index)
	{
		if (Line == FString(Name) + TEXT(" ") + AcNativeSpeakerMarker::GetGesture(bOlthoiSpeaker, Index))
		{
			return true;
		}
	}
	return false;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSpeakerMarkerTest,
	"Mattekar.NativeCore.Gameplay.SpeakerMarker", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSpeakerMarkerTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRetailLineTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();

	Access::Speech(*Worker, "Baby Olthoi&");
	TArray<FAcNativeGameplayText> Lines = Access::TakeLines(*Worker);
	TestTrue(TEXT("a human sees an Olthoi's gesture, not its words"), Lines.Num() == 1 && !Lines[0].bSpeech &&
		Lines[0].ChatType == 2 && Lines[0].SpeakerId == Access::Speaker && IsGesture(Lines[0].Text, TEXT("Baby Olthoi"), true));
	Access::Tell(*Worker, "Queen&&");
	Lines = Access::TakeLines(*Worker);
	TestTrue(TEXT("nor the words of its tell"),
		Lines.Num() == 1 && Lines[0].ChatType == 3 && IsGesture(Lines[0].Text, TEXT("Queen"), true));
	Access::Emote(*Worker, "Queen&");
	Lines = Access::TakeLines(*Worker);
	TestTrue(TEXT("nor its custom emote"),
		Lines.Num() == 1 && Lines[0].ChatType == 0x0C && IsGesture(Lines[0].Text, TEXT("Queen"), true));

	Access::Speech(*Worker, "Envoy^");
	Lines = Access::TakeLines(*Worker);
	TestTrue(TEXT("a speaker everyone understands keeps the words and loses the marker"), Lines.Num() == 1 &&
		Lines[0].bSpeech && Lines[0].SpeakerName == TEXT("Envoy") && Lines[0].Text == TEXT("Secret words"));
	Access::Speech(*Worker, "Bob");
	TestEqual(TEXT("humans understand each other"), Access::TakeText(*Worker), FString(TEXT("Secret words")));
	Access::Speech(*Worker, "Me&", Access::Player);
	TestEqual(TEXT("the player's own words are never hidden"), Access::TakeText(*Worker), FString(TEXT("Secret words")));

	std::optional<AcCore::FPlayerDescriptionQualities> Olthoi;
	Olthoi.emplace().Properties.Integers.Entries[188] = 12;
	TestTrue(TEXT("an Olthoi does not understand a human"),
		AcNativeSpeakerMarker::IsGarbled(EAcNativeSpeakerMarker::None, Olthoi));
	TestFalse(TEXT("but understands another Olthoi"),
		AcNativeSpeakerMarker::IsGarbled(EAcNativeSpeakerMarker::Olthoi, Olthoi));
	Olthoi->Properties.WireBooleans.Entries[0x81] = 1;
	TestFalse(TEXT("nothing is hidden from a character the server exempts"),
		AcNativeSpeakerMarker::IsGarbled(EAcNativeSpeakerMarker::None, Olthoi));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRetailChatLinesTest,
	"Mattekar.NativeCore.Gameplay.RetailChatLines", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRetailChatLinesTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRetailLineTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();

	// Player killer deaths.
	Access::HearPlayerKillerDeaths(*Worker, false);
	Access::ServerText(*Worker, "Ann has slain Bob!\n[PKDe]");
	TestEqual(TEXT("a player killer death stays hidden from a player who did not ask"), Access::TakeText(*Worker), FString());
	Access::ServerText(*Worker, "Welcome");
	TestEqual(TEXT("other server text shows"), Access::TakeText(*Worker), FString(TEXT("Welcome")));
	Access::HearPlayerKillerDeaths(*Worker, true);
	Access::ServerText(*Worker, "Ann has slain Bob!\n[PKDe]");
	TestEqual(TEXT("it shows without the server's tag once asked for"),
		Access::TakeText(*Worker), FString(TEXT("Ann has slain Bob!")));

	// Deaths nearby.
	Access::Death(*Worker, Access::Speaker, Access::Stranger);
	TestEqual(TEXT("a death nearby is told to a bystander"), Access::TakeText(*Worker), FString(TEXT("Drudge eats Bob!")));
	Access::Death(*Worker, Access::Player, Access::Stranger);
	Access::Death(*Worker, Access::Speaker, Access::Player);
	TestEqual(TEXT("the two in it get their own notice instead"), Access::TakeText(*Worker), FString());

	// Allegiance members.
	Access::Send(*Worker, {0xF7B0, Access::Player, 1, 0x027A, Access::Speaker, 1});
	TestEqual(TEXT("a login before the profile has no name to show"), Access::TakeText(*Worker), FString());
	// A version 0 profile: one node, with the old f64 online time.
	Access::Send(*Worker, {0xF7B0, Access::Player, 2, 0x0020, 0, 1, 0, 1,
		Access::Speaker, 0, 0, 0, 0, 0, 0, 0, 0x00430001});
	Access::Send(*Worker, {0xF7B0, Access::Player, 3, 0x027A, Access::Speaker, 1});
	Access::Send(*Worker, {0xF7B0, Access::Player, 4, 0x027A, Access::Speaker, 0});
	Access::Send(*Worker, {0xF7B0, Access::Player, 5, 0x027A, Access::Stranger, 1});
	TestEqual(TEXT("a member's login and logout are told, a stranger's is not"),
		Access::TakeText(*Worker), FString(TEXT("C is logged in.|C has logged out.")));

	// An item refused.
	constexpr uint32 Item = 0x80001234;
	Access::Send(*Worker, {0xF7B0, Access::Player, 6, 0x00A0, Item, 0x002A});
	const TArray<FAcNativeGameplayText> Refusal = Access::TakeLines(*Worker);
	TestTrue(TEXT("a refused item says why, also when no request of ours waits"), Refusal.Num() == 1 && Refusal[0].bScreen &&
		Refusal[0].Text == TEXT("You are too encumbered to carry that!"));
	Access::Send(*Worker, {0xF7B0, Access::Player, 7, 0x00A0, Item, 0x002B});
	Access::Send(*Worker, {0xF7B0, Access::Player, 8, 0x00A0, Item, 0});
	Access::Send(*Worker, {0xF7B0, Access::Stranger, 9, 0x00A0, Item, 0x002A});
	TestEqual(TEXT("a code explained elsewhere, no code, and another player's refusal say nothing"),
		Access::TakeText(*Worker), FString());

	// Vitae.
	constexpr uint32 Vitae = 666;
	Access::AddSpell(*Worker, Vitae, "Vitae");
	Access::Send(*Worker, {0xF7B0, Access::Player, 10, 0x0013, 0, 1, 0, Access::Player, 0, 0, 0, 0, 0});
	Access::Send(*Worker, {0xF7B0, Access::Player, 11, 0x02C2,
		Vitae, 0, 1, 0, 0, 0, 0x403E0000, Access::Player, 0, 0, 0, 0, 0x00804000, 0, 0});
	Access::TakeLines(*Worker);
	Access::Send(*Worker, {0xF7B0, Access::Player, 12, 0x02C3, Vitae});
	TestEqual(TEXT("worked off vitae is told"), Access::TakeText(*Worker), FString(TEXT("Vitae penalty has expired.")));

	// Server text held while entering follows the same rule.
	Worker = Access::MakeWorker(EAcNativeSessionPhase::Entering);
	Access::ServerText(*Worker, "Ann has slain Bob!\n[PKDe]");
	Access::ServerText(*Worker, "Hello");
	Access::EnterWorld(*Worker);
	TestEqual(TEXT("a death announced during the entry stays hidden"), Access::TakeText(*Worker), FString(TEXT("Hello")));
	return true;
}

#endif
