#include "AcGamepadWheel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInput.h"
#include "AcBridgeInputTestAccess.h"
#include "AcGamepadTestSwitch.h"
#include "AcInputActionCatalog.h"
#include "AcLobbyDomain.h"
#include "AcPlayerActions.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

// #10119: the pad's use button held on another player.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadHoldOnPlayerTest, "Mattekar.Input.Gamepad.HoldOnPlayer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadHoldOnPlayerTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	FScopedGamepadSwitch Switch(true);
	FAcInputBindingSet Player;
	Player.ResetToPreset(EAcInputPreset::Modern);
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	Access::SetInWorld(*Input, true);
	Input->ApplyCommittedBindings(Player);
	Input->SetCombatMode(EAcInputCombatModes::Peace);
	const FKey A = EKeys::Gamepad_FaceButton_Bottom;
	const FKey B = EKeys::Gamepad_FaceButton_Right;
	const FKey Y = EKeys::Gamepad_FaceButton_Top;
	Access::DeviceTracker(*Input).NoteKey(A);
	constexpr uint32 Friend = 7;
	int32 Uses = 0;
	Access::SetPlayer(*Input, Friend, [&Uses](FName ActionId)
	{
		Uses += ActionId == TEXT("gamepad.use") ? 1 : 0;
		return true;
	});
	FAcGamepadWheel& Wheel = Input->GetGamepadPlayerWheel();
	const auto Tick = [&Wheel](float Seconds) { Wheel.Tick(static_cast<int32>(EAcPlayerAction::Count), 0.24f, Seconds); };
	const auto Open = [&]()
	{
		const bool bTook = Access::PressForPlayer(*Input, A);
		Tick(0.3f);
		return bTook && Wheel.IsOpen();
	};

	Access::SetAimTarget(*Input, 8);
	TestFalse(TEXT("on anything else the button is the binding's, at once"), Access::PressForPlayer(*Input, A));
	Access::SetAimTarget(*Input, Friend);
	TestTrue(TEXT("a tap"), Access::PressForPlayer(*Input, A) && Uses == 0);
	Tick(0.1f);
	TestTrue(TEXT("uses, as it is let go"), Access::ReleaseForPlayer(*Input, A) && Uses == 1 && Wheel.TakeChosen() == INDEX_NONE);

	TestTrue(TEXT("held, the wheel opens"), Open() && Input->GetGamepadPlayerHeld() == Friend && Input->IsWholePadWheelOpen());
	Wheel.NoteStick(EKeys::Gamepad_LeftX, -0.8f);
	Wheel.NoteStick(EKeys::Gamepad_LeftY, 0.5f);
	Tick(0.02f);
	Access::ReleaseForPlayer(*Input, A);
	TestEqual(TEXT("the upper left is Recruit"), Wheel.TakeChosen(), static_cast<int32>(EAcPlayerAction::Recruit));
	Wheel.NoteStick(EKeys::Gamepad_LeftX, 0.0f);
	Wheel.NoteStick(EKeys::Gamepad_LeftY, 0.0f);
	Tick(0.02f);
	TestTrue(TEXT("let go in the middle"), Open() && Access::ReleaseForPlayer(*Input, A) && !Wheel.IsOpen());
	TestEqual(TEXT("chooses nothing"), Wheel.TakeChosen(), static_cast<int32>(INDEX_NONE));
	TestTrue(TEXT("Y is no chat there"), Open() && Access::PressForPlayer(*Input, Y) && Wheel.IsOpen() && !Wheel.TakeChat());
	TestTrue(TEXT("B closes it"), Access::PressForPlayer(*Input, B) && !Wheel.IsOpen());
	TestTrue(TEXT("and letting go after it does nothing"), Access::ReleaseForPlayer(*Input, A) && Wheel.TakeChosen() == INDEX_NONE);
	TestEqual(TEXT("none of which used anything"), Uses, 1);

	Open();
	Input->GiveGamepadToWheel(Input->GetGamepadWheel());
	TestFalse(TEXT("another wheel opens: this one closes"), Wheel.IsOpen());
	Switch.Set(false);
	TestFalse(TEXT("off, none of it is there"), Access::PressForPlayer(*Input, A));
	return true;
}

#endif
