#include "AcUiCommandPointer.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "AcActionBar.h"
#include "AcActionBarDomain.h"
#include "AcActionBarSlotWidget.h"
#include "AcHudLayoutTestViewport.h"
#include "AcUiPointerTestWindow.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Dom/JsonObject.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

// #2222: a qualified name reaches a widget inside a nested user widget's own tree: the action bar's spell slot
// wrappers each hold their kit item slot (Slot) in a tree of their own, so SpellSlot0/Slot is that slot. The
// tooltip op renders its tooltip and a click presses it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerNestedSlotWidgetTest,
	"Mattekar.UI.Pointer.NestedSlotWidget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerNestedSlotWidgetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiPointerTests::ExecuteUiPointerTestLine;
	using AcUiPointerTests::FUiPointerTestWindow;
	using AcUiPointerTests::ReadUiPointerTestField;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	FAcUiActionBarState Snapshot;
	Snapshot.bValid = true;
	Snapshot.bSpellsValid = true;
	Snapshot.Presentation = EAcUiActionBarPresentation::Spell;
	Snapshot.ActiveTab = 0;
	Snapshot.Tabs.SetNum(8);
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FAcUiActionBarSpell& Spell = Snapshot.Tabs[0].Spells.AddDefaulted_GetRef();
		Spell.SpellId = 100 + Index;
		Spell.Name = FString::Printf(TEXT("Spell %d"), Index + 1);
	}
	Snapshot.Tabs[0].SourceCount = 3;
	UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	Domain->TestActionBar = &Snapshot;
	FHudLayoutTestViewport Viewport;
	UAcActionBarWidget* Bar = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
	if (!TestNotNull(TEXT("an action bar"), Bar))
	{
		return false;
	}
	ON_SCOPE_EXIT { Bar->RemoveFromParent(); };
	NewObject<UAcUiWindowManager>()->Present(Bar);
	Bar->SetActionBarDomain(Domain);
	Bar->ApplyActionBar(Snapshot);
	const FUiPointerTestWindow Window(Viewport.Layer, FIntPoint(1920, 1080));
	for (int32 Frame = 0; Frame < 3; ++Frame)
	{
		Window.Paint();
	}
	UAcActionBarSlotWidget* First = Bar->GetSpellSlot(0);
	UAcUiItemSlot* Tile = First != nullptr && First->WidgetTree != nullptr
		? First->WidgetTree->FindWidget<UAcUiItemSlot>(TEXT("Slot")) : nullptr;
	if (!TestNotNull(TEXT("the first spell slot holds its kit slot in its own tree"), Tile))
	{
		return false;
	}
	TestTrue(TEXT("which the bar's own tree does not have"), Bar->WidgetTree->FindWidget(TEXT("Slot")) == nullptr);

	TArray<UWidget*> Chain;
	TestTrue(TEXT("SpellSlot0/Slot is the slot inside the wrapper"),
		AcUiKitChrome::Resolve(*Bar->WidgetTree, Bar->GetWindowFrame(), TEXT("SpellSlot0/Slot"), &Chain) == Tile);
	TestTrue(TEXT("reached through the wrapper"), Chain.Num() == 1 && Chain[0] == First);
	TestTrue(TEXT("a plain name is still the wrapper"),
		AcUiKitChrome::Resolve(*Bar->WidgetTree, Bar->GetWindowFrame(), TEXT("SpellSlot0")) == First);
	TestNull(TEXT("a name the wrapper's tree does not have is missing"),
		AcUiKitChrome::Resolve(*Bar->WidgetTree, Bar->GetWindowFrame(), TEXT("SpellSlot0/NoSuchWidget")));
	TestNull(TEXT("and a plain widget has no tree to descend into"),
		AcUiKitChrome::Resolve(*Bar->WidgetTree, Bar->GetWindowFrame(), TEXT("SpellScroll/Slot")));

	UWorld& World = *Viewport.World;
	FString Error;
	const TSharedPtr<FJsonObject> Tooltip = ExecuteUiPointerTestLine(World, TEXT("tooltip ActionBar SpellSlot0/Slot"), Error);
	TestEqual(TEXT("the slot's tooltip is rendered"), ReadUiPointerTestField(Tooltip, TEXT("result")),
		FString(TEXT("rendered")));
	TestTrue(FString::Printf(TEXT("naming its spell (%s)"), *ReadUiPointerTestField(Tooltip, TEXT("text"))),
		ReadUiPointerTestField(Tooltip, TEXT("text")).Contains(TEXT("Spell 1")));
	TestEqual(TEXT("a click on it plans (this overlay has no game viewport, so nothing is sent)"),
		ReadUiPointerTestField(ExecuteUiPointerTestLine(World, TEXT("click ActionBar SpellSlot0/Slot"), Error),
			TEXT("reason")), FString(TEXT("no_game_viewport")));

	int32 Clicks = 0;
	Tile->OnSlotClicked().AddLambda([&Clicks](UAcUiItemSlot&, const FAcUiPayload&) { ++Clicks; });
	AcUiPointer::FRequest Request;
	Request.WidgetName = TEXT("SpellSlot0/Slot");
	AcUiPointer::FPlan Plan;
	if (!TestNull(TEXT("the click plans on the nested slot"), AcUiPointer::PlanRequest(*Bar, Request, Plan)))
	{
		return false;
	}
	TestTrue(TEXT("aimed at the slot itself"), Plan.Target == Tile->GetCachedWidget());
	AcUiPointer::FPreconditions Preconditions;
	AcUiPointer::ReadPressPreconditions(Plan, Window.PathAt(Plan.Points[0]), &Window.Window.Get(), Preconditions);
	TestFalse(TEXT("the press lands on the slot"), Preconditions.bPathMissesTarget);
	const AcUiPointer::FDelivery Delivery = AcUiPointer::Inject(Plan, Window.PathAt(Plan.Points[0]), Window.Locate());
	TestTrue(TEXT("the slot took the press and let go on the release"), Delivery.bCapturedAfterPress &&
		Delivery.bReleaseHandled && Delivery.bCaptorReleased);
	TestEqual(TEXT("and clicked once"), Clicks, 1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
