#include "AcNativeCharacterData.h"
#include "AcNativeSessionWorker.h"
#include "AcCore/AcGameEnvelopes.h"
#include "ac_bridge_protocol.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"
#include <initializer_list>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCharacterDataTest,
	"Mattekar.NativeCore.Gameplay.CharacterData", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeCharacterDataTest>
{
	static bool Run(FAcNativeCharacterDataTest& Test, const FString& Parameters);
};

bool FAcNativeCharacterDataTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeCharacterDataTest>::Run(*this, Parameters);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeCharacterDataTest>::Run(FAcNativeCharacterDataTest& Test, const FString& Parameters)
{
	constexpr uint32 Player = 0x50001234;
	FString Password;
	FAcNativeSessionWorker Worker(*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM),
		TEXT("127.0.0.1"), 9000, TEXT("fixture"), Password, FString());
	Worker.PlayerId = Player;
	Worker.Publish(EAcNativeSessionPhase::Entering);

	// A PlayerDescription with Strength 90 and one trained skill.
	const uint32 Login[] = {0xF7B0, Player, 1, 0x13, 0, 1, 3, Player, 1, 0, 90, 0,
		0x00080001, 6, 0x00010000, 2, 0, 5, 0, 0, 0, 0, 0, 0, 0, 0};
	Worker.HandleMessage(reinterpret_cast<const uint8*>(Login), sizeof(Login), 0, 5.0);
	uint32 Revision = 0;
	FAcNativeCharacterData Data;
	Test.TestFalse(TEXT("Entering does not publish a partial character"), Worker.CopyCharacter(Revision, Data));
	Worker.Publish(EAcNativeSessionPhase::InWorld);
	if (!Test.TestTrue(TEXT("Player description publishes on entry"), Worker.CopyCharacter(Revision, Data)))
	{
		return false;
	}
	Test.TestEqual(TEXT("Character identity"), Data.PlayerId, Player);
	Test.TestEqual(TEXT("Initial Strength"), Data.Qualities.Attributes.Attributes[0].InitialLevel, 90u);
	const AcCore::FPlayerDescriptionSkill* InitialSkill = nullptr;
	const auto Initial = Data.Qualities.Skills.Entries.find(6);
	if (Initial != Data.Qualities.Skills.Entries.end())
	{
		InitialSkill = &Initial->second;
	}
	if (!Test.TestNotNull(TEXT("Initial skill record"), InitialSkill))
	{
		return false;
	}
	Test.TestEqual(TEXT("Initial skill class"), InitialSkill->AdvancementClass, 2u);
	Test.TestFalse(TEXT("Same revision does not copy twice"), Worker.CopyCharacter(Revision, Data));

	const auto ReceiveUpdate = [&Worker](uint32 Opcode, std::initializer_list<uint32> Words)
	{
		TArray<uint8> Packet;
		Packet.Append(reinterpret_cast<const uint8*>(&Opcode), sizeof(Opcode));
		Packet.Add(1);
		for (const uint32 Word : Words)
		{
			Packet.Append(reinterpret_cast<const uint8*>(&Word), sizeof(Word));
		}
		Worker.HandleMessage(Packet.GetData(), Packet.Num(), 0, 6.0);
	};
	ReceiveUpdate(0x02E3, {1, 2, 90, 100});
	ReceiveUpdate(0x02E1, {6, 3});
	if (!Test.TestTrue(TEXT("Private stat and skill updates publish"), Worker.CopyCharacter(Revision, Data)))
	{
		return false;
	}
	Test.TestEqual(TEXT("Updated Strength ranks"), Data.Qualities.Attributes.Attributes[0].Ranks, 2u);
	const auto Updated = Data.Qualities.Skills.Entries.find(6);
	if (Test.TestTrue(TEXT("Updated skill remains present"), Updated != Data.Qualities.Skills.Entries.end()))
	{
		Test.TestEqual(TEXT("Updated skill class"), Updated->second.AdvancementClass, 3u);
	}

	constexpr uint32 NearbyObject = 0x80001234;
	const uint32 Create[] = {0xF745, NearbyObject, 0x11, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0};
	Worker.HandleMessage(reinterpret_cast<const uint8*>(Create), sizeof(Create), 0, 7.0);
	ReceiveUpdate(0x02CE, {NearbyObject, 25, 10});
	Test.TestNotNull(TEXT("Nearby object's quality delta applied"), Worker.WorldState.FindObjectQualityDeltas(NearbyObject));
	Test.TestFalse(TEXT("Nearby object's delta leaves the character revision alone"), Worker.CopyCharacter(Revision, Data));
	ReceiveUpdate(0x02CE, {Player, 25, 10});
	if (!Test.TestTrue(TEXT("An explicit player delta publishes"), Worker.CopyCharacter(Revision, Data)))
	{
		return false;
	}
	const auto Level = Data.Qualities.Properties.Integers.Entries.find(25);
	if (Test.TestTrue(TEXT("The new level is present"), Level != Data.Qualities.Properties.Integers.Entries.end()))
	{
		Test.TestEqual(TEXT("The new level was copied"), Level->second, 10);
	}
	ReceiveUpdate(0x02D9, {1, NearbyObject});
	Test.TestTrue(TEXT("A delta with an implicit player target publishes"), Worker.CopyCharacter(Revision, Data));

	Worker.Publish(EAcNativeSessionPhase::Closing);
	Revision = 0;
	Test.TestFalse(TEXT("Closing session cannot supply a character"), Worker.CopyCharacter(Revision, Data));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCharacterQuoteTest,
	"Mattekar.NativeCore.Gameplay.CharacterAdvance.Quote",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCharacterQuoteTest::RunTest(const FString& Parameters)
{
	using AcCore::ECharacterAdvanceAction;
	AcCore::FQualityTables Tables;
	Tables.AttributeExperience = {0, 110, 277};
	Tables.VitalExperience = {0, 73, 184};
	Tables.TrainedExperience = {0, 58, 144, 262, 416, 526, 704};
	Tables.Skills.emplace(47, AcCore::FSkillFormula{});
	Tables.Skills.emplace(7, AcCore::FSkillFormula{0, {}, {}, 6});
	AcCore::FPlayerDescriptionQualities Qualities;
	Qualities.Attributes.WireMask = 0x41;
	Qualities.Attributes.Attributes[0] = {1, 100, 130};
	Qualities.Skills.Entries[47] = {5, 1, 2, 526};
	const std::optional<AcCore::FCharacterAdvanceQuote> Primary = AcCore::QuoteCharacterAdvance(
		Qualities, Tables, ECharacterAdvanceAction::RaiseAttribute, 1, 1);
	const std::optional<AcCore::FCharacterAdvanceQuote> Vital = AcCore::QuoteCharacterAdvance(
		Qualities, Tables, ECharacterAdvanceAction::RaiseVital, 1, 10);
	const std::optional<AcCore::FCharacterAdvanceQuote> Skill = AcCore::QuoteCharacterAdvance(
		Qualities, Tables, ECharacterAdvanceAction::RaiseSkill, 47, 1);
	const std::optional<AcCore::FCharacterAdvanceQuote> Train = AcCore::QuoteCharacterAdvance(
		Qualities, Tables, ECharacterAdvanceAction::TrainSkill, 7, 0);
	if (!TestTrue(TEXT("All four eligible targets quote"), Primary && Vital && Skill && Train))
	{
		return false;
	}
	TestEqual(TEXT("Primary uses the actual invested XP for the remainder"), Primary->Cost, 147u);
	TestEqual(TEXT("Raise ten stops at the table cap"), Vital->RankGain, 2u);
	TestEqual(TEXT("Vital uses its own curve"), Vital->Cost, 184u);
	TestEqual(TEXT("Skill uses its trained curve"), Skill->Cost, 178u);
	TestEqual(TEXT("Training uses the table's credit cost"), Train->Cost, 6u);
	TestFalse(TEXT("An untrained skill can't take XP"), AcCore::QuoteCharacterAdvance(
		Qualities, Tables, ECharacterAdvanceAction::RaiseSkill, 7, 1).has_value());

	const std::vector<uint8_t> Wire = AcCore::EncodeCharacterAdvance(17, ECharacterAdvanceAction::TrainSkill, 7, 6);
	const std::vector<uint8_t> Expected{0xb1, 0xf7, 0, 0, 17, 0, 0, 0, 0x47, 0, 0, 0, 7, 0, 0, 0, 6, 0, 0, 0};
	TestTrue(TEXT("Train sends target and exact credit count in the action"), Wire == Expected);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCharacterAdvanceTest,
	"Mattekar.NativeCore.Gameplay.CharacterAdvance.Authority",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeCharacterAdvanceTest>
{
	static bool Run(FAcNativeCharacterAdvanceTest& Test, const FString& Parameters);
};

bool FAcNativeCharacterAdvanceTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeCharacterAdvanceTest>::Run(*this, Parameters);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeCharacterAdvanceTest>::Run(FAcNativeCharacterAdvanceTest& Test, const FString& Parameters)
{
	constexpr uint32 Player = 0x50001234;
	FString Password;
	FAcNativeSessionWorker Worker(*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM),
		TEXT("127.0.0.1"), 9000, TEXT("fixture"), Password, FString());
	Worker.PlayerId = Player;
	Worker.Publish(EAcNativeSessionPhase::InWorld);
	Worker.QualityTables.emplace().AttributeExperience = {0, 110, 277};
	const uint32 Login[] = {0xF7B0, Player, 1, 0x13, 0x80, 1, 0x00080001, 2, 1100, 0,
		1, Player, 1, 0, 90, 0, 0, 0, 0, 0, 0};
	Worker.HandleMessage(reinterpret_cast<const uint8*>(Login), sizeof(Login), 0, 5.0);
	FAcNativeCharacterAdvanceRequest Request{1, 1, Player, Worker.CharacterRevision - 1,
		AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_1, 1, 110};
	uint32 Sequence = 0;
	uint32 Cursor = 0;
	FAcNativeCharacterAdvanceResult Result;
	if (!Test.TestTrue(TEXT("Submit a stale quote for worker validation"), Worker.RequestCharacterAdvance(Request, Sequence)))
	{
		return false;
	}
	Worker.PumpCharacterAdvance(5.0);
	Test.TestTrue(TEXT("Rejection terminates the request"), Worker.CopyCharacterAdvanceResult(Cursor, Result));
	Test.TestEqual(TEXT("Stale quote is refused"), Result.Error, static_cast<uint32>(AC_CHARACTER_ERROR_STALE_GENERATION));
	Test.TestEqual(TEXT("Refusal sends no action"), Worker.LastActionSequence.load(), 0u);

	Request.RequestId = 2;
	Request.Revision = Worker.CharacterRevision;
	if (!Test.TestTrue(TEXT("A fresh quote enters the pending slot"), Worker.RequestCharacterAdvance(Request, Sequence)))
	{
		return false;
	}
	Test.TestFalse(TEXT("Only one advancement can be pending"), Worker.RequestCharacterAdvance(Request, Sequence));
	// The transport is absent in this fixture. Start at the post-send boundary and feed its decoded server replies.
	Worker.PendingCharacterAdvance->SentQuote = AcCore::FCharacterAdvanceQuote{{0, 0, 0}, 1, 110};
	Worker.PendingCharacterAdvance->BeforeXp = 1100;
	Worker.PendingCharacterAdvance->Deadline = 15.0;
	const auto InboundUpdate = [&Worker](uint32 Opcode, std::initializer_list<uint32> Words, double Now)
	{
		TArray<uint8> Packet;
		Packet.Append(reinterpret_cast<const uint8*>(&Opcode), sizeof(Opcode));
		Packet.Add(1);
		for (const uint32 Word : Words)
		{
			Packet.Append(reinterpret_cast<const uint8*>(&Word), sizeof(Word));
		}
		Worker.HandleMessage(Packet.GetData(), Packet.Num(), 0, Now);
		Worker.PumpCharacterAdvance(Now);
	};
	InboundUpdate(0x02CF, {2, 990, 0}, 6.0);
	Test.TestFalse(TEXT("Balance alone cannot confirm a raise"), Worker.CopyCharacterAdvanceResult(Cursor, Result));
	InboundUpdate(0x02E3, {1, 1, 90, 110}, 7.0);
	Test.TestTrue(TEXT("Both server updates confirm the raise"), Worker.CopyCharacterAdvanceResult(Cursor, Result));
	Test.TestEqual(TEXT("The response belongs to this operation"), Result.Request.RequestId, Request.RequestId);
	Test.TestEqual(TEXT("Exact progress confirms success"), Result.State, static_cast<uint32>(AC_CHARACTER_TERMINAL_SUCCEEDED));
	return true;
}

#endif
