#include "AcTargetHud.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcLayoutProfileStore.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "AcUiModelTestAccess.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"
#include "AcVitalsHud.h"
#include "Blueprint/GameViewportSubsystem.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ac_bridge_protocol.h"

#include "AcHudLayoutTestViewport.h"
#include "AcTargetHudTestAccess.h"

// #7487: the Details stop above the world tooltip's zone only when they would run into it, run to the viewport's bottom
// margin otherwise, and never shrink under a few lines (they overlap what is below, the tooltip drawing over them).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetHudDetailsRoomTest,
	"Mattekar.UI.TargetHud.DetailsRoom",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetHudDetailsRoomTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcTargetHud::MinimumDetailsHeight;
	using AcTargetHud::UsefulDetailsHeight;
	// A 1280x720 layout's bottom-right tooltip zone.
	const FBox2D Tooltip(FVector2D(900.0, 520.0), FVector2D(1272.0, 712.0));
	const FBox2D NoTooltip(ForceInit);
	const auto Compute = [](double Top, double Left, double Right, const FBox2D& Zone, TConstArrayView<FBox2D> Panels = {},
		TOptional<double> HangsFrom = {})
	{
		return AcTargetHud::ComputeDetailsRoom({Top, Left, Right, HangsFrom.Get(Top), 0.0}, 720.0, Zone, Panels);
	};

	TestEqual(TEXT("Details over the tooltip's columns stop above it"),
		Compute(200.0, 1000.0, 1250.0, Tooltip).Height, 520.0f - 8.0f - 200.0f);
	TestEqual(TEXT("Details beside it run to the bottom margin"),
		Compute(200.0, 40.0, 380.0, Tooltip).Height, 720.0f - 8.0f - 200.0f);
	TestEqual(TEXT("one unit of shared column is enough to stop"),
		Compute(200.0, 600.0, 901.0, Tooltip).Height, 520.0f - 8.0f - 200.0f);
	TestEqual(TEXT("Details already below its top do not stop at it"),
		Compute(560.0, 1000.0, 1250.0, Tooltip).Height, 720.0f - 8.0f - 560.0f);
	TestEqual(TEXT("with no tooltip zone (another anchor) they run to the bottom margin"),
		Compute(200.0, 1000.0, 1250.0, NoTooltip).Height, 720.0f - 8.0f - 200.0f);
	TestEqual(TEXT("a frame low on the screen over the tooltip keeps a few lines"),
		Compute(500.0, 1000.0, 1250.0, Tooltip).Height, MinimumDetailsHeight);

	// #10037: another panel (Chat) in the bottom-left corner.
	const FBox2D Chat(FVector2D(16.0, 454.0), FVector2D(446.0, 704.0));
	const FBox2D Vitals(FVector2D(16.0, 24.0), FVector2D(276.0, 160.0));
	const AcTargetHud::FDetailsRoom Above = Compute(100.0, 16.0, 336.0, NoTooltip, {Vitals, Chat});
	TestEqual(TEXT("Details stop above the panel below them"), Above.Height, 454.0f - 8.0f - 100.0f);
	TestEqual(TEXT("with what the frame draws under them"),
		AcTargetHud::ComputeDetailsRoom({100.0, 16.0, 336.0, 100.0, 14.0}, 720.0, NoTooltip, {Chat}).Height,
		454.0f - 8.0f - 14.0f - 100.0f);
	TestEqual(TEXT("and above the nearest of two"),
		Compute(100.0, 16.0, 336.0, NoTooltip, {Chat, FBox2D(FVector2D(16.0, 400.0), FVector2D(300.0, 440.0))}).Height,
		400.0f - 8.0f - 100.0f);
	const AcTargetHud::FDetailsRoom Beside = Compute(100.0, 460.0, 780.0, NoTooltip, {Vitals, Chat});
	TestEqual(TEXT("a panel beside them does not stop them"), Beside.Height, 720.0f - 8.0f - 100.0f);
	TestFalse(TEXT("nor are they over it"), Beside.bOverPanel);
	const AcTargetHud::FDetailsRoom Close = Compute(300.0, 16.0, 336.0, NoTooltip, {Chat});
	TestEqual(TEXT("a panel so close that a few lines would be left does not take a useful height"), Close.Height,
		UsefulDetailsHeight);
	TestTrue(TEXT("they lie over it"), Close.bOverPanel);
	TestFalse(TEXT("Details that stopped above a panel are not over it"),
		Compute(180.0, 16.0, 336.0, NoTooltip, {Vitals, Chat}).bOverPanel);
	TestEqual(TEXT("the bottom edge still limits a useful height"),
		Compute(560.0, 16.0, 336.0, NoTooltip, {FBox2D(FVector2D(16.0, 600.0), FVector2D(446.0, 704.0))}).Height,
		720.0f - 8.0f - 560.0f);
	// A moved frame grows both ways from its centre, so its Details' top passes the panel above; the panel must not
	// become one below them, which would shrink them and bring the top back, frame after frame.
	const AcTargetHud::FDetailsRoom Grown = Compute(20.0, 16.0, 336.0, NoTooltip, {Vitals, Chat}, 250.0);
	TestEqual(TEXT("a panel above the frame's centre never stops the Details"), Grown.Height, 454.0f - 8.0f - 20.0f);
	TestTrue(TEXT("grown over it, they are drawn over it"), Grown.bOverPanel);
	TestTrue(TEXT("a few lines is more than one"), MinimumDetailsHeight >= 100.0f);
	return true;
}

// #10037: the live frame. A player's target frame over another HUD panel in the same columns (the vitals stand in for
// Chat) with Details longer than the room: they end above it, at any frame Size, follow it when it moves, lie over it
// drawn above it where there is no room, and go back to their own row after.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetHudDetailsClearPanelsTest,
	"Mattekar.UI.TargetHud.DetailsClearOtherPanels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetHudDetailsClearPanelsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted details are skipped"));
		return true;
	}
	constexpr int64 CoatIid = 0x80000012;
	FHudLayoutTestViewport Viewport;
	UAcUiModel* Model = NewObject<UAcUiModel>();
	UAcUiInventoryModel* Inventory = NewObject<UAcUiInventoryModel>();
	UAcMagicDomain* MagicDomain = FAcUiModelTestAccess::MakeMagicDomain();
	UAcTargetHudWidget* Hud = CreateWidget<UAcTargetHudWidget>(Viewport.World, UAcTargetHudWidget::StaticClass());
	UAcVitalsWidget* Below = CreateWidget<UAcVitalsWidget>(Viewport.World, UAcVitalsWidget::StaticClass());
	if (!TestTrue(TEXT("the panels are created"), Hud && Below))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Hud->RemoveFromParent();
		Below->RemoveFromParent();
	};
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	Manager->Present(Hud);
	Manager->Present(Below);
	Below->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	FAcTargetHudWidgetTestAccess::BindModels(*Hud, *Model, *Inventory, *MagicDomain->GetModel());
	FAcUiSelection Coat;
	Coat.bValid = true;
	Coat.bHasTarget = true;
	Coat.SelectedIid = CoatIid;
	Coat.Name = TEXT("Chainmail Coat");
	FAcUiModelTestAccess::ChangeSelection(*Model, Coat);
	FAcUiInventoryDetail Detail;
	Detail.Iid = CoatIid;
	Detail.TextState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
	for (int32 Line = 0; Line < 60; ++Line)
	{
		Detail.Text += TEXT("For my brother, who held the pass at the Direlands gate until the caravans had gone. ");
	}
	Inventory->SetItemDetail(Detail);
	FAcUiAppraisal Appraisal;
	Appraisal.Iid = CoatIid;
	Appraisal.bSuccess = true;
	FAcUiModelTestAccess::ReceiveAppraisal(*Model, Appraisal);
	FAcTargetHudWidgetTestAccess::ClickExamine(*Hud);

	const auto Place = [](UAcHudPanel& Panel, double Y, double Scale)
	{
		FAcLayoutEntry Entry;
		Entry.bHasAnchor = true;
		Entry.Anchor = FVector2D(0.15, Y);
		Entry.bHasScale = true;
		Entry.Scale = Scale;
		Panel.ApplyLayoutEntry(&Entry);
	};
	FBox2D Frame(ForceInit);
	FBox2D Other(ForceInit);
	const auto Settle = [&]()
	{
		// The frame hangs from its centre, so a change of the room settles over some paints.
		for (int32 Pass = 0; Pass < 16; ++Pass)
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
			Hud->SyncDrawOrder();
		}
		return Hud->GetFrameCanvasRect(Frame) && Below->GetFrameCanvasRect(Other);
	};
	const auto DrawnAt = [Hud]() { return UGameViewportSubsystem::Get()->GetWidgetSlot(Hud).ZOrder; };
	const int32 OwnRow = AcUiZBands::HudZ(AcUiZBands::EHudRow::Target);
	struct FCase
	{
		const TCHAR* What;
		double Scale;
		double BelowY;
	};
	for (const FCase& Case : {FCase{TEXT("above a panel"), 1.0, 0.8}, FCase{TEXT("after it moved up"), 1.0, 0.65},
		FCase{TEXT("with a larger frame"), 1.5, 0.8}, FCase{TEXT("with a smaller frame"), 0.75, 0.8}})
	{
		Place(*Hud, 0.35, Case.Scale);
		Place(*Below, Case.BelowY, 1.0);
		if (!TestTrue(TEXT("both are laid out"), Settle()))
		{
			return false;
		}
		TestTrue(FString::Printf(TEXT("%s, the frame %s ends 8 units over %s"), Case.What, *Frame.ToString(), *Other.ToString()),
			FMath::IsNearlyEqual(Other.Min.Y - Frame.Max.Y, 8.0, 1.0));
		TestEqual(FString::Printf(TEXT("%s, it stays in its row"), Case.What), DrawnAt(), OwnRow);
	}

	Place(*Hud, 0.35, 1.0);
	Place(*Below, 0.45, 1.0);
	TestTrue(TEXT("both are laid out"), Settle());
	TestTrue(FString::Printf(TEXT("a panel too close: the frame %s keeps a useful height over %s"), *Frame.ToString(),
		*Other.ToString()), Frame.GetSize().Y > AcTargetHud::UsefulDetailsHeight && Frame.Max.Y > Other.Min.Y);
	TestEqual(TEXT("and is drawn over the other panels"), DrawnAt(), AcUiZBands::HudRaised);

	FAcTargetHudWidgetTestAccess::ClickCloseDetails(*Hud);
	Settle();
	TestEqual(TEXT("folded, it is back in its row"), DrawnAt(), OwnRow);

	FAcTargetHudWidgetTestAccess::ClickExamine(*Hud);
	Below->SetVisibility(ESlateVisibility::Collapsed);
	Settle();
	TestTrue(FString::Printf(TEXT("the panel hidden, the frame %s takes the screen"), *Frame.ToString()),
		Frame.Max.Y > 1080.0 - 16.0);
	TestEqual(TEXT("over nothing, it stays in its row"), DrawnAt(), OwnRow);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
