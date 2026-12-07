#include "AcBridgeReader.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcLobbyDomain.h"
#include "Misc/AutomationTest.h"

// The UI model drains its reader while out of the world (#5871). A native reader is left alone: its session gives
// nothing out of its own world, and a read there would spend an entry's first read, the one carrying the server text
// held while entering (the MOTD), before the world frame is ready. A read of a native lobby with no session in its
// world resets the cursor, so a drain that read would show here.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiEventDrainTest, "Mattekar.UI.Model.OutOfWorldDrain",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiEventDrainTest::RunTest(const FString& Parameters)
{
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	FAcBridgeReader Native(Lobby);
	uint32 Cursor = 42;
	Native.DrainUiEventsOutOfWorld(Cursor);
	TestEqual(TEXT("an out-of-world drain leaves the native reader's cursor alone"), Cursor, 42u);
	TArray<FAcUiEvent> Events;
	uint32 Dropped = 0;
	Native.ReadUiEvents(Cursor, Events, Dropped);
	TestEqual(TEXT("where a read would have restarted it"), Cursor, ~0u);
	return true;
}

#endif
