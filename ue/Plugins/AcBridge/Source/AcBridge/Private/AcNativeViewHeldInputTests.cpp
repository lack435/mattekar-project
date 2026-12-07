#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputTestAccess.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeViewHeldInputTest,
	"Mattekar.Input.NativeViewHeldInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeViewHeldInputTest::RunTest(const FString& Parameters)
{
	using Access = FAcBridgeInputTestAccess;
	TStrongObjectPtr<UAcBridgeInput> Input(NewObject<UAcBridgeInput>());
	Input->CurrentCombatMode = EAcInputCombatModes::MeleeOrMissile;
	const int32 OldForward = Access::AddBinding(*Input, TEXT("move.forward"), EKeys::W);
	const int32 OldJump = Access::AddBinding(*Input, TEXT("move.jump"), EKeys::SpaceBar);
	const int32 OldAttack = Access::AddBinding(*Input, TEXT("combat.attack_high"), EKeys::Delete);
	const int32 OldStrafe = Access::AddBinding(*Input, TEXT("move.strafe_left"), EKeys::Q);
	Access::Press(*Input, OldForward);
	Access::Press(*Input, OldJump);
	Access::Press(*Input, OldAttack);
	Access::Press(*Input, OldStrafe);
	TestTrue(TEXT("The held attack started at its configured height"),
		Input->bAttackKeyHeld && Input->CombatAttackHeight == AC_ATK_HEIGHT_HIGH);
	const uint64 ActivationBeforeSwitch = Input->ActionActivationSerial;

	TArray<UAcBridgeInput::FRuntimeBinding> PreviousBindings = MoveTemp(Input->RuntimeBindings);
	const int32 NewStrafe = Access::AddBinding(*Input, TEXT("move.strafe_right"), EKeys::E);
	const int32 NewTurn = Access::AddBinding(*Input, TEXT("move.turn_left"), EKeys::Q);
	const int32 NewForward = Access::AddBinding(*Input, TEXT("move.forward"), EKeys::W);
	const int32 NewAttack = Access::AddBinding(*Input, TEXT("combat.attack_high"), EKeys::Delete);
	const int32 NewJump = Access::AddBinding(*Input, TEXT("move.jump"), EKeys::SpaceBar);
	TArray<UAcBridgeInput::FRuntimeBinding> NextBindings = MoveTemp(Input->RuntimeBindings);
	Input->RuntimeBindings = MoveTemp(PreviousBindings);
	for (const FKey& Held : {EKeys::W, EKeys::SpaceBar, EKeys::Delete, EKeys::Q, EKeys::G})
	{
		Input->KeysRequiringRelease.Add(Held);
	}
	Input->bAwaitingPhysicalRelease = true;
	Input->bReleaseOnlyHeldControls = true;
	Input->CarryNativeViewHolds(NextBindings);
	Input->RuntimeBindings = MoveTemp(NextBindings);

	TestEqual(TEXT("Only the unchanged movement buttons remain down"),
		Input->GetHeldButtonMaskForDiagnostics(), uint32(AC_IN_FORWARD | AC_IN_JUMP));
	TestTrue(TEXT("The charge and its original height survive"),
		Access::IsBindingActive(*Input, NewAttack) && Input->bAttackKeyHeld &&
		Input->CombatAttackHeight == AC_ATK_HEIGHT_HIGH);
	TestTrue(TEXT("Retained movement follows its new binding indices"),
		Access::IsBindingActive(*Input, NewForward) && Access::IsBindingActive(*Input, NewJump));
	Access::Press(*Input, NewForward);
	Access::Press(*Input, NewAttack);
	Access::Press(*Input, NewTurn);
	TestEqual(TEXT("Neither a retained nor a remapped down key starts again"),
		Input->ActionActivationSerial, ActivationBeforeSwitch);
	Access::Press(*Input, NewStrafe);
	TestTrue(TEXT("A fresh key works while the earlier keys are still held"),
		Access::IsBindingActive(*Input, NewStrafe));

	Input->NotifyPhysicalKeyReleased(EKeys::W);
	Input->NotifyPhysicalKeyReleased(EKeys::SpaceBar);
	Input->NotifyPhysicalKeyReleased(EKeys::Delete);
	TestEqual(TEXT("The physical release clears only its retained movement"),
		Input->GetHeldButtonMaskForDiagnostics(), uint32(AC_IN_STRAFE_RIGHT));
	TestFalse(TEXT("Physical release ends the carried charge"), Input->bAttackKeyHeld);
	Input->NotifyPhysicalKeyReleased(EKeys::Q);
	Access::Press(*Input, NewTurn);
	TestTrue(TEXT("The remapped key works after it is released"), Access::IsBindingActive(*Input, NewTurn));

	Input->BeginPhysicalReleaseGate(FAcInputBindingSet());
	TestEqual(TEXT("The ordinary release path still clears every button"),
		Input->GetHeldButtonMaskForDiagnostics(), uint32(0));
	return true;
}

#endif
