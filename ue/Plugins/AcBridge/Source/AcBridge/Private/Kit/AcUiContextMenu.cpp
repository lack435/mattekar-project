#include "Kit/AcUiContextMenu.h"

#include "AcBridgeLog.h"
#include "AcHudPanel.h"
#include "AcHudVisibility.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiPresentation.h"
#include "AcUiZBands.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/SAcUiContextMenuHost.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/ButtonSlot.h"
#include "Components/SizeBox.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Layout/SBox.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

/** Closes the open kit menu on a press anywhere outside it (before anything else sees the press). */
class FAcUiContextMenuPressWatcher final : public IInputProcessor
{
public:
	explicit FAcUiContextMenuPressWatcher(UAcUiContextMenu& InMenu)
		: Menu(&InMenu)
	{
	}

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override
	{
		(void)DeltaTime;
		(void)SlateApp;
		(void)Cursor;
	}

	virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
	{
		(void)SlateApp;
		HandlePress(MouseEvent.GetScreenSpacePosition());
		// The press goes on to whatever is under it (another item's right-click opens its own menu).
		return false;
	}

	virtual const TCHAR* GetDebugName() const override { return TEXT("AcUiContextMenuPressWatcher"); }

	void HandlePress(const FVector2D& ScreenPosition)
	{
		if (UAcUiContextMenu* Open = Menu.Get())
		{
			Open->HandlePress(ScreenPosition);
		}
	}

private:
	TWeakObjectPtr<UAcUiContextMenu> Menu;
};

/** The one kit menu open now (opening another closes it). */
static TWeakObjectPtr<UAcUiContextMenu> GAcUiOpenContextMenu;

/** The narrowest a menu of entries is, so a short one still reads as a menu. */
static constexpr float GAcUiMenuMinWidth = 160.0f;

UAcUiContextMenu::UAcUiContextMenu(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// A zero-size anchor in its window's tree: collapsed while closed, so a closed menu's entries are never pressed.
	SetVisibilityInternal(ESlateVisibility::Collapsed);
}

UAcUiContextMenu* UAcUiContextMenu::GetOpenMenu()
{
	UAcUiContextMenu* Open = GAcUiOpenContextMenu.Get();
	return Open != nullptr && Open->IsOpen() ? Open : nullptr;
}

bool UAcUiContextMenu::CloseOpenMenu()
{
	if (UAcUiContextMenu* Open = GetOpenMenu())
	{
		Open->Close();
		return true;
	}
	return false;
}

void UAcUiContextMenu::EnsurePlate()
{
	if (Plate != nullptr)
	{
		return;
	}
	Plate = NewObject<UBorder>(this, TEXT("MenuPlate"));
	EntryWidth = NewObject<USizeBox>(this, TEXT("MenuWidth"));
	EntryWidth->SetMinDesiredWidth(GAcUiMenuMinWidth);
	EntryList = NewObject<UVerticalBox>(this, TEXT("MenuEntries"));
	EntryWidth->SetContent(EntryList);
	ApplyTheme();
}

void UAcUiContextMenu::SetItems(const TArray<FAcUiMenuItem>& InItems)
{
	Items = InItems;
	Content = nullptr;
	RebuildPlate();
}

void UAcUiContextMenu::SetContent(UWidget* InContent)
{
	Content = InContent;
	Items.Reset();
	RebuildPlate();
}

void UAcUiContextMenu::RebuildPlate()
{
	EnsurePlate();
	if (Content != nullptr)
	{
		// The window's own panel, as it laid it out.
		Plate->SetPadding(FMargin(8.0f));
		Plate->SetContent(Content);
		return;
	}
	Plate->SetPadding(FMargin(4.0f));
	if (Plate->GetContent() != EntryWidth)
	{
		Plate->SetContent(EntryWidth);
	}
	EntryList->ClearChildren();
	int32 SeparatorsUsed = 0;
	for (int32 Index = 0; Index < Items.Num(); ++Index)
	{
		const FAcUiMenuItem& Item = Items[Index];
		if (Item.bSeparatorBefore && Index > 0)
		{
			if (!Separators.IsValidIndex(SeparatorsUsed))
			{
				UBorder* Rule = NewObject<UBorder>(this, *FString::Printf(TEXT("Separator%d"), SeparatorsUsed));
				Rule->SetPadding(FMargin(0.0f));
				USizeBox* Height = NewObject<USizeBox>(Rule, TEXT("RuleHeight"));
				Height->SetHeightOverride(1.0f);
				Rule->SetContent(Height);
				Separators.Add(Rule);
			}
			if (UVerticalBoxSlot* RuleSlot = EntryList->AddChildToVerticalBox(Separators[SeparatorsUsed]))
			{
				RuleSlot->SetPadding(FMargin(6.0f, 3.0f));
				RuleSlot->SetHorizontalAlignment(HAlign_Fill);
			}
			++SeparatorsUsed;
		}
		if (!ItemButtons.IsValidIndex(Index))
		{
			UAcUiButton* Created = NewObject<UAcUiButton>(this, *FString::Printf(TEXT("Item%d"), Index));
			Created->OnPayloadClicked().AddUObject(this, &UAcUiContextMenu::HandleItemClicked);
			ItemButtons.Add(Created);
		}
		UAcUiButton* Button = ItemButtons[Index];
		Button->SetRole(Item.Role);
		Button->SetLabel(Item.Label);
		Button->SetPayload(Item.Payload);
		Button->SetIsEnabled(Item.bEnabled);
		UAcTooltipWidget::Apply(Button, Item.bEnabled ? FText::GetEmpty() : Item.DisabledReason);
		// A menu reads down its left edge; each row is as wide as the widest, so its hover plate is too.
		if (UButtonSlot* LabelSlot = Cast<UButtonSlot>(Button->GetContentSlot()))
		{
			LabelSlot->SetHorizontalAlignment(HAlign_Left);
		}
		if (UVerticalBoxSlot* EntrySlot = EntryList->AddChildToVerticalBox(Button))
		{
			EntrySlot->SetHorizontalAlignment(HAlign_Fill);
		}
	}
	ApplyTheme();
}

void UAcUiContextMenu::ApplyTheme()
{
	if (Plate == nullptr)
	{
		return;
	}
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	// The window's own ground in the confirmation's horn edge: an entry's Ghost plate (the raised
	// plate) shows under the pointer, and the edge marks the menu out from what it covers.
	AcUiKitStyle::FConfirmationPaint Paint = AcUiKitStyle::ResolveConfirmation(bHighContrast);
	Paint.Plate = AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Panel, bHighContrast);
	Paint.Plate.A = 1.0f;
	Plate->SetBrush(AcUiKitStyle::MakeConfirmationPlate(Paint));
	Plate->SetBrushColor(FLinearColor::White);
	for (UBorder* Rule : Separators)
	{
		if (Rule != nullptr)
		{
			Rule->SetBrushColor(AcUiKitStyle::ListHeaderRule(bHighContrast));
		}
	}
}

void UAcUiContextMenu::OpenAt(const FVector2D& ScreenPosition)
{
	Opener.Reset();
	Present(FSlateRect(ScreenPosition, ScreenPosition), false);
}

void UAcUiContextMenu::OpenAtCursor()
{
	OpenAt(FSlateApplication::IsInitialized() ? FVector2D(FSlateApplication::Get().GetCursorPos()) : FVector2D::ZeroVector);
}

void UAcUiContextMenu::OpenBelow(const UWidget& Anchor, bool bAlignRight)
{
	const FGeometry& Geometry = Anchor.GetCachedGeometry();
	const FVector2D TopLeft = FVector2D(Geometry.GetAbsolutePosition());
	Opener = const_cast<UWidget*>(&Anchor);
	Present(FSlateRect(TopLeft, TopLeft + FVector2D(Geometry.GetAbsoluteSize())), bAlignRight);
}

void UAcUiContextMenu::Present(const FSlateRect& Anchor, bool bAlignRight)
{
	UWorld* World = GetWorld();
	if (AcHudVisibility::IsOriginalViewPresented(World))
	{
		return;
	}
	EnsurePlate();
	if (Plate->GetContent() == nullptr)
	{
		RebuildPlate();
	}
	UGameViewportClient* Viewport = World != nullptr ? World->GetGameViewport() : nullptr;
	if (Viewport == nullptr)
	{
		UE_LOG(LogAcUi, Warning, TEXT("Kit menu %s: no game viewport to open in"), *GetName());
		return;
	}
	if (UAcUiContextMenu* Other = GetOpenMenu(); Other != nullptr && Other != this)
	{
		Other->Close();
	}
	if (!Host.IsValid())
	{
		Host = SNew(SAcUiContextMenuHost)[Plate->TakeWidget()];
	}
	Host->SetAnchor(Anchor, bAlignRight);
	ApplyTheme();
	if (bOpen)
	{
		// Already open: it moves to the new place.
		return;
	}
	Viewport->AddViewportWidgetContent(Host.ToSharedRef(), AcUiZBands::KitMenu);
	HostViewport = Viewport;
	bOpen = true;
	GAcUiOpenContextMenu = this;
	SetVisibility(ESlateVisibility::HitTestInvisible);
	// The plate is the HUD where it lies: a press there never reaches the world.
	UAcHudPanel::RegisterHudPointerBlocker(Plate);
	if (FSlateApplication::IsInitialized())
	{
		PressWatcher = MakeShared<FAcUiContextMenuPressWatcher>(*this);
		FSlateApplication::Get().RegisterInputPreProcessor(PressWatcher, 0);
	}
}

void UAcUiContextMenu::Close()
{
	if (!bOpen)
	{
		return;
	}
	bOpen = false;
	if (GAcUiOpenContextMenu.Get() == this)
	{
		GAcUiOpenContextMenu.Reset();
	}
	if (UGameViewportClient* Viewport = HostViewport.Get(); Viewport != nullptr && Host.IsValid())
	{
		Viewport->RemoveViewportWidgetContent(Host.ToSharedRef());
	}
	HostViewport.Reset();
	UAcHudPanel::UnregisterHudPointerBlocker(Plate);
	if (PressWatcher.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(PressWatcher);
	}
	PressWatcher.Reset();
	SetVisibility(ESlateVisibility::Collapsed);
	Closed.Broadcast(*this);
}

bool UAcUiContextMenu::IsTopmost() const
{
	return bOpen && !(FSlateApplication::IsInitialized() && FSlateApplication::Get().AnyMenusVisible());
}

UAcUiButton* UAcUiContextMenu::GetItemButton(int32 Index) const
{
	return Index >= 0 && Index < Items.Num() && ItemButtons.IsValidIndex(Index) ? ItemButtons[Index].Get() : nullptr;
}

bool UAcUiContextMenu::GetOpenRect(FSlateRect& OutAbsoluteRect) const
{
	// Only once the plate has been laid out at its current anchor: after a re-anchor its cached geometry
	// is still the previous place until the next paint.
	if (!bOpen || Plate == nullptr || !Host.IsValid() || !Host->IsPlacedAtAnchor())
	{
		return false;
	}
	const FGeometry& Geometry = Plate->GetCachedGeometry();
	const FVector2D Size = FVector2D(Geometry.GetAbsoluteSize());
	if (Size.X <= 0.0 || Size.Y <= 0.0)
	{
		return false;
	}
	const FVector2D TopLeft = FVector2D(Geometry.GetAbsolutePosition());
	OutAbsoluteRect = FSlateRect(TopLeft, TopLeft + Size);
	return true;
}

bool UAcUiContextMenu::IsPointOnMenu(const FVector2D& ScreenPosition) const
{
	FSlateRect Rect;
	return GetOpenRect(Rect) && Rect.ContainsPoint(ScreenPosition);
}

void UAcUiContextMenu::HandlePress(const FVector2D& ScreenPosition)
{
	// A press on the control it opened under is that control's (a second click on it closes it).
	if (bOpen && !IsPointOnMenu(ScreenPosition) && !IsPointOnOpener(ScreenPosition))
	{
		Close();
	}
}

bool UAcUiContextMenu::IsWatchingPresses() const
{
	return PressWatcher.IsValid() && FSlateApplication::IsInitialized() &&
		FSlateApplication::Get().FindInputPreProcessor(PressWatcher) != INDEX_NONE;
}

bool UAcUiContextMenu::IsPointOnOpener(const FVector2D& ScreenPosition) const
{
	const UWidget* Anchor = Opener.Get();
	return bOpen && Anchor != nullptr && Anchor->GetCachedGeometry().IsUnderLocation(ScreenPosition);
}

void UAcUiContextMenu::HandleItemClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	const FAcUiPayload Chosen = Payload;
	// Closed first: what the choice does may open another menu or a question.
	Close();
	ItemChosen.Broadcast(*this, Chosen);
}

void UAcUiContextMenu::ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const
{
	if (Content != nullptr)
	{
		UWidgetTree::ForWidgetAndChildren(Content, [&Visitor](UWidget* Widget)
		{
			if (Widget != nullptr)
			{
				Visitor(*Widget);
			}
		});
		return;
	}
	for (int32 Index = 0; Index < Items.Num() && ItemButtons.IsValidIndex(Index); ++Index)
	{
		if (UAcUiButton* Button = ItemButtons[Index])
		{
			Visitor(*Button);
		}
	}
}

TSharedRef<SWidget> UAcUiContextMenu::RebuildWidget()
{
	MyAnchor = SNew(SBox).WidthOverride(0.0f).HeightOverride(0.0f);
	if (!IsTemplate() && !IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// Text Scale, High Contrast and a theme reload repaint the plate (its entries repaint themselves).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { ApplyTheme(); });
	}
	return MyAnchor.ToSharedRef();
}

void UAcUiContextMenu::ReleaseSlateResources(bool bReleaseChildren)
{
	Close();
	Super::ReleaseSlateResources(bReleaseChildren);
	if (Plate != nullptr)
	{
		Plate->ReleaseSlateResources(bReleaseChildren);
	}
	Host.Reset();
	MyAnchor.Reset();
}

void UAcUiContextMenu::BeginDestroy()
{
	if (bOpen)
	{
		// Going away open (the world ended): take the plate down without telling anyone.
		bOpen = false;
		if (UGameViewportClient* Viewport = HostViewport.Get(); Viewport != nullptr && Host.IsValid())
		{
			Viewport->RemoveViewportWidgetContent(Host.ToSharedRef());
		}
		if (PressWatcher.IsValid() && FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().UnregisterInputPreProcessor(PressWatcher);
		}
	}
	PressWatcher.Reset();
	Host.Reset();
	if (PresentationRefreshHandle.IsValid())
	{
		AcTextStyle::OnPresentationRefresh().Remove(PresentationRefreshHandle);
		PresentationRefreshHandle.Reset();
	}
	Super::BeginDestroy();
}

#if WITH_EDITOR
const FText UAcUiContextMenu::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
