#include "Kit/AcUiDropdown.h"

#include "AcGamepad.h"
#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiClassicArt.h"
#include "AcUiPresentation.h"
#include "AcUiSkin.h"
#include "AcUiTheme.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitSkin.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiPadLight.h"
#include "Kit/AcUiSkinScrollBar.h"
#include "Kit/SAcUiSkinPaint.h"

#include "Algo/Compare.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/Children.h"
#include "Layout/LayoutUtils.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

/** Every descendant widget of Type under Root (breadth-first). */
static void CollectDropdownDescendants(const TSharedRef<SWidget>& Root, FName Type,
	TArray<TSharedPtr<SWidget>>& OutMatches)
{
	TArray<TSharedRef<SWidget>> Level{Root};
	while (!Level.IsEmpty())
	{
		TArray<TSharedRef<SWidget>> Next;
		for (const TSharedRef<SWidget>& Widget : Level)
		{
			if (Widget->GetType() == Type)
			{
				OutMatches.Add(Widget);
			}
			FChildren* Children = Widget->GetChildren();
			for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
			{
				Next.Add(Children->GetChildAt(Index));
			}
		}
		Level = MoveTemp(Next);
	}
}

namespace
{
	/**
	 * #8714: SComboBox subclass exposing the open list's border and internal scroll bar so a skin can paint drop_list
	 * at density with its glow (on an overlay layer behind the list content) and fit AcUiSkinScrollBar onto the list's
	 * SScrollBar across live theme changes.
	 */
	class SAcUiComboBox final : public SComboBox<TSharedPtr<FString>>
	{
	public:
		using Super = SComboBox<TSharedPtr<FString>>;
		using FArguments = Super::FArguments;

		void Construct(const FArguments& InArgs)
		{
			Super::Construct(InArgs);
			if (MenuContent.IsValid() && MenuContent->GetType() == TEXT("SBorder"))
			{
				MenuBorder = StaticCastSharedPtr<SBorder>(MenuContent);
				const TWeakPtr<SBorder> WeakBorder = MenuBorder;
				const TSharedRef<FName> SharedListFamily = ListSkinFamily;
				const TSharedRef<SWidget> Inner = MenuBorder->GetContent();
				// Inner is SComboBox::ComboBoxMenuContent (an SBox whose child is ComboListView).
				if (FChildren* InnerChildren = Inner->GetChildren(); InnerChildren && InnerChildren->Num() == 1)
				{
					ListView = InnerChildren->GetChildAt(0);
				}
				MenuBorder->SetContent(
					SNew(SOverlay)
					+ SOverlay::Slot()
					[
						SNew(SAcUiSkinPaint)
						.Paint([WeakBorder, SharedListFamily](const SWidget&, const FGeometry&, FSlateWindowElementList& OutDrawElements,
							int32 LayerId, ESlateDrawEffect Effect, const FLinearColor& Tint)
						{
							const TSharedPtr<SBorder> Border = WeakBorder.Pin();
							const AcUiSkin::FPiece* Piece = Border
								? AcUiSkin::Find(*SharedListFamily) : nullptr;
							if (!Piece)
							{
								return LayerId;
							}
							const FGeometry& Geometry = Border->GetPaintSpaceGeometry();
							AcUiSkin::Draw(*Piece, OutDrawElements, LayerId, Geometry, FVector2f::ZeroVector,
								FVector2f(Geometry.GetLocalSize()), Effect, Tint);
							return LayerId;
						})
					]
					+ SOverlay::Slot()
					[
						Inner
					]);
				CollectDropdownDescendants(Inner, TEXT("SListPanel"), ListItemPanels);
				TArray<TSharedPtr<SWidget>> ScrollBars;
				CollectDropdownDescendants(Inner, TEXT("SScrollBar"), ScrollBars);
				if (!ScrollBars.IsEmpty())
				{
					const TSharedPtr<SWidget>& FoundBar = ScrollBars[0];
					ListScrollBar = StaticCastSharedPtr<SScrollBar>(FoundBar);
					if (const TSharedPtr<SWidget> Parent = FoundBar->GetParentWidget();
						Parent.IsValid() && Parent->GetType() == TEXT("SBox"))
					{
						ListScrollBarBox = StaticCastSharedPtr<SBox>(Parent);
					}
				}
			}
		}

		void SyncListSkin(const FMargin& InMenuPadding, const FScrollBarStyle& InScrollBarStyle, bool bSkinScroll,
			FName InListFamily, float InPopupGap)
		{
			*ListSkinFamily = InListFamily;
			PopupGap = InPopupGap;
			MenuBorderPadding = InMenuPadding;
			if (MenuBorder.IsValid())
			{
				MenuBorder->SetPadding(InMenuPadding);
			}
			// STableViewBase::OnClippingChanged copies ListView's clipping to ItemsPanel, so after relaxing ListView
			// to Inherit under a skin (so the scroll bar's glow bleeds), re-clip every SListPanel so scrolled rows
			// stay inside the list viewport.
			if (ListView.IsValid())
			{
				ListView->SetClipping(bSkinScroll ? EWidgetClipping::Inherit : EWidgetClipping::ClipToBounds);
				for (const TSharedPtr<SWidget>& Panel : ListItemPanels)
				{
					if (Panel.IsValid())
					{
						Panel->SetClipping(EWidgetClipping::ClipToBounds);
					}
				}
			}
			if (ListScrollBar.IsValid())
			{
				ListScrollBar->SetStyle(&InScrollBarStyle);
				if (ListScrollBarBox.IsValid())
				{
					ListScrollBarBox->SetWidthOverride(
						InScrollBarStyle.Thickness + SScrollBar::DefaultUniformPadding * 2.0f);
				}
				if (bSkinScroll)
				{
					AcUiSkinScrollBar::Fit(ListScrollBar.ToSharedRef(), EAcUiScrollLook::Standard);
				}
				else
				{
					AcUiSkinScrollBar::SetActive(*ListScrollBar, false);
				}
			}
			// The list keeps the rows it has made, open or shut, and a row's layout is fixed when it is made.
			if (SComboListType* List = GetList())
			{
				List->RebuildList();
			}
		}

		bool IsListScrollBarFitted() const
		{
			return ListScrollBar.IsValid() && AcUiSkinScrollBar::IsFitted(*ListScrollBar);
		}

		bool HasSkinBorderOverlay() const
		{
			return MenuBorder.IsValid();
		}

		bool AreListItemsClipped() const
		{
			if (ListItemPanels.IsEmpty())
			{
				return false;
			}
			for (const TSharedPtr<SWidget>& Panel : ListItemPanels)
			{
				if (!Panel.IsValid() || Panel->GetClipping() != EWidgetClipping::ClipToBounds)
				{
					return false;
				}
			}
			return true;
		}

		float GetPopupGap() const { return PopupGap; }

		/** #3782: Step chooses the option that many places on, for a gamepad's left and right on the shut box. */
		void SetPadStep(TFunction<void(int32)> InStep) { PadStep = MoveTemp(InStep); }

		/** Marks the option that many rows on in the open list, choosing nothing yet; bRound: past one end is the other. */
		bool MoveInList(int32 Rows, bool bRound)
		{
			SComboListType* List = GetList();
			if (!List)
			{
				return false;
			}
			const TArrayView<const TSharedPtr<FString>> Items = List->GetItems();
			if (Items.IsEmpty())
			{
				return false;
			}
			const TArray<TSharedPtr<FString>> Marked = List->GetSelectedItems();
			const int32 From = Marked.IsEmpty() ? INDEX_NONE : Items.Find(Marked[0]);
			const int32 Next = From + Rows;
			const int32 Last = Items.Num() - 1;
			const TSharedPtr<FString> To = Items[bRound && Next > Last ? 0 : bRound && Next < 0 ? Last : FMath::Clamp(Next, 0, Last)];
			List->SetSelection(To, ESelectInfo::OnNavigation);
			List->RequestScrollIntoView(To, 0);
			return true;
		}

		/** Item's row is the one Enter or a pad's A would choose: the shown choice until something moves in the open list. */
		bool IsMarkedInList(const TSharedPtr<FString>& Item) const
		{
			const SComboListType* List = GetList();
			return List && Item && List->IsItemSelected(Item);
		}

		/** A shell's box takes the focus while a gamepad may play (#9506), and is the mouse's alone otherwise. */
		bool SupportsKeyboardFocus() const override
		{
			return Super::SupportsKeyboardFocus() || (PadStep && AcGamepad::IsEnabled());
		}

		/** The edge below is its only focus mark (#10350). */
		const FSlateBrush* GetFocusBrush() const override { return nullptr; }

		FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
		{
			if (!PadStep || !AcGamepad::IsEnabled())
			{
				return Super::OnKeyDown(MyGeometry, InKeyEvent);
			}
			const FKey Key = InKeyEvent.GetKey();
			const EUINavigation Way = FSlateApplication::Get().GetNavigationDirectionFromKey(InKeyEvent);
			if (Way == EUINavigation::Left || Way == EUINavigation::Right)
			{
				PadStep(Way == EUINavigation::Right ? 1 : -1);
				return FReply::Handled();
			}
			if (Key.IsGamepadKey() && (Way == EUINavigation::Up || Way == EUINavigation::Down))
			{
				// On to the next control; the box's own up and down would choose.
				return SWidget::OnKeyDown(MyGeometry, InKeyEvent);
			}
			return Super::OnKeyDown(MyGeometry, InKeyEvent);
		}

		int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
			FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
			bool bParentEnabled) const override
		{
			const bool bPadHere = FAcUiPadLight::IsOn(*this);
			if (bPadHere)
			{
				LayerId = PadLight.PaintGlow(OutDrawElements, LayerId, AllottedGeometry, InWidgetStyle) + 1;
			}
			const int32 Layer = Super::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId,
				InWidgetStyle, bParentEnabled);
			// Shown to the pad, and to a keyboard that moved here; not after a click.
			const TOptional<EFocusCause> Focus = HasAnyUserFocus();
			if (PadStep ? !AcShellGamepad::ShowsFocus(*this) : !Focus || *Focus != EFocusCause::Navigation)
			{
				return Layer;
			}
			if (bPadHere)
			{
				return PadLight.PaintEdge(OutDrawElements, Layer + 1, AllottedGeometry, InWidgetStyle, FAcUiPadLight::GlowEdgeOut);
			}
			FocusOutline = AcUiKitStyle::MakeShellFocusOutline(AcUiPresentation::IsHighContrast());
			FSlateDrawElement::MakeBox(OutDrawElements, Layer + 1, AllottedGeometry.ToPaintGeometry(), &FocusOutline,
				ESlateDrawEffect::None, FocusOutline.GetTint(InWidgetStyle));
			return Layer + 1;
		}

	protected:
		void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override
		{
			const TSharedPtr<SWindow> PopupWindow = PopupWindowPtr.Pin();
			if (PopupGap > 0.0f && PopupWindow.IsValid() && IsOpenViaCreatedWindow())
			{
				// Compute directly from the unshifted placement (same as SMenuAnchor::Tick) so the gap never
				// accumulates across ticks and ReshapeWindow is called once instead of jittering back and forth.
				const EMenuPlacement PlacementMode = GetPlacementAttribute().Get();
				const FVector2D PopupContentDesiredSize = PopupWindow->GetContent()->GetDesiredSize();
				const FGeometry PopupGeometry = ComputeNewWindowMenuPlacement(
					AllottedGeometry, PopupContentDesiredSize, PlacementMode);
				const FVector2D UnshiftedPosition = PopupGeometry.LocalToAbsolute(FVector2D::ZeroVector);
				const float WindowScale = FMath::Max(KINDA_SMALL_NUMBER,
					PopupWindow->GetLocalToWindowTransform().GetScale());
				const float AnchorScale = AllottedGeometry.GetAccumulatedLayoutTransform().GetScale();
				const FVector2D NewSize = PopupGeometry.GetDrawSize() / (AnchorScale / WindowScale);
				if (PlacementMode == MenuPlacement_ComboBox)
				{
					FWindowSizeLimits SizeLimits = PopupWindow->GetSizeLimits();
					SizeLimits.SetMinWidth(static_cast<float>(NewSize.X));
					PopupWindow->SetSizeLimits(SizeLimits);
				}
				const double AnchorTopY = AllottedGeometry.LocalToAbsolute(FVector2D::ZeroVector).Y;
				const double AnchorBottomY = AllottedGeometry.LocalToAbsolute(AllottedGeometry.GetLocalSize()).Y;
				const FVector2D GappedPosition = UAcUiDropdown::ComputeGappedCreatedWindowPosition(
					AnchorTopY, AnchorBottomY, UnshiftedPosition, NewSize, PopupGap * AnchorScale);
				PopupWindow->ReshapeWindow(GappedPosition, NewSize);
				bDismissedThisTick = false;
				return;
			}
			Super::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
			if (PopupGap <= 0.0f || !PopupWindow.IsValid() || !IsOpenAndReusingWindow())
			{
				return;
			}
			const FPopupPlacement LocalPlacement(AllottedGeometry, Children[1].GetWidget()->GetDesiredSize(),
				GetPlacementAttribute().Get());
			const FSlateRect WindowRectLocalSpace = bFitInWindow
				? TransformRect(Inverse(AllottedGeometry.GetAccumulatedLayoutTransform()),
					PopupWindow->GetClientRectInScreen())
				: FSlateRect();
			LocalPopupPosition = UAcUiDropdown::ComputeGappedPopupPosition(
				LocalPlacement.AnchorLocalSpace, LocalPlacement.LocalPopupOffset, LocalPlacement.LocalPopupSize,
				LocalPlacement.Orientation, PopupGap, bFitInWindow, WindowRectLocalSpace);
			ScreenPopupPosition = AllottedGeometry.GetAccumulatedLayoutTransform().TransformPoint(LocalPopupPosition);
		}

	private:
		/** The open list itself. SNew names a widget by the word it is given, so it is this and not SListView. */
		SComboListType* GetList() const
		{
			return ListView && ListView->GetType() == TEXT("SComboListType")
				? static_cast<SComboListType*>(ListView.Get()) : nullptr;
		}

		TSharedPtr<SBorder> MenuBorder;
		TSharedRef<FName> ListSkinFamily = MakeShared<FName>(AcUiKitStyle::DropdownListFamily);
		TSharedPtr<SWidget> ListView;
		TArray<TSharedPtr<SWidget>> ListItemPanels;
		TSharedPtr<SScrollBar> ListScrollBar;
		TSharedPtr<SBox> ListScrollBarBox;
		float PopupGap = 0.0f;
		TFunction<void(int32)> PadStep;
		FAcUiPadLight PadLight;
		/** The edge's brush, resolved each paint (a draw element keeps a pointer to it). */
		mutable FSlateBrush FocusOutline;
	};
}

/** Every built kit dropdown, so the kit tooltip can ask whether one's list is open (#2467). */
static TArray<TWeakObjectPtr<UAcUiDropdown>> GAcUiBuiltDropdowns;

bool UAcUiDropdown::IsAnyListOpen()
{
	GAcUiBuiltDropdowns.RemoveAllSwap([](const TWeakObjectPtr<UAcUiDropdown>& Dropdown) { return !Dropdown.IsValid(); });
	for (const TWeakObjectPtr<UAcUiDropdown>& Dropdown : GAcUiBuiltDropdowns)
	{
		if (Dropdown->IsOpen())
		{
			return true;
		}
	}
	return false;
}

bool UAcUiDropdown::IsMarkedInList(const TSharedPtr<FString>& Item) const
{
	return MyComboBox && StaticCastSharedPtr<SAcUiComboBox>(MyComboBox)->IsMarkedInList(Item);
}

bool UAcUiDropdown::MoveInOpenList(int32 Rows, bool bRound)
{
	for (const TWeakObjectPtr<UAcUiDropdown>& Dropdown : GAcUiBuiltDropdowns)
	{
		if (Dropdown.IsValid() && Dropdown->MyComboBox && Dropdown->IsOpen())
		{
			return StaticCastSharedPtr<SAcUiComboBox>(Dropdown->MyComboBox)->MoveInList(Rows, bRound);
		}
	}
	return false;
}

UAcUiDropdown::UAcUiDropdown(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Kit controls never take the keyboard: in-world it stays with the game (ADR 0046 section 6).
	InitIsFocusable(false);
	InitScrollBarStyle(AcUiKitStyle::MakeScrollBarStyle(false));
}

const FAcUiDropdownOption* UAcUiDropdown::FindByLabel(const FString& Label) const
{
	return DropdownOptions.FindByPredicate([&Label](const FAcUiDropdownOption& Option)
	{
		return Option.Label.ToString() == Label;
	});
}

const FAcUiDropdownOption* UAcUiDropdown::FindByKey(FName Key) const
{
	return DropdownOptions.FindByPredicate([Key](const FAcUiDropdownOption& Option) { return Option.Key == Key; });
}

void UAcUiDropdown::SetOptions(const TArray<FAcUiDropdownOption>& InOptions)
{
	const bool bSame = InOptions.Num() == DropdownOptions.Num() && GetOptionCount() == InOptions.Num() &&
		Algo::Compare(InOptions, DropdownOptions, [](const FAcUiDropdownOption& A, const FAcUiDropdownOption& B)
		{
			return A.Key == B.Key && A.Label.ToString() == B.Label.ToString();
		});
	if (bSame)
	{
		// The same choices: leave the list alone (an open list stays open).
		return;
	}
	DropdownOptions = InOptions;
	TGuardValue<bool> Guard(bSettingSelection, true);
	ClearOptions();
	for (const FAcUiDropdownOption& Option : DropdownOptions)
	{
		AddOption(Option.Label.ToString());
	}
	if (FindByKey(SelectedKey) == nullptr)
	{
		SelectedKey = DropdownOptions.IsEmpty() ? NAME_None : DropdownOptions[0].Key;
	}
	ShowSelected();
}

bool UAcUiDropdown::SetSelectedKey(FName Key)
{
	if (FindByKey(Key) == nullptr)
	{
		return false;
	}
	SelectedKey = Key;
	TGuardValue<bool> Guard(bSettingSelection, true);
	ShowSelected();
	return true;
}

bool UAcUiDropdown::SelectKey(FName Key)
{
	const FAcUiDropdownOption* Option = FindByKey(Key);
	if (Option == nullptr)
	{
		return false;
	}
	const bool bChanged = SelectedKey != Key;
	SelectedKey = Key;
	{
		TGuardValue<bool> Guard(bSettingSelection, true);
		ShowSelected();
	}
	if (bChanged)
	{
		OnKeyChanged.Broadcast(this, Key);
		KeyChanged.Broadcast(*this, Key);
	}
	return true;
}

bool UAcUiDropdown::Step(int32 Delta)
{
	const int32 Current = DropdownOptions.IndexOfByPredicate(
		[this](const FAcUiDropdownOption& Option) { return Option.Key == SelectedKey; });
	const int32 Wanted = FMath::Clamp(Current + Delta, 0, DropdownOptions.Num() - 1);
	return DropdownOptions.IsValidIndex(Wanted) && Wanted != Current && SelectKey(DropdownOptions[Wanted].Key);
}

void UAcUiDropdown::SetShellFocusable(bool bInShellFocusable)
{
	if (ensure(!MyComboBox.IsValid()))
	{
		bShellFocusable = bInShellFocusable;
	}
}

void UAcUiDropdown::ShowSelected()
{
	const FAcUiDropdownOption* Option = FindByKey(SelectedKey);
	const int32 Index = Option != nullptr ? FindOptionIndex(Option->Label.ToString()) : INDEX_NONE;
	if (Index == INDEX_NONE)
	{
		ClearSelection();
		ShowEmptyFace();
		return;
	}
	if (MyComboBox.IsValid())
	{
		// Straight to the built box: ClearOptions leaves the old choice's string behind, and
		// SetSelectedOption skips a string that has not changed, which would leave the box empty
		// after SetOptions. Selecting the new option's item shows it (a Direct change).
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		const TSharedPtr<FString> Item = UComboBoxString::Options[Index];
PRAGMA_ENABLE_DEPRECATION_WARNINGS
		if (MyComboBox->GetSelectedItem() == Item && CurrentOptionPtr == Item)
		{
			// Already shown (#2467): a window re-asserting its key on every refresh must not touch
			// the box, because the combo closes an open list on any Direct selection, even of
			// the item it already shows.
			return;
		}
		MyComboBox->SetSelectedItem(Item);
		CurrentOptionPtr = Item;
		UpdateOrGenerateWidget(Item);
	}
	else
	{
		// Not built yet: the box shows the selected option's string when it is.
		SetSelectedOption(Option->Label.ToString());
	}
}

void UAcUiDropdown::SetAccessibleLabel(const FText& InAccessibleLabel)
{
	AccessibleLabel = InAccessibleLabel;
	ApplyAccessibleLabel();
	if (!IsTemplate())
	{
		UAcTooltipWidget::Apply(this, AccessibleLabel);
	}
}

void UAcUiDropdown::ApplyAccessibleLabel()
{
#if WITH_ACCESSIBILITY
	if (MyComboBox.IsValid() && !AccessibleLabel.IsEmpty())
	{
		MyComboBox->SetAccessibleBehavior(EAccessibleBehavior::Custom, AccessibleLabel);
	}
#endif
}

void UAcUiDropdown::HandleSelectionChanged(TSharedPtr<FString> Item, ESelectInfo::Type SelectionType)
{
	Super::HandleSelectionChanged(Item, SelectionType);
	if (bSettingSelection || SelectionType == ESelectInfo::Direct || !Item.IsValid())
	{
		return;
	}
	if (const FAcUiDropdownOption* Option = FindByLabel(*Item); Option != nullptr && Option->Key != SelectedKey)
	{
		SelectedKey = Option->Key;
		OnKeyChanged.Broadcast(this, SelectedKey);
		KeyChanged.Broadcast(*this, SelectedKey);
	}
}

/**
 * #8689: the skin's art behind a generated widget (Self's), at the skin's density with its glow: the face over the
 * box's button while Self is the shown choice (open while the list is), or a row over its list row. Nothing under a
 * theme without the pieces.
 */
static int32 PaintDropdownSkin(const UAcUiDropdown& Dropdown, const TSharedPtr<FString>& Item, const SWidget& Self,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, ESlateDrawEffect Effect, const FLinearColor& Tint)
{
	using AcUiKitSkin::EInteraction;
	static const FName ButtonType(TEXT("SButton"));
	static const FName Open(TEXT("open"));
	static const FName Selected(TEXT("selected"));
	for (TSharedPtr<SWidget> Parent = Self.GetParentWidget(); Parent; Parent = Parent->GetParentWidget())
	{
		const AcUiSkin::FPiece* Piece = nullptr;
		if (Parent->GetType() == ButtonType)
		{
			const SButton& Button = static_cast<const SButton&>(*Parent);
			Piece = AcUiSkin::Find(Dropdown.GetSkinFaceFamily(), Dropdown.IsOpen() ? Open
				: AcUiKitSkin::HeldState(AcUiKitSkin::GetInteraction(Button.IsEnabled(), Button.IsPressed(),
					Button.IsHovered())));
		}
		else if (Parent->GetType().ToString().StartsWith(TEXT("SComboRow")))
		{
			// The list's mark, as every other style's row brushes show it: a pad moves it before anything is chosen (#10635).
			Piece = AcUiSkin::Find(Dropdown.GetSkinRowFamily(), Dropdown.IsMarkedInList(Item) ? Selected
				: AcUiKitSkin::HeldState(Parent->IsHovered() ? EInteraction::Hover : EInteraction::Ready));
		}
		else
		{
			continue;
		}
		if (Piece)
		{
			const FGeometry& Geometry = Parent->GetPaintSpaceGeometry();
			AcUiSkin::Draw(*Piece, OutDrawElements, LayerId, Geometry, FVector2f::ZeroVector,
				FVector2f(Geometry.GetLocalSize()), Effect, Tint);
		}
		return LayerId;
	}
	return LayerId;
}

static bool IsSelectedSkinnedDropdownRow(const UAcUiDropdown* Dropdown, const TSharedPtr<FString>& Item,
	const SWidget* Self)
{
	if (!Dropdown || !Self || !Dropdown->IsMarkedInList(Item))
	{
		return false;
	}
	static const FName Selected(TEXT("selected"));
	if (!AcUiSkin::Find(Dropdown->GetSkinRowFamily(), Selected))
	{
		return false;
	}
	static const FName ButtonType(TEXT("SButton"));
	for (TSharedPtr<SWidget> Parent = Self->GetParentWidget(); Parent; Parent = Parent->GetParentWidget())
	{
		if (Parent->GetType() == ButtonType)
		{
			return false;
		}
		if (Parent->GetType().ToString().StartsWith(TEXT("SComboRow")))
		{
			return true;
		}
	}
	return false;
}

TSharedRef<SWidget> UAcUiDropdown::HandleGenerateWidget(TSharedPtr<FString> Item) const
{
	// The shown choice and each row of the open list: body text in the current face, size and
	// contrast (the engine's own reads a font fixed when the box was built).
	const TWeakObjectPtr<const UAcUiDropdown> WeakThis(this);
	const float RowHeight = AcUiTheme::Get().Refs.Size.DropdownRowHeight;
	TSharedPtr<STextBlock> LabelBlock;
	TSharedRef<SWidget> Built = SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SAcUiSkinPaint)
			.Paint([WeakThis, Item](const SWidget& Self, const FGeometry&, FSlateWindowElementList& OutDrawElements,
				int32 LayerId, ESlateDrawEffect Effect, const FLinearColor& Tint)
			{
				const UAcUiDropdown* Dropdown = WeakThis.Get();
				return Dropdown ? PaintDropdownSkin(*Dropdown, Item, Self, OutDrawElements, LayerId, Effect, Tint)
					: LayerId;
			})
		]
		+ SOverlay::Slot()
		[
			SNew(SBox)
			.MinDesiredHeight(MakeAttributeLambda([]() -> FOptionalSize
			{
				const float Height = AcUiTheme::Get().Refs.Size.DropdownRowHeight;
				return Height > 0.0f ? FOptionalSize(Height) : FOptionalSize();
			}))
			.VAlign(RowHeight > 0.0f ? VAlign_Center : VAlign_Fill)
			.Padding(FMargin(AcUiKitMetrics::DropdownRowPaddingX, AcUiKitMetrics::DropdownRowPaddingY))
			[
				SAssignNew(LabelBlock, STextBlock)
				.Text(FText::FromString(Item.IsValid() ? *Item : FString()))
				.ShadowOffset(FVector2D(0.0, 1.0))
				.Font(MakeAttributeLambda([Size = TextSize]()
				{
					return AcTextStyle::Font(AcTextStyle::EAcTextRole::Body,
						Size > 0 ? AcTextStyle::EAcTextSurface::Shell : AcTextStyle::EAcTextSurface::Hud, Size);
				}))
			]
		];
	const TWeakPtr<STextBlock> WeakLabel(LabelBlock);
	LabelBlock->SetColorAndOpacity(MakeAttributeLambda([WeakThis, Item, WeakLabel]()
	{
		const bool bHighContrast = AcUiPresentation::IsHighContrast();
		if (IsSelectedSkinnedDropdownRow(WeakThis.Get(), Item, WeakLabel.Pin().Get()))
		{
			return FSlateColor(AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Accent, bHighContrast));
		}
		return FSlateColor(AcUiKitStyle::ResolveButton(EAcUiButtonRole::Secondary, bHighContrast).Label);
	}));
	LabelBlock->SetShadowColorAndOpacity(MakeAttributeLambda([WeakThis, Item, WeakLabel]()
	{
		return IsSelectedSkinnedDropdownRow(WeakThis.Get(), Item, WeakLabel.Pin().Get())
			? FLinearColor(0.0f, 0.0f, 0.0f, 0.85f) : FLinearColor::Transparent;
	}));
	return Built;
}

void UAcUiDropdown::SetSkinFamilies(FName InFaceFamily, FName InListFamily, FName InRowFamily)
{
	if (SkinFaceFamily == InFaceFamily && SkinListFamily == InListFamily && SkinRowFamily == InRowFamily)
	{
		return;
	}
	SkinFaceFamily = InFaceFamily;
	SkinListFamily = InListFamily;
	SkinRowFamily = InRowFamily;
	if (MyComboBox.IsValid())
	{
		ApplyTheme();
	}
}

FName UAcUiDropdown::GetSkinFaceFamily() const
{
	return SkinFaceFamily.IsNone() ? AcUiKitStyle::DropdownFaceFamily : SkinFaceFamily;
}

FName UAcUiDropdown::GetSkinListFamily() const
{
	return SkinListFamily.IsNone() ? AcUiKitStyle::DropdownListFamily : SkinListFamily;
}

FName UAcUiDropdown::GetSkinRowFamily() const
{
	return SkinRowFamily.IsNone() ? AcUiKitStyle::DropdownRowFamily : SkinRowFamily;
}

void UAcUiDropdown::ApplyTheme()
{
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	const FName FaceFamily = GetSkinFaceFamily();
	const FName ListFamily = GetSkinListFamily();
	const FName RowFamily = GetSkinRowFamily();
	SetWidgetStyle(AcUiKitStyle::MakeDropdownStyle(GetWidgetStyle(), bHighContrast, FaceFamily, ListFamily));
	SetItemStyle(AcUiKitStyle::MakeDropdownRowStyle(GetItemStyle(), bHighContrast, RowFamily));
	const bool bSkinScroll = AcUiSkinScrollBar::HasPieces(EAcUiScrollLook::Standard);
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UComboBoxString::ScrollBarStyle = bSkinScroll ? AcUiKitStyle::MakeSkinScrollBarNoDrawStyle()
		: AcUiKitStyle::MakeScrollBarStyle(bHighContrast, EAcUiSurface::Panel);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	if (MyComboBox.IsValid())
	{
		// #8689: ACUI leaves a 3-unit gap between the dropdown face and its open list (standards/08_menus_and_tooltips.md).
		static constexpr float AcUiDropdownPopupGap = 3.0f;
		const float PopupGap = AcUiSkin::Find(ListFamily) != nullptr ? AcUiDropdownPopupGap : 0.0f;
		StaticCastSharedRef<SAcUiComboBox>(MyComboBox.ToSharedRef())->SyncListSkin(
			GetWidgetStyle().ComboButtonStyle.MenuBorderPadding, GetScrollBarStyle(), bSkinScroll, ListFamily, PopupGap);
	}
	// #7687 Classic: the box is a bar button, whose gold border would crowd the choice; give it a button's room.
	static constexpr float ClassicExtraX = 6.0f;
	static constexpr float ClassicExtraY = 3.0f;
	const bool bClassicBar = AcUiClassicArt::FindBarButton(AcUiClassicArt::EControlState::Normal, false) != nullptr;
	FMargin BoxPadding = bClassicBar
		? FMargin(AcUiKitMetrics::DropdownPaddingX + ClassicExtraX, AcUiKitMetrics::DropdownPaddingY + ClassicExtraY)
		: FMargin(AcUiKitMetrics::DropdownPaddingX, AcUiKitMetrics::DropdownPaddingY);
	if (AcUiKitSkin::HasFamily(FaceFamily))
	{
		// #8689: a skin's face draws its own arrow further in than the token arrow's room; the choice stops short.
		BoxPadding.Right += AcUiKitMetrics::DropdownSkinArrowRoom;
	}
	SetContentPadding(BoxPadding);
	if (ComboBoxContent.IsValid())
	{
		const float DropHeight = AcUiTheme::Get().Refs.Size.DropdownHeight;
		const float InnerMin = DropHeight > 0.0f
			? FMath::Max(0.0f, DropHeight - BoxPadding.Top - BoxPadding.Bottom) : 0.0f;
		ComboBoxContent->SetMinDesiredHeight(InnerMin > 0.0f ? FOptionalSize(InnerMin) : FOptionalSize());
	}
	// The shown choice is a generated widget: make it again in the new face and colour.
	if (GetSelectedIndex() != INDEX_NONE)
	{
		UpdateOrGenerateWidget(MakeShared<FString>(GetSelectedOption()));
	}
	else
	{
		ShowEmptyFace();
	}
}

bool UAcUiDropdown::IsListScrollBarFitted() const
{
	return MyComboBox.IsValid() && StaticCastSharedRef<SAcUiComboBox>(MyComboBox.ToSharedRef())->IsListScrollBarFitted();
}

bool UAcUiDropdown::IsListFrameSkinPainted() const
{
	return MyComboBox.IsValid() &&
		StaticCastSharedRef<SAcUiComboBox>(MyComboBox.ToSharedRef())->HasSkinBorderOverlay() &&
		AcUiSkin::Find(GetSkinListFamily()) != nullptr &&
		GetWidgetStyle().ComboButtonStyle.MenuBorderBrush.DrawAs == ESlateBrushDrawType::NoDrawType;
}

bool UAcUiDropdown::AreListItemsClipped() const
{
	return MyComboBox.IsValid() &&
		StaticCastSharedRef<SAcUiComboBox>(MyComboBox.ToSharedRef())->AreListItemsClipped();
}

float UAcUiDropdown::GetPopupGapForTesting() const
{
	return MyComboBox.IsValid()
		? StaticCastSharedRef<SAcUiComboBox>(MyComboBox.ToSharedRef())->GetPopupGap() : 0.0f;
}

FVector2D UAcUiDropdown::ComputeGappedPopupPosition(const FSlateRect& AnchorLocalSpace, const FVector2D& PopupOffset,
	const FVector2D& PopupSize, EOrientation Orientation, float Gap, bool bFitInWindow,
	const FSlateRect& WindowRectLocalSpace)
{
	FSlateRect GappedAnchor = AnchorLocalSpace;
	FVector2D ProposedOffset = PopupOffset;
	if (Gap > 0.0f)
	{
		GappedAnchor.Top -= Gap;
		GappedAnchor.Bottom += Gap;
		if (ProposedOffset.Y >= AnchorLocalSpace.Bottom - 0.5)
		{
			ProposedOffset.Y += Gap;
		}
		else if (ProposedOffset.Y + PopupSize.Y <= AnchorLocalSpace.Top + 0.5)
		{
			ProposedOffset.Y -= Gap;
		}
	}
	if (bFitInWindow)
	{
		return ComputePopupFitInRect(GappedAnchor, FSlateRect(ProposedOffset, ProposedOffset + PopupSize),
			Orientation, WindowRectLocalSpace);
	}
	return ProposedOffset;
}

FVector2D UAcUiDropdown::ComputeGappedCreatedWindowPosition(double AnchorTopY, double AnchorBottomY,
	const FVector2D& UnshiftedPosition, const FVector2D& PopupSize, float GapPx)
{
	FVector2D Position = UnshiftedPosition;
	if (GapPx <= 0.0f)
	{
		return Position;
	}
	if (Position.Y >= AnchorBottomY - 1.0)
	{
		Position.Y += GapPx;
	}
	else if (Position.Y + PopupSize.Y <= AnchorTopY + 1.0)
	{
		Position.Y -= GapPx;
	}
	return Position;
}

void UAcUiDropdown::ShowEmptyFace()
{
	// #8689: the engine shows no widget with nothing chosen, and a skin's face is painted by the shown widget.
	if (ComboBoxContent.IsValid())
	{
		ComboBoxContent->SetContent(AcUiKitSkin::HasFamily(GetSkinFaceFamily())
			? HandleGenerateWidget(nullptr) : SNullWidget::NullWidget);
	}
}

TSharedRef<SWidget> UAcUiDropdown::RebuildWidget()
{
	if (!DropdownOptions.IsEmpty() && GetOptionCount() != DropdownOptions.Num())
	{
		// A designer's options reach the engine's list before it is built.
		TGuardValue<bool> Guard(bSettingSelection, true);
		ClearOptions();
		for (const FAcUiDropdownOption& Option : DropdownOptions)
		{
			AddOption(Option.Label.ToString());
		}
		ShowSelected();
	}
	const FAcUiDropdownOption* InitialOption = FindByKey(SelectedKey);
	const int32 InitialIndex = InitialOption != nullptr ? FindOptionIndex(InitialOption->Label.ToString())
		: (CurrentOptionPtr.IsValid() ? FindOptionIndex(*CurrentOptionPtr) : INDEX_NONE);
	if (InitialIndex != INDEX_NONE)
	{
		CurrentOptionPtr = Options[InitialIndex];
	}
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	MyComboBox =
		SNew(SAcUiComboBox)
		.ComboBoxStyle(&WidgetStyle)
		.ItemStyle(&ItemStyle)
		.ForegroundColor(ForegroundColor)
		.OptionsSource(&Options)
		.InitiallySelectedItem(CurrentOptionPtr)
		.ContentPadding(ContentPadding)
		.MaxListHeight(MaxListHeight)
		.HasDownArrow(HasDownArrow)
		.EnableGamepadNavigationMode(EnableGamepadNavigationMode)
		.OnGenerateWidget(BIND_UOBJECT_DELEGATE(SComboBox<TSharedPtr<FString>>::FOnGenerateWidget, HandleGenerateWidget))
		.OnSelectionChanged(BIND_UOBJECT_DELEGATE(SComboBox<TSharedPtr<FString>>::FOnSelectionChanged, HandleSelectionChanged))
		.OnComboBoxOpening(BIND_UOBJECT_DELEGATE(FOnComboBoxOpening, HandleOpening))
		.ScrollBarStyle(&ScrollBarStyle)
		.IsFocusable(bIsFocusable)
		[
			SAssignNew(ComboBoxContent, SBox)
		];
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	if (bShellFocusable)
	{
		StaticCastSharedRef<SAcUiComboBox>(MyComboBox.ToSharedRef())->SetPadStep(
			[WeakThis = TWeakObjectPtr<UAcUiDropdown>(this)](int32 Delta)
			{
				if (UAcUiDropdown* Dropdown = WeakThis.Get())
				{
					Dropdown->Step(Delta);
				}
			});
	}
	if (!IsTemplate() && !IsDesignTime())
	{
		GAcUiBuiltDropdowns.AddUnique(this);
	}
	ApplyAccessibleLabel();
	if (!IsTemplate() && !IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// Text Scale, High Contrast and a theme reload repaint the dropdown (AcTextStyle).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { ApplyTheme(); });
	}
	ApplyTheme();
	return MyComboBox.ToSharedRef();
}

void UAcUiDropdown::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	ApplyTheme();
}

#if WITH_EDITOR
const FText UAcUiDropdown::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
