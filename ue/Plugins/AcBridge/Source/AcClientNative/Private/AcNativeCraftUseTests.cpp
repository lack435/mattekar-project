#include "AcNativeSessionWorker.h"

#include "Misc/AutomationTest.h"
#include "Sockets.h"

#include <initializer_list>

#if WITH_DEV_AUTOMATION_TESTS

// #10280: a dye that the server does not apply, and the little it says about that.
using FAcNativeCraftUseTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeCraftUseTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeCraftUseTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;
	static constexpr uint32 Dye = 0x80001230;
	static constexpr uint32 Shirt = 0x80001231;
	static constexpr uint32 EmptyPot = 0x80001232;

	TUniquePtr<FAcNativeSessionWorker> Worker;
	uint32 LastSequence = ~0u;

	/** The player carries two dye pots and a shirt in a main pack of this many slots. */
	TAcNativeSessionWorkerTestAccess(bool bClassic, uint32 Slots, uint32 DyeType = 0x00400000)
	{
		FString Password;
		Worker = MakeUnique<FAcNativeSessionWorker>(*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM),
			TEXT("127.0.0.1"), 9000, TEXT("fixture"), Password, FString());
		if (bClassic)
		{
			Worker->ApplyClassicGdlRules();
		}
		Worker->PlayerId = Player;
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		Inbound({AcCore::CreatePlayerMessageType, Player});
		constexpr uint32 HasItemCapacity = 0x2;
		constexpr uint32 HasStack = 0x3000;
		Create(Player, HasItemCapacity, 0x10, Slots);
		Receive(Dye, HasStack, DyeType, (100u << 16) | 2u);
		Receive(Shirt, HasStack, 0x4, (1u << 16) | 1u);
	}

	void Inbound(std::initializer_list<uint32> Words)
	{
		Worker->HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 5.0);
	}

	void Create(uint32 Id, uint32 Fields, uint32 Type, uint32 Field)
	{
		Inbound({AcCore::CreateObjectMessageType, Id, 0x11, 0, 0, 0, 0, 0, 0, 0, Fields, 0, 0, Type, 0, Field});
	}

	void Receive(uint32 Id, uint32 Fields, uint32 Type, uint32 Field)
	{
		Inbound({0xF7B0, Player, 1, 0x0022, Id, Player, 0, 0});
		Create(Id, Fields, Type, Field);
	}

	void Use(AcCore::EInventoryActionType Type)
	{
		Worker->PendingInventory.Type = Type;
		Worker->PendingInventoryItem = Dye;
		Worker->PendingInventoryRequestId = 9;
		if (Type == AcCore::EInventoryActionType::UseWithTarget)
		{
			Worker->PendingInventory.Payload = AcCore::FUseWithTarget{Dye, Shirt};
			Worker->CraftUse.Begin({Dye, Shirt}, Worker->WorldState);
		}
		Lines();
	}

	/** The player's next action takes the place of a use that has not ended. */
	void GiveUpUse()
	{
		Worker->bInventoryUseReplacementQueued = true;
		Worker->ReleaseUseAwaitingDone();
	}

	void Refuse(uint32 Item, uint32 Code) { Inbound({0xF7B0, Player, 1, 0x00A0, Item, Code}); }
	void UseUpOnePot() { Inbound({0xF7B0, Player, 1, 0x0197, 1, Dye, 1, 0}); }

	/** A cast waits for its answer too, or no longer does. */
	void WaitForCast(bool bWaits) { Worker->CastAwaitingDone = bWaits ? 1u : 0u; }

	/** The server sends an error on its own. */
	void SayError(uint32 Code)
	{
		const uint32 Words[] = {0x028Au, Code};
		Worker->HandleGameplayText(reinterpret_cast<const uint8*>(Words), sizeof(Words));
	}

	/** The server ends the use: how it went, then what the player reads. */
	FString Done(uint32 Code = 0)
	{
		Inbound({0xF7B0, Player, 1, 0x01C7, Code});
		return FString::Printf(TEXT("%s: %s"), Worker->InventoryResult.State == AC_INVENTORY_OPERATION_SUCCEEDED ?
			TEXT("worked") : TEXT("failed"), *Lines());
	}

	/** The lines since the last read that refuse the player's own action. */
	FString Refusals()
	{
		return Lines(true);
	}

	FString Lines(bool bRefusalsOnly = false)
	{
		uint32 Dropped = 0;
		TArray<FAcNativeUiEvent> Events;
		Worker->ReadUiEvents(LastSequence, Events, Dropped);
		TArray<FString> Said;
		for (const FAcNativeUiEvent& Event : Events)
		{
			if (const FAcNativeGameplayText* Text = std::get_if<FAcNativeGameplayText>(&Event.Payload);
				Text && (Text->bRefusal || !bRefusalsOnly))
			{
				Said.Add(Text->Text);
			}
		}
		return FString::Join(Said, TEXT("|"));
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCraftUseTest,
	"Mattekar.NativeCore.Gameplay.CraftUseUnsaidRefusals", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCraftUseTest::RunTest(const FString&)
{
	using Access = FAcNativeCraftUseTestAccess;
	using AcCore::EInventoryActionType;
	constexpr uint32 NotAcceptingGifts = 0x03EF;
	constexpr uint32 CombatStance = 0x0042;
	const FString PackFull = TEXT("failed: Your main pack is full. Free a slot in it and try again.");
	const FString Incompatible = TEXT("failed: That target is incompatible with the item.");
	const FString Worked = TEXT("worked: ");

	for (const EInventoryActionType Type : {EInventoryActionType::UseWithTarget, EInventoryActionType::Use})
	{
		Access Full(true, 2);
		Full.Use(Type);
		Full.Refuse(Access::EmptyPot, NotAcceptingGifts);
		TestEqual(TEXT("no room for the empty pot is named"), Full.Done(), PackFull);
		Full.Use(Type);
		Full.UseUpOnePot();
		TestEqual(TEXT("and forgotten by the next use"), Full.Done(), Worked);
	}
	Access Replaced(true, 2);
	Replaced.Use(EInventoryActionType::Use);
	Replaced.Refuse(Access::EmptyPot, NotAcceptingGifts);
	Replaced.GiveUpUse();
	Replaced.Use(EInventoryActionType::Use);
	TestEqual(TEXT("a use given up leaves nothing to the next"), Replaced.Done(), Worked);

	Access Roomy(true, 3);
	Roomy.Use(EInventoryActionType::UseWithTarget);
	Roomy.Refuse(Access::EmptyPot, NotAcceptingGifts);
	TestEqual(TEXT("the pack is not blamed while it has room"), Roomy.Done(), Worked);
	Roomy.Use(EInventoryActionType::UseWithTarget);
	Roomy.UseUpOnePot();
	TestEqual(TEXT("a used pot is a dye applied"), Roomy.Done(), Worked);
	Roomy.Use(EInventoryActionType::UseWithTarget);
	TestEqual(TEXT("nothing used and nothing said is a dye that does not fit"), Roomy.Done(), Incompatible);
	Roomy.Use(EInventoryActionType::UseWithTarget);
	TestEqual(TEXT("a combat stance is named"), Roomy.Done(CombatStance),
		FString(TEXT("failed: You must be at rest in peace mode to do trade skills.")));

	Access Tool(true, 3, 0x4000);
	Tool.Use(EInventoryActionType::UseWithTarget);
	TestEqual(TEXT("another tool may have worked unseen"), Tool.Done(), Worked);

	Access Later(false, 3);
	Later.Use(EInventoryActionType::UseWithTarget);
	TestEqual(TEXT("a server that explains itself is taken at its word"), Later.Done(), Worked);
	Later.Use(EInventoryActionType::UseWithTarget);
	Later.Inbound({0xF7B0, Access::Player, 1, 0x028A, CombatStance});
	TestEqual(TEXT("a combat stance refused on its own, before a use that ends well, is named"), Later.Done(),
		FString(TEXT("worked: You must be at rest in peace mode to do trade skills.")));
	Later.Inbound({0xF7B0, Access::Player, 1, 0x028A, CombatStance});
	TestEqual(TEXT("and says nothing with no craft waiting"), Later.Lines(), FString());
	Access LaterTool(false, 3, 0x4000);
	LaterTool.Use(EInventoryActionType::UseWithTarget);
	LaterTool.Inbound({0xF7B0, Access::Player, 1, 0x028A, CombatStance});
	TestEqual(TEXT("nor for a tool of another kind"), LaterTool.Done(), Worked);
	Access LaterFull(false, 2);
	LaterFull.Use(EInventoryActionType::UseWithTarget);
	LaterFull.Refuse(Access::EmptyPot, NotAcceptingGifts);
	TestEqual(TEXT("and over a full pack too"), LaterFull.Done(), Worked);
	return true;
}

// #10364: a refusal of the player's own action is told by its error code and by an action that waits for its answer,
// never by the words.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRefusalLinesTest,
	"Mattekar.NativeCore.Gameplay.RefusalLines",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRefusalLinesTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeCraftUseTestAccess;
	constexpr AcCore::EInventoryActionType UseOnTarget = AcCore::EInventoryActionType::UseWithTarget;
	const FString WrongKey = TEXT("The key doesn't fit this lock.\n");
	Access Session(true, 10);
	Session.Use(UseOnTarget);
	Session.Inbound({0xF7B0, Access::Player, 1, 0x01C7, 0x04B2});
	TestEqual(TEXT("a use that ends with an error is refused"), Session.Refusals(), WrongKey);

	Session.Use(UseOnTarget);
	Session.Inbound({0xF7B0, Access::Player, 1, 0x01C7, 0});
	TestEqual(TEXT("one that ends without is not"), Session.Refusals(), FString());

	Session.Use(UseOnTarget);
	Session.SayError(0x04B2);
	TestEqual(TEXT("an error that comes before the use ends refuses it too"), Session.Refusals(), WrongKey);
	Session.SayError(0x04E1);
	TestEqual(TEXT("a success said by the same message does not"), Session.Refusals(), FString());
	Session.SayError(0x001D);
	TestEqual(TEXT("nor a line the game shows centre-screen itself"), Session.Refusals(), FString());
	Session.WaitForCast(true);
	Session.SayError(0x04B2);
	TestEqual(TEXT("nor one that may be a spell's"), Session.Refusals(), FString());
	Session.WaitForCast(false);
	Session.Done();
	Session.SayError(0x04B2);
	TestEqual(TEXT("nor one with no action waiting"), Session.Refusals(), FString());
	return true;
}

#endif
