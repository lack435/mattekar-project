#include "AcExternalInventoryDragOperation.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChatDomain.h"
#include "AcExternalContainerTestFixture.h"
#include "AcUiModel.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalInventoryWorldReleaseTest,
	"Mattekar.UI.ExternalContainer.WorldReleaseNeedsPickup",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalInventoryWorldReleaseTest::RunTest(const FString& Parameters)
{
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcUiModel* UiModel = NewObject<UAcUiModel>();
	UAcChatDomain* Chat = NewObject<UAcChatDomain>();
	Chat->BindUiModel(UiModel);
	const FVector2D OutsideHud(-200.0, -200.0);
	const FPointerEvent Release(0, OutsideHud, OutsideHud, TSet<FKey>(), EKeys::LeftMouseButton, 0.0f, {});
	const FPointerEvent Cancel(0, OutsideHud, OutsideHud, TSet<FKey>(), FKey(), 0.0f, {});
	const auto Begin = [&](int64 Iid, int32 SourceSession = Session)
	{
		UAcExternalInventoryDragOperation* Drag = NewObject<UAcExternalInventoryDragOperation>();
		Drag->SourceIid = Iid;
		Drag->SourceRootIid = RootIid;
		Drag->SourceSessionGeneration = SourceSession;
		Drag->ArmWorldRelease(*Window.Domain, *UiModel);
		return Drag;
	};
	const auto CheckLine = [&](int32 LineCount, const TCHAR* Text)
	{
		const auto& Lines = Chat->GetChatLog().GetLines();
		if (TestEqual(TEXT("One notice per release"), Lines.Num(), LineCount))
		{
			TestEqual(TEXT("Retail pickup-first text"), Lines.Last().Line, FString(Text));
			TestEqual(TEXT("Retail system message type"), Lines.Last().ChatType, 26);
		}
	};

	PublishInventory(Window.Model(), 10, {});
	const FAcUiInventoryItem Shield = MakeItem(0x80000300, TEXT("Round Shield"), RootIid, 0);
	FAcUiInventoryItem Arrows = MakeItem(0x80000301, TEXT("Arrow"), RootIid, 1);
	Arrows.StackSize = 7;
	Arrows.MaxStackSize = 250;
	PublishContainer(Window.Model(), 20, {Shield, Arrows});
	UAcExternalInventoryDragOperation* ShieldDrag = Begin(Shield.Iid);
	TestTrue(TEXT("Explicit viewport world drop is handled"),
		Window.Inventory->DropInventoryOperationToWorld(ShieldDrag, OutsideHud));
	ShieldDrag->DragCancelled(Release);
	CheckLine(1, TEXT("You must first pick up the Round Shield"));

	Begin(Arrows.Iid)->DragCancelled(Release);
	CheckLine(2, TEXT("You must first pick up the Arrows"));

	const FAcUiInventoryItem Note = MakeItem(0x80000302, TEXT("Standing Orders"), RootIid, 0);
	FAcUiExternalContainer Corpse = Window.Model().GetExternalContainer();
	Corpse.Name = TEXT("Corpse");
	++Corpse.Generation;
	++Corpse.SessionGeneration;
	Window.Model().ReplaceExternalSnapshot(Corpse, {Note});
	Begin(Note.Iid)->DragCancelled(Release);
	Begin(Note.Iid, Corpse.SessionGeneration)->DragCancelled(Cancel);
	CheckLine(2, TEXT("You must first pick up the Arrows"));
	Begin(Note.Iid, Corpse.SessionGeneration)->DragCancelled(Release);
	CheckLine(3, TEXT("You must first pick up the Standing Orders"));
	TestEqual(TEXT("No inventory request was submitted"), Window.Sent.Num(), 0);
	FAcUiInventoryItem StillInCorpse;
	TestTrue(TEXT("The external item remains in its source"),
		Window.Model().FindExternalItem(Note.Iid, StillInCorpse) && StillInCorpse.ParentIid == RootIid);
	Chat->BindUiModel(nullptr);
	return true;
}

#endif
