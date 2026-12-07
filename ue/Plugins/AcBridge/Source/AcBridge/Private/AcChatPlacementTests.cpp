#include "AcChat.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcEditHudDomain.h"
#include "AcHudLayoutTestViewport.h"
#include "AcHudResizeGripTestHelpers.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcUiWindowManager.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatDeferredPlacementTest,
	"Mattekar.UI.Chat.TearOffWaitsForGeometry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatDeferredPlacementTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: deferred placement checks skipped"));
		return true;
	}
	for (bool bTooling : {false, true})
	{
		const FString Root = FPaths::Combine(FPaths::AutomationTransientDir(),
			TEXT("ChatPlacement"), FGuid::NewGuid().ToString(EGuidFormats::Digits));
		ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
		FAcLayoutProfileStore& Profiles = Manager->GetLayoutProfiles();
		Profiles.SetRoot(Root);
		FAcLocalAccountScope Scope;
		Scope.Token = TEXT("v1-00000000000000dd");
		Scope.bWritable = true;
		Manager->ActivateLayoutProfile(Scope, 0x50000003u);
		ON_SCOPE_EXIT { Profiles.Deactivate(); };
		UAcChatWidget* Combat = CreateWidget<UAcChatWidget>(Viewport.World, UAcChatWidget::StaticClass());
		if (!TestNotNull(TEXT("Combat created"), Combat)) { return false; }
		ON_SCOPE_EXIT { Combat->RemoveFromParent(); };
		Combat->ConfigureChatWindow(nullptr, TEXT("Chat.Combat"), EAcChatWindowRole::Detached, TEXT("Combat"));
		Manager->Present(Combat);
		// X is outside the viewport to exercise clamping; Y is a real drop offset.
		const FVector2D Drop(2500.0, 120.0);
		if (bTooling)
		{
			const FAcUiToolingLayoutScope ToolingLayout;
			Combat->SetInitialWindowScreenPosition(Drop);
		}
		else
		{
			Combat->SetInitialWindowScreenPosition(Drop);
		}
		const FGeometry EmptyGeometry;
		Combat->NativeTick(EmptyGeometry, 0.0f);
		Combat->NativeTick(EmptyGeometry, 0.0f);
		TestFalse(TEXT("no position before geometry"), Combat->MeasureLayoutFacts().bHasSavedAnchor);
		TestFalse(TEXT("no write before geometry"), Profiles.HasPendingWrite());
		PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		Combat->NativeTick(Combat->GetCachedGeometry(), 0.0f);
		PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		const FAcHudPanelLayoutFacts Facts = Combat->MeasureLayoutFacts();
		TestTrue(TEXT("drop applied after geometry"), Facts.bHasSavedAnchor && Facts.bHasLiveRect);
		const FVector2D Size = Facts.LiveRectLocal.GetSize();
		const FVector2D ExpectedPosition(FMath::Max(0.0, Facts.LiveParentSize.X - Size.X),
			FMath::Clamp(Drop.Y, 0.0, FMath::Max(0.0, Facts.LiveParentSize.Y - Size.Y)));
		TestTrue(TEXT("painted position matches clamped drop"),
			Facts.LiveRectLocal.Min.Equals(ExpectedPosition, 1.0));
		const FAcLayoutEntry* Entry = Profiles.Find(TEXT("Chat.Combat"));
		if (bTooling)
		{
			TestNull(TEXT("deferred tooling placement never records"), Entry);
			TestFalse(TEXT("deferred tooling placement queues no write"), Profiles.HasPendingWrite());
		}
		else
		{
			TestTrue(TEXT("player drop is persisted"), Entry && Entry->bHasAnchor);
			TestTrue(TEXT("player drop queues write"), Profiles.HasPendingWrite());
		}
		const FVector2D Anchor = Facts.SavedAnchor;
		Combat->NativeTick(Combat->GetCachedGeometry(), 0.0f);
		TestTrue(TEXT("successful placement is stable"),
			Combat->MeasureLayoutFacts().SavedAnchor.Equals(Anchor, 0.001));
	}
	return true;
}

// #2584: Chat keeps its grip in its frame's bottom-right corner (its resize is unchanged), and the grip takes the bars'
// plate and least on-screen size: at 1280x720 with UI Scale 0.75 it is at least 20 px, and the pointer finds it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatGripMinimumTest,
	"Mattekar.UI.Chat.EditHudGripKeepsItsCorner",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatGripMinimumTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted chat is skipped"));
		return true;
	}
	const FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("ChatGrip"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	constexpr uint32 Gid = 0x50000033u;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	FAcLayoutProfileStore& Profiles = Manager->GetLayoutProfiles();
	Profiles.SetRoot(Root);
	FAcLocalAccountScope Scope;
	Scope.Token = TEXT("v1-00000000000000f3");
	Scope.bWritable = true;
	Manager->ActivateLayoutProfile(Scope, Gid);
	ON_SCOPE_EXIT { Profiles.Deactivate(); };
	UAcEditHudDomain* EditHud = NewObject<UAcEditHudDomain>();
	EditHud->ConnectForTesting(*Manager, Viewport.World, nullptr, Gid, []() { return false; });
	ON_SCOPE_EXIT { EditHud->Deinitialize(); };
	UAcChatWidget* Chat = CreateWidget<UAcChatWidget>(Viewport.World, UAcChatWidget::StaticClass());
	if (!TestNotNull(TEXT("Chat created"), Chat))
	{
		return false;
	}
	ON_SCOPE_EXIT { Chat->RemoveFromParent(); };
	Manager->Present(Chat);
	const FIntPoint Pixels(1280, 720);
	const float PaintScale = AcHudResizeGripTests::PaintScaleFor(Pixels, 0.75f);
	const AcUiPointerTests::FUiPointerTestWindow Window(Viewport.Layer, Pixels, PaintScale);
	Window.Paint();
	Window.Paint();
	if (!TestTrue(TEXT("Edit HUD opens"), EditHud->Begin()))
	{
		return false;
	}
	Window.Paint();
	Window.Paint();
	FBox2D Grip(ForceInit);
	if (!AcHudResizeGripTests::ExpectGripClear(*this, TEXT("1280x720 at UI Scale 0.75"), *Chat, Window, {}, Grip))
	{
		return false;
	}
	FBox2D Frame(ForceInit);
	TestTrue(TEXT("the frame is laid out"), Chat->GetFrameCanvasRect(Frame));
	const FVector2D Corner = Frame.Max * PaintScale;
	TestTrue(FString::Printf(TEXT("the grip (%s) sits in the frame's bottom-right corner (%s)"), *Grip.ToString(),
		*Corner.ToString()), Grip.Max.Equals(Corner, 1.0) && Grip.Min.X >= Frame.Min.X * PaintScale - 0.5 &&
		Grip.Min.Y >= Frame.Min.Y * PaintScale - 0.5);
	TestTrue(TEXT("Cancel"), EditHud->Cancel());
	return true;
}

#endif
