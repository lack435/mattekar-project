#include "AcTeleportGate.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderTypes.h"
#include "AcBridgeSubsystem.h"
#include "AcHudLayoutTestViewport.h"
#include "AcNotificationsDomain.h"
#include "AcPortalRig.h"
#include "AcPreWorldModel.h"
#include "AcUiModel.h"
#include "AcUiModelTestAccess.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Util/AcConsoleVariableOverride.h"
#include "Widgets/Images/SImage.h"
#include "ac_bridge_protocol.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEntryFromCharacterSceneTest,
	"Mattekar.Streaming.Portal.EntryFromCharacterScene",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEntryFromCharacterSceneTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Fixture;
	FAcConsoleVariableOverride Switch;
	ON_SCOPE_EXIT { Switch.Restore(); };
	UAcBridgeSubsystem* Bridge = NewObject<UAcBridgeSubsystem>(Fixture.World);
	UAcUiModel* UiModel = NewObject<UAcUiModel>(Bridge);
	UAcNotificationsDomain* Notices = NewObject<UAcNotificationsDomain>(Bridge);
	Bridge->Domains = {UiModel, Notices};
	UAcTeleportGate* Gate = NewObject<UAcTeleportGate>(Bridge);
	Gate->Subsystem = Bridge;
	const auto SetHealth = [UiModel](int32 Health)
	{
		FAcUiVitals Vitals;
		Vitals.bValid = true;
		Vitals.HealthCurrent = Health;
		Vitals.HealthMax = 100;
		FAcUiModelTestAccess::SetVitals(*UiModel, Vitals);
	};
	const auto Enter = [Gate](double HeldSeconds)
	{
		Gate->bHolding = true;
		Gate->HoldStartSeconds = FPlatformTime::Seconds() - HeldSeconds;
		Gate->BeginSceneHandOver(true, false);
	};
	constexpr float Frame = 0.05f;

	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("0"));
	TestTrue(TEXT("switched off, the entering screen waits for portal space to begin"), Gate->AwaitsFirstTunnel());
	Gate->bPortalActive = true;
	Enter(0.0);
	TestEqual(TEXT("switched off, the HUD stays on through portal space"), Gate->GetHudShare(), 1.0f);
	TestTrue(TEXT("and for the tunnel to be drawn"), Gate->AwaitsFirstTunnel());
	Gate->BeginSceneHandOver(false, false);
	TestTrue(TEXT("through a teleport on the way in"), Gate->AwaitsFirstTunnel());
	TestEqual(TEXT("switched off, portal space comes up at once"), Gate->AdvanceEntryFade(Frame), 1.0f);
	TestFalse(TEXT("once, and no longer"), Gate->AwaitsFirstTunnel());
	Enter(5.0);
	TestFalse(TEXT("nor for one that never is"), Gate->AwaitsFirstTunnel());
	Gate->bPortalActive = false;
	Enter(0.0);
	TestFalse(TEXT("nor with no portal space"), Gate->AwaitsFirstTunnel());

	Switch.Restore();
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	Enter(1.0);
	Gate->bEntryFades = true;
	const float Classic = Gate->AdvanceEntryFade(Frame);
	TestTrue(TEXT("Classic portal space comes up softly over the scene"), Classic > 0.0f && Classic < 1.0f && Gate->bEntryFades);
	Enter(1.0);
	Switch.Restore();
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("0"));
	Gate->TickHudShare(true, Frame);
	TestEqual(TEXT("switched off on the way in, the HUD is back at once"), Gate->GetHudShare(), 1.0f);
	Switch.Restore();
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	Enter(1.0);
	SetHealth(80);
	Gate->TickHudShare(true, Frame);
	TestEqual(TEXT("the HUD waits for the world"), Gate->GetHudShare(), 0.0f);
	Gate->BeginSceneHandOver(false, false);
	Gate->TickHudShare(true, Frame);
	TestEqual(TEXT("a teleport on the way in keeps it waiting"), Gate->GetHudShare(), 0.0f);
	Gate->bRevealing = true;
	Gate->TickHudShare(true, Frame);
	TestTrue(TEXT("it comes in with the world, softly"), Gate->GetHudShare() > 0.0f && Gate->GetHudShare() < 1.0f);
	for (int32 Index = 0; Index < 20; ++Index)
	{
		Gate->TickHudShare(true, Frame);
	}
	TestEqual(TEXT("and is all there"), Gate->GetHudShare(), 1.0f);
	Gate->bRevealing = false;

	Enter(1.0);
	SetHealth(80);
	Gate->TickHudShare(true, Frame);
	SetHealth(90);
	Gate->TickHudShare(true, Frame);
	TestEqual(TEXT("healing does not bring it"), Gate->GetHudShare(), 0.0f);
	SetHealth(70);
	Gate->TickHudShare(true, Frame);
	TestEqual(TEXT("an attack brings it at once"), Gate->GetHudShare(), 1.0f);

	const auto CountLines = [Notices] { return Notices->GetStack().GetLines().Num(); };
	Enter(12.0);
	Gate->TickHudShare(true, Frame);
	TestEqual(TEXT("a wait of 12 s says nothing"), CountLines(), 0);
	Enter(25.0);
	Gate->bInboundExitPlaying = true;
	Gate->InboundExitStartSeconds = FPlatformTime::Seconds();
	Gate->TickHudShare(true, Frame);
	TestEqual(TEXT("nor does one that is loaded and opening when the time comes"), CountLines(), 0);
	Gate->bInboundExitPlaying = false;
	Gate->TickHudShare(true, Frame);
	TestEqual(TEXT("a long way in says that it still loads"), CountLines(), 1);
	Gate->BeginSceneHandOver(false, false);
	Gate->TickHudShare(true, Frame);
	TestEqual(TEXT("once, though the server teleports on the way"), CountLines(), 1);
	Gate->bInboundExitPlaying = true;
	Gate->InboundExitStartSeconds = FPlatformTime::Seconds();
	Gate->TickHudShare(true, Frame);
	TestEqual(TEXT("and takes it back when portal space begins to open"), CountLines(), 0);
	Gate->bInboundExitPlaying = false;
	Gate->TickHudShare(true, Frame);
	TestEqual(TEXT("for good"), CountLines(), 0);
	Gate->EndSceneHandOver();
	Gate->BeginSceneHandOver(false, false);
	Gate->HoldStartSeconds = FPlatformTime::Seconds() - 5.0;
	Gate->TickHudShare(true, Frame);
	TestFalse(TEXT("a teleport in the world says nothing at first"), Gate->bSaidStillLoading);
	Gate->HoldStartSeconds = FPlatformTime::Seconds() - 25.0;
	Gate->TickHudShare(true, Frame);
	TestTrue(TEXT("and says it too when it is long"), Gate->bSaidStillLoading);

	Enter(1.0);
	Gate->BeginSceneHandOver(false, true);
	Gate->bWorldExitHold = true;
	Gate->TickHudShare(true, Frame);
	TestEqual(TEXT("leaving, the HUD stays while the world does"), Gate->GetHudShare(), 1.0f);
	Gate->bWorldExitPortalPhase = true;
	Gate->TickHudShare(true, Frame);
	TestTrue(TEXT("and goes as portal space opens"), Gate->GetHudShare() < 1.0f);
	Gate->bPortalActive = Gate->bReadySent = true;
	Gate->NativeWorldExitEpoch = 1;
	TestFalse(TEXT("the world is kept while any of the HUD shows"), Gate->HasLeftWorld());
	for (int32 Index = 0; Index < 20; ++Index)
	{
		Gate->TickHudShare(true, Frame);
	}
	TestTrue(TEXT("and let go of behind portal space, before the server confirms"), Gate->HasLeftWorld());
	const auto StaysInWorld = [Gate]
	{
		const TUniquePtr<AcBridgeFrame> Sent = MakeUnique<AcBridgeFrame>();
		Sent->header.flags = AC_FRAME_IN_WORLD;
		Gate->DropWorldLeft(*Sent);
		return (Sent->header.flags & AC_FRAME_IN_WORLD) != 0;
	};
	TestFalse(TEXT("for every domain"), StaysInWorld());
	Gate->bReadySent = false;
	TestFalse(TEXT("but not before the log-off is asked for"), Gate->HasLeftWorld());
	TestTrue(TEXT("and a log-off called off gives the world back"), StaysInWorld());
	Gate->bPortalActive = false;
	Gate->NativeWorldExitEpoch = 0;
	Gate->bHolding = Gate->bWorldExitHold = false;
	Gate->TickHudShare(true, Frame);
	TestEqual(TEXT("a logout called off gives it back"), Gate->GetHudShare(), 1.0f);

	TestEqual(TEXT("with no tunnel over it, all of the list shows"), Gate->GetRosterShare(), 1.0f);
	Gate->RosterFade = UE_SMALL_NUMBER;
	TestTrue(TEXT("the list waits for the tunnel to clear"), Gate->GetRosterShare() < 0.01f);

	// Remastered portal space takes the player from the scene with its whole snatch.
	Gate->PortalRig = Fixture.World->SpawnActor<AAcPortalRig>();
	if (TestTrue(TEXT("a rig"), Gate->PortalRig.IsValid()))
	{
		const TSharedRef<SImage> Image = SNew(SImage);
		Gate->PortalWidget = Image;
		Gate->CompositeMID = UMaterialInstanceDynamic::Create(
			LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Mattekar/RuntimeContent/M_AcPortalComposite.M_AcPortalComposite")), Gate);
		Gate->bPortalActive = Gate->bPortalTunnelAuthored = true;
		Enter(0.0);
		Gate->bEntryFades = true;
		Gate->UpdatePortal(Fixture.World, 0.0f, 0.0f);
		TestTrue(TEXT("the scene stays through the tunnel's hidden first frame, and until the tunnel can be seen"),
			Gate->AdvanceEntryFade(Frame) == 0.0f && Gate->bEntryFades && Gate->PortalFirstVisibleSeconds == 0.0);
		int32 Pulled = 0;
		float Opacity = 0.0f;
		while (Pulled < 10 && (Opacity = Gate->AdvanceEntryFade(Frame)) == 0.0f)
		{
			++Pulled;
		}
		TestEqual(TEXT("the snatch draws the scene in first, seen even at a low frame rate"), Pulled, 2);
		Gate->UpdatePortal(Fixture.World, Opacity, 0.0f);
		TestEqual(TEXT("then the tunnel covers it, with no fade"), Image->GetRenderOpacity(), 1.0f);
		TestFalse(TEXT("and the scene is let go"), Gate->bEntryFades);
		float Warp = 0.0f;
		TestTrue(TEXT("at the snatch's peak"), Gate->CompositeMID &&
			Gate->CompositeMID->GetScalarParameterValue(TEXT("Warp"), Warp) && Warp > 0.8f);
		Gate->PortalFirstVisibleSeconds = FPlatformTime::Seconds() - 0.3;
		Gate->UpdatePortal(Fixture.World, Gate->AdvanceEntryFade(Frame), 0.0f);
		Gate->CompositeMID->GetScalarParameterValue(TEXT("Warp"), Warp);
		TestTrue(TEXT("and it opens out from there"), Warp > 0.0f && Warp < 0.3f);
		Gate->DespawnPortal();
		Gate->bPortalActive = false;
	}

	Enter(1.0);
	Gate->ResetState();
	TestEqual(TEXT("a lost connection never leaves it hidden"), Gate->GetHudShare(), 1.0f);
	return true;
}

#endif
