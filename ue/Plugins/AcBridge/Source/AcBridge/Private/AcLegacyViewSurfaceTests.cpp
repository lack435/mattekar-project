#include "AcLegacyViewSurface.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcHudLayoutTestViewport.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcLegacyViewDomain.h"
#include "AcNotificationsDomain.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/UnrealTemplate.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewEntryRefusalTest,
	"Mattekar.UI.OriginalView.EntryRefusalNotice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewEntryRefusalTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	if (!TestNotNull(TEXT("the bridge subsystem exists"), Bridge))
	{
		return false;
	}
	UAcLegacyViewDomain* View = Bridge->GetDomain<UAcLegacyViewDomain>();
	UAcNotificationsDomain* Notifications = Bridge->GetDomain<UAcNotificationsDomain>();
	if (!TestNotNull(TEXT("the view domain exists"), View) ||
		!TestNotNull(TEXT("the screen notice domain exists"), Notifications))
	{
		return false;
	}
	IConsoleVariable* const Source = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.OriginalView.Emulation"));
	IConsoleVariable* const Enable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.LegacyView.Enable"));
	if (!TestNotNull(TEXT("the source cvar exists"), Source) ||
		!TestNotNull(TEXT("the enable cvar exists"), Enable))
	{
		return false;
	}
	const int32 PriorSource = Source->GetInt();
	const int32 PriorEnable = Enable->GetInt();
	ON_SCOPE_EXIT
	{
		Source->Set(PriorSource, ECVF_SetByConsole);
		Enable->Set(PriorEnable, ECVF_SetByConsole);
	};
	Source->Set(1, ECVF_SetByConsole);
	Enable->Set(1, ECVF_SetByConsole);
	int32 Posted = 0;
	const FDelegateHandle PostHandle = Notifications->OnPosted().AddLambda([&Posted](const FText&) { ++Posted; });
	ON_SCOPE_EXIT { Notifications->OnPosted().Remove(PostHandle); };

	View->bLatestInWorld = true;
	if (!TestTrue(TEXT("the toggle accepts an in-world request"), View->RequestToggle()))
	{
		return false;
	}
	TestTrue(TEXT("a pending request has no refusal notice"), Notifications->GetStack().IsEmpty());

	// Leave the world before the renderer can enter Original View.
	FAcFrameContextV2 Context;
	View->TickDomain(Context, 0.0f);
	Notifications->TickDomain(Context, 0.0f);
	TestTrue(TEXT("the refusal leaves Remastered active"), View->GetMode() == EAcLegacyViewMode::Remastered);
	TestFalse(TEXT("the failed request stops waiting"), View->bEmulationEntryPending);
	const TArray<FAcNotificationLine>& Lines = Notifications->GetStack().GetLines();
	if (!TestEqual(TEXT("the refusal shows one notice even after leaving the world"), Lines.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("the notice explains the refusal"), Lines[0].Text.ToString(),
		FString(TEXT("Enter the world to use Original View.")));
	View->TickDomain(Context, 0.0f);
	TestEqual(TEXT("the aborted request posts exactly one notice"), Posted, 1);
	return true;
}

// #4248: the opaque Original View surface hides the whole viewport, so the Remastered world behind it
// is not rendered while it is up; it renders again before the surface goes, and the DEV comparison
// cvar keeps it rendering.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLegacyViewCoveredWorldTest,
	"Mattekar.UI.OriginalView.CoveredWorldRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLegacyViewCoveredWorldTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* const RenderCoveredWorld =
		IConsoleManager::Get().FindConsoleVariable(TEXT("ac.LegacyView.RenderCoveredWorld"));
	if (!TestNotNull(TEXT("the comparison cvar exists"), RenderCoveredWorld))
	{
		return false;
	}
	const int32 PreviousCvar = RenderCoveredWorld->GetInt();
	RenderCoveredWorld->Set(0, ECVF_SetByCode);

	FHudLayoutTestViewport Fixture;
	UGameViewportClient* const Viewport = Fixture.World->GetGameViewport();
	TGuardValue<TObjectPtr<UGameViewportClient>> GameViewportGuard(GEngine->GameViewport, Viewport);
	UAcLegacyViewDomain* const Domain = NewObject<UAcLegacyViewDomain>();
	UAcLegacyViewSurface* const Surface = NewObject<UAcLegacyViewSurface>(Domain);
	Surface->Initialize(*Domain);

	TestFalse(TEXT("the world renders before Original View"), Viewport->bDisableWorldRendering);
	TestTrue(TEXT("the surface is shown"), Surface->EnsureWidget());
	TestTrue(TEXT("the covered world is not rendered"), Viewport->bDisableWorldRendering);

	RenderCoveredWorld->Set(1, ECVF_SetByCode);
	Surface->UpdateWorldRenderingCover();
	TestFalse(TEXT("the comparison cvar renders it again"), Viewport->bDisableWorldRendering);
	RenderCoveredWorld->Set(0, ECVF_SetByCode);
	Surface->UpdateWorldRenderingCover();
	TestTrue(TEXT("and clearing it skips it again"), Viewport->bDisableWorldRendering);

	Surface->RemoveWidget();
	TestFalse(TEXT("returning to Remastered renders the world"), Viewport->bDisableWorldRendering);
	Surface->UpdateWorldRenderingCover();
	TestFalse(TEXT("no surface, no cover"), Viewport->bDisableWorldRendering);

	// The surface leaves the viewport it covered even when the engine has switched viewports since.
	TestTrue(TEXT("the surface is shown again"), Surface->EnsureWidget());
	TestEqual(TEXT("on the covered viewport"), Fixture.Layer->GetChildren()->Num(), 1);
	GEngine->GameViewport = NewObject<UGameViewportClient>(GEngine);
	Surface->RemoveWidget();
	TestEqual(TEXT("its widget leaves the viewport it was added to"), Fixture.Layer->GetChildren()->Num(), 0);
	TestFalse(TEXT("which renders its world again"), Viewport->bDisableWorldRendering);

	RenderCoveredWorld->Set(PreviousCvar, ECVF_SetByCode);
	return true;
}

// #7437: the emulated Original View (every player's) shows the "press G to return" line at each entry, fades
// it out over its last second, hides it while the client UI is kept off a take, and takes it down on return.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewEmulationHintTest,
	"Mattekar.UI.OriginalView.EmulationEntryHint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewEmulationHintTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FHudLayoutTestViewport Fixture;
	UGameViewportClient* const Viewport = Fixture.World->GetGameViewport();
	TGuardValue<TObjectPtr<UGameViewportClient>> GameViewportGuard(GEngine->GameViewport, Viewport);
	UAcLegacyViewDomain* const Domain = NewObject<UAcLegacyViewDomain>();
	UAcLegacyViewSurface* const Surface = NewObject<UAcLegacyViewSurface>(Domain);
	Surface->Initialize(*Domain);

	Surface->ArmEmulationHint(100.0);
	TestTrue(TEXT("entry shows the hint"), Surface->IsEmulationHintShown());
	TestEqual(TEXT("over the viewport"), Fixture.Layer->GetChildren()->Num(), 1);
	TestEqual(TEXT("with no key bound it says how to get one"), Surface->GetEmulationHintText(),
		FString(TEXT("Original View - set a key for Toggle Original View in Settings to return")));
	TestEqual(TEXT("at full strength"), Surface->GetEmulationHintOpacity(), 1.0f);

	Domain->bCertificationFrozen = true;
	Surface->UpdateEmulationHint(101.0);
	TestFalse(TEXT("hidden while the client UI is kept off a take"), Surface->IsEmulationHintShown());
	Domain->bCertificationFrozen = false;
	Surface->UpdateEmulationHint(103.5);
	TestTrue(TEXT("shown again after"), Surface->IsEmulationHintShown());
	TestEqual(TEXT("half faded half a second from its end"), Surface->GetEmulationHintOpacity(), 0.5f, 0.01f);

	Surface->UpdateEmulationHint(104.1);
	TestFalse(TEXT("gone once it has run"), Surface->IsEmulationHintShown());
	TestEqual(TEXT("and off the viewport"), Fixture.Layer->GetChildren()->Num(), 0);

	Surface->ArmEmulationHint(200.0);
	TestTrue(TEXT("the next entry shows it again"), Surface->IsEmulationHintShown());
	Surface->RemoveEmulationHint();
	TestEqual(TEXT("the return takes it down"), Fixture.Layer->GetChildren()->Num(), 0);
	return true;
}

#endif
