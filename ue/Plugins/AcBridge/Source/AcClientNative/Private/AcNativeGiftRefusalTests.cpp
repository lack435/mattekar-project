#include "AcNativeDecalSessionTestAccess.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include <cstring>
#include <string>
#include <vector>

using FAcNativeGiftRefusalTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeGiftRefusalTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeGiftRefusalTestAccessTag>
{
	static constexpr uint32 ItemId = 0x80000001;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = 0x50001234;
		return Worker;
	}
	static void Give(FAcNativeSessionWorker& Worker)
	{
		Worker.InventoryResult = {};
		Worker.bInventoryQueued = true;
		Worker.PendingInventoryRequestId = 42;
		Worker.PendingInventory = {AcCore::EInventoryRefusal::None, AcCore::EInventoryActionType::Give,
			AcCore::FGiveItem{0x50005678, ItemId, 1}};
		Worker.PendingInventoryItem = ItemId;
	}
	static void Say(FAcNativeSessionWorker& Worker, uint32 Code)
	{
		AcCore::FCommunicationEvent Event;
		Event.Type = AcCore::ECommunicationEventType::WeenieErrorWithString;
		Event.Payload = AcCore::FCommunicationError{Code, "Someone"};
		AcCore::FInboundMessage Message;
		Message.Payload = Event;
		Worker.ObserveInventory(Message);
	}
	/** The item's CreateObject: an empty model and physics description, then its name, class and type. */
	static bool AddItem(FAcNativeSessionWorker& Worker, const std::string& Name)
	{
		std::vector<uint32> Words{0xF745, ItemId, 0x11, 0, 0, 0, 0, 0, 0, 1, 0};
		std::string Packed(sizeof(uint16), '\0');
		Packed[0] = static_cast<char>(Name.size());
		Packed += Name;
		Packed.resize((Packed.size() + 3) / 4 * 4);
		const size_t NameAt = Words.size();
		Words.resize(NameAt + Packed.size() / sizeof(uint32));
		std::memcpy(Words.data() + NameAt, Packed.data(), Packed.size());
		Words.insert(Words.end(), {631, 0x80, 0});
		AcCore::FInboundMessage Message;
		return Worker.WorldState.Consume(reinterpret_cast<const uint8*>(Words.data()), Words.size() * sizeof(uint32),
			Message, 5.0) == AcCore::EInboundDecode::Decoded;
	}
	/** The last line said for the screen, if the Inventory says it too. */
	static FString LastGiftLine(const FAcNativeSessionWorker& Worker)
	{
		const FAcNativeGameplayText* Line = Worker.UiEvents.IsEmpty() ? nullptr
			: std::get_if<FAcNativeGameplayText>(&Worker.UiEvents.Last().Payload);
		return Line && Line->bScreen && Line->bGiftRefusal ? Line->Text : FString();
	}
	/** The failure, naming Code (0: none); the code the result has. */
	static uint32 Refuse(FAcNativeSessionWorker& Worker, uint32 Code = 0)
	{
		AcCore::FInventoryEvent Event;
		Event.Envelope.ObjectId = Worker.PlayerId;
		Event.Type = AcCore::EInventoryEventType::InventoryFailure;
		Event.Payload = AcCore::FInventoryError{ItemId, Code};
		AcCore::FInboundMessage Message;
		Message.Payload = Event;
		Worker.ObserveInventory(Message);
		return Worker.InventoryResult.RequestId == 42 && Worker.InventoryResult.State == AC_INVENTORY_OPERATION_FAILED
			? Worker.InventoryResult.ServerError : MAX_uint32;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeGiftRefusalTest,
	"Mattekar.NativeCore.Gameplay.GiftRefusal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeGiftRefusalTest::RunTest(const FString& Parameters)
{
	constexpr uint32 NotAcceptingGifts = 0x03EF;
	constexpr uint32 NoStackedObjects = 0x04CF;
	constexpr uint32 EnteredChatRoom = 0x051B;
	const TUniquePtr<FAcNativeSessionWorker> Worker = FAcNativeGiftRefusalTestAccess::MakeWorker();
	FAcNativeGiftRefusalTestAccess::Say(*Worker, NotAcceptingGifts);
	FAcNativeGiftRefusalTestAccess::Give(*Worker);
	TestEqual(TEXT("a gift refused without a word has no code, whatever was said before it"),
		FAcNativeGiftRefusalTestAccess::Refuse(*Worker), 0u);
	FAcNativeGiftRefusalTestAccess::Give(*Worker);
	FAcNativeGiftRefusalTestAccess::Say(*Worker, NotAcceptingGifts);
	TestEqual(TEXT("one refused after the server's line has that line's code (#9757)"),
		FAcNativeGiftRefusalTestAccess::Refuse(*Worker), NotAcceptingGifts);
	FAcNativeGiftRefusalTestAccess::Give(*Worker);
	FAcNativeGiftRefusalTestAccess::Say(*Worker, NoStackedObjects);
	TestEqual(TEXT("so has one refused as a stack"), FAcNativeGiftRefusalTestAccess::Refuse(*Worker), NoStackedObjects);
	FAcNativeGiftRefusalTestAccess::Give(*Worker);
	FAcNativeGiftRefusalTestAccess::Say(*Worker, EnteredChatRoom);
	TestEqual(TEXT("a line about something else is no reason"), FAcNativeGiftRefusalTestAccess::Refuse(*Worker), 0u);
	FAcNativeGiftRefusalTestAccess::Give(*Worker);
	FAcNativeGiftRefusalTestAccess::Say(*Worker, NotAcceptingGifts);
	FAcNativeGiftRefusalTestAccess::Refuse(*Worker);
	FAcNativeGiftRefusalTestAccess::Give(*Worker);
	TestEqual(TEXT("and the next gift starts without it"), FAcNativeGiftRefusalTestAccess::Refuse(*Worker), 0u);
	constexpr uint32 OnlyExamined = 0x04CD;
	FAcNativeGiftRefusalTestAccess::Give(*Worker);
	TestEqual(TEXT("one an NPC only looked at keeps the failure's own code (#9801)"),
		FAcNativeGiftRefusalTestAccess::Refuse(*Worker, OnlyExamined), OnlyExamined);
	// #10470: the line names the item with one article, and is marked as the Inventory's to say.
	for (const auto& [Name, Line] : {TPair<const char*, const TCHAR*>("Ust", TEXT("The Ust can't be given")),
		TPair<const char*, const TCHAR*>("A List of Items", TEXT("A List of Items can't be given")),
		TPair<const char*, const TCHAR*>("Apple", TEXT("The Apple can't be given"))})
	{
		const TUniquePtr<FAcNativeSessionWorker> Giver = FAcNativeGiftRefusalTestAccess::MakeWorker();
		TestTrue(TEXT("the item is known"), FAcNativeGiftRefusalTestAccess::AddItem(*Giver, Name));
		FAcNativeGiftRefusalTestAccess::Give(*Giver);
		FAcNativeGiftRefusalTestAccess::Refuse(*Giver);
		TestEqual(TEXT("the refused gift's line"), FAcNativeGiftRefusalTestAccess::LastGiftLine(*Giver), FString(Line));
	}
	return true;
}

#endif
