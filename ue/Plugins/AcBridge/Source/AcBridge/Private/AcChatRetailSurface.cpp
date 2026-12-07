#include "AcChatRetailSurface.h"

#include "AcChat.h"
#include "AcChatDomain.h"
#include "AcChatRetailLayout.h"
#include "AcHudPanel.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailPointerPixel.h"
#include "AcUiModel.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/EditableTextBox.h"
#include "Components/Image.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Kit/AcUiTextField.h"
#include "Styling/SlateBrush.h"
#include "Widgets/Input/SEditableText.h"

// The caret's blink half-period: Windows' default caret blink time, which retail's text element follows.
static constexpr double GAcRetailCaretBlinkSeconds = 0.53;
// Where the native entry waits, keyboard focus and all, out of the window's sight: even unseen in place, its box
// and focus visuals would draw over retail's line.
static constexpr float GAcRetailEntryParking = -20000.0f;
// Each tick the opacity moves toward its target by this share of the gap between the resting and active values
// (ChatInterface::ListenToGlobalMessage).
static constexpr float GAcRetailChatOpacityStepShare = 0.05f;

void UAcChatRetailSurface::Bind(UAcChatWidget& InOwner, TSharedPtr<IAcOriginalViewRetailWindow> InWindow,
	int32 InFloatingIndex)
{
	Owner = &InOwner;
	Window = MoveTemp(InWindow);
	FloatingIndex = InFloatingIndex;
	SyncPointerBlocker();
	ShownEntryText.Reset();
	ShownCaretIndex = INDEX_NONE;
	bPressed = false;
	bSelectingLog = false;
	bTalkFocusPressed = false;
	if (WindowImage)
	{
		WindowImage->SetRenderOpacity(RestOpacity);
	}
}

void UAcChatRetailSurface::SetOpacities(float InRest, float InActive)
{
	ActiveOpacity = FMath::Clamp(InActive, 0.0f, 1.0f);
	RestOpacity = FMath::Clamp(InRest, 0.0f, ActiveOpacity);
}

void UAcChatRetailSurface::MakeFloatingEntry()
{
	UAcUiTextField* Entry = WidgetTree->ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(),
		TEXT("FloatingChatEntry"));
	Entry->OnTextChanged.AddUniqueDynamic(this, &UAcChatRetailSurface::HandleFloatingEntryChanged);
	Entry->OnTextCommitted.AddUniqueDynamic(this, &UAcChatRetailSurface::HandleFloatingEntryCommitted);
	AdoptEntry(*Entry);
}

void UAcChatRetailSurface::HandleFloatingEntryChanged(const FText& Text)
{
	if (UAcUiModel::ChatCommandFits(Text.ToString()))
	{
		LastFittingFloatingEntry = Text;
	}
	else if (UEditableTextBox* Entry = Cast<UEditableTextBox>(AdoptedEntry))
	{
		Entry->SetText(LastFittingFloatingEntry);
	}
}

void UAcChatRetailSurface::HandleFloatingEntryCommitted(const FText& Text, ETextCommit::Type CommitMethod)
{
	FAcChatHistory* History = FindFloatingHistory();
	if (!History)
	{
		return;
	}
	History->EndRecall();
	if (UEditableTextBox* Entry = Cast<UEditableTextBox>(AdoptedEntry); Entry && CommitMethod == ETextCommit::OnEnter)
	{
		const FString Draft = Text.ToString();
		if (Owner->SubmitChatEntry(*Entry, Text))
		{
			History->Record(Draft);
		}
	}
}

FAcChatHistory* UAcChatRetailSurface::FindFloatingHistory() const
{
	return Owner && Owner->RetailFloatingHistories.IsValidIndex(FloatingIndex)
		? &Owner->RetailFloatingHistories[FloatingIndex] : nullptr;
}

FReply UAcChatRetailSurface::NativeOnPreviewKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
{
	const FKey Key = InKeyEvent.GetKey();
	FAcChatHistory* History = FindFloatingHistory();
	UAcUiTextField* Entry = Cast<UAcUiTextField>(AdoptedEntry);
	if (!History || !Entry || !Entry->HasKeyboardFocus() || (Key != EKeys::Up && Key != EKeys::Down))
	{
		return Super::NativeOnPreviewKeyDown(InGeometry, InKeyEvent);
	}
	FString Recalled;
	// Down at the newest end of a retail floating history clears the entry.
	const bool bUpdate = Key == EKeys::Up ? History->RecallOlder(FString(), Recalled)
		: History->RecallNewer(Recalled) || !Entry->GetText().IsEmpty();
	if (bUpdate)
	{
		Entry->SetText(FText::FromString(Recalled));
		Entry->MoveCaretToEnd();
	}
	return FReply::Handled();
}

TSharedRef<SWidget> UAcChatRetailSurface::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RetailChatCanvas"));
		WidgetTree->RootWidget = Canvas;
		WindowImage = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("RetailChatImage"));
		WindowImage->SetVisibility(ESlateVisibility::HitTestInvisible);
		WindowImage->SetRenderOpacity(RestOpacity);
		if (UCanvasPanelSlot* ImageSlot = Canvas->AddChildToCanvas(WindowImage))
		{
			ImageSlot->SetAutoSize(true);
		}
		SetVisibility(ESlateVisibility::Visible);
	}
	return Super::RebuildWidget();
}

void UAcChatRetailSurface::AdoptEntry(UWidget& Entry)
{
	if (!Canvas)
	{
		TakeWidget();
	}
	AdoptedEntry = &Entry;
	// The native entry keeps the keyboard and its own editing, parked out of sight; retail's line draws what it holds.
	Entry.SetRenderOpacity(0.0f);
	if (UCanvasPanelSlot* EntrySlot = Canvas->AddChildToCanvas(&Entry))
	{
		// A centre anchor keeps the parked offset out of the hosted canvas's desired size.
		EntrySlot->SetAnchors(FAnchors(0.5f, 0.5f));
		EntrySlot->SetPosition(FVector2D(GAcRetailEntryParking, GAcRetailEntryParking));
	}
	Present();
}

void UAcChatRetailSurface::Present()
{
	SyncPointerBlocker();
	if (!Window || !WindowImage)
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
	FIntRect Line;
	if (AdoptedEntry && Window->FindElementRect(AcChatRetail::Entry, Line))
	{
		if (UCanvasPanelSlot* EntrySlot = Cast<UCanvasPanelSlot>(AdoptedEntry->Slot))
		{
			EntrySlot->SetSize(FVector2D(Line.Size()) * Units);
		}
	}
}

void UAcChatRetailSurface::SyncPointerBlocker()
{
	const UWidget* Frame = GetParent();
	const bool bShown = Window.IsValid() && IsVisible() && Frame && Frame->IsVisible();
	if (bShown == bBlockingPointer)
	{
		return;
	}
	bBlockingPointer = bShown;
	if (bShown)
	{
		UAcHudPanel::RegisterRetailPointerBlocker(this);
	}
	else
	{
		UAcHudPanel::UnregisterRetailPointerBlocker(this);
	}
}

void UAcChatRetailSurface::NativeDestruct()
{
	if (bBlockingPointer)
	{
		UAcHudPanel::UnregisterRetailPointerBlocker(this);
		bBlockingPointer = false;
	}
	Super::NativeDestruct();
}

FIntPoint UAcChatRetailSurface::ToWindowPixel(const FGeometry& Geometry, const FVector2D& ScreenPosition) const
{
	const FVector2D Local = Geometry.AbsoluteToLocal(ScreenPosition);
	return AcRetailPointer::ToWindowPixel(Local, UWidgetLayoutLibrary::GetViewportScale(this));
}

void UAcChatRetailSurface::MirrorEntry(double Now)
{
	const UEditableTextBox* Entry = Cast<UEditableTextBox>(AdoptedEntry);
	if (!Window || !Entry)
	{
		return;
	}
	const FString Text = Entry->GetText().ToString();
	const bool bTextChanged = !Text.Equals(ShownEntryText, ESearchCase::CaseSensitive);
	if (bTextChanged)
	{
		ShownEntryText = Text;
		Window->SetText(AcChatRetail::Entry, Text);
	}
	const bool bFocused = Entry->HasKeyboardFocus();
	int32 CaretIndex = Text.Len();
	if (bFocused && FSlateApplication::IsInitialized())
	{
		// The box gives focus to its single-line Slate editor. Its selection's second location is
		// the cursor even when there is no selection.
		static const FName EditableTextType(TEXT("SEditableText"));
		const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
		if (Focused && Focused->GetType() == EditableTextType)
		{
			const FTextLocation CaretLocation = StaticCastSharedPtr<SEditableText>(Focused)->GetSelection().LocationB;
			CaretIndex = FMath::Clamp(CaretLocation.GetOffset(), 0, Text.Len());
		}
	}
	if (!bFocused || bTextChanged || CaretIndex != ShownCaretIndex)
	{
		ShownCaretIndex = CaretIndex;
		CaretPhaseStart = Now;
	}
	// Retail activates its entry while it has the keyboard (UIElement Activate: state 4).
	Window->SetState(AcChatRetail::Entry, bFocused ? AcChatRetail::EntryActive : AcChatRetail::EntryRest);
	const bool bCaretOn = bFocused && FMath::FloorToInt64((Now - CaretPhaseStart) / GAcRetailCaretBlinkSeconds) % 2 == 0;
	Window->SetTextCaret(AcChatRetail::Entry, bCaretOn ? TOptional<int32>(CaretIndex) : TOptional<int32>());
}

void UAcChatRetailSurface::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (Window)
	{
		const double Now = FPlatformTime::Seconds();
		// A held arrow or track repeats.
		Window->UpdatePointer(Now);
		MirrorEntry(Now);
		UpdateOpacity(IsHovered() || (AdoptedEntry && AdoptedEntry->HasKeyboardFocus()));
		Present();
	}
}

void UAcChatRetailSurface::UpdateOpacity(bool bActive)
{
	if (!WindowImage)
	{
		return;
	}
	const float Current = WindowImage->GetRenderOpacity();
	const float Target = bActive ? ActiveOpacity : RestOpacity;
	const float Step = (ActiveOpacity - RestOpacity) * GAcRetailChatOpacityStepShare;
	// Equal values (no gap) or new values far from the current one: the window takes its target.
	const float Next = Step > 0.0f ? FMath::FInterpConstantTo(Current, Target, 1.0f, Step) : Target;
	if (Next != Current)
	{
		WindowImage->SetRenderOpacity(Next);
	}
}

FReply UAcChatRetailSurface::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton || !Window)
	{
		return FReply::Unhandled();
	}
	const FIntPoint Pixel = ToWindowPixel(InGeometry, InMouseEvent.GetScreenSpacePosition());
	FIntRect MenuBox(0, 0, 0, 0);
	if (Owner && Window->FindElementRect(AcChatRetail::TalkFocusMenu, MenuBox) && MenuBox.Contains(Pixel))
	{
		bTalkFocusPressed = true;
		Window->SetState(AcChatRetail::TalkFocusMenu, 3u);
		Present();
		return FReply::Handled().CaptureMouse(TakeWidget());
	}
	if (Owner)
	{
		Owner->CloseRetailTalkFocus();
	}
	FIntRect Line;
	if (Owner && Window->FindElementRect(AcChatRetail::Entry, Line) && Line.Contains(Pixel))
	{
		// A press on retail's input line activates it, as on the native entry.
		if (FloatingIndex != INDEX_NONE && AdoptedEntry)
		{
			AdoptedEntry->SetKeyboardFocus();
		}
		else
		{
			Owner->FocusEntry();
		}
		return FReply::Handled();
	}
	Window->MovePointer(Pixel);
	const uint32 Captured = Window->PressPointer(FPlatformTime::Seconds());
	bPressed = true;
	FIntRect LogBox(0, 0, 0, 0);
	if (Owner && (Captured == AcChatRetail::Log || Captured == 0) && Window->FindElementRect(AcChatRetail::Log, LogBox) &&
		LogBox.Contains(Pixel) && Window->SelectLogAt(AcChatRetail::Log, Pixel, InMouseEvent.IsShiftDown()))
	{
		bSelectingLog = true;
		if (Owner->OwnerDomain)
		{
			Owner->OwnerDomain->ClearOtherLogSelections(*Owner);
		}
		if (Owner->RetailSurface && Owner->RetailSurface != this)
		{
			Owner->RetailSurface->ClearLogSelection();
		}
		for (UAcChatRetailSurface* Floating : Owner->RetailFloatingSurfaces)
		{
			if (Floating && Floating != this)
			{
				Floating->ClearLogSelection();
			}
		}
	}
	Present();
	return Captured != 0 || bSelectingLog ? FReply::Handled().CaptureMouse(TakeWidget()) : FReply::Handled();
}

FReply UAcChatRetailSurface::NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry,
	const FPointerEvent& InMouseEvent)
{
	if (Window && FloatingIndex == INDEX_NONE && InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		const FIntPoint Pixel = ToWindowPixel(InGeometry, InMouseEvent.GetScreenSpacePosition());
		for (int32 Index = 0; Index < AcChatRetail::FloatingCount; ++Index)
		{
			FIntRect ButtonBox(0, 0, 0, 0);
			if (Window->FindElementRect(AcChatRetail::FirstFloatingButton + static_cast<uint32>(Index), ButtonBox)
				&& ButtonBox.Contains(Pixel))
			{
				// Slate reports a rapid second down separately. The numbered toggle still acts on release.
				return NativeOnMouseButtonDown(InGeometry, InMouseEvent);
			}
		}
	}
	return Super::NativeOnMouseButtonDoubleClick(InGeometry, InMouseEvent);
}

FReply UAcChatRetailSurface::NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton || !Window || !Owner)
	{
		return FReply::Unhandled();
	}
	const FIntPoint Pixel = ToWindowPixel(InGeometry, InMouseEvent.GetScreenSpacePosition());
	if (bTalkFocusPressed)
	{
		bTalkFocusPressed = false;
		Window->SetState(AcChatRetail::TalkFocusMenu, 1u);
		FIntRect MenuBox(0, 0, 0, 0);
		if (Window->FindElementRect(AcChatRetail::TalkFocusMenu, MenuBox) && MenuBox.Contains(Pixel))
		{
			Owner->ToggleRetailTalkFocus();
		}
		Present();
		return FReply::Handled().ReleaseMouseCapture();
	}
	Window->MovePointer(Pixel);
	const uint32 Clicked = Window->ReleasePointer();
	bPressed = false;
	if (bSelectingLog)
	{
		bSelectingLog = false;
		Window->SelectLogAt(AcChatRetail::Log, Pixel, true);
		// Both log surfaces dispatch the tag on release. Speaker replies use the main entry.
		FAcOriginalViewTextTag Tag = Window->FindLogTagAt(AcChatRetail::Log, Pixel);
		if (Owner->OwnerDomain && Tag.PluginId.IsSet())
		{
			FAcChatLink Link;
			Link.Id = Tag.PluginId.GetValue();
			Link.Text = MoveTemp(Tag.Text);
			Owner->OwnerDomain->ClickLink(Link);
		}
		else if (Owner->OwnerDomain && !Tag.Text.IsEmpty())
		{
			Owner->OwnerDomain->BeginTellRecipient(Tag.Text, /*bFromRetailLog=*/true);
		}
	}
	else if (Clicked == AcChatRetail::SendButton)
	{
		if (FloatingIndex != INDEX_NONE)
		{
			if (const UEditableTextBox* Entry = Cast<UEditableTextBox>(AdoptedEntry))
			{
				HandleFloatingEntryCommitted(Entry->GetText(), ETextCommit::OnEnter);
			}
		}
		else
		{
			Owner->SubmitRetailEntry();
		}
	}
	else if (Clicked == AcChatRetail::NewTextIndicator)
	{
		// ChatInterface: the indicator takes the log to its newest line and goes.
		Window->ScrollLogToEnd(AcChatRetail::Log);
		Window->SetState(AcChatRetail::NewTextIndicator, AcChatRetail::NewTextHidden);
	}
	else if (Clicked == AcChatRetail::MaximizeButton)
	{
		Owner->ToggleRetailMaximize();
	}
	else if (FloatingIndex != INDEX_NONE && Clicked == AcChatRetail::FloatingClose)
	{
		Owner->ShowRetailFloatingWindowByPlayer(FloatingIndex, false);
	}
	else if (FloatingIndex == INDEX_NONE && Clicked >= AcChatRetail::FirstFloatingButton &&
		Clicked < AcChatRetail::FirstFloatingButton + AcChatRetail::FloatingCount)
	{
		Owner->ToggleRetailFloatingWindow(static_cast<int32>(Clicked - AcChatRetail::FirstFloatingButton));
	}
	Present();
	return FReply::Handled().ReleaseMouseCapture();
}

FReply UAcChatRetailSurface::NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (Window)
	{
		const FIntPoint Pixel = ToWindowPixel(InGeometry, InMouseEvent.GetScreenSpacePosition());
		Window->MovePointer(Pixel);
		if (bSelectingLog)
		{
			Window->SelectLogAt(AcChatRetail::Log, Pixel, true);
		}
		Present();
	}
	return Super::NativeOnMouseMove(InGeometry, InMouseEvent);
}

FReply UAcChatRetailSurface::NativeOnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	// A notch forward scrolls the log a line toward its top.
	const float Delta = InMouseEvent.GetWheelDelta();
	if (Window && Delta != 0.0f)
	{
		Window->MovePointer(ToWindowPixel(InGeometry, InMouseEvent.GetScreenSpacePosition()));
		if (Window->WheelPointer(Delta > 0.0f ? 1 : -1))
		{
			Present();
			return FReply::Handled();
		}
	}
	return Super::NativeOnMouseWheel(InGeometry, InMouseEvent);
}

void UAcChatRetailSurface::NativeOnMouseLeave(const FPointerEvent& InMouseEvent)
{
	if (Window && !HasMouseCapture())
	{
		CancelPointer();
	}
	Super::NativeOnMouseLeave(InMouseEvent);
}

void UAcChatRetailSurface::NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	CancelPointer();
	Super::NativeOnMouseCaptureLost(CaptureLostEvent);
}

void UAcChatRetailSurface::CancelPointer()
{
	bSelectingLog = false;
	if (Window)
	{
		Window->LeavePointer();
		if (bTalkFocusPressed)
		{
			bTalkFocusPressed = false;
			Window->SetState(AcChatRetail::TalkFocusMenu, 1u);
		}
		if (bPressed)
		{
			Window->ReleasePointer();
			bPressed = false;
		}
		Present();
	}
}

void UAcChatRetailSurface::ClearLogSelection()
{
	bSelectingLog = false;
	if (Window)
	{
		Window->ClearLogSelection(AcChatRetail::Log);
		Present();
	}
}

FString UAcChatRetailSurface::GetLogSelectionText() const
{
	return Window ? Window->GetLogSelectionText(AcChatRetail::Log) : FString();
}
