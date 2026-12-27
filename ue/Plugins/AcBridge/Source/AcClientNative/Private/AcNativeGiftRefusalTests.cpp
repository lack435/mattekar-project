#include "AcNativeDecalSessionTestAccess.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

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
	return true;
}

#endif
