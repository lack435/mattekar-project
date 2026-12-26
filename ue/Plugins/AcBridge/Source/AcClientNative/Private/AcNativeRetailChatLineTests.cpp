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

	static void ServerText(FAcNativeSessionWorker& Worker, const char* Value, uint32 ChatType = 0)
	{
		TArray<uint8> Bytes;
		Word(Bytes, 0xF7E0);
		Text(Bytes, Value);
		Word(Bytes, ChatType);
		Send(Worker, Bytes);
	}

	/** The server's squelch list: nobody squelched, and the types in the mask words filtered. */
	static void Filter(FAcNativeSessionWorker& Worker, uint32 Low, uint32 High = 0)
	{
		Send(Worker, {0xF7B0, Player, 1, 0x01F4, 0, 0, 4, Low, High, High, High, 0, 0});
	}

	/** A game event with a name or sentence, then Words. */
	static void NamedEvent(FAcNativeSessionWorker& Worker, uint32 Type, const char* Value,
		std::initializer_list<uint32> Words = {})
	{
		TArray<uint8> Bytes;
		for (const uint32 Header : {0xF7B0u, Player, 1u, Type})
		{
			Word(Bytes, Header);
		}
		Text(Bytes, Value);
		for (const uint32 Argument : Words)
		{
			Word(Bytes, Argument);
		}
		Send(Worker, Bytes);
	}

	/** Combat feedback published since the last call: true as shown in chat, false as hidden there. */
	static TArray<bool> TakeCombatShown(FAcNativeSessionWorker& Worker)
	{
		TArray<bool> Shown;
		for (const FAcNativeUiEvent& Event : Worker.UiEvents)
		{
			if (const FAcNativeCombatFeedback* Feedback = std::get_if<FAcNativeCombatFeedback>(&Event.Payload))
			{
				Shown.Add(!Feedback->bChatHidden);
			}
		}
		Worker.UiEvents.Reset();
		return Shown;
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

// #9655: the global filter hides the lines retail asks it about (re/wire/communication-events.md, "Global filter").
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeGlobalChatFilterTest,
	"Mattekar.NativeCore.Gameplay.GlobalChatFilter", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeGlobalChatFilterTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRetailLineTestAccess;
	constexpr uint32 System = 5;
	constexpr uint32 Combat = 6;
	constexpr uint32 Magic = 7;
	constexpr uint32 Recall = 23;
	constexpr uint32 Salvaging = 25;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	const auto Hits = [&Worker]
	{
		// A hit by the player, one on the player, and an evasion each way.
		Access::NamedEvent(*Worker, 0x01B1, "Drudge", {1, 0, 0, 10, 0, 0, 0});
		Access::NamedEvent(*Worker, 0x01B2, "Drudge", {1, 0, 0, 10, 0, 0, 0, 0});
		Access::NamedEvent(*Worker, 0x01B3, "Drudge");
		Access::NamedEvent(*Worker, 0x01B4, "Drudge");
		return Access::TakeCombatShown(*Worker);
	};
	const auto Salvage = [&Worker]
	{
		Access::Send(*Worker, {0xF7B0, Access::Player, 1, 0x02B4, 40, 0, 0, 0});
		return Access::TakeText(*Worker);
	};
	const TArray<bool> AllShown{true, true, true, true};

	// The server's text, with a filter on Recall.
	Access::Filter(*Worker, 1u << Recall);
	Access::ServerText(*Worker, "Recalled", Recall);
	TestEqual(TEXT("server text of a filtered type is hidden"), Access::TakeText(*Worker), FString());
	Access::ServerText(*Worker, "Cast", Magic);
	TestEqual(TEXT("another type shows"), Access::TakeText(*Worker), FString(TEXT("Cast")));
	TestTrue(TEXT("and so do hits and evasions"), Hits() == AllShown);
	TestEqual(TEXT("and a salvage result"), Salvage(), FString(TEXT("Salvaging Failed!")));

	// Everything filtered: the types retail never filters still show.
	Access::Filter(*Worker, MAX_uint32, MAX_uint32);
	for (const uint32 Type : {0u, 4u, System, 13u, 20u, 0x1Au, 31u, 0x21u})
	{
		Access::ServerText(*Worker, "Always", Type);
		TestEqual(*FString::Printf(TEXT("type %u always shows"), Type), Access::TakeText(*Worker), FString(TEXT("Always")));
	}
	for (const uint32 Type : {1u, 2u, 3u, Combat, Magic, 12u, 16u, 17u, 18u, 19u, 21u, 22u, Recall, 24u, Salvaging})
	{
		Access::ServerText(*Worker, "Never", Type);
		TestEqual(*FString::Printf(TEXT("type %u is hidden"), Type), Access::TakeText(*Worker), FString());
	}

	// The lines the client writes itself. Types 21 and 22 are the colors hits print in, not what filters them.
	Access::Filter(*Worker, (1u << 21) | (1u << 22));
	TestTrue(TEXT("a filter on the hits' colors leaves them"), Hits() == AllShown);
	Access::Filter(*Worker, 1u << Combat);
	TestTrue(TEXT("the Combat filter hides hits and evasions in chat only"), Hits() == TArray<bool>({false, false, false, false}));
	Access::NamedEvent(*Worker, 0x01AD, "You flatten Drudge!");
	Access::NamedEvent(*Worker, 0x01AC, "Drudge flattens you!");
	TestTrue(TEXT("both sides of a death always show"), Access::TakeCombatShown(*Worker) == TArray<bool>({true, true}));
	Access::Death(*Worker, Access::Speaker, Access::Stranger);
	TestEqual(TEXT("and a death nearby"), Access::TakeText(*Worker), FString(TEXT("Drudge eats Bob!")));
	Access::Filter(*Worker, 1u << Salvaging);
	TestEqual(TEXT("the Salvaging filter hides the result"), Salvage(), FString());

	const auto MagicHit = [&Worker]
	{
		Access::ServerText(*Worker, "You blast Drudge for 12 points with Flame Bolt I.", Magic);
		return Access::TakeCombatShown(*Worker);
	};
	constexpr uint32 Vitae = 666;
	Access::AddSpell(*Worker, Vitae, "Vitae");
	const auto Expire = [&Worker]
	{
		Access::Send(*Worker, {0xF7B0, Access::Player, 10, 0x0013, 0, 1, 0, Access::Player, 0, 0, 0, 0, 0});
		Access::Send(*Worker, {0xF7B0, Access::Player, 11, 0x02C2,
			Vitae, 0, 1, 0, 0, 0, 0x403E0000, Access::Player, 0, 0, 0, 0, 0x00804000, 0, 0});
		Access::TakeLines(*Worker);
		Access::Send(*Worker, {0xF7B0, Access::Player, 12, 0x02C3, Vitae});
		return Access::TakeText(*Worker);
	};
	TestTrue(TEXT("a spell's hit shows"), MagicHit() == TArray<bool>({true}));
	TestEqual(TEXT("and its expiry"), Expire(), FString(TEXT("Vitae penalty has expired.")));
	Access::Filter(*Worker, 1u << Magic);
	TestTrue(TEXT("the Magic filter hides a spell's hit in chat only"), MagicHit() == TArray<bool>({false}));
	TestEqual(TEXT("and the expiry"), Expire(), FString());

	// Server text held while entering, once the filter is known.
	Worker = Access::MakeWorker(EAcNativeSessionPhase::Entering);
	Access::Filter(*Worker, 1u << Recall);
	Access::ServerText(*Worker, "Recalled", Recall);
	Access::ServerText(*Worker, "Hello", System);
	Access::EnterWorld(*Worker);
	TestEqual(TEXT("the filter holds during the entry"), Access::TakeText(*Worker), FString(TEXT("Hello")));
	return true;
}

#endif
