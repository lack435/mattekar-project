#include "AcInventoryRetailSurface.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcCore/AcUiPanel.h"
#include "AcCursorLeasedDragOperation.h"
#include "AcHudPanel.h"
#include "AcInventoryDomain.h"
#include "AcInventoryPackDragOperation.h"
#include "AcInventoryRetailLayout.h"
#include "AcInventoryWidget.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcPaperDollPortraitDomain.h"
#include "AcRetailPointerPixel.h"
#include "AcTargetedUseDomain.h"
#include "AcTooltipWidget.h"
#include "AcUiModel.h"
#include "Blueprint/DragDropOperation.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"
#include "Styling/SlateBrush.h"
#include "ac_bridge_protocol.h"

// A grid cell's width in window pixels (the slot layout's 32 x 32 item slot).
static constexpr int32 GAcRetailGridCell = 32;
// A slot's drag-accept states (the item slot layout's DragAccept_Normal, _Accept, _Reject, _DropIn).
static constexpr uint32 GAcRetailDragNone = 0x1000003Fu;
static constexpr uint32 GAcRetailDragAccept = 0x10000040u;
static constexpr uint32 GAcRetailDragReject = 0x10000041u;
static constexpr uint32 GAcRetailDragDropIn = 0x10000046u;

static UAcTargetedUseDomain* FindTargetedUse(const UAcInventoryWidget* Owner)
{
	const UAcInventoryDomain* Domain = Owner ? Owner->GetInventoryDomain() : nullptr;
	return Domain ? Domain->GetTargetedUse() : nullptr;
}

/**
 * What a target mode picks at Target (HandleTargetedUseLeftClick): a slot's item, and the paper doll's figure the player
 * (gmPaperDollUI); 0 for nothing.
 */
static int64 FindTargetModePick(const UAcInventoryWidget& Owner, const FAcInventoryRetailSlotTarget& Target)
{
	if (Target.Kind != FAcInventoryRetailSlotTarget::EKind::DollFigure)
	{
		return Target.Iid;
	}
	const UAcUiInventoryModel* Model = Owner.GetBoundModel();
	return Target.DollRegion != 0u && Model ? static_cast<int64>(Model->GetPlayerIid()) : 0;
}

void UAcInventoryRetailSurface::Bind(UAcInventoryWidget& InOwner, TSharedPtr<IAcOriginalViewRetailWindow> InWindow)
{
	if (InWindow != Window)
	{
		Tooltip.ClearTemplates(*this);
	}
	Owner = &InOwner;
	Window = MoveTemp(InWindow);
	SlotItems.Reset();
	Pressed = FAcInventoryRetailSlotTarget();
	Marked = FAcInventoryRetailSlotTarget();
	Ghosted = FAcInventoryRetailSlotTarget();
	DollDragOverlay.Reset();
	bDollDragMarkVisible = false;
	NoteHovered(0);
	SyncBlocking();
}

void UAcInventoryRetailSurface::SyncBlocking()
{
	// The blocker check itself skips a surface that is collapsed, hidden or detached from its window.
	const bool bShown = Window.IsValid();
	if (bShown == bBlocking)
	{
		return;
	}
	bBlocking = bShown;
	if (bShown)
	{
		UAcHudPanel::RegisterRetailPointerBlocker(this);
	}
	else
	{
		UAcHudPanel::UnregisterRetailPointerBlocker(this);
	}
}

TSharedRef<SWidget> UAcInventoryRetailSurface::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RetailCanvas"));
		WidgetTree->RootWidget = Canvas;
		WindowImage = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("RetailWindowImage"));
		WindowImage->SetVisibility(ESlateVisibility::HitTestInvisible);
		if (UCanvasPanelSlot* ImageSlot = Canvas->AddChildToCanvas(WindowImage))
		{
			ImageSlot->SetAutoSize(true);
		}
		// The title bar drags the window (the panel's drag handle); it draws nothing of its own.
		TitleHandle = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("RetailTitleHandle"));
		TitleHandle->SetBrushColor(FLinearColor::Transparent);
		Canvas->AddChildToCanvas(TitleHandle);
	}
	return Super::RebuildWidget();
}

UWidget* UAcInventoryRetailSurface::GetTitleHandle() const
{
	return TitleHandle;
}

void UAcInventoryRetailSurface::Present()
{
	if (!Window || !WindowImage || !TitleHandle)
	{
		return;
	}
	const FSlateBrush& Brush = Window->GetBrush();
	WindowImage->SetBrush(Brush);
	// One texel per screen pixel, whatever the viewport's UI scale.
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(this);
	const float Units = Scale > 0.0f ? 1.0f / Scale : 1.0f;
	PresentedSize = Brush.ImageSize * Units;
	WindowImage->SetDesiredSizeOverride(PresentedSize);
	FIntRect Title;
	if (UCanvasPanelSlot* HandleSlot = Cast<UCanvasPanelSlot>(TitleHandle->Slot))
	{
		if (Window->FindElementRect(AcInventoryRetail::TitleText, Title))
		{
			HandleSlot->SetPosition(FVector2D(Title.Min) * Units);
			HandleSlot->SetSize(FVector2D(Title.Size()) * Units);
		}
		else
		{
			HandleSlot->SetSize(FVector2D::ZeroVector);
		}
	}
}

FIntPoint UAcInventoryRetailSurface::ToWindowPixel(const FVector2D& ScreenPosition) const
{
	const FVector2D Local = GetCachedGeometry().AbsoluteToLocal(ScreenPosition);
	return AcRetailPointer::ToWindowPixel(Local, UWidgetLayoutLibrary::GetViewportScale(this));
}

bool UAcInventoryRetailSurface::IsInWindow(const FIntPoint& Pixel) const
{
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(this);
	return Window && Pixel.X >= 0 && Pixel.Y >= 0 && Pixel.X < FMath::RoundToInt32(PresentedSize.X * Scale)
		&& Pixel.Y < FMath::RoundToInt32(PresentedSize.Y * Scale);
}

FAcInventoryRetailSlotTarget UAcInventoryRetailSurface::FindTargetAt(const FVector2D& ScreenPosition) const
{
	namespace Retail = AcInventoryRetail;
	FAcInventoryRetailSlotTarget Target;
	const FIntPoint Pixel = ToWindowPixel(ScreenPosition);
	uint32 ListId = 0;
	int32 Index = INDEX_NONE;
	if (!IsInWindow(Pixel))
	{
		return Target;
	}
	if (!Window->FindItemSlotAt(Pixel, ListId, Index))
	{
		FIntRect Button{};
		if (Window->FindElementRect(Retail::DollButton, Button) && Button.Contains(Pixel))
		{
			Target.Kind = FAcInventoryRetailSlotTarget::EKind::DollFigure;
			if (Owner && Owner->OriginalViewAppearance)
			{
				Target.DollRegion = Owner->OriginalViewAppearance->FindPaperDollRegion(Pixel - Button.Min);
			}
			if (const UAcPaperDollPortraitDomain* Source = DollSource.Get(); Source && Owner)
			{
				Target.Iid = Source->PickRetailWornItem(*Owner, Target.DollRegion);
			}
		}
		return Target;
	}
	Target.ListId = ListId;
	Target.Index = Index;
	if (ListId == Retail::GridList)
	{
		Target.Kind = FAcInventoryRetailSlotTarget::EKind::Grid;
	}
	else if (ListId == Retail::MainPackList)
	{
		Target.Kind = FAcInventoryRetailSlotTarget::EKind::MainPack;
	}
	else if (ListId == Retail::SidePackList)
	{
		Target.Kind = FAcInventoryRetailSlotTarget::EKind::SidePack;
	}
	else if ((Target.DollIndex = Retail::FindDollIndex(ListId)) != INDEX_NONE)
	{
		Target.Kind = FAcInventoryRetailSlotTarget::EKind::Doll;
	}
	if (const TArray<int64>* Iids = SlotItems.Find(ListId); Iids && Iids->IsValidIndex(Index))
	{
		Target.Iid = (*Iids)[Index];
	}
	return Target;
}

bool UAcInventoryRetailSurface::IsStoragePack(int64 PackIid) const
{
	FAcUiInventoryItem Pack;
	return Owner && Owner->FindOwnedItem(PackIid, Pack) && (Pack.ItemCapacity > 0 || Pack.ContainerCapacity > 0);
}

void UAcInventoryRetailSurface::NoteHovered(int64 Iid)
{
	if (Iid == HoveredIid)
	{
		return;
	}
	// Target mode's cursor reads the slot under the pointer, as over the Remastered Inventory's slots.
	UAcTargetedUseDomain* TargetedUse = FindTargetedUse(Owner);
	if (Owner && HoveredIid != 0)
	{
		Owner->NoteItemHovered(HoveredIid, false);
		if (TargetedUse)
		{
			TargetedUse->NoteSlotHovered(HoveredIid, false);
		}
	}
	HoveredIid = Iid;
	// A stack's tooltip shows its plural, which the name query is asked for.
	if (UAcInventoryDomain* Domain = Owner ? Owner->GetInventoryDomain() : nullptr)
	{
		Domain->NoteRetailSlotHovered(Iid);
	}
	if (TargetedUse && Iid != 0)
	{
		TargetedUse->NoteSlotHovered(Iid, true);
	}
	if (Owner && Iid != 0)
	{
		Owner->NoteItemHovered(Iid, true);
	}
	// Retail's own tooltip names the slot's item where the window's art has its template; Mattekar's rich tooltip stands
	// in only for a window without it.
	if (!Owner || Iid == 0 || HasRetailTooltips())
	{
		UAcTooltipWidget::ApplyRich(this, FAcUiRichTooltipProvider());
		return;
	}
	UAcTooltipWidget::ApplyRich(this, FAcUiRichTooltipProvider::CreateWeakLambda(this, [this, Iid]()
	{
		return Owner ? Owner->BuildItemTooltip(Iid, UAcTooltipWidget::IsFullDetailHeld()) : FAcUiRichTooltipContent();
	}));
}

void UAcInventoryRetailSurface::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	// A held arrow or track repeats.
	if (Window)
	{
		const double Now = FPlatformTime::Seconds();
		Window->UpdatePointer(Now);
		Present();
		Tooltip.UpdateFromWindow(*this, Window.Get(), Now);
	}
}

void UAcInventoryRetailSurface::NativeConstruct()
{
	Super::NativeConstruct();
	// #7098: Original View's retail UI host takes the surface into its tree again each time the Inventory opens, and
	// NativeDestruct let go of the blocker when it left the old one.
	SyncBlocking();
}

void UAcInventoryRetailSurface::NativeDestruct()
{
	Tooltip.Reset(*this);
	if (bBlocking)
	{
		bBlocking = false;
		UAcHudPanel::UnregisterRetailPointerBlocker(this);
	}
	if (HoveredIid != 0)
	{
		// The slot it hovered goes with it: its stack is asked about no longer.
		HoveredIid = 0;
		if (UAcInventoryDomain* Domain = Owner ? Owner->GetInventoryDomain() : nullptr)
		{
			Domain->NoteRetailSlotHovered(0);
		}
	}
	Super::NativeDestruct();
}

bool UAcInventoryRetailSurface::HasRetailTooltips()
{
	return Window && Tooltip.FindTemplate(*Window, AcCore::UiTooltipLayoutId, AcCore::UiTooltipRootId);
}

void UAcInventoryRetailSurface::SetDollFigure(UTextureRenderTarget2D* Figure, const FIntRect& Viewport,
	UAcPaperDollPortraitDomain* Source)
{
	DollSource = Source;
	if (!Figure && !DollFigure)
	{
		return;
	}
	if (DollFigure != Figure)
	{
		DollFigure = Figure;
		DollBrush.SetResourceObject(Figure);
		DollBrush.DrawAs = ESlateBrushDrawType::Image;
	}
	DollViewport = Viewport;
	Invalidate(EInvalidateWidgetReason::Paint);
}

int32 UAcInventoryRetailSurface::NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
	const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId,
	const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	int32 Layer = Super::NativePaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle,
		bParentEnabled);
	if (!DollFigure && !bDollDragMarkVisible)
	{
		return Tooltip.Paint(*this, AllottedGeometry, OutDrawElements, Layer);
	}
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(this);
	const float Units = Scale > 0.0f ? 1.0f / Scale : 1.0f;
	if (DollFigure)
	{
		// The resolved figure supplies only its premultiplied coverage, over the window's current equipment and art.
		const FVector2D Size = FVector2D(DollViewport.Size()) * Units;
		const FSlateLayoutTransform Place(FVector2D(DollViewport.Min) * Units);
		FSlateDrawElement::MakeBox(OutDrawElements, ++Layer, AllottedGeometry.ToPaintGeometry(Size, Place), &DollBrush,
			ESlateDrawEffect::PreMultipliedAlpha | ESlateDrawEffect::NoGamma);
	}
	if (bDollDragMarkVisible && DollDragOverlay)
	{
		const FVector2D Size = FVector2D(DollDragMarkRect.Size()) * Units;
		const FSlateLayoutTransform Place(FVector2D(DollDragMarkRect.Min) * Units);
		FSlateDrawElement::MakeBox(OutDrawElements, ++Layer, AllottedGeometry.ToPaintGeometry(Size, Place),
			&DollDragOverlay->GetBrush(), ESlateDrawEffect::None);
	}
	return Tooltip.Paint(*this, AllottedGeometry, OutDrawElements, Layer);
}

FReply UAcInventoryRetailSurface::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	using EKind = FAcInventoryRetailSlotTarget::EKind;
	const FVector2D Screen = InMouseEvent.GetScreenSpacePosition();
	const FAcInventoryRetailSlotTarget Target = FindTargetAt(Screen);
	// A press puts the tooltip away until the pointer next moves.
	Tooltip.Reset(*this);
	if (!Owner || !Window)
	{
		return FReply::Unhandled();
	}
	// A target mode (re/wire/ui-target-modes.md): a left press on an item, or on the doll's figure, picks it and selects
	// nothing; a right press leaves the mode and opens no menu. Any other press leaves it once released (the
	// domain's press watcher), after doing what it does.
	if (UAcTargetedUseDomain* TargetedUse = FindTargetedUse(Owner); TargetedUse && TargetedUse->IsArmed())
	{
		if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
		{
			TargetedUse->Cancel();
			return FReply::Handled();
		}
		if (const int64 Picked = FindTargetModePick(*Owner, Target);
			Picked != 0 && InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			TargetedUse->Acquire(Picked);
			return FReply::Handled();
		}
	}
	if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		// Every item slot examines what it holds, and the figure what it picks (#6643). The main pack holds the player,
		// whom the selection then frames there; the player is no inventory item, so the window's own selection clears.
		if (Target.Iid != 0)
		{
			Owner->SelectItem(Target.Kind == EKind::MainPack ? 0 : Target.Iid);
			if (UAcUiModel* Model = Owner->GetUiModel())
			{
				// The examine command also selects the item for the gameplay toolbar.
				Model->Examine(Target.Iid);
			}
			Present();
			return FReply::Handled();
		}
		// A region of the figure with nothing worn there picks the player.
		if (const UAcPaperDollPortraitDomain* Source = DollSource.Get();
			Source && Target.Kind == EKind::DollFigure && Target.DollRegion != 0u)
		{
			Source->SelectRetailPlayer(*Owner, true);
			Present();
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}
	if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}
	Window->MovePointer(ToWindowPixel(Screen));
	const uint32 Captured = Window->PressPointer(FPlatformTime::Seconds());
	Pressed = Target;
	// Retail acts on the press: an item is selected (its frame shows at once), a pack opens. A pack is selected too:
	// the main pack's object is the player (#6643).
	if (Target.Iid != 0)
	{
		bool bSelectForGameplay = false;
		switch (Target.Kind)
		{
		case EKind::MainPack:
			Owner->SelectContainer(0);
			bSelectForGameplay = true;
			break;
		case EKind::SidePack:
			// A pack that holds nothing (a focus) is not a pack to open.
			if (IsStoragePack(Target.Iid))
			{
				Owner->SelectContainer(Target.Iid);
			}
			else
			{
				Owner->SelectItem(Target.Iid);
			}
			bSelectForGameplay = true;
			break;
		case EKind::Doll:
		case EKind::DollFigure:
			Owner->SelectItem(Target.Iid);
			bSelectForGameplay = true;
			break;
		default:
		{
			const bool bControlDown = InMouseEvent.IsControlDown();
			const bool bShiftDown = InMouseEvent.IsShiftDown();
			if (bControlDown && !bShiftDown)
			{
				// Stock Ctrl-click selects one item. Drop any bulk selection before a later drag.
				Owner->SetSelectionMode(false);
			}
			Owner->SelectItemFromInput(Target.Iid, bControlDown && bShiftDown, bShiftDown);
			bSelectForGameplay = !bShiftDown;
			break;
		}
		}
		if (bSelectForGameplay)
		{
			// The toolbar and item-shortcut keys follow the native gameplay selection, including worn items.
			UWorld* World = GetWorld();
			UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
			if (UAcBridgeInput* Input = Bridge ? Bridge->GetInputSource() : nullptr;
				Input && Input->UsesNativeGameplayInput())
			{
				Input->SendObjectCommand(AC_USE_VERB_SELECT, static_cast<uint32>(Target.Iid));
			}
		}
	}
	else if (Target.Kind == EKind::DollFigure && Target.DollRegion != 0u)
	{
		if (const UAcPaperDollPortraitDomain* Source = DollSource.Get())
		{
			Source->SelectRetailPlayer(*Owner, false);
		}
	}
	Present();
	if (Target.Iid != 0 && (Target.Kind == EKind::Grid || Target.Kind == EKind::Doll ||
		Target.Kind == EKind::MainPack || Target.Kind == EKind::SidePack || Target.Kind == EKind::DollFigure))
	{
		return FReply::Handled().DetectDrag(TakeWidget(), EKeys::LeftMouseButton);
	}
	if (Target.Kind != EKind::None)
	{
		return FReply::Handled();
	}
	// A retail button (an arrow, the track, the thumb, close, Slots) keeps the pointer until the release.
	return Captured != 0 ? FReply::Handled().CaptureMouse(TakeWidget()) : FReply::Unhandled();
}

FReply UAcInventoryRetailSurface::NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton || !Owner || !Window)
	{
		return FReply::Unhandled();
	}
	Window->MovePointer(ToWindowPixel(InMouseEvent.GetScreenSpacePosition()));
	const uint32 Clicked = Window->ReleasePointer();
	Pressed = FAcInventoryRetailSlotTarget();
	Present();
	FReply Reply = FReply::Handled().ReleaseMouseCapture();
	if (Clicked == AcInventoryRetail::CloseButton)
	{
		Owner->RequestWindowClose();
	}
	else if (Clicked == AcInventoryRetail::SlotsButton)
	{
		Owner->ToggleRetailDollSlots();
	}
	return Reply;
}

FReply UAcInventoryRetailSurface::NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry,
	const FPointerEvent& InMouseEvent)
{
	using EKind = FAcInventoryRetailSlotTarget::EKind;
	const FAcInventoryRetailSlotTarget Target = FindTargetAt(InMouseEvent.GetScreenSpacePosition());
	if (!Owner || InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}
	// The second click of a double-click on a target just picked belongs to the pick, not a Use of it.
	if (const UAcTargetedUseDomain* TargetedUse = FindTargetedUse(Owner); TargetedUse &&
		(TargetedUse->IsArmed() || TargetedUse->ShouldSwallowDoubleClick(FindTargetModePick(*Owner, Target))))
	{
		return FReply::Handled();
	}
	if (Target.Kind == EKind::DollFigure)
	{
		if (Target.Iid != 0)
		{
			Owner->SelectItem(Target.Iid);
			Owner->ExecuteItemAction(Target.Iid, EAcInventoryItemAction::Details);
		}
		else if (const UAcPaperDollPortraitDomain* Source = DollSource.Get(); Source && Target.DollRegion != 0u)
		{
			Source->SelectRetailPlayer(*Owner, true);
		}
		return FReply::Handled();
	}
	if (Target.Kind == EKind::None)
	{
		// Window buttons and scrollbar controls take a normal second press.
		return NativeOnMouseButtonDown(InGeometry, InMouseEvent);
	}
	if (Target.Iid == 0 || Target.Kind == EKind::MainPack)
	{
		return FReply::Unhandled();
	}
	if (Target.Kind == EKind::SidePack && IsStoragePack(Target.Iid))
	{
		// The first press already opened the carried pack.
		return FReply::Handled();
	}
	Owner->UseItemFromDoubleClick(Target.Iid);
	return FReply::Handled();
}

FReply UAcInventoryRetailSurface::NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	const FVector2D Screen = InMouseEvent.GetScreenSpacePosition();
	if (Window)
	{
		Window->MovePointer(ToWindowPixel(Screen));
		Present();
		// A held button keeps the tooltip away (no tooltip starts while a press holds the pointer).
		if (InMouseEvent.GetPressedButtons().IsEmpty())
		{
			Tooltip.TrackPointer(*this, Screen, FPlatformTime::Seconds());
		}
	}
	const FAcInventoryRetailSlotTarget Target = FindTargetAt(Screen);
	NoteHovered(Target.Kind == FAcInventoryRetailSlotTarget::EKind::MainPack ? 0 : Target.Iid);
	return Super::NativeOnMouseMove(InGeometry, InMouseEvent);
}

FReply UAcInventoryRetailSurface::NativeOnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	// A notch forward scrolls the list under the pointer a line toward its top.
	const float Delta = InMouseEvent.GetWheelDelta();
	if (Window && Delta != 0.0f)
	{
		const FIntPoint Pixel = ToWindowPixel(InMouseEvent.GetScreenSpacePosition());
		Window->MovePointer(Pixel);
		if (Window->WheelPointer(Delta > 0.0f ? 1 : -1))
		{
			Present();
			NativeOnMouseMove(InGeometry, InMouseEvent);
			return FReply::Handled();
		}
		// The item grid owns the wheel even when its scroll position has reached a limit.
		FIntRect Grid{};
		if (Window->FindElementRect(AcInventoryRetail::GridList, Grid) && Grid.Contains(Pixel))
		{
			return FReply::Handled();
		}
	}
	return Super::NativeOnMouseWheel(InGeometry, InMouseEvent);
}

void UAcInventoryRetailSurface::NativeOnMouseLeave(const FPointerEvent& InMouseEvent)
{
	if (Window && !HasMouseCapture())
	{
		// Without Slate's capture the release will not come here: a press in progress (on a slot that did not
		// start a drag) ends now, off its element, so it clicks nothing.
		CancelPointer();
	}
	NoteHovered(0);
	Tooltip.Reset(*this);
	Super::NativeOnMouseLeave(InMouseEvent);
}

void UAcInventoryRetailSurface::NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	CancelPointer();
	Super::NativeOnMouseCaptureLost(CaptureLostEvent);
}

void UAcInventoryRetailSurface::CancelPointer()
{
	if (Window)
	{
		Window->LeavePointer();
		Window->ReleasePointer();
		Pressed = FAcInventoryRetailSlotTarget();
		Present();
	}
}

void UAcInventoryRetailSurface::NativeOnDragDetected(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent,
	UDragDropOperation*& OutOperation)
{
	using EKind = FAcInventoryRetailSlotTarget::EKind;
	OutOperation = nullptr;
	Tooltip.Reset(*this);
	FAcUiInventoryItem Item;
	if (Owner && Pressed.Iid != 0 && (Pressed.Kind == EKind::MainPack || Pressed.Kind == EKind::SidePack))
	{
		OutOperation = Owner->BeginPackDrag(Pressed.Iid);
	}
	else if (Owner && Pressed.Iid != 0 && Owner->FindOwnedItem(Pressed.Iid, Item))
	{
		OutOperation = Owner->CreateOwnedDrag(*this, Item, GAcRetailGridCell);
	}
	if (OutOperation && Window)
	{
		if (UAcCursorLeasedDragOperation* Drag = Cast<UAcCursorLeasedDragOperation>(OutOperation))
		{
			Drag->StartRetailDrag(GetWorld(), InMouseEvent.GetScreenSpacePosition());
		}
		// The slot the drag left shows ghosted until the drag ends.
		if (Pressed.Kind != EKind::DollFigure)
		{
			Ghosted = Pressed;
			Window->SetItemSlotGhosted(Ghosted.ListId, Ghosted.Index, true);
		}
		OutOperation->OnDrop.AddUniqueDynamic(this, &UAcInventoryRetailSurface::HandleDragEnded);
		OutOperation->OnDragCancelled.AddUniqueDynamic(this, &UAcInventoryRetailSurface::HandleDragEnded);
		Window->ReleasePointer();
		Present();
	}
	Pressed = FAcInventoryRetailSlotTarget();
}

void UAcInventoryRetailSurface::HandleDragEnded(UDragDropOperation* Operation)
{
	MarkDragTarget(FAcInventoryRetailSlotTarget(), nullptr);
	if (Window && Ghosted.Kind != FAcInventoryRetailSlotTarget::EKind::None)
	{
		Window->SetItemSlotGhosted(Ghosted.ListId, Ghosted.Index, false);
		Present();
	}
	Ghosted = FAcInventoryRetailSlotTarget();
}

uint32 UAcInventoryRetailSurface::DragStateFor(const FAcInventoryRetailSlotTarget& Target,
	const UDragDropOperation& Operation) const
{
	using EKind = FAcInventoryRetailSlotTarget::EKind;
	const UAcUiInventoryModel* Model = Owner ? Owner->GetBoundModel() : nullptr;
	if (!Owner || !Model)
	{
		return GAcRetailDragNone;
	}
	const bool bPack = Cast<UAcInventoryPackDragOperation>(&Operation) != nullptr || Owner->IsPackDrag(&Operation);
	// Whether a container has room for one more item.
	const auto HasRoom = [&](int64 Container, int32 Capacity)
	{
		int32 Held = 0;
		for (const FAcUiInventoryItem& Child : Model->GetChildren(Container))
		{
			Held += !Child.bContainerSlot && !Child.bWielded ? 1 : 0;
		}
		return Capacity > 0 && Held < Capacity;
	};
	switch (Target.Kind)
	{
	case EKind::Grid:
		return bPack ? GAcRetailDragReject : GAcRetailDragAccept;
	case EKind::MainPack:
	{
		if (bPack)
		{
			return GAcRetailDragAccept;
		}
		const UAcInventoryWidget::FItemDrop Drop = Owner->PlanRetailPackIconDrop(&Operation, Target.Iid);
		const bool bCanMerge = Drop.Kind == EAcInventoryItemDrop::Merge || Drop.Waiting == EAcInventoryItemDrop::Merge;
		return bCanMerge || HasRoom(Model->GetPlayerIid(), Model->GetItemCapacity())
			? GAcRetailDragDropIn : GAcRetailDragReject;
	}
	case EKind::SidePack:
	{
		FAcUiInventoryItem Pack;
		if (bPack)
		{
			return GAcRetailDragAccept;
		}
		if (Target.Iid == 0 || !Owner->FindOwnedItem(Target.Iid, Pack))
		{
			return GAcRetailDragReject;
		}
		const UAcInventoryWidget::FItemDrop Drop = Owner->PlanRetailPackIconDrop(&Operation, Pack.Iid);
		const bool bCanMerge = Drop.Kind == EAcInventoryItemDrop::Merge || Drop.Waiting == EAcInventoryItemDrop::Merge;
		return HasRoom(Pack.Iid, Pack.ItemCapacity) || (Pack.ItemCapacity > 0 && bCanMerge)
			? GAcRetailDragDropIn : GAcRetailDragReject;
	}
	case EKind::Doll:
	{
		FAcUiInventoryItem Item;
		return Owner->IsOneOwnedItem(&Operation, Item) && Owner->IsDollSlotLegal(Item, Target.DollIndex)
			? GAcRetailDragAccept : GAcRetailDragReject;
	}
	case EKind::DollFigure:
		switch (Owner->DollFigureDropVerdict(&Operation))
		{
		case EAcUiItemSlotDrop::Accept: return GAcRetailDragAccept;
		case EAcUiItemSlotDrop::Reject: return GAcRetailDragReject;
		default: return GAcRetailDragNone;
		}
	default:
		return GAcRetailDragNone;
	}
}

void UAcInventoryRetailSurface::MarkDragTarget(const FAcInventoryRetailSlotTarget& Target, const UDragDropOperation* Operation)
{
	using EKind = FAcInventoryRetailSlotTarget::EKind;
	// Retail decides the mark once, as the drag enters a slot, and clears it as the drag leaves.
	if (!Window || (Target.Kind == Marked.Kind && Target.ListId == Marked.ListId && Target.Index == Marked.Index))
	{
		return;
	}
	if (Marked.Kind == EKind::DollFigure)
	{
		SetDollDragMark(GAcRetailDragNone);
	}
	else if (Marked.Kind != EKind::None)
	{
		Window->SetItemSlotDragState(Marked.ListId, Marked.Index, GAcRetailDragNone);
	}
	Marked = Target;
	if (Target.Kind == EKind::DollFigure && Operation)
	{
		SetDollDragMark(DragStateFor(Target, *Operation));
	}
	else if (Target.Kind != EKind::None && Operation)
	{
		Window->SetItemSlotDragState(Target.ListId, Target.Index, DragStateFor(Target, *Operation));
	}
	Present();
}

void UAcInventoryRetailSurface::SetDollDragMark(uint32 State)
{
	using AcInventoryRetail::DollDragMark;
	bDollDragMarkVisible = false;
	if (Window && Owner && Owner->OriginalViewAppearance && State != GAcRetailDragNone)
	{
		if (!DollDragOverlay)
		{
			DollDragOverlay = Owner->OriginalViewAppearance->CreatePaperDollDragMark();
		}
		if (DollDragOverlay)
		{
			// Read the authored placement, then keep the mark out of the figure's background copy.
			Window->SetVisible(DollDragMark, true);
			bDollDragMarkVisible = Window->FindElementRect(DollDragMark, DollDragMarkRect);
			Window->SetVisible(DollDragMark, false);
			DollDragOverlay->SetState(DollDragMark, State);
			DollDragOverlay->GetBrush();
		}
	}
	Invalidate(EInvalidateWidgetReason::Paint);
}

bool UAcInventoryRetailSurface::NativeOnDragOver(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
	UDragDropOperation* InOperation)
{
	const FAcInventoryRetailSlotTarget Target = FindTargetAt(InDragDropEvent.GetScreenSpacePosition());
	MarkDragTarget(Target, InOperation);
	return Target.Kind != FAcInventoryRetailSlotTarget::EKind::None;
}

void UAcInventoryRetailSurface::NativeOnDragLeave(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	MarkDragTarget(FAcInventoryRetailSlotTarget(), nullptr);
	Super::NativeOnDragLeave(InDragDropEvent, InOperation);
}

bool UAcInventoryRetailSurface::NativeOnDrop(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
	UDragDropOperation* InOperation)
{
	const FAcInventoryRetailSlotTarget Target = FindTargetAt(InDragDropEvent.GetScreenSpacePosition());
	MarkDragTarget(FAcInventoryRetailSlotTarget(), nullptr);
	if (!Owner || !InOperation)
	{
		return false;
	}
	switch (Target.Kind)
	{
	case FAcInventoryRetailSlotTarget::EKind::Grid:
		return Target.Iid != 0 ? Owner->DropOntoRetailItem(InOperation, Target.Iid)
			: Owner->DropOnEmptyCell(InOperation);
	case FAcInventoryRetailSlotTarget::EKind::MainPack:
		return Target.Iid != 0 && Owner->DropOnRetailPackIcon(Target.Iid, true, InOperation);
	case FAcInventoryRetailSlotTarget::EKind::SidePack:
		return Target.Iid != 0 ? Owner->DropOnRetailPackIcon(Target.Iid, IsStoragePack(Target.Iid), InOperation)
			: Owner->DropOnEmptyPackSlot(InOperation);
	case FAcInventoryRetailSlotTarget::EKind::Doll:
		return Owner->DropOnDollSlot(Target.DollIndex, InOperation);
	case FAcInventoryRetailSlotTarget::EKind::DollFigure:
		return Owner->DropOnDollFigure(InOperation);
	default:
		return false;
	}
}
