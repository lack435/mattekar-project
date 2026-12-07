#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeSubsystem.h"
#include "AcInventoryTestAccess.h"
#include "AcLegacyViewDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "AcStagedItemDragOperation.h"
#include "AcWorldObjectDragOperation.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Input/HittestGrid.h"
#include "Layout/WidgetPath.h"
#include "MattekarGameViewportClient.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "Widgets/SVirtualWindow.h"

namespace
{
	class FDragAppearance final : public IAcOriginalViewUiAppearance
	{
	public:
		explicit FDragAppearance(UTexture2D& InIcon) : Icon(InIcon) {}

		FAcUiItemArt ResolveItemArt(const FAcUiInventoryItem&, EAcOriginalViewItemArtUse) const override { return {}; }
		FSlateFontInfo ResolveFont(FName, const FSlateFontInfo& Font) const override { return Font; }
		UTexture2D* CreateRetailDragIcon(const FAcOriginalViewItemSlot& Slot) const override
		{
			return Slot.Icon != 0 ? &Icon : nullptr;
		}

	private:
		UTexture2D& Icon;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewDragPresentationTest,
	"Mattekar.UI.OriginalView.DragPresentation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewDragPresentationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	FHudLayoutTestViewport Fixture(UMattekarGameViewportClient::StaticClass(), EWorldType::Game);
	UAcBridgeSubsystem* Bridge = Fixture.World->GetSubsystem<UAcBridgeSubsystem>();
	UAcLegacyViewDomain* View = Bridge ? Bridge->GetDomain<UAcLegacyViewDomain>() : nullptr;
	UAcRetailUiDomain* Host = Bridge ? Bridge->GetDomain<UAcRetailUiDomain>() : nullptr;
	UAcInventoryDomain* InventoryDomain = nullptr;
	UAcUiWindowManager* WindowManager = nullptr;
	UAcInventoryWidget* Inventory = OpenInventory(*this, Fixture, InventoryDomain, WindowManager);
	if (!TestNotNull(TEXT("the view domain exists"), View) || !TestNotNull(TEXT("the retail host exists"), Host) || !Inventory)
	{
		return false;
	}
	constexpr uint32 GroundIid = 0x80003130u;
	constexpr uint32 IconDid = 0x060015CBu;
	Publish(*InventoryDomain->GetModel(), {});
	UDragDropOperation* RemasteredDrag = FAcInventoryWidgetTestAccess::WorldDrag(*Inventory, GroundIid, 1, IconDid);
	TestTrue(TEXT("Remastered still builds a Slate decorator for the same ground item"),
		RemasteredDrag && RemasteredDrag->DefaultDragVisual);

	UTexture2D* Icon = UTexture2D::CreateTransient(32, 32);
	View->SetNativeUiPreviewAppearance(MakeShared<FDragAppearance>(*Icon));
	View->Mode = EAcLegacyViewMode::Original;
	View->bUiPreviewActive = true;
	ON_SCOPE_EXIT
	{
		View->Mode = EAcLegacyViewMode::Remastered;
		View->bUiPreviewActive = false;
	};
	if (FApp::CanEverRender())
	{
		UAcInventoryWorldDropTarget* DropTarget = CreateWidget<UAcInventoryWorldDropTarget>(Fixture.World);
		DropTarget->SetVisibility(ESlateVisibility::Visible);
		const FVector2D Size(96, 96);
		const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(Size);
		Window->SetContent(DropTarget->TakeWidget());
		FHittestGrid Grid;
		FWidgetRenderer* Renderer = new FWidgetRenderer(true);
		UTextureRenderTarget2D* Target = FWidgetRenderer::CreateTargetFor(Size, TF_Bilinear, true);
		Renderer->DrawWindow(Target, Grid, Window, 1.0f, Size, 0.0f);
		FlushRenderingCommands();
		const FWidgetPath Hit(Grid.GetBubblePath(Size * 0.5, 0.0f, true));
		TestTrue(TEXT("an item released over the scene can reach Original View's world drop receiver"),
			Hit.ContainsWidget(DropTarget->GetRootWidget()->GetCachedWidget().Get()));
		Target->ReleaseResource();
		BeginCleanup(Renderer);
	}
	UAcRetailWindowSurface* Surface = CreateWidget<UAcRetailWindowSurface>(Fixture.World);
	Host->HostDialog(*Surface, FIntPoint(64, 64), FIntPoint::ZeroValue);
	ON_SCOPE_EXIT { Host->ReleaseWindow(*Surface); };
	const UMattekarGameViewportClient* Viewport = CastChecked<UMattekarGameViewportClient>(Fixture.World->GetGameViewport());
	const auto CheckHosted = [this, Viewport, &Fixture](const TCHAR* Origin, UAcCursorLeasedDragOperation* Drag)
	{
		if (!TestNotNull(Origin, Drag))
		{
			return;
		}
		TestNull(TEXT("Original View produces no Slate drag decorator"), Drag->DefaultDragVisual.Get());
		// The fixture texture is intentionally unregistered. This observes the host's actual brush source.
		Drag->StartRetailDrag(Fixture.World, FVector2D(32, 32));
		TestTrue(TEXT("The retail host received the icon"),
			Viewport->FindVisibleMattekarWidgets().Contains(TEXT("Retail UI host: unknown drag texture")));
		Drag->DragCancelled(FPointerEvent{});
		TestFalse(TEXT("Cancelling clears the hosted icon"),
			Viewport->FindVisibleMattekarWidgets().Contains(TEXT("Retail UI host: unknown drag texture")));
	};
	CheckHosted(TEXT("the same ground item starts a drag"), Cast<UAcWorldObjectDragOperation>(
		FAcInventoryWidgetTestAccess::WorldDrag(*Inventory, GroundIid, 1, IconDid)));
	FAcUiInventoryItem Staged = MakeItem(GroundIid + 1, TEXT("Fixture"), PlayerIid, 0);
	Staged.BaseIconDid = IconDid;
	CheckHosted(TEXT("taking an item out of a staged list starts a drag"),
		UAcStagedItemDragOperation::Begin(*Surface, *Surface, InventoryDomain, Staged, 32, {}));
	const UDragDropOperation* MissingIcon = FAcInventoryWidgetTestAccess::WorldDrag(*Inventory, GroundIid, 1);
	TestTrue(TEXT("a missing retail icon keeps the payload without falling back to kit art"),
		MissingIcon && !MissingIcon->DefaultDragVisual);
	return true;
}

#endif
