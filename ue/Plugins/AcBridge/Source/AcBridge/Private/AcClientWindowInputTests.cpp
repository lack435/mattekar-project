#include "AcClientWindowInput.h"

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

#include "Misc/AutomationTest.h"

// #3728: the client reads a key message's key as its scan code plus 0x80 for the extended bit (lParam bit 24), so
// Num Enter reaches it as DIK_NUMPADENTER (0x9C), retail's map view, only when it is packed as VK_RETURN with that bit,
// on its press and its release; the main Enter (DIK_RETURN, 0x1C, chat) is packed without it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcClientWindowInputNumPadEnterTest,
	"Mattekar.Input.ClientWindowNumPadEnter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static uint32 ClientKeyOf(const FAcClientKeyMessage& Packed)
{
	const uint32 Scan = (Packed.LParam >> 16) & 0xFFu;
	return Scan | ((Packed.LParam & (1u << 24)) != 0u ? 0x80u : 0u);
}

bool FAcClientWindowInputNumPadEnterTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FModifierKeysState NoModifiers;
	// The Num Enter translator keeps Enter's key code on the Num Enter event it sends.
	const FKeyEvent NumPadEnter(AcInputKeys::NumPadEnter, NoModifiers, 0, false, 0, VK_RETURN);
	const FKeyEvent Enter(EKeys::Enter, NoModifiers, 0, false, 0, VK_RETURN);

	const FAcClientKeyMessage NumPadDown = AcPackKeyMessage(NumPadEnter, true);
	const FAcClientKeyMessage NumPadUp = AcPackKeyMessage(NumPadEnter, false);
	TestEqual(TEXT("Num Enter goes as VK_RETURN"), NumPadDown.VirtualKey, static_cast<uint32>(VK_RETURN));
	TestEqual(TEXT("its press is a key down"), NumPadDown.Message, static_cast<uint32>(WM_KEYDOWN));
	TestEqual(TEXT("and reads as DIK_NUMPADENTER"), ClientKeyOf(NumPadDown), 0x9Cu);
	TestEqual(TEXT("its release is a key up"), NumPadUp.Message, static_cast<uint32>(WM_KEYUP));
	TestEqual(TEXT("and reads as DIK_NUMPADENTER too"), ClientKeyOf(NumPadUp), 0x9Cu);

	const FAcClientKeyMessage EnterDown = AcPackKeyMessage(Enter, true);
	TestEqual(TEXT("the main Enter goes as VK_RETURN"), EnterDown.VirtualKey, static_cast<uint32>(VK_RETURN));
	TestEqual(TEXT("and reads as DIK_RETURN"), ClientKeyOf(EnterDown), 0x1Cu);

	TestEqual(TEXT("Num Enter maps to VK_RETURN without a key event"),
		AcMapKeyboardVirtualKey(AcInputKeys::NumPadEnter), static_cast<uint32>(VK_RETURN));
	return true;
}

// #6997: Decal gets one move outside its windows when the pointer leaves it, and none while it never had it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDecalHoverLeaveTest,
	"Mattekar.Input.DecalHoverLeave",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDecalHoverLeaveTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcDecalHoverTracker Hover;
	TestFalse(TEXT("moves over the world owe Decal nothing"), Hover.TakeLeave());

	Hover.NoteOnDecal();
	Hover.NoteOnDecal();
	TestTrue(TEXT("leaving Decal owes it a leave move"), Hover.TakeLeave());
	TestFalse(TEXT("only once, not on every later world move"), Hover.TakeLeave());

	Hover.NoteOnDecal();
	TestTrue(TEXT("coming back and leaving again owes another"), Hover.TakeLeave());

	const uint32 Point = AcPackClientPoint(AcDecalHoverLeaveCoordinate, AcDecalHoverLeaveCoordinate);
	TestTrue(TEXT("the leave point reads outside the client rect"),
		static_cast<int16>(LOWORD(Point)) < 0 && static_cast<int16>(HIWORD(Point)) < 0);
	return true;
}

#endif
