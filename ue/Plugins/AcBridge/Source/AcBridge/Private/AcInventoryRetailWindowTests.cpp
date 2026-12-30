#include "AcInventoryRetailSurface.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcCore/AcUiLayoutDat.h"
#include "AcExternalInventoryDragOperation.h"
#include "AcHudPanel.h"
#include "AcInventoryDragOperation.h"
#include "AcInventoryPackDragOperation.h"
#include "AcInventoryRetailLayout.h"
#include "AcOriginalViewRetailArt.h"
#include "AcPaperDollPortrait.h"
#include "AcPaperDollPortraitDomain.h"
#include "AcPresentationFrame.h"
#include "AcWorldTooltipDomain.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Components/PanelWidget.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiContextMenu.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Rendering/DrawElements.h"
#include "ac_bridge_protocol.h"

#include "AcInventoryTestAccess.h"
#include "AcUiModelTestAccess.h"
#include "AcUiSlateTestHost.h"

struct FAcInventoryRetailSurfaceTestAccess
{
	static FPointerEvent Mouse(const FVector2D& Screen, const FKey& Button, const FModifierKeysState& Modifiers = {})
	{
		return FPointerEvent(0, Screen, Screen, TSet<FKey>(), Button, 0.0f, Modifiers);
	}
	/** A press, and the pointer leaving the window before any release. */
	static void PressAndLeave(UAcInventoryRetailSurface& Surface, const FVector2D& Screen)
	{
		const FPointerEvent Event = Mouse(Screen, EKeys::LeftMouseButton);
		Surface.NativeOnMouseButtonDown(Surface.GetCachedGeometry(), Event);
		Surface.NativeOnMouseLeave(Event);
	}
	/** The surface torn down (its owner closed or rebuilt it). */
	static void Destruct(UAcInventoryRetailSurface& Surface)
	{
		Surface.NativeDestruct();
	}
	static void Click(UAcInventoryRetailSurface& Surface, const FVector2D& Screen,
		const FKey& Button = EKeys::LeftMouseButton, const FModifierKeysState& Modifiers = {})
	{
		const FPointerEvent Event = Mouse(Screen, Button, Modifiers);
		Surface.NativeOnMouseButtonDown(Surface.GetCachedGeometry(), Event);
		Surface.NativeOnMouseButtonUp(Surface.GetCachedGeometry(), Event);
	}
	static bool DoubleClick(UAcInventoryRetailSurface& Surface, const FVector2D& Screen)
	{
		Click(Surface, Screen);
		const FPointerEvent Event = Mouse(Screen, EKeys::LeftMouseButton);
		const FReply SecondPress = Surface.NativeOnMouseButtonDoubleClick(Surface.GetCachedGeometry(), Event);
		Surface.NativeOnMouseButtonUp(Surface.GetCachedGeometry(), Event);
		return SecondPress.IsEventHandled();
	}
	/**
	 * A press at Screen that the pointer then drags far enough to start a drag, as Slate runs it: only when the
	 * press asked Slate to detect a drag; null otherwise.
	 */
	static UDragDropOperation* DragFrom(UAcInventoryRetailSurface& Surface, const FVector2D& Screen)
	{
		const FPointerEvent Event = Mouse(Screen, EKeys::LeftMouseButton);
		const FReply Press = Surface.NativeOnMouseButtonDown(Surface.GetCachedGeometry(), Event);
		if (!Press.GetDetectDragRequest().IsValid())
		{
			return nullptr;
		}
		UDragDropOperation* Operation = nullptr;
		Surface.NativeOnDragDetected(Surface.GetCachedGeometry(), Event, Operation);
		return Operation;
	}
	static bool Wheel(UAcInventoryRetailSurface& Surface, const FVector2D& Screen, float Notches)
	{
		const FPointerEvent Event(0, Screen, Screen, TSet<FKey>(), EKeys::Invalid, Notches, FModifierKeysState());
		return Surface.NativeOnMouseWheel(Surface.GetCachedGeometry(), Event).IsEventHandled();
	}
	static void DragOver(UAcInventoryRetailSurface& Surface, UDragDropOperation* Operation, const FVector2D& Screen)
	{
		Surface.NativeOnDragOver(Surface.GetCachedGeometry(), FAcInventoryWidgetTestAccess::DragEventAt(Screen), Operation);
	}
	static void DragLeave(UAcInventoryRetailSurface& Surface, UDragDropOperation* Operation, const FVector2D& Screen)
	{
		Surface.NativeOnDragLeave(FAcInventoryWidgetTestAccess::DragEventAt(Screen), Operation);
	}
	static bool IsDollDragMarkVisible(const UAcInventoryRetailSurface& Surface)
	{
		return Surface.bDollDragMarkVisible;
	}
	static void ShowDoll(UAcPaperDollPortraitDomain& Doll, UAcInventoryWidget& Inventory, const FIntRect& Viewport)
	{
		Doll.RetailShownOn = &Inventory;
		Doll.RetailPlayerGuid = static_cast<uint32>(AcInventoryWidgetTests::PlayerIid);
		Inventory.SetRetailDollFigure(NewObject<UTextureRenderTarget2D>(&Inventory), Viewport, &Doll);
	}
	static bool HasDoll(const UAcInventoryRetailSurface& Surface)
	{
		return Surface.DollFigure && Surface.DollSource.IsValid();
	}
	static bool HasClearedDoll(const UAcInventoryRetailSurface& Surface)
	{
		return !Surface.DollFigure && !Surface.DollSource.IsValid();
	}
	static void Move(UAcInventoryRetailSurface& Surface, const FVector2D& Screen)
	{
		Surface.NativeOnMouseMove(Surface.GetCachedGeometry(), Mouse(Screen, EKeys::Invalid));
	}
	static void Leave(UAcInventoryRetailSurface& Surface, const FVector2D& Screen)
	{
		Surface.NativeOnMouseLeave(Mouse(Screen, EKeys::Invalid));
	}
	static bool Drop(UAcInventoryRetailSurface& Surface, UDragDropOperation* Operation, const FVector2D& Screen)
	{
		return Surface.NativeOnDrop(Surface.GetCachedGeometry(), FAcInventoryWidgetTestAccess::DragEventAt(Screen), Operation);
	}
};

namespace AcInventoryRetailWindowTests
{
	using namespace AcInventoryWidgetTests;

	constexpr int64 AxeIid = 0x80000403;
	constexpr int64 HelmIid = 0x80000404;
	constexpr int64 GlovesIid = 0x80000405;
	constexpr int64 BraceletIid = 0x80000406;
	constexpr uint32 LeftWristList = 0x100001DBu;
	constexpr uint32 RightWristList = 0x100001DDu;
	constexpr uint32 SlotKey = 0x1000033Au;
	constexpr uint32 Empty = 0xFF0000FFu;
	constexpr uint32 Icon = 0xFFFF0000u;
	constexpr uint32 Accept = 0xFF00FF00u;
	constexpr uint32 Frame = 0xFFFFFF00u;

	AcCore::FUiLayoutElement MakeElement(uint32 Key, uint32 Type, int32 X, int32 Y, int32 Width, int32 Height)
	{
		AcCore::FUiLayoutElement Result;
		Result.Key = Key;
		Result.Id = Key;
		Result.Type = Type;
		Result.X = X;
		Result.Y = Y;
		Result.Width = Width;
		Result.Height = Height;
		Result.Edges = {1, 1, 1, 1};
		return Result;
	}

	AcCore::FUiLayoutDat MakeInventoryLayout()
	{
		AcCore::FUiLayoutDat Layout;
		AcCore::FUiLayoutElement& Root = Layout.Elements.emplace_back();
		Root.Key = AcInventoryRetail::RootKey;
		for (const TTuple<uint32, int32, int32, int32>& Region : {MakeTuple(0x100001CDu, 0, 24, 200),
			MakeTuple(0x100001CEu, 222, 24, 35), MakeTuple(0x100001CFu, 0, 200, 210)})
		{
			AcCore::FUiLayoutElement& Child = Root.Children.emplace_back();
			Child.Key = Region.Get<0>();
			Child.X = Region.Get<1>();
			Child.Y = Region.Get<2>();
			Child.Width = Region.Get<3>();
		}
		return Layout;
	}

	AcCore::FUiLayoutProperty Word(uint32 Name, uint32 Value)
	{
		AcCore::FUiLayoutProperty Property;
		Property.Name = Name;
		Property.Type = AcCore::EUiPropertyType::Integer;
		Property.Word = Value;
		return Property;
	}

	AcCore::FUiSurface Solid(uint32 Color, uint32 Size)
	{
		AcCore::FUiSurface Surface;
		Surface.Width = Size;
		Surface.Height = Size;
		Surface.Format = 21;
		Surface.Pixels.assign(static_cast<size_t>(Size) * Size, Color);
		return Surface;
	}

	/** A 200 x 100 Inventory: a title bar, a two-column grid, the main pack and the side packs, every slot 32 x 32. */
	struct FFixture
	{
		AcCore::FUiLayoutElement Slot;
		AcCore::FUiSurface EmptyArt = Solid(Empty, 1);
		AcCore::FUiSurface AcceptArt = Solid(Accept, 1);
		AcCore::FUiSurface FrameArt = Solid(Frame, 1);
		AcCore::FUiSurface ItemIcon = Solid(Icon, 32);

		FFixture()
		{
			Slot = MakeElement(SlotKey, 0x10000032u, 0, 0, 32, 32);
			AcCore::FUiLayoutElement Art = MakeElement(0x1000033Bu, 3, 0, 0, 32, 32);
			AcCore::FUiLayoutState EmptyState;
			EmptyState.Id = 0x1000001Cu;
			EmptyState.Images.push_back({0x06000002u, 1});
			AcCore::FUiLayoutState Filled;
			Filled.Id = 0x1000001Du;
			Art.States = {EmptyState, Filled};
			Art.ReadOrder = 1;
			// The drag-accept mark: hidden normally, a green fill for an accepting drag.
			AcCore::FUiLayoutElement Mark = MakeElement(0x1000045Au, 3, 0, 0, 32, 32);
			Mark.ReadOrder = 2;
			Mark.BaseState.Properties = {Word(0x3B, 1)};
			AcCore::FUiLayoutState Normal;
			Normal.Id = 0x1000003Fu;
			Normal.Properties = {Word(0x3B, 1)};
			AcCore::FUiLayoutState Accepting;
			Accepting.Id = 0x10000040u;
			Accepting.Images.push_back({0x06000003u, 1});
			Accepting.Properties = {Word(0x3B, 0)};
			Mark.States = {Normal, Accepting};
			// The selection frame: a mark in the slot's bottom-right corner, shown while the slot's object is selected.
			AcCore::FUiLayoutElement Selection = MakeElement(0x10000342u, 3, 30, 30, 2, 2);
			Selection.ReadOrder = 3;
			Selection.BaseState.Images.push_back({0x06000005u, 1});
			Slot.Children = {Art, Mark, Selection};
		}

		AcCore::FUiLayoutElement FigureMark() const
		{
			AcCore::FUiLayoutElement Mark = Slot.Children[1];
			Mark.Key = Mark.Id = AcInventoryRetail::DollDragMark;
			Mark.Width = Mark.Height = 10;
			AcCore::FUiLayoutState Rejecting;
			Rejecting.Id = 0x10000041u;
			Rejecting.Images.push_back({0x06000004u, 1});
			Rejecting.Properties = {Word(0x3B, 0)};
			Mark.States.push_back(MoveTemp(Rejecting));
			return Mark;
		}

		FAcRetailWindowSource Source() const
		{
			namespace Retail = AcInventoryRetail;
			FAcRetailWindowSource Out;
			Out.Root = MakeElement(Retail::RootKey, 3, 0, 0, 200, 100);
			Out.Root.Children.push_back(MakeElement(Retail::TitleText, 0x0Cu, 0, 0, 180, 10));
			Out.Root.Children.push_back(MakeElement(Retail::CloseButton, 1, 190, 0, 10, 10));
			AcCore::FUiLayoutElement Grid = MakeElement(Retail::GridList, 0x10000031u, 0, 20, 64, 32);
			Grid.BaseState.Properties = {Word(0x5F, 2), Word(0x5C, 1), Word(0x1000000E, SlotKey), Word(0x72, 0x100001C7u)};
			AcCore::FUiLayoutElement Main = MakeElement(Retail::MainPackList, 0x10000031u, 100, 20, 32, 32);
			Main.BaseState.Properties = {Word(0x5F, 1), Word(0x1000000E, SlotKey)};
			AcCore::FUiLayoutElement Side = MakeElement(Retail::SidePackList, 0x10000031u, 140, 20, 32, 64);
			Side.BaseState.Properties = {Word(0x5F, 1), Word(0x1000000E, SlotKey)};
			Out.Root.Children.push_back(Grid);
			Out.Root.Children.push_back(Main);
			Out.Root.Children.push_back(Side);
			AcCore::FUiLayoutElement LeftWrist = MakeElement(LeftWristList, 0x10000031u, 0, 60, 32, 32);
			LeftWrist.BaseState.Properties = {Word(0x5F, 1), Word(0x1000000E, SlotKey)};
			Out.Root.Children.push_back(LeftWrist);
			AcCore::FUiLayoutElement RightWrist = MakeElement(RightWristList, 0x10000031u, 96, 60, 32, 32);
			RightWrist.BaseState.Properties = LeftWrist.BaseState.Properties;
			Out.Root.Children.push_back(RightWrist);
			Out.Root.Children.push_back(MakeElement(Retail::DollViewport, 0x0Du, 40, 60, 50, 30));
			AcCore::FUiLayoutElement Figure = MakeElement(Retail::DollButton, 1, 40, 60, 50, 30);
			Figure.Children.push_back(FigureMark());
			Out.Root.Children.push_back(MoveTemp(Figure));
			Out.LayoutWidth = 200;
			Out.LayoutHeight = 100;
			Out.FindSlotTemplate = [this](uint32 Key) { return Key == SlotKey ? &Slot : nullptr; };
			Out.FindItemIcon = [this](const AcCore::FUiItemIconSource&) { return &ItemIcon; };
			return Out;
		}

		AcCore::FUiPanelResources Resources() const
		{
			AcCore::FUiPanelResources Out;
			Out.FindImage = [this](uint32_t Id)
			{
				return Id == 0x06000002u ? &EmptyArt : Id == 0x06000003u ? &AcceptArt
					: Id == 0x06000004u ? &ItemIcon : Id == 0x06000005u ? &FrameArt : nullptr;
			};
			return Out;
		}
	};

	class FRetailAppearance final : public IAcOriginalViewUiAppearance
	{
	public:
		FAcUiItemArt ResolveItemArt(const FAcUiInventoryItem& Item, EAcOriginalViewItemArtUse Use) const override
		{
			return GetDefault()->ResolveItemArt(Item, Use);
		}

		FSlateFontInfo ResolveFont(FName Element, const FSlateFontInfo& StockFont) const override
		{
			return GetDefault()->ResolveFont(Element, StockFont);
		}

		TSharedPtr<IAcOriginalViewRetailWindow> CreateRetailWindow(uint32 LayoutId, uint32 RootKey) const override
		{
			if (LayoutId != AcInventoryRetail::LayoutId || RootKey != AcInventoryRetail::RootKey)
			{
				return nullptr;
			}
			LastWindow = MakeShared<FAcRetailWindow>(Data->Source(), Data->Resources(), Data);
			return LastWindow;
		}

		TSharedRef<FFixture> Data = MakeShared<FFixture>();
		mutable TSharedPtr<FAcRetailWindow> LastWindow;
		mutable TSharedPtr<FAcRetailWindow> LastDollMark;

		uint32 FindPaperDollRegion(const FIntPoint& Pixel) const override
		{
			return AcPaperDollPortrait::RegionFromClickMapPixel(Pixel == FIntPoint(5, 5) ? 0xFF0000FFu : 0u);
		}

		TSharedPtr<IAcOriginalViewRetailWindow> CreatePaperDollDragMark() const override
		{
			FAcRetailWindowSource Source = Data->Source();
			Source.Root = Data->FigureMark();
			LastDollMark = MakeShared<FAcRetailWindow>(MoveTemp(Source), Data->Resources(), Data);
			LastDollMark->SetVisible(AcInventoryRetail::DollDragMark, true);
			return LastDollMark;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryRetailWindowTest,
	"Mattekar.UI.Inventory.OriginalView.RetailWindowKeepsNativeActions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryRetailWindowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryRetailWindowTests;
	using FTarget = FAcInventoryRetailSlotTarget;
	FSinkWindow Window{FHudLayoutTestViewport(UGameViewportClient::StaticClass(), EWorldType::Game)};
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	FAcUiInventoryItem Helm = MakeItem(HelmIid, TEXT("Helm"), PlayerIid, 0);
	Helm.bWielded = true;
	Helm.ValidWieldLocations = Helm.CurrentWieldLocation = AcPaperDollPortrait::HeadRegion;
	FAcUiInventoryItem Gloves = MakeItem(GlovesIid, TEXT("Gloves"), PackIid, 0);
	Gloves.ValidWieldLocations = AcPaperDollPortrait::HandsRegion;
	FAcUiInventoryItem Bracelet = MakeItem(BraceletIid, TEXT("Bracelet"), PlayerIid, 0);
	Bracelet.bWielded = true;
	Bracelet.ValidWieldLocations = 0x00030000;
	Bracelet.CurrentWieldLocation = 0x00020000;
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakePack(SackIid, TEXT("Sack"), 1),
		MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 0), Helm, Gloves, Bracelet});

	// The descriptor regions the layout preview needs, and an appearance with retail art.
	AcCore::FUiLayoutDat Layout = MakeInventoryLayout();
	const TSharedRef<FRetailAppearance> Appearance = MakeShared<FRetailAppearance>();
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
	Window.Paint();

	UAcInventoryRetailSurface* Surface = FAcInventoryWidgetTestAccess::RetailSurface(Inventory);
	const TSharedPtr<FAcRetailWindow> Retail = Appearance->LastWindow;
	if (!TestTrue(TEXT("The retail window replaces the kit frame"), Surface && Retail.IsValid()
		&& FAcInventoryWidgetTestAccess::FrameContent(Inventory) == Surface))
	{
		return false;
	}
	TestFalse(TEXT("Retail's window has one size"), FAcInventoryWidgetTestAccess::IsResizeOffered(Inventory));
	TestTrue(TEXT("Its title bar drags it with the HUD locked"),
		FAcInventoryWidgetTestAccess::IsLayoutInteractionAlwaysEnabled(Inventory)
		&& Surface->GetTitleHandle()->GetVisibility() == ESlateVisibility::Visible);
	const auto Pixel = [&Retail](int32 X, int32 Y) { return Retail->GetCanvas().Pixels[static_cast<size_t>(Y) * 200 + X]; };
	TestEqual(TEXT("The axe's icon fills the first grid slot"), Pixel(5, 25), Icon);
	TestEqual(TEXT("The second grid slot is empty"), Pixel(40, 25), Empty);
	TestEqual(TEXT("The first side pack shows its icon"), Pixel(145, 25), Icon);

	// Retail's figure takes its viewport, over the window's own art, while the Slots toggle is off; on, the armour
	// places take that room. The native portrait stays off the page either way.
	if (Inventory.AreDollSlotsShown())
	{
		FAcInventoryWidgetTestAccess::ToggleRetailDollSlots(Inventory);
	}
	FIntRect Viewport;
	TestTrue(TEXT("The figure's viewport shows over the window's art"),
		Inventory.FindRetailDollViewport(Viewport) && Viewport == FIntRect(40, 60, 90, 90));
	TestFalse(TEXT("The native portrait does not draw under the retail window"), Inventory.IsPortraitShown());
	FAcInventoryWidgetTestAccess::ToggleRetailDollSlots(Inventory);
	TestFalse(TEXT("The Slots toggle takes the figure's viewport away"), Inventory.FindRetailDollViewport(Viewport));
	FAcInventoryWidgetTestAccess::ToggleRetailDollSlots(Inventory);
	Inventory.SetInventoryOpen(false);
	TestTrue(TEXT("The closed Inventory still resolves the doll viewport for prewarming"),
		Inventory.FindRetailDollViewport(Viewport) && Viewport == FIntRect(40, 60, 90, 90));
	Inventory.SetInventoryOpen(true);

	// Screen points of window pixels, as the pointer meets them.
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(Surface);
	const auto At = [Surface, Scale](int32 X, int32 Y)
	{
		return Surface->GetCachedGeometry().LocalToAbsolute(FVector2D(X + 0.5, Y + 0.5) / (Scale > 0.0f ? Scale : 1.0f));
	};
	const FTarget Axe = Surface->FindTargetAt(At(5, 25));
	TestTrue(TEXT("The first grid slot holds the axe"), Axe.Kind == FTarget::EKind::Grid && Axe.Iid == AxeIid);
	const FTarget Pack = Surface->FindTargetAt(At(145, 25));
	TestTrue(TEXT("The first side pack slot holds the pack"), Pack.Kind == FTarget::EKind::SidePack && Pack.Iid == PackIid);
	const FTarget LeftWrist = Surface->FindTargetAt(At(5, 65));
	const FTarget RightWrist = Surface->FindTargetAt(At(101, 65));
	TestTrue(TEXT("Both wrist places use the confirmed equip location"),
		LeftWrist.Kind == FTarget::EKind::Doll && LeftWrist.Iid == 0 &&
		RightWrist.Kind == FTarget::EKind::Doll && RightWrist.Iid == BraceletIid);
	TestTrue(TEXT("The title bar is no slot"), Surface->FindTargetAt(At(50, 5)).Kind == FTarget::EKind::None);
	UAcPaperDollPortraitDomain* Doll = NewObject<UAcPaperDollPortraitDomain>(&Inventory);
	Surface->SetDollFigure(nullptr, Viewport, Doll);
	const FTarget Head = Surface->FindTargetAt(At(45, 65));
	TestTrue(TEXT("The click map is relative to the figure button"), Head.Kind == FTarget::EKind::DollFigure &&
		Head.DollRegion == AcPaperDollPortrait::HeadRegion && Head.Iid == HelmIid);
	FAcInventoryRetailSurfaceTestAccess::Click(*Surface, At(45, 65));
	TestEqual(TEXT("Pressing the head selects the helmet"), Inventory.GetSelectedItemIid(), HelmIid);
	const UAcBridgeSubsystem* Bridge = Window.Viewport.World->GetSubsystem<UAcBridgeSubsystem>();
	const UAcBridgeInput* Input = Bridge ? Bridge->GetInputSource() : nullptr;
	if (!TestNotNull(TEXT("The inventory can send an examine request"), Input))
	{
		return false;
	}
	const uint32 PriorRequests = Input->GetExamineRequestCount();
	FAcInventoryRetailSurfaceTestAccess::Click(*Surface, At(40, 25), EKeys::RightMouseButton);
	TestEqual(TEXT("An empty slot does not request an examine"), Input->GetExamineRequestCount(), PriorRequests);
	FAcInventoryRetailSurfaceTestAccess::Click(*Surface, At(5, 25), EKeys::RightMouseButton);
	TestEqual(TEXT("Right-clicking an occupied slot selects that item locally"), Inventory.GetSelectedItemIid(), AxeIid);
	TestEqual(TEXT("The click sends one Examine request to the hosted window"), Input->GetExamineRequestCount(),
		PriorRequests + 1u);
	TestEqual(TEXT("The Examine request names the slot's item"), Input->GetLastExamineIid(), static_cast<uint32>(AxeIid));
	const UAcUiContextMenu* Menu = FAcInventoryWidgetTestAccess::ItemMenu(Inventory);
	TestFalse(TEXT("The click leaves Mattekar's context menu closed"), Menu && Menu->IsOpen());
	// The window draws again on the domain's next tick.
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
	TestEqual(TEXT("The selected axe's slot shows the selection frame"), Pixel(30, 50), Frame);
	TestNotEqual(TEXT("The main pack shows no frame while the player is not selected"), Pixel(130, 50), Frame);

	// #6643: the main pack holds the player. A right-click examines them, and their selection frames the pack.
	FAcInventoryRetailSurfaceTestAccess::Click(*Surface, At(105, 25), EKeys::RightMouseButton);
	TestEqual(TEXT("Right-clicking the main pack sends an Examine request"), Input->GetExamineRequestCount(),
		PriorRequests + 2u);
	TestEqual(TEXT("The main pack's Examine names the player"), Input->GetLastExamineIid(), static_cast<uint32>(PlayerIid));
	TestEqual(TEXT("The player is no inventory item, so the window's own selection clears"), Inventory.GetSelectedItemIid(),
		int64{0});
	TestFalse(TEXT("The main pack's right-click opens no context menu"), Menu && Menu->IsOpen());
	if (UAcUiModel* UiModel = Inventory.GetUiModel(); TestNotNull(TEXT("The inventory reads the client's selection"), UiModel))
	{
		FAcUiSelection Player;
		Player.bValid = true;
		Player.bHasTarget = true;
		Player.SelectedIid = PlayerIid;
		FAcUiModelTestAccess::SetSelection(*UiModel, Player);
		FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
		TestEqual(TEXT("The selected player frames the main pack"), Pixel(130, 50), Frame);
		TestNotEqual(TEXT("The axe's frame went with the window's selection"), Pixel(30, 50), Frame);
		FAcUiModelTestAccess::SetSelection(*UiModel, FAcUiSelection());
		FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
		TestNotEqual(TEXT("The frame goes with the selection"), Pixel(130, 50), Frame);
		// The window's pick follows the client's selection when it changes by another path.
		FAcUiSelection AxeSelection = Player;
		AxeSelection.SelectedIid = AxeIid;
		FAcUiModelTestAccess::SetSelection(*UiModel, AxeSelection);
		FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
		TestEqual(TEXT("An item the client selects is picked here too"), Inventory.GetSelectedItemIid(), AxeIid);
		TestEqual(TEXT("and its slot is framed"), Pixel(30, 50), Frame);
		FAcUiSelection Creature = Player;
		Creature.SelectedIid = 0x80001234;
		FAcUiModelTestAccess::SetSelection(*UiModel, Creature);
		FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
		TestEqual(TEXT("Selecting something outside the inventory drops the pick"), Inventory.GetSelectedItemIid(), int64{0});
		TestNotEqual(TEXT("so no item stays framed"), Pixel(30, 50), Frame);
		TestNotEqual(TEXT("nor the main pack"), Pixel(130, 50), Frame);
	}
	// The figure examines what it picks: the outermost item worn there.
	FAcInventoryRetailSurfaceTestAccess::Click(*Surface, At(45, 65), EKeys::RightMouseButton);
	TestEqual(TEXT("Right-clicking the figure's head examines the helmet"), Input->GetLastExamineIid(),
		static_cast<uint32>(HelmIid));
	TestEqual(TEXT("The figure's examine selects the worn item"), Inventory.GetSelectedItemIid(), HelmIid);
	UDragDropOperation* FigureDrag = FAcInventoryRetailSurfaceTestAccess::DragFrom(*Surface, At(45, 65));
	TestNotNull(TEXT("The worn item can start the ordinary inventory drag from the figure"), FigureDrag);
	UAcInventoryDragOperation* Wearable = NewObject<UAcInventoryDragOperation>();
	Wearable->PrimaryIid = GlovesIid;
	Wearable->SourceIids.Add(GlovesIid);
	FAcInventoryRetailSurfaceTestAccess::DragOver(*Surface, Wearable, At(45, 65));
	TestTrue(TEXT("Accept draws on a separate layer above the figure without altering its backdrop"),
		FAcInventoryRetailSurfaceTestAccess::IsDollDragMarkVisible(*Surface) && Appearance->LastDollMark &&
		!Appearance->LastDollMark->GetCanvas().Pixels.empty() &&
		Appearance->LastDollMark->GetCanvas().Pixels[0] == Accept && Pixel(45, 65) != Accept);
	FAcInventoryRetailSurfaceTestAccess::DragLeave(*Surface, Wearable, At(45, 65));
	UAcInventoryDragOperation* Ineligible = NewObject<UAcInventoryDragOperation>();
	Ineligible->PrimaryIid = AxeIid;
	Ineligible->SourceIids.Add(AxeIid);
	FAcInventoryRetailSurfaceTestAccess::DragOver(*Surface, Ineligible, At(45, 65));
	TestTrue(TEXT("Reject draws on the same layer for an ineligible item"),
		FAcInventoryRetailSurfaceTestAccess::IsDollDragMarkVisible(*Surface) && Appearance->LastDollMark &&
		!Appearance->LastDollMark->GetCanvas().Pixels.empty() && Appearance->LastDollMark->GetCanvas().Pixels[0] == Icon);
	FAcInventoryRetailSurfaceTestAccess::DragLeave(*Surface, Ineligible, At(45, 65));
	TestFalse(TEXT("The figure's mark clears on drag leave"), FAcInventoryRetailSurfaceTestAccess::IsDollDragMarkVisible(*Surface));
	FAcInventoryRetailSurfaceTestAccess::ShowDoll(*Doll, Inventory, Viewport);
	TestTrue(TEXT("The retail surface retains the figure and its input source"),
		FAcInventoryRetailSurfaceTestAccess::HasDoll(*Surface));
	Doll->TickDomain(FAcFrameContextV2{}, 0.0f);
	TestTrue(TEXT("A missing frame releases the figure and its input source on the still-open Inventory"),
		Inventory.IsInventoryOpen() && FAcInventoryRetailSurfaceTestAccess::HasClearedDoll(*Surface));

	// The grid shows one row of the backpack's 102 places; the wheel scrolls it a row at a time, and the
	// slots are found where they then draw.
	TestTrue(TEXT("The grid handles a wheel notch down"), FAcInventoryRetailSurfaceTestAccess::Wheel(*Surface, At(5, 25), -1.0f));
	const FTarget Scrolled = Surface->FindTargetAt(At(5, 25));
	TestTrue(TEXT("A notch down shows the next row's empty place"), Scrolled.Kind == FTarget::EKind::Grid && Scrolled.Iid == 0);
	FAcInventoryRetailSurfaceTestAccess::Wheel(*Surface, At(5, 25), 1.0f);
	TestEqual(TEXT("A notch up shows the axe again"), Surface->FindTargetAt(At(5, 25)).Iid, AxeIid);
	TestTrue(TEXT("An extra notch at the top is consumed"), FAcInventoryRetailSurfaceTestAccess::Wheel(*Surface, At(5, 25), 1.0f));
	TestEqual(TEXT("The grid remains at its limit"), Surface->FindTargetAt(At(5, 25)).Iid, AxeIid);
	TestFalse(TEXT("The inventory leaves a notch outside the window alone"),
		FAcInventoryRetailSurfaceTestAccess::Wheel(*Surface, At(-5, -5), -1.0f));

	// Dragged over the empty second slot, the axe shows retail's accept mark there, gone as the drag leaves.
	UDragDropOperation* Over = Window.Drag(AxeIid);
	if (TestNotNull(TEXT("The axe starts a drag to hover with"), Over))
	{
		FAcInventoryRetailSurfaceTestAccess::DragOver(*Surface, Over, At(40, 25));
		TestEqual(TEXT("An item over an empty grid slot shows the accept mark"), Pixel(40, 25), Accept);
		FAcInventoryRetailSurfaceTestAccess::DragLeave(*Surface, Over, At(40, 25));
		TestEqual(TEXT("The mark goes as the drag leaves"), Pixel(40, 25), Empty);
	}

	// A drag of the axe onto the pack moves it there, as the native pack slot does.
	UDragDropOperation* Drag = Window.Drag(AxeIid);
	if (TestNotNull(TEXT("The axe starts a drag"), Drag))
	{
		TestTrue(TEXT("The side pack takes the drop"), FAcInventoryRetailSurfaceTestAccess::Drop(*Surface, Drag, At(145, 25)));
		FAcInventoryDomainTestAccess::Tick(*Window.Domain);
		TestTrue(TEXT("The domain submits the authoritative move"),
			Window.Sent.ContainsByPredicate([](const FAcInventoryOperationRequest& Request)
			{
				return Request.Action == AC_INVENTORY_ACTION_MOVE_EXACT && Request.SourceIid == static_cast<uint32>(AxeIid)
					&& Request.DestinationIid == static_cast<uint32>(PackIid);
			}));
	}

	UAcInventoryDragOperation* MainDrag = Cast<UAcInventoryPackDragOperation>(
		FAcInventoryRetailSurfaceTestAccess::DragFrom(*Surface, At(105, 25)));
	if (TestNotNull(TEXT("The main pack starts a pack drag"), MainDrag))
	{
		const TConstArrayView<int64> StagingSources = MainDrag->GetStagingSourceIids();
		TestTrue(TEXT("Housing or Salvage can stage its contents without the player being a drag item"),
			MainDrag->SourceIids.IsEmpty() && StagingSources.Num() == 1 && StagingSources[0] == PlayerIid);
		MainDrag->OnDragCancelled.Broadcast(MainDrag);
	}

	// A side pack drags as the native pack slot's drag does, and the next pack slot takes it.
	UDragDropOperation* PackDrag = FAcInventoryRetailSurfaceTestAccess::DragFrom(*Surface, At(145, 25));
	TestTrue(TEXT("A side pack starts the pack drag"), Cast<UAcInventoryPackDragOperation>(PackDrag) != nullptr);
	TestTrue(TEXT("The next side pack slot takes the pack"),
		PackDrag && FAcInventoryRetailSurfaceTestAccess::Drop(*Surface, PackDrag, At(145, 60)));

	// A press on the main pack whose release never comes back (the pointer left) does not hold the pointer.
	FAcInventoryRetailSurfaceTestAccess::PressAndLeave(*Surface, At(105, 25));

	// A click on the pack opens it; the main pack opens the backpack again.
	FAcInventoryRetailSurfaceTestAccess::Click(*Surface, At(145, 25));
	TestEqual(TEXT("A side pack's click opens it"), Inventory.GetSelectedContainerIid(), PackIid);
	FAcInventoryRetailSurfaceTestAccess::Click(*Surface, At(105, 25));
	TestEqual(TEXT("The main pack's click opens the backpack"), Inventory.GetSelectedContainerIid(), int64{0});

	// After a press abandoned off the window, retail's close button still takes a click and closes it.
	FAcInventoryRetailSurfaceTestAccess::PressAndLeave(*Surface, At(105, 25));
	FAcInventoryRetailSurfaceTestAccess::Click(*Surface, At(195, 5));
	TestFalse(TEXT("The close button closes the window"), Inventory.IsInventoryOpen());

	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, nullptr, nullptr);
	TestTrue(TEXT("The kit frame returns"), FAcInventoryWidgetTestAccess::FrameContent(Inventory)
		== FAcInventoryWidgetTestAccess::KitFrame(Inventory));
	TestTrue(TEXT("The native window resizes again"), FAcInventoryWidgetTestAccess::IsResizeOffered(Inventory));
	return true;
}

// #6113: entering Original View with the Inventory closed does not build retail's window on the switch frame; it does
// on the next frame, or as it opens if that comes first. Leaving restyles at once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryRetailWindowRestylesAfterSwitchTest,
	"Mattekar.UI.Inventory.OriginalView.ClosedEntryRestylesAfterSwitch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryRetailWindowRestylesAfterSwitchTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryRetailWindowTests;
	FSinkWindow Window{FHudLayoutTestViewport(UGameViewportClient::StaticClass(), EWorldType::Game)};
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 0)});
	AcCore::FUiLayoutDat Layout = MakeInventoryLayout();
	const TSharedRef<FRetailAppearance> Appearance = MakeShared<FRetailAppearance>();
	UWidget* const KitFrame = FAcInventoryWidgetTestAccess::KitFrame(Inventory);

	Inventory.SetInventoryOpen(false);
	FAcInventoryWidgetTestAccess::StageOriginalViewLayout(Inventory, &Layout, Appearance);
	FAcInventoryWidgetTestAccess::StageOriginalViewLayout(Inventory, &Layout, Appearance);
	TestTrue(TEXT("A closed window keeps its look through the view change"),
		!Appearance->LastWindow.IsValid() && FAcInventoryWidgetTestAccess::FrameContent(Inventory) == KitFrame);
	Inventory.SetInventoryOpen(true);
	UAcInventoryRetailSurface* Surface = FAcInventoryWidgetTestAccess::RetailSurface(Inventory);
	TestTrue(TEXT("It opens as retail's window"), Surface && Appearance->LastWindow.IsValid()
		&& FAcInventoryWidgetTestAccess::FrameContent(Inventory) == Surface);
	Window.Paint();
	const TSharedPtr<FAcRetailWindow> Retail = Appearance->LastWindow;
	TestEqual(TEXT("with its items drawn"), Retail ? Retail->GetCanvas().Pixels[25 * 200 + 5] : 0u, Icon);

	Inventory.SetInventoryOpen(false);
	FAcInventoryWidgetTestAccess::StageOriginalViewLayout(Inventory, nullptr, nullptr);
	// Leaving restyles at once: no retail window stays behind for pick-up routing or a hosted page's reopen.
	TestTrue(TEXT("Leaving the view with it closed takes the kit frame on the switch frame"),
		!Inventory.IsRetailWindowShown() && !Inventory.IsRetailWindowMode()
		&& FAcInventoryWidgetTestAccess::FrameContent(Inventory) == KitFrame);
	Inventory.SetInventoryOpen(true);
	TestTrue(TEXT("It opens in the kit frame"), FAcInventoryWidgetTestAccess::FrameContent(Inventory) == KitFrame);

	// Entering with it closed: retail's window is ready a frame after the switch, so the closed-window paper doll
	// prewarm (#6453) has its viewport before the first open.
	Inventory.SetInventoryOpen(false);
	FAcInventoryWidgetTestAccess::StageOriginalViewLayout(Inventory, &Layout, Appearance);
	TestTrue(TEXT("Not on the switch frame, though its mode is retail's already"),
		!Inventory.IsRetailWindowShown() && Inventory.IsRetailWindowMode());
	FAcInventoryWidgetTestAccess::AgePendingOriginalViewLayout(Inventory);
	FAcInventoryWidgetTestAccess::StageOriginalViewLayout(Inventory, &Layout, Appearance);
	TestTrue(TEXT("On the next, closed, so the paper doll can prewarm in it"), Inventory.IsRetailWindowShown());
	FAcInventoryWidgetTestAccess::StageOriginalViewLayout(Inventory, nullptr, nullptr);
	Inventory.SetInventoryOpen(true);
	FAcInventoryWidgetTestAccess::StageOriginalViewLayout(Inventory, &Layout, Appearance);
	TestTrue(TEXT("An open window restyles at once"), FAcInventoryWidgetTestAccess::FrameContent(Inventory) == Surface);
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, nullptr, nullptr);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryRetailControlClickTest,
	"Mattekar.UI.Inventory.OriginalView.ControlClickSelectsSingleItem",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryRetailControlClickTest::RunTest(const FString&)
{
	using namespace AcInventoryRetailWindowTests;
	AcCore::FUiLayoutDat Layout = MakeInventoryLayout();
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 0),
		MakeItem(HelmIid, TEXT("Helm"), PlayerIid, 1), MakeItem(GlovesIid, TEXT("Gloves"), PackIid, 0)});
	const TSharedRef<FRetailAppearance> Appearance = MakeShared<FRetailAppearance>();
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
	Window.Paint();
	UAcInventoryRetailSurface* Surface = FAcInventoryWidgetTestAccess::RetailSurface(Inventory);
	if (!TestNotNull(TEXT("The hosted Inventory is open"), Surface))
	{
		return false;
	}
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(Surface);
	const auto At = [Surface, Scale](int32 X, int32 Y)
	{
		return Surface->GetCachedGeometry().LocalToAbsolute(FVector2D(X + 0.5, Y + 0.5) / (Scale > 0.0f ? Scale : 1.0f));
	};
	const FModifierKeysState Control(false, false, true, false, false, false, false, false, false);
	const auto CheckSingleDrag = [this, Surface](const FVector2D& Point, int64 Iid)
	{
		const FAcInventoryRetailSlotTarget Picked = Surface->FindTargetAt(Point);
		TestEqual(TEXT("The target slot holds the expected item"), Picked.Iid, Iid);
		if (UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(
			FAcInventoryRetailSurfaceTestAccess::DragFrom(*Surface, Point)))
		{
			TestTrue(TEXT("The next drag carries just its source IID"), Drag->SourceIids == TArray<int64>{Iid});
			Drag->OnDragCancelled.Broadcast(Drag);
		}
		else
		{
			AddError(TEXT("The occupied grid slot did not start a drag"));
		}
	};

	Inventory.SelectItemFromInput(AxeIid, true, false);
	FAcInventoryRetailSurfaceTestAccess::Click(*Surface, At(40, 25), EKeys::LeftMouseButton, Control);
	TestEqual(TEXT("Ctrl-click replaces the picked main pack item"), Inventory.GetSelectedItemIid(), HelmIid);
	// The reported drag followed an ordinary click on the same item.
	FAcInventoryRetailSurfaceTestAccess::Click(*Surface, At(40, 25));
	CheckSingleDrag(At(40, 25), HelmIid);

	FAcInventoryRetailSurfaceTestAccess::Click(*Surface, At(145, 25));
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
	FAcInventoryRetailSurfaceTestAccess::Click(*Surface, At(5, 25), EKeys::LeftMouseButton, Control);
	TestEqual(TEXT("Ctrl-click picks the item in the open side pack"), Inventory.GetSelectedItemIid(), GlovesIid);
	CheckSingleDrag(At(5, 25), GlovesIid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryRetailBlocksWorldTest,
	"Mattekar.UI.Inventory.OriginalView.BlocksWorldPointer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryRetailBlocksWorldTest::RunTest(const FString&)
{
	// #7098: the world's hover and press (UAcHudPanel::IsPointerOverHud) never take a point on retail's Inventory.
	using namespace AcInventoryRetailWindowTests;
	AcCore::FUiLayoutDat Layout = MakeInventoryLayout();
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	// The main pack's second slot, where the Ctrl-click test finds its item.
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(HelmIid, TEXT("Helm"), PlayerIid, 0),
		MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 1)});
	const TSharedRef<FRetailAppearance> Appearance = MakeShared<FRetailAppearance>();
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
	Window.Paint();
	UAcInventoryRetailSurface* Surface = FAcInventoryWidgetTestAccess::RetailSurface(Inventory);
	if (!TestNotNull(TEXT("The hosted Inventory is open"), Surface))
	{
		return false;
	}
	// The game viewport's layer sits in a window, as the blockers require of a shown surface.
	FAcUiSlateTestHost SlateHost(Window.Viewport.Layer, FVector2D(1920.0, 1080.0));
	FSlateWindowElementList DrawElements(SlateHost.Window);
	SlateHost.Window->PaintWindow(0.0, 0.0f, DrawElements, FWidgetStyle(), true);
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(Surface);
	const FVector2D ItemCell = Surface->GetCachedGeometry().LocalToAbsolute(
		FVector2D(40.5, 25.5) / (Scale > 0.0f ? Scale : 1.0f));
	TestEqual(TEXT("The point is on the Axe's slot"), Surface->FindTargetAt(ItemCell).Iid, AxeIid);
	const auto SurfaceBlocks = [&ItemCell, Surface]()
	{
		TArray<UWidget*> Blockers;
		UAcHudPanel::FindPointerBlockersAt(ItemCell, Blockers);
		return Blockers.Contains(Surface);
	};
	TestTrue(TEXT("The Inventory's item slot holds the pointer from the world"), SurfaceBlocks());
	TestTrue(TEXT("The world sees UI under the item slot"), UAcHudPanel::IsPointerOverHud(ItemCell));
	// Original View's retail UI host takes the surface out of its frame when the Inventory closes and back when it
	// opens: the new Slate widget holds the pointer too.
	UPanelWidget* SurfaceFrame = Surface->GetParent();
	if (TestNotNull(TEXT("The surface sits in a frame"), SurfaceFrame))
	{
		Surface->RemoveFromParent();
		DrawElements.ResetElementList();
		SlateHost.Window->PaintWindow(0.0, 0.0f, DrawElements, FWidgetStyle(), true);
		TestFalse(TEXT("A surface out of its window lets the pointer go"), SurfaceBlocks());
		SurfaceFrame->AddChild(Surface);
		DrawElements.ResetElementList();
		SlateHost.Window->PaintWindow(0.0, 0.0f, DrawElements, FWidgetStyle(), true);
		TestTrue(TEXT("Taken back into its frame, the surface holds the pointer again"), SurfaceBlocks());
	}
	Surface->Bind(Inventory, nullptr);
	TestFalse(TEXT("A surface without a window lets the pointer go"), SurfaceBlocks());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryRetailGridTakeTest,
	"Mattekar.UI.Inventory.OriginalView.ExactGridTake",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryRetailGridTakeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryRetailWindowTests;
	AcCore::FUiLayoutDat Layout = MakeInventoryLayout();
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 0),
		MakeItem(GlovesIid, TEXT("Gloves"), PackIid, 0)});
	const TSharedRef<FRetailAppearance> Appearance = MakeShared<FRetailAppearance>();
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
	Window.Paint();
	UAcInventoryRetailSurface* Surface = FAcInventoryWidgetTestAccess::RetailSurface(Inventory);
	if (!TestNotNull(TEXT("The hosted Inventory is open"), Surface))
	{
		return false;
	}
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(Surface);
	const auto At = [Surface, Scale](int32 X, int32 Y)
	{
		return Surface->GetCachedGeometry().LocalToAbsolute(FVector2D(X + 0.5, Y + 0.5) / (Scale > 0.0f ? Scale : 1.0f));
	};

	TestTrue(TEXT("The hosted side-pack slot handles a double-click"),
		FAcInventoryRetailSurfaceTestAccess::DoubleClick(*Surface, At(145, 25)));
	TestEqual(TEXT("Double-click opens the carried pack"), Inventory.GetSelectedContainerIid(), PackIid);
	TestTrue(TEXT("Opening the carried pack does not send an item Use"), Window.Sent.IsEmpty());
	TestTrue(TEXT("Opening the carried pack produces no notice"), Window.Line().IsEmpty());
	FAcInventoryRetailSurfaceTestAccess::Click(*Surface, At(105, 25));
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);

	constexpr int64 GroundIid = 0x80000240;
	UDragDropOperation* GroundItem = FAcInventoryWidgetTestAccess::WorldDrag(Inventory, GroundIid, 0x01);
	if (!TestNotNull(TEXT("A loose item starts a world drag"), GroundItem))
	{
		return false;
	}
	const auto VerifyTake = [&Window, this](int32 PreviousCount, uint32 Action, uint32 Source, uint32 Destination,
		uint32 Ordinal, const TCHAR* What)
	{
		if (TestEqual(TEXT("The drop sends one request"), Window.Sent.Num(), PreviousCount + 1))
		{
			const FAcInventoryOperationRequest& Request = Window.Sent.Last();
			TestTrue(What, Request.Action == Action && Request.SourceIid == Source &&
				Request.DestinationIid == Destination && Request.OrdinalOrWieldLocation == Ordinal);
			FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Request, AC_INVENTORY_OPERATION_SUCCEEDED));
		}
	};
	const int32 RequestsBeforeBackpack = Window.Sent.Num();
	TestTrue(TEXT("The occupied backpack slot handles a world drag"),
		FAcInventoryRetailSurfaceTestAccess::Drop(*Surface, GroundItem, At(25, 25)));
	VerifyTake(RequestsBeforeBackpack, AC_INVENTORY_ACTION_SPLIT_FROM_WORLD, GroundIid, PlayerIid, 0,
		TEXT("The right half still sends the occupied slot's exact ordinal"));
	FAcInventoryRetailSurfaceTestAccess::Click(*Surface, At(145, 25));
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
	TestEqual(TEXT("The open side pack shows the gloves"), Surface->FindTargetAt(At(5, 25)).Iid, GlovesIid);
	const int32 RequestsBeforeSidePack = Window.Sent.Num();
	TestTrue(TEXT("The occupied side-pack slot handles a world drag"),
		FAcInventoryRetailSurfaceTestAccess::Drop(*Surface, GroundItem, At(5, 25)));
	VerifyTake(RequestsBeforeSidePack, AC_INVENTORY_ACTION_SPLIT_FROM_WORLD, GroundIid, PackIid, 0,
		TEXT("The occupied slot's parent owns the destination"));
	TestEqual(TEXT("A ground single still sends one"), Window.Sent.Last().Quantity, 1u);

	constexpr int64 GroundStackIid = 0x80000243;
	FAcUiInventoryItem GroundStack = MakeItem(GroundStackIid, TEXT("Arrows"), 0, 0, 7);
	GroundStack.MaxStackSize = 250;
	const FVector2D EmptySidePackCell = At(40, 25);
	TestEqual(TEXT("The next side-pack cell is empty"), Surface->FindTargetAt(EmptySidePackCell).Iid, 0ll);
	UDragDropOperation* GroundStackDrag = FAcInventoryWidgetTestAccess::WorldDrag(Inventory, GroundStack);
	if (!TestNotNull(TEXT("A loose stack starts a world drag"), GroundStackDrag))
	{
		return false;
	}
	const int32 RequestsBeforeWhole = Window.Sent.Num();
	TestTrue(TEXT("The empty side-pack cell handles a whole stack"),
		FAcInventoryRetailSurfaceTestAccess::Drop(*Surface, GroundStackDrag, EmptySidePackCell));
	VerifyTake(RequestsBeforeWhole, AC_INVENTORY_ACTION_SPLIT_FROM_WORLD, GroundStackIid, PackIid, 1,
		TEXT("The whole stack goes to the next side-pack cell"));
	TestEqual(TEXT("The default drag carries the whole ground stack"), Window.Sent.Last().Quantity, 7u);

	Window.Domain->SetStackSplit(GroundStackIid, 3);
	const int32 RequestsBeforeSelected = Window.Sent.Num();
	TestTrue(TEXT("The empty side-pack cell handles a selected partial stack"),
		FAcInventoryRetailSurfaceTestAccess::Drop(*Surface, GroundStackDrag, EmptySidePackCell));
	VerifyTake(RequestsBeforeSelected, AC_INVENTORY_ACTION_SPLIT_FROM_WORLD, GroundStackIid, PackIid, 1,
		TEXT("The partial pickup goes to the same side-pack cell"));
	TestEqual(TEXT("The drag carries exactly the selected three"), Window.Sent.Last().Quantity, 3u);
	Window.Domain->ClearStackSplit();
	FAcInventoryRetailSurfaceTestAccess::Click(*Surface, At(105, 25));
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);

	constexpr int64 ChestIid = 0x80000241;
	constexpr int64 LootIid = 0x80000242;
	FAcUiExternalContainer Chest;
	Chest.bActive = Chest.bValid = Chest.bComplete = true;
	Chest.RootIid = ChestIid;
	Chest.Generation = 1;
	Chest.SessionGeneration = 1;
	Window.Model().ReplaceExternalSnapshot(Chest, {MakeItem(LootIid, TEXT("Loot"), ChestIid, 0)});
	UAcExternalInventoryDragOperation* Loot = NewObject<UAcExternalInventoryDragOperation>();
	Loot->SourceIid = LootIid;
	Loot->SourceRootIid = ChestIid;
	Loot->SourceSessionGeneration = 1;
	const int32 RequestsBeforeLoot = Window.Sent.Num();
	TestTrue(TEXT("The same slot takes an item from a current external container"),
		FAcInventoryRetailSurfaceTestAccess::Drop(*Surface, Loot, At(5, 25)));
	VerifyTake(RequestsBeforeLoot, AC_INVENTORY_ACTION_TAKE_EXACT, LootIid, PlayerIid, 0,
		TEXT("An external-container item has the same exact destination"));
	FAcUiInventoryItem Stack = MakeItem(LootIid, TEXT("Pyreal"), ChestIid, 0, 5000);
	Stack.MaxStackSize = 25000;
	Window.Model().ReplaceExternalSnapshot(Chest, {Stack});
	Window.Domain->SetStackSplit(LootIid, 7);
	const int32 RequestsBeforePartial = Window.Sent.Num();
	TestTrue(TEXT("The same item place handles the selected partial external stack"),
		FAcInventoryRetailSurfaceTestAccess::Drop(*Surface, Loot, At(5, 25)));
	VerifyTake(RequestsBeforePartial, AC_INVENTORY_ACTION_SPLIT_FROM_WORLD, LootIid, PlayerIid, 0,
		TEXT("A partial external drag preserves its exact destination"));
	TestEqual(TEXT("The drag carries seven, not the whole five thousand"), Window.Sent.Last().Quantity, 7u);
	FAcUiInventoryItem Unchanged;
	TestTrue(TEXT("Sending the split does not predict an external count change"),
		Window.Model().FindExternalItem(LootIid, Unchanged) && Unchanged.StackSize == 5000);
	TestTrue(TEXT("Ordinary pickup remains whole with seven still selected"), Window.Domain->TakeItemPreferred(LootIid));
	TestEqual(TEXT("Pickup does not use the drag split"), Window.Sent.Last().Quantity, 0u);
	TestEqual(TEXT("Pickup retains the preferred-take action"), Window.Sent.Last().Action,
		static_cast<uint32>(AC_INVENTORY_ACTION_TAKE_PREFERRED));
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));
	Window.Domain->ClearStackSplit();
	const int32 RequestsAfterLoot = Window.Sent.Num();
	Loot->SourceSessionGeneration = 0;
	TestTrue(TEXT("The slot consumes a stale drag without submitting it"),
		FAcInventoryRetailSurfaceTestAccess::Drop(*Surface, Loot, At(5, 25)));
	TestEqual(TEXT("A stale drag sends no take"), Window.Sent.Num(), RequestsAfterLoot);

	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0, 1), MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 0),
		MakeItem(GlovesIid, TEXT("Gloves"), PackIid, 0)});
	FAcInventoryRetailSurfaceTestAccess::Click(*Surface, At(145, 25));
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
	TestTrue(TEXT("The clicked slot is in the full side pack while the backpack has room"),
		Surface->FindTargetAt(At(5, 25)).Iid == GlovesIid &&
		Window.Model().GetFirstFreeOrdinal(PackIid, false) == INDEX_NONE &&
		Window.Model().GetFirstFreeOrdinal(PlayerIid, false) >= 0);
	Loot->SourceSessionGeneration = 1;
	TestTrue(TEXT("The full pack consumes the drop before Slate can bubble it to the window"),
		FAcInventoryRetailSurfaceTestAccess::Drop(*Surface, Loot, At(5, 25)));
	TestEqual(TEXT("Dropping on the full pack sends no take"), Window.Sent.Num(), RequestsAfterLoot);
	Window.Domain->SetStackSplit(LootIid, 7);
	TestTrue(TEXT("The full pack icon handles a partial external drop"),
		FAcInventoryRetailSurfaceTestAccess::Drop(*Surface, Loot, At(145, 25)));
	VerifyTake(RequestsAfterLoot, AC_INVENTORY_ACTION_SPLIT_FROM_WORLD, LootIid, PackIid, 0,
		TEXT("A partial drop reaches the planner to merge or refuse in the full destination"));
	TestEqual(TEXT("The full-pack request preserves the selected quantity"), Window.Sent.Last().Quantity, 7u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryRetailWornStackSplitTest,
	"Mattekar.UI.Inventory.OriginalView.WornStackSplitsIntoEmptyCell",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryRetailWornStackSplitTest::RunTest(const FString&)
{
	using namespace AcInventoryRetailWindowTests;
	AcCore::FUiLayoutDat Layout = MakeInventoryLayout();
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	constexpr int64 AmmoIid = 0x80000406;
	FAcUiInventoryItem Ammo = MakeItem(AmmoIid, TEXT("Arrow"), PlayerIid, 0, 7);
	Ammo.bWielded = true;
	Publish(Window.Model(), {MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 0), Ammo});
	const TSharedRef<FRetailAppearance> Appearance = MakeShared<FRetailAppearance>();
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
	Window.Paint();
	UAcInventoryRetailSurface* Surface = FAcInventoryWidgetTestAccess::RetailSurface(Inventory);
	if (!TestNotNull(TEXT("The hosted Inventory is open"), Surface))
	{
		return false;
	}
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(Surface);
	const FVector2D EmptyCell = Surface->GetCachedGeometry().LocalToAbsolute(
		FVector2D(40.5, 25.5) / (Scale > 0.0f ? Scale : 1.0f));
	const FAcInventoryRetailSlotTarget Target = Surface->FindTargetAt(EmptyCell);
	if (!TestTrue(TEXT("The destination is an explicit empty grid cell"),
		Target.Kind == FAcInventoryRetailSlotTarget::EKind::Grid && Target.Iid == 0))
	{
		return false;
	}
	Window.Domain->SetStackSplit(AmmoIid, 3);
	UAcInventoryDragOperation* Drag = NewObject<UAcInventoryDragOperation>(&Inventory);
	Drag->PrimaryIid = AmmoIid;
	Drag->SourceIids = {AmmoIid};
	TestTrue(TEXT("The grid consumes the worn ammo drop"),
		FAcInventoryRetailSurfaceTestAccess::Drop(*Surface, Drag, EmptyCell));
	if (TestEqual(TEXT("The drop sends one request"), Window.Sent.Num(), 1))
	{
		const FAcInventoryOperationRequest& Request = Window.Sent[0];
		TestTrue(TEXT("The empty cell takes three arrows from the equipped stack"),
			Request.Action == AC_INVENTORY_ACTION_SPLIT && Request.SourceIid == AmmoIid &&
			Request.DestinationIid == PlayerIid && Request.OrdinalOrWieldLocation == 1u && Request.Quantity == 3u);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryRetailGridDropBeforeTest,
	"Mattekar.UI.Inventory.OriginalView.GridDropGoesBeforeTheCell",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #7029: a carried item dropped on an occupied grid cell goes before the cell's item whichever half of the cell is under
// the pointer, as stock's does (the Remastered grid's trailing half inserts after).
bool FAcInventoryRetailGridDropBeforeTest::RunTest(const FString&)
{
	using namespace AcInventoryRetailWindowTests;
	AcCore::FUiLayoutDat Layout = MakeInventoryLayout();
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	const TArray<FAcUiInventoryItem> Items = {MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 0),
		MakeItem(HelmIid, TEXT("Helm"), PlayerIid, 1), MakeItem(GlovesIid, TEXT("Gloves"), PlayerIid, 2)};
	Publish(Window.Model(), Items);
	const TSharedRef<FRetailAppearance> Appearance = MakeShared<FRetailAppearance>();
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
	Window.Paint();
	UAcInventoryRetailSurface* Surface = FAcInventoryWidgetTestAccess::RetailSurface(Inventory);
	if (!TestNotNull(TEXT("The hosted Inventory is open"), Surface))
	{
		return false;
	}
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(Surface);
	const auto At = [Surface, Scale](int32 X, int32 Y)
	{
		return Surface->GetCachedGeometry().LocalToAbsolute(FVector2D(X + 0.5, Y + 0.5) / (Scale > 0.0f ? Scale : 1.0f));
	};
	// The second cell's first and last pixel (the test grid is two columns wide).
	int32 First = INDEX_NONE;
	int32 Last = INDEX_NONE;
	for (int32 X = 0; X < 200; ++X)
	{
		if (Surface->FindTargetAt(At(X, 25)).Iid == HelmIid)
		{
			First = First == INDEX_NONE ? X : First;
			Last = X;
		}
	}
	if (!TestTrue(TEXT("The helm's cell is on the grid"), First != INDEX_NONE && Last - First > 16))
	{
		return false;
	}
	TArray<FAcInventoryOperationRequest> Requests;
	for (const int32 X : {First + 1, Last - 1})
	{
		Publish(Window.Model(), Items);
		FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
		Window.Paint();
		UAcInventoryDragOperation* Drag = NewObject<UAcInventoryDragOperation>(&Inventory);
		Drag->PrimaryIid = GlovesIid;
		Drag->SourceIids = {GlovesIid};
		const int32 Before = Window.Sent.Num();
		TestTrue(TEXT("The occupied cell takes the drop"), FAcInventoryRetailSurfaceTestAccess::Drop(*Surface, Drag, At(X, 25)));
		if (TestEqual(TEXT("The drop sends one request"), Window.Sent.Num(), Before + 1))
		{
			Requests.Add(Window.Sent.Last());
			FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));
		}
	}
	if (Requests.Num() == 2)
	{
		TestTrue(TEXT("Both halves send the same move"), Requests[0].Action == Requests[1].Action &&
			Requests[0].SourceIid == Requests[1].SourceIid && Requests[0].DestinationIid == Requests[1].DestinationIid &&
			Requests[0].OrdinalOrWieldLocation == Requests[1].OrdinalOrWieldLocation);
		TestTrue(TEXT("The gloves go to the helm's ordinal in the backpack, before it"),
			Requests[1].SourceIid == GlovesIid && Requests[1].DestinationIid == PlayerIid &&
			Requests[1].OrdinalOrWieldLocation == 1u);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryRetailGroundStackMergeTest,
	"Mattekar.UI.Inventory.OriginalView.GroundStackMergesIntoTarget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryRetailGroundStackMergeTest::RunTest(const FString&)
{
	using namespace AcInventoryRetailWindowTests;
	AcCore::FUiLayoutDat Layout = MakeInventoryLayout();
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	constexpr uint32 ArrowClass = 31717;
	constexpr int64 GroundIid = 0x80000240;
	FAcUiInventoryItem First = MakeItem(AxeIid, TEXT("Arrows"), PlayerIid, 0, 50);
	First.Wcid = ArrowClass;
	First.MaxStackSize = 250;
	FAcUiInventoryItem Target = MakeItem(GlovesIid, TEXT("Arrows"), PlayerIid, 1, 243);
	Target.Wcid = ArrowClass;
	Target.MaxStackSize = First.MaxStackSize;
	Publish(Window.Model(), {First, Target});
	const TSharedRef<FRetailAppearance> Appearance = MakeShared<FRetailAppearance>();
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
	Window.Paint();
	UAcInventoryRetailSurface* Surface = FAcInventoryWidgetTestAccess::RetailSurface(Inventory);
	if (!TestNotNull(TEXT("The hosted Inventory is open"), Surface))
	{
		return false;
	}
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(Surface);
	const FVector2D TargetPoint = Surface->GetCachedGeometry().LocalToAbsolute(
		FVector2D(40.5, 25.5) / (Scale > 0.0f ? Scale : 1.0f));
	FAcUiInventoryItem Ground = MakeItem(GroundIid, TEXT("Arrows"), 0, 0, 7);
	Ground.Wcid = ArrowClass;
	Ground.MaxStackSize = First.MaxStackSize;
	UDragDropOperation* Drag = FAcInventoryWidgetTestAccess::WorldDrag(Inventory, Ground);
	if (!TestNotNull(TEXT("The ground stack starts a drag"), Drag))
	{
		return false;
	}
	TestTrue(TEXT("The target is the second compatible stack"),
		Surface->FindTargetAt(TargetPoint).Iid == Target.Iid);
	TestTrue(TEXT("The target cell consumes the world drop"),
		FAcInventoryRetailSurfaceTestAccess::Drop(*Surface, Drag, TargetPoint));
	if (TestEqual(TEXT("The drop sends one request"), Window.Sent.Num(), 1))
	{
		const FAcInventoryOperationRequest& Request = Window.Sent[0];
		TestTrue(TEXT("The drop merges all seven into the exact targeted stack"),
			Request.Action == AC_INVENTORY_ACTION_MERGE && Request.SourceIid == GroundIid &&
			Request.TargetIid == Target.Iid && Request.Quantity == 7u);
		TestEqual(TEXT("The retail bridge request identifies a loose ground source"), Request.Flags,
			static_cast<uint32>(AC_INVENTORY_REQUEST_MERGE_FROM_GROUND));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryRetailBackpackDropTest,
	"Mattekar.UI.Inventory.OriginalView.BackpackIconInsertsOrMerges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryRetailBackpackDropTest::RunTest(const FString&)
{
	using namespace AcInventoryRetailWindowTests;
	AcCore::FUiLayoutDat Layout = MakeInventoryLayout();
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	const FAcUiInventoryItem Bag = MakePack(PackIid, TEXT("Pack"), 0);
	Publish(Window.Model(), {Bag, MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 0),
		MakeItem(GlovesIid, TEXT("Gloves"), PackIid, 0)});
	const TSharedRef<FRetailAppearance> Appearance = MakeShared<FRetailAppearance>();
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
	Window.Paint();
	UAcInventoryRetailSurface* Surface = FAcInventoryWidgetTestAccess::RetailSurface(Inventory);
	if (!TestNotNull(TEXT("The hosted Inventory is open"), Surface))
	{
		return false;
	}
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(Surface);
	const auto At = [Surface, Scale](int32 X, int32 Y)
	{
		return Surface->GetCachedGeometry().LocalToAbsolute(FVector2D(X + 0.5, Y + 0.5) / (Scale > 0.0f ? Scale : 1.0f));
	};
	FAcInventoryRetailSurfaceTestAccess::Click(*Surface, At(145, 25));
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
	const auto DropOnBackpack = [this, Surface, &At]()
	{
		UDragDropOperation* Drag = FAcInventoryRetailSurfaceTestAccess::DragFrom(*Surface, At(5, 25));
		if (TestNotNull(TEXT("The side-pack item starts a drag"), Drag))
		{
			TestTrue(TEXT("The Backpack icon consumes the drop"),
				FAcInventoryRetailSurfaceTestAccess::Drop(*Surface, Drag, At(105, 25)));
			Drag->OnDrop.Broadcast(Drag);
		}
	};
	DropOnBackpack();
	if (TestEqual(TEXT("The unique item sends one request"), Window.Sent.Num(), 1))
	{
		const FAcInventoryOperationRequest& Request = Window.Sent[0];
		TestTrue(TEXT("The unique item goes before the item already at ordinal zero"),
			Request.Action == AC_INVENTORY_ACTION_MOVE_EXACT && Request.SourceIid == GlovesIid &&
			Request.DestinationIid == PlayerIid && Request.OrdinalOrWieldLocation == 0u);
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Request, AC_INVENTORY_OPERATION_SUCCEEDED));
	}

	FAcUiInventoryItem Incoming = MakeItem(GlovesIid, TEXT("Arrow"), PackIid, 0, 2);
	Incoming.Wcid = 300;
	FAcUiInventoryItem TooSmall = MakeItem(AxeIid, TEXT("Arrow"), PlayerIid, 0, 99);
	TooSmall.Wcid = Incoming.Wcid;
	FAcUiInventoryItem Fits = MakeItem(HelmIid, TEXT("Arrow"), PlayerIid, 1, 20);
	Fits.Wcid = Incoming.Wcid;
	Publish(Window.Model(), {Bag, Incoming, TooSmall, Fits});
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
	DropOnBackpack();
	if (TestEqual(TEXT("The second drop also sends exactly one request"), Window.Sent.Num(), 2))
	{
		const FAcInventoryOperationRequest& Request = Window.Sent[1];
		TestTrue(TEXT("The whole stack merges with the first stack that can absorb it"),
			Request.Action == AC_INVENTORY_ACTION_MERGE && Request.SourceIid == GlovesIid &&
			Request.TargetIid == HelmIid && Request.Quantity == 2u);
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Request, AC_INVENTORY_OPERATION_SUCCEEDED));
	}

	FAcUiInventoryItem Ammo = MakeItem(GlovesIid, TEXT("Arrow"), PlayerIid, 0, 25);
	Ammo.bWielded = true;
	Publish(Window.Model(), {Bag, MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 0), Ammo});
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
	UAcInventoryDragOperation* WornDrag = NewObject<UAcInventoryDragOperation>(&Inventory);
	WornDrag->PrimaryIid = Ammo.Iid;
	WornDrag->SourceIids = {Ammo.Iid};
	TestTrue(TEXT("The Backpack icon handles the full worn stack"),
		FAcInventoryRetailSurfaceTestAccess::Drop(*Surface, WornDrag, At(105, 25)));
	if (TestEqual(TEXT("The worn stack sends one additional request"), Window.Sent.Num(), 3))
	{
		const FAcInventoryOperationRequest& Request = Window.Sent[2];
		TestTrue(TEXT("The full worn stack moves into the Backpack's first slot"),
			Request.Action == AC_INVENTORY_ACTION_MOVE_EXACT && Request.SourceIid == Ammo.Iid &&
			Request.DestinationIid == PlayerIid && Request.OrdinalOrWieldLocation == 0u);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryRetailSidePackMergeTest,
	"Mattekar.UI.Inventory.OriginalView.SidePackIconMergesWholeStack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryRetailSidePackMergeTest::RunTest(const FString&)
{
	using namespace AcInventoryRetailWindowTests;
	AcCore::FUiLayoutDat Layout = MakeInventoryLayout();
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	constexpr int64 SourcePackIid = 0x80000408;
	FAcUiInventoryItem Source = MakeItem(GlovesIid, TEXT("Arrow"), SourcePackIid, 0, 3);
	FAcUiInventoryItem Target = MakeItem(AxeIid, TEXT("Arrow"), PackIid, 0, 247);
	Source.Wcid = Target.Wcid = 31717;
	Source.MaxStackSize = Target.MaxStackSize = 250;
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Target sack"), 0, 1),
		MakePack(SourcePackIid, TEXT("Source sack"), 1), Source, Target});
	const TSharedRef<FRetailAppearance> Appearance = MakeShared<FRetailAppearance>();
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
	Window.Paint();
	UAcInventoryRetailSurface* Surface = FAcInventoryWidgetTestAccess::RetailSurface(Inventory);
	if (!TestNotNull(TEXT("The hosted Inventory is open"), Surface))
	{
		return false;
	}
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(Surface);
	const FVector2D Point = Surface->GetCachedGeometry().LocalToAbsolute(
		FVector2D(145.5, 25.5) / (Scale > 0.0f ? Scale : 1.0f));
	TestEqual(TEXT("The target is the first side-pack icon"), Surface->FindTargetAt(Point).Iid, PackIid);
	TestEqual(TEXT("The target sack has no empty cell"), Window.Model().GetFirstFreeOrdinal(PackIid, false), INDEX_NONE);
	UAcInventoryDragOperation* Drag = NewObject<UAcInventoryDragOperation>(&Inventory);
	Drag->PrimaryIid = Source.Iid;
	Drag->SourceIids = {Source.Iid};
	TestTrue(TEXT("The target sack consumes the drop"), FAcInventoryRetailSurfaceTestAccess::Drop(*Surface, Drag, Point));
	if (TestEqual(TEXT("The drop sends one request"), Window.Sent.Num(), 1))
	{
		const FAcInventoryOperationRequest& Request = Window.Sent[0];
		TestTrue(TEXT("The drop sends one merge into the target sack's existing stack"),
			Request.Action == AC_INVENTORY_ACTION_MERGE && Request.SourceIid == Source.Iid &&
			Request.TargetIid == Target.Iid && Request.Quantity == 3u);
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Request, AC_INVENTORY_OPERATION_SUCCEEDED));
	}

	// #10294: the split is what joins from the icon, but stock's grid puts a stack in the empty cell it is dropped on.
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Target sack"), 0), MakePack(SourcePackIid, TEXT("Source sack"), 1),
		Source, Target});
	Inventory.SelectContainer(PackIid);
	TestTrue(TEXT("An empty cell takes the drop"), Inventory.DropOnEmptyCell(Drag));
	if (TestEqual(TEXT("The cell's drop sends one request"), Window.Sent.Num(), 2))
	{
		TestTrue(TEXT("The stack goes in the cell and joins nothing"),
			Window.Sent[1].Action == AC_INVENTORY_ACTION_MOVE_EXACT && Window.Sent[1].SourceIid == Source.Iid &&
			Window.Sent[1].DestinationIid == PackIid);
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[1], AC_INVENTORY_OPERATION_SUCCEEDED));
	}
	Window.Domain->SetStackSplit(Source.Iid, 2);
	TestTrue(TEXT("The icon takes the split"), FAcInventoryRetailSurfaceTestAccess::Drop(*Surface, Drag, Point));
	if (TestEqual(TEXT("The split sends one request"), Window.Sent.Num(), 3))
	{
		TestTrue(TEXT("The split's two join the stack"), Window.Sent[2].Action == AC_INVENTORY_ACTION_MERGE &&
			Window.Sent[2].TargetIid == Target.Iid && Window.Sent[2].Quantity == 2u);
	}
	return true;
}

// #6801 3.5.2: stock puts one item dropped on a side-pack icon in that pack's first slot, carried or worn, ahead of
// what the pack holds; a full pack takes nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryRetailSidePackInsertTest,
	"Mattekar.UI.Inventory.OriginalView.SidePackIconInsertsFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryRetailSidePackInsertTest::RunTest(const FString&)
{
	using namespace AcInventoryRetailWindowTests;
	AcCore::FUiLayoutDat Layout = MakeInventoryLayout();
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	FAcUiInventoryItem Helm = MakeItem(HelmIid, TEXT("Helm"), PlayerIid, 0);
	Helm.bWielded = true;
	Helm.ValidWieldLocations = Helm.CurrentWieldLocation = AcPaperDollPortrait::HeadRegion;
	const TArray<FAcUiInventoryItem> Items = {MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 0),
		MakeItem(GlovesIid, TEXT("Gloves"), PackIid, 0), Helm};
	const TSharedRef<FRetailAppearance> Appearance = MakeShared<FRetailAppearance>();
	UAcInventoryRetailSurface* Surface = nullptr;
	const auto Show = [&](int32 Capacity)
	{
		TArray<FAcUiInventoryItem> Shown = Items;
		Shown.Add(MakePack(PackIid, TEXT("Pack"), 0, Capacity));
		Publish(Window.Model(), Shown);
		FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, Appearance);
		Window.Paint();
		Surface = FAcInventoryWidgetTestAccess::RetailSurface(Inventory);
	};
	Show(24);
	if (!TestNotNull(TEXT("The hosted Inventory is open"), Surface))
	{
		return false;
	}
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(Surface);
	const FVector2D PackIcon = Surface->GetCachedGeometry().LocalToAbsolute(
		FVector2D(145.5, 25.5) / (Scale > 0.0f ? Scale : 1.0f));
	TestEqual(TEXT("The target is the first side-pack icon"), Surface->FindTargetAt(PackIcon).Iid, PackIid);
	const auto DropOnPack = [&](int64 Iid)
	{
		UAcInventoryDragOperation* Drag = NewObject<UAcInventoryDragOperation>(&Inventory);
		Drag->PrimaryIid = Iid;
		Drag->SourceIids = {Iid};
		TestTrue(TEXT("The side-pack icon consumes the drop"), FAcInventoryRetailSurfaceTestAccess::Drop(*Surface, Drag, PackIcon));
	};
	const auto SentFirstSlotMove = [&](int32 Index, int64 Iid)
	{
		return Window.Sent.IsValidIndex(Index) && Window.Sent[Index].Action == AC_INVENTORY_ACTION_MOVE_EXACT &&
			Window.Sent[Index].SourceIid == static_cast<uint32>(Iid) &&
			Window.Sent[Index].DestinationIid == static_cast<uint32>(PackIid) && Window.Sent[Index].OrdinalOrWieldLocation == 0u;
	};

	DropOnPack(AxeIid);
	TestEqual(TEXT("The carried item sends one request"), Window.Sent.Num(), 1);
	TestTrue(TEXT("The carried item goes ahead of the gloves in the pack's first slot"), SentFirstSlotMove(0, AxeIid));
	if (Window.Sent.Num() == 1)
	{
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
	}

	Show(24);
	DropOnPack(HelmIid);
	TestEqual(TEXT("The worn item sends one more request"), Window.Sent.Num(), 2);
	TestTrue(TEXT("The worn item leaves the doll for the pack's first slot"), SentFirstSlotMove(1, HelmIid));
	if (Window.Sent.Num() == 2)
	{
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[1], AC_INVENTORY_OPERATION_SUCCEEDED));
	}

	Show(1);
	DropOnPack(AxeIid);
	TestEqual(TEXT("A full pack sends nothing"), Window.Sent.Num(), 2);
	return true;
}

// #5403: a retail Inventory slot's tooltip (UIElement_UIItem::UpdateTooltip): a single item shows its name, a stack
// "N <plural>" in retail's standard template. A stack the pointer rests on is asked about (after a quantity prompt's
// stack, before the selection's) until the client names its plural, which its tooltip then shows.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryRetailSlotTooltipTest,
	"Mattekar.UI.Inventory.OriginalView.RetailSlotTooltips",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryRetailSlotTooltipTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryRetailWindowTests;
	constexpr int64 PyrealsIid = 0x80000406;
	constexpr uint32 PromptStackIid = 0x80000407u;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcWorldTooltipDomain* WorldTooltip = NewObject<UAcWorldTooltipDomain>();
	FAcInventoryDomainTestAccess::ConnectWorldTooltip(*Window.Domain, WorldTooltip);
	ON_SCOPE_EXIT { FAcInventoryDomainTestAccess::ConnectWorldTooltip(*Window.Domain, nullptr); };
	WorldTooltip->TickNameQuery(7u, 10u, nullptr, nullptr, 0u, 1.0);
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 0),
		MakeItem(PyrealsIid, TEXT("Pyreal"), PlayerIid, 1, 5)});
	// The descriptor regions the layout preview needs, and an appearance with retail art.
	AcCore::FUiLayoutDat Layout = MakeInventoryLayout();
	const TSharedRef<FRetailAppearance> Appearance = MakeShared<FRetailAppearance>();
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(*Window.Inventory, &Layout, Appearance);
	Window.Paint();
	UAcInventoryRetailSurface* Surface = FAcInventoryWidgetTestAccess::RetailSurface(*Window.Inventory);
	const TSharedPtr<FAcRetailWindow> Retail = Appearance->LastWindow;
	if (!TestTrue(TEXT("The retail Inventory shows"), Surface && Retail.IsValid()))
	{
		return false;
	}
	const auto TooltipAt = [&Retail](const FIntPoint& Pixel)
	{
		Retail->MovePointer(Pixel);
		FAcRetailTooltip Tooltip;
		return Retail->FindPointerTooltip(Tooltip) ? Tooltip : FAcRetailTooltip();
	};
	TestEqual(TEXT("A single item shows its name"), TooltipAt(FIntPoint(5, 25)).Text, FString(TEXT("Axe")));
	TestEqual(TEXT("A side pack shows its name"), TooltipAt(FIntPoint(145, 25)).Text, FString(TEXT("Pack")));
	TestTrue(TEXT("An empty place shows none"), TooltipAt(FIntPoint(145, 60)).Text.IsEmpty());
	TestEqual(TEXT("Before the client names the stack, its count and its name"), TooltipAt(FIntPoint(40, 25)).Text,
		FString(TEXT("5 Pyreal")));

	// The pointer rests on the stack: the name query asks about it, after a quantity prompt's stack.
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(Surface);
	const auto At = [Surface, Scale](int32 X, int32 Y)
	{
		return Surface->GetCachedGeometry().LocalToAbsolute(FVector2D(X + 0.5, Y + 0.5) / (Scale > 0.0f ? Scale : 1.0f));
	};
	TestEqual(TEXT("Nothing to ask about yet"), WorldTooltip->FindBackgroundNameIid(1.0), 0u);
	FAcInventoryRetailSurfaceTestAccess::Move(*Surface, At(40, 25));
	TestEqual(TEXT("The hovered stack is asked about"), WorldTooltip->FindBackgroundNameIid(1.0),
		static_cast<uint32>(PyrealsIid));
	FAcInventoryRetailSurfaceTestAccess::Move(*Surface, At(5, 25));
	TestEqual(TEXT("A single item is not"), WorldTooltip->FindBackgroundNameIid(1.0), 0u);
	FAcInventoryRetailSurfaceTestAccess::Move(*Surface, At(40, 25));
	WorldTooltip->WantStackName(PromptStackIid);
	TestEqual(TEXT("A quantity prompt's stack still comes first"), WorldTooltip->FindBackgroundNameIid(1.0),
		PromptStackIid);
	WorldTooltip->WantStackName(0u);

	// The client names it: the tooltip reads the plural.
	FAcWorldNameAckState Ack;
	Ack.BridgeEpoch = 7u;
	Ack.RequestSeq = 1u;
	Ack.Iid = static_cast<uint32>(PyrealsIid);
	Ack.Result = AC_WORLD_NAME_NAMED;
	Ack.Name = TEXT("Pyreals");
	Ack.StackSize = 5u;
	Ack.MaxStackSize = 25000u;
	FAcWorldNameQuery& Query = WorldTooltip->GetNameQueryForTesting();
	Query.NoteRequested(Ack.Iid, 1u, 1.0);
	if (!TestTrue(TEXT("The client names the stack"), Query.ObserveAck(Ack, 1.1)))
	{
		return false;
	}
	TestEqual(TEXT("then asks about it no more"), WorldTooltip->FindBackgroundNameIid(1.2), 0u);
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(*Window.Inventory, &Layout, Appearance);
	const FAcRetailTooltip Stack = TooltipAt(FIntPoint(40, 25));
	TestEqual(TEXT("A stack shows its count and plural"), Stack.Text, FString(TEXT("5 Pyreals")));
	TestTrue(TEXT("in retail's standard template"), Stack.TemplateLayoutId == AcCore::UiTooltipLayoutId &&
		Stack.TemplateElementId == AcCore::UiTooltipRootId);
	FAcInventoryRetailSurfaceTestAccess::Leave(*Surface, At(300, 300));
	Query.ObserveStackSignal(11u);
	TestEqual(TEXT("Left, a stale stack is not asked about for its tooltip"), WorldTooltip->FindBackgroundNameIid(1.3), 0u);
	// Torn down while the pointer rests on the stack: the stack is not asked about after it.
	FAcInventoryRetailSurfaceTestAccess::Move(*Surface, At(40, 25));
	TestEqual(TEXT("Hovered again, the unnamed stack is asked about"), WorldTooltip->FindBackgroundNameIid(1.4),
		static_cast<uint32>(PyrealsIid));
	// Taken down to one under the still pointer, it is asked about no more; a stack again, it is.
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 0),
		MakeItem(PyrealsIid, TEXT("Pyreal"), PlayerIid, 1, 1)});
	FAcInventoryDomainTestAccess::TickHoveredStack(*Window.Domain);
	TestEqual(TEXT("A single one left is not asked about"), WorldTooltip->FindBackgroundNameIid(1.4), 0u);
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 0),
		MakeItem(PyrealsIid, TEXT("Pyreal"), PlayerIid, 1, 5)});
	FAcInventoryDomainTestAccess::TickHoveredStack(*Window.Domain);
	TestEqual(TEXT("A stack again is"), WorldTooltip->FindBackgroundNameIid(1.4), static_cast<uint32>(PyrealsIid));
	FAcInventoryRetailSurfaceTestAccess::Destruct(*Surface);
	TestEqual(TEXT("Torn down, it is asked about no more"), WorldTooltip->FindBackgroundNameIid(1.4), 0u);
	return true;
}

#endif
