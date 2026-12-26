#include "AcAudioDomain.h"
#include "AcAudioDropWarning.h"
#include "AcPresentationFrame.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAudioNativeArmTest,
	"Mattekar.Audio.NativeArmsOnIncompleteRegistry", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAudioNativeArmTest::RunTest(const FString& Parameters)
{
	// #8949: a player's archive lacking registry waves left the native owner unarmed: no game sound, only music.
	// A settled prewarm arms whatever it left resident: complete, failed on missing waves, a missing archive, a
	// cooked pass whose Classic misses never latch a failure, or no registry at all.
	TestTrue(TEXT("a settled prewarm arms"), UAcAudioDomain::IsNativeArmable(true, 0, false));
	TestFalse(TEXT("a running cookless sweep waits"), UAcAudioDomain::IsNativeArmable(true, 0, true));
	TestFalse(TEXT("in-flight loads wait"), UAcAudioDomain::IsNativeArmable(true, 3, false));
	TestFalse(TEXT("no bus graph has nowhere to play"), UAcAudioDomain::IsNativeArmable(false, 0, false));

	// Which prewarm states are still to settle. Only the cookless sweep settles later; it always ends.
	TestTrue(TEXT("a cookless sweep part way is running"),
		UAcAudioDomain::IsCooklessPrewarmRunning(true, true, true, false, 400, 786));
	TestFalse(TEXT("a complete cookless sweep has settled"),
		UAcAudioDomain::IsCooklessPrewarmRunning(true, true, true, false, 786, 786));
	TestFalse(TEXT("a cookless sweep that failed on missing waves has settled"),
		UAcAudioDomain::IsCooklessPrewarmRunning(true, true, true, true, 780, 786));
	TestFalse(TEXT("a cooked prewarm with unresolved Classic waves has settled"),
		UAcAudioDomain::IsCooklessPrewarmRunning(false, true, true, false, 0, 786));
	TestFalse(TEXT("a missing registry has nothing to wait for"),
		UAcAudioDomain::IsCooklessPrewarmRunning(true, false, false, true, 0, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAudioNewNativeSessionTest,
	"Mattekar.Audio.PortalEnterCueOutlivesTheLastSession", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAudioNewNativeSessionTest::RunTest(const FString& Parameters)
{
	// Entering the world a second time from character select: the portal gate asks for its cue within a frame of the new
	// session's sounds, before or after.
	TStrongObjectPtr<UAcAudioDomain> Audio(NewObject<UAcAudioDomain>());
	FAcFrameContextV2 Context{};
	Context.bInWorld = true;
	const FName World(TEXT("World"));
	const FName Interface(TEXT("Interface"));
	for (const bool bCueFirst : {true, false})
	{
		const TCHAR* const Order = bCueFirst ? TEXT("cue first") : TEXT("session first");
		Audio->bOwnershipLatched = true;
		Audio->Ownership = UAcAudioDomain::EOwnership::Active;
		Audio->bHaveBaseline = true;
		Audio->RenderEpoch = 1u;
		Audio->SoundEpoch = 2u;
		Audio->SoundLastSeq = 0u;
		Audio->BusVoices.Empty();
		Audio->BusVoices.FindOrAdd(World).AddDefaulted();
		if (bCueFirst)
		{
			Audio->BusVoices.FindOrAdd(Interface).AddDefaulted();
		}
		Audio->DriveNativeOwnership(Context);
		TestFalse(FString::Printf(TEXT("%s: the last session's sounds stop"), Order), Audio->BusVoices.Contains(World));
		if (!bCueFirst)
		{
			Audio->BusVoices.FindOrAdd(Interface).AddDefaulted();
		}
		Audio->DriveNativeOwnership(Context);
		TestTrue(FString::Printf(TEXT("%s: the cue's voice is kept"), Order), Audio->BusVoices.Contains(Interface));
	}
	Audio->StopAllOwnedVoices();
	TestFalse(TEXT("closing the sound down stops it too"), Audio->BusVoices.Contains(Interface));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAudioPortalCueViewSwitchTest,
	"Mattekar.Audio.PortalEnterCueOutlivesTheViewSwitch", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAudioPortalCueViewSwitchTest::RunTest(const FString& Parameters)
{
	// A remembered Original View takes over about 0.7 s into the portal's 1.1 s opening sound (#9737).
	TStrongObjectPtr<UAcAudioDomain> Audio(NewObject<UAcAudioDomain>());
	const FName World(TEXT("World"));
	const FName Interface(TEXT("Interface"));
	Audio->BusVoices.FindOrAdd(World).AddDefaulted();
	Audio->BusVoices.FindOrAdd(Interface).AddDefaulted();
	Audio->CommitEmulatedPresentation(EAcAudioPresentation::OriginalView, 1u);
	TestFalse(TEXT("the other view's world sounds stop"), Audio->BusVoices.Contains(World));
	TestTrue(TEXT("the cue's voice is kept"), Audio->BusVoices.Contains(Interface));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAudioPreWorldClickTest,
	"Mattekar.Audio.PreWorldClickIsNotHeardInTheWorld", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAudioPreWorldClickTest::RunTest(const FString& Parameters)
{
	// The Enter World click and the portal's opening can both wait for the first tick in the world.
	TStrongObjectPtr<UAcAudioDomain> Audio(NewObject<UAcAudioDomain>());
	Audio->DropPreWorldInterfaceSounds(false);
	Audio->DeferredInterfaceCues = {EAcInterfaceSoundCue::ButtonPress, EAcInterfaceSoundCue::TeleportEnter};
	Audio->DropPreWorldInterfaceSounds(true);
	TestTrue(TEXT("only the portal's opening goes in"),
		Audio->DeferredInterfaceCues == TArray<EAcInterfaceSoundCue>{EAcInterfaceSoundCue::TeleportEnter});
	Audio->DeferredInterfaceCues = {EAcInterfaceSoundCue::ButtonPress};
	Audio->DropPreWorldInterfaceSounds(true);
	TestEqual(TEXT("a click in the world waits its turn"), Audio->DeferredInterfaceCues.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAudioDropWarningTest,
	"Mattekar.Audio.DropWarningRateLimit", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAudioDropWarningTest::RunTest(const FString& Parameters)
{
	FAcAudioDropWarning Warning;
	uint64 Count = 0;
	TestTrue(TEXT("the first drop warns"), Warning.Admit(100.0, Count));
	TestEqual(TEXT("it covers one drop"), Count, uint64{1});
	TestFalse(TEXT("a drop inside the interval is held"), Warning.Admit(101.0, Count));
	TestFalse(TEXT("another is held"), Warning.Admit(150.0, Count));
	TestTrue(TEXT("the interval elapsed warns again"), Warning.Admit(100.0 + FAcAudioDropWarning::IntervalSeconds, Count));
	TestEqual(TEXT("it counts the held drops"), Count, uint64{3});
	return true;
}

#endif
