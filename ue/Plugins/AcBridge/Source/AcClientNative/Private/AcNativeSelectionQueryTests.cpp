#include "AcNativeSelectionQueries.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcShadowState.h"
#include "Misc/AutomationTest.h"

#include <cstring>

static constexpr uint32 QueryFixturePlayer = 0x50001234;
static constexpr uint32 QueryFixtureCreature = 0x80001235;
static constexpr uint32 QueryFixtureItem = 0x80001236;

class FAcSelectionQueryFixture final
{
public:
	explicit FAcSelectionQueryFixture(FAutomationTestBase& InTest) : Test(InTest)
	{
		Inbound({0xF7B0, QueryFixturePlayer, 1, 0x13, 0, 1, 0, QueryFixturePlayer,
			0, 0, 0, 1, QueryFixtureItem, 0, 0});
		Create(QueryFixturePlayer, 0x10, 8);
		Create(QueryFixtureCreature, 0x10, 0x10);
		Create(QueryFixtureItem, 1, 0);
	}

	void Create(uint32 Id, uint32 Type, uint32 Flags, uint16 Instance = 0)
	{
		Inbound({0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, Instance, 0, 0, 0, Type, Flags});
	}

	void Select(uint32 Id)
	{
		Selection = Id;
		Queries.Refresh(World, Selection);
	}

	void Inbound(std::initializer_list<uint32> Words)
	{
		AcCore::FInboundMessage Message;
		Test.TestTrue(TEXT("fixture message decodes"), World.Consume(
			reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), Message) ==
			AcCore::EInboundDecode::Decoded);
		Queries.Refresh(World, Selection);
		std::optional<float> Health;
		Queries.Observe(Message, World.GetPlayerId(), Health);
	}

	bool TakesAction(uint32 Sequence, uint32 Type, uint32 Target, double Now = 0.0, double HealthInterval = 0.0)
	{
		const std::vector<uint8> Bytes = Queries.TakeAction(Sequence, Now, HealthInterval);
		uint32 Words[4]{};
		if (Bytes.size() != sizeof(Words))
		{
			return false;
		}
		std::memcpy(Words, Bytes.data(), sizeof(Words));
		return Words[0] == 0xF7B1 && Words[1] == Sequence && Words[2] == Type && Words[3] == Target;
	}

	bool HasNoAction(double Now = 0.0, double HealthInterval = 0.0)
	{
		return Queries.TakeAction(100, Now, HealthInterval).empty();
	}
	const FAcNativeSelectionVitalState& State() const { return Queries.GetState(); }

private:
	FAutomationTestBase& Test;
	AcCore::FShadowState World;
	FAcNativeSelectionQueries Queries;
	uint32 Selection = 0;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSelectionHealthTest,
	"Mattekar.NativeCore.Selection.HealthQuery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSelectionHealthTest::RunTest(const FString& Parameters)
{
	FAcSelectionQueryFixture Fixture(*this);
	Fixture.Select(QueryFixtureCreature);
	TestFalse(TEXT("health starts invalid"), Fixture.State().bHealthValid);
	TestTrue(TEXT("creature health query"), Fixture.TakesAction(7, 0x1BF, QueryFixtureCreature));
	TestTrue(TEXT("query is sent once"), Fixture.HasNoAction());
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 2, 0x1C0, QueryFixtureCreature, 0x3E800000});
	TestTrue(TEXT("matching health reply valid"), Fixture.State().bHealthValid);
	TestEqual(TEXT("health fraction"), Fixture.State().HealthFraction, 0.25f);
	Fixture.Inbound({0xF7B0, QueryFixturePlayer + 1, 3, 0x1C0, QueryFixtureCreature, 0x3F800000});
	TestEqual(TEXT("foreign recipient ignored"), Fixture.State().HealthFraction, 0.25f);
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 4, 0x1C0, QueryFixtureCreature, 0x40000000});
	TestEqual(TEXT("health clamps high"), Fixture.State().HealthFraction, 1.0f);
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 5, 0x1C0, QueryFixtureCreature, 0x7FC00000});
	TestFalse(TEXT("non-finite health invalidates"), Fixture.State().bHealthValid);
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 6, 0x1C0, QueryFixtureCreature, 0x3F000000});
	Fixture.Create(QueryFixtureCreature, 0x10, 0x10, 1);
	TestFalse(TEXT("replacement instance clears health"), Fixture.State().bHealthValid);
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 7, 0x1C0, QueryFixtureCreature, 0x3F800000});
	TestFalse(TEXT("old active instance reply ignored"), Fixture.State().bHealthValid);
	TestTrue(TEXT("old instance query stops"), Fixture.TakesAction(8, 0x1BF, 0));
	TestTrue(TEXT("new instance query starts"), Fixture.TakesAction(9, 0x1BF, QueryFixtureCreature));
	Fixture.Select(QueryFixtureItem);
	TestTrue(TEXT("health stops before item mana"), Fixture.TakesAction(10, 0x1BF, 0));
	TestTrue(TEXT("owned item mana starts"), Fixture.TakesAction(11, 0x263, QueryFixtureItem));
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 8, 0x1C0, QueryFixtureCreature, 0x3F800000});
	TestFalse(TEXT("former target cannot restore health"), Fixture.State().bHealthValid);
	Fixture.Select(QueryFixturePlayer);
	TestTrue(TEXT("mana stops before player health"), Fixture.TakesAction(12, 0x263, 0));
	TestTrue(TEXT("player health starts"), Fixture.TakesAction(13, 0x1BF, QueryFixturePlayer));
	Fixture.Select(0);
	TestTrue(TEXT("cleared selection stops health"), Fixture.TakesAction(14, 0x1BF, 0));
	TestTrue(TEXT("cleared selection stays quiet"), Fixture.HasNoAction());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSelectionHealthRepeatTest,
	"Mattekar.NativeCore.Selection.HealthQueryRepeats",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSelectionHealthRepeatTest::RunTest(const FString& Parameters)
{
	FAcSelectionQueryFixture Fixture(*this);
	Fixture.Select(QueryFixtureCreature);
	TestTrue(TEXT("first query"), Fixture.TakesAction(1, 0x1BF, QueryFixtureCreature, 100.0, 5.0));
	TestTrue(TEXT("not again before the interval"), Fixture.HasNoAction(104.9, 5.0));
	TestTrue(TEXT("a server that refreshes health is asked once"), Fixture.HasNoAction(200.0));
	TestTrue(TEXT("again after the interval"), Fixture.TakesAction(2, 0x1BF, QueryFixtureCreature, 105.0, 5.0));
	TestTrue(TEXT("one query per interval"), Fixture.HasNoAction(105.1, 5.0));
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 2, 0x1C0, QueryFixtureCreature, 0x3E800000});
	TestEqual(TEXT("the later answer is shown"), Fixture.State().HealthFraction, 0.25f);
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 3, 0x1C0, QueryFixtureCreature, 0});
	TestTrue(TEXT("a dead target is not asked about"), Fixture.HasNoAction(115.0, 5.0));
	Fixture.Select(0);
	TestTrue(TEXT("clearing the selection stops it"), Fixture.TakesAction(3, 0x1BF, 0, 120.0, 5.0));
	TestTrue(TEXT("no query without a target"), Fixture.HasNoAction(130.0, 5.0));
	Fixture.Select(QueryFixturePlayer);
	TestTrue(TEXT("a player is asked about on selection"), Fixture.TakesAction(4, 0x1BF, QueryFixturePlayer, 131.0, 5.0));
	TestTrue(TEXT("but not again when they cannot be attacked"), Fixture.HasNoAction(140.0, 5.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSelectionManaTest,
	"Mattekar.NativeCore.Selection.ItemManaQuery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSelectionManaTest::RunTest(const FString& Parameters)
{
	FAcSelectionQueryFixture Fixture(*this);
	Fixture.Select(QueryFixtureItem);
	TestTrue(TEXT("owned item query"), Fixture.TakesAction(1, 0x263, QueryFixtureItem));
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 2, 0x264, QueryFixtureItem, 0x3F000000, 1});
	TestTrue(TEXT("matching mana reply valid"), Fixture.State().bManaValid);
	TestEqual(TEXT("mana fraction"), Fixture.State().ManaFraction, 0.5f);
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 3, 0x264, QueryFixtureItem + 1, 0x3F800000, 1});
	TestEqual(TEXT("former item ignored"), Fixture.State().ManaFraction, 0.5f);
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 4, 0x264, QueryFixtureItem, 0x40000000, 1});
	TestEqual(TEXT("mana clamps high"), Fixture.State().ManaFraction, 1.0f);
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 5, 0x264, QueryFixtureItem, 0x7FC00000, 1});
	TestTrue(TEXT("successful non-finite mana follows shared validity rule"), Fixture.State().bManaValid);
	TestEqual(TEXT("non-finite mana normalizes to zero"), Fixture.State().ManaFraction, 0.0f);
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 6, 0x264, QueryFixtureItem, 0x3F000000, 0});
	TestFalse(TEXT("failed reply clears validity"), Fixture.State().bManaValid);
	TestTrue(TEXT("failed mana query stops"), Fixture.TakesAction(2, 0x263, 0));
	TestTrue(TEXT("failed query is not retried each frame"), Fixture.HasNoAction());
	Fixture.Select(0);
	Fixture.Select(QueryFixtureItem);
	TestTrue(TEXT("new selection can retry"), Fixture.TakesAction(3, 0x263, QueryFixtureItem));
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 7, 0x264, QueryFixtureItem, 0x3F000000, 1});
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 8, 0x197, 1, QueryFixtureItem, 2, 0});
	TestFalse(TEXT("stack growth clears mana"), Fixture.State().bManaValid);
	TestTrue(TEXT("stack growth stops query"), Fixture.TakesAction(4, 0x263, 0));
	TestTrue(TEXT("stack has no query"), Fixture.HasNoAction());
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 9, 0x197, 2, QueryFixtureItem, 1, 0});
	TestTrue(TEXT("single item can query again"), Fixture.TakesAction(5, 0x263, QueryFixtureItem));
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 10, 0x24, QueryFixtureItem});
	TestFalse(TEXT("ownership loss clears mana"), Fixture.State().bManaValid);
	TestTrue(TEXT("ownership loss stops query"), Fixture.TakesAction(6, 0x263, 0));
	TestTrue(TEXT("unowned item stays quiet"), Fixture.HasNoAction());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSelectionQuickReselectTest,
	"Mattekar.NativeCore.Selection.QuickReselect",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSelectionQuickReselectTest::RunTest(const FString& Parameters)
{
	FAcSelectionQueryFixture Fixture(*this);
	Fixture.Select(QueryFixtureItem);
	TestTrue(TEXT("initial mana query"), Fixture.TakesAction(1, 0x263, QueryFixtureItem));
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 2, 0x264, QueryFixtureItem, 0, 0});
	Fixture.Select(0);
	Fixture.Select(QueryFixtureItem);
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 3, 0x264, QueryFixtureItem, 0x3F800000, 1});
	TestFalse(TEXT("pending stop rejects old mana reply"), Fixture.State().bManaValid);
	TestTrue(TEXT("quick reselect preserves failed mana stop"), Fixture.TakesAction(2, 0x263, 0));
	TestTrue(TEXT("eligible reselect retries after stop"), Fixture.TakesAction(3, 0x263, QueryFixtureItem));
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 4, 0x264, QueryFixtureItem, 0x3F000000, 1});
	TestTrue(TEXT("new query accepts mana reply"), Fixture.State().bManaValid);
	Fixture.Select(QueryFixtureCreature);
	TestTrue(TEXT("item query stops"), Fixture.TakesAction(4, 0x263, 0));
	TestTrue(TEXT("health query starts"), Fixture.TakesAction(5, 0x1BF, QueryFixtureCreature));
	Fixture.Select(0);
	Fixture.Select(QueryFixtureCreature);
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 5, 0x1C0, QueryFixtureCreature, 0x3F800000});
	TestFalse(TEXT("pending stop rejects old health reply"), Fixture.State().bHealthValid);
	TestTrue(TEXT("quick reselect preserves health stop"), Fixture.TakesAction(6, 0x1BF, 0));
	TestTrue(TEXT("health reselect starts fresh query"), Fixture.TakesAction(7, 0x1BF, QueryFixtureCreature));
	Fixture.Inbound({0xF7B0, QueryFixturePlayer, 6, 0x1C0, QueryFixtureCreature, 0x3F000000});
	TestTrue(TEXT("new query accepts health reply"), Fixture.State().bHealthValid);
	return true;
}

#endif
