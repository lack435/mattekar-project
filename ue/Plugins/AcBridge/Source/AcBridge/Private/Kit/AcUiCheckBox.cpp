#include "Kit/AcUiCheckBox.h"

#include "AcBridgeLog.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitSkin.h"
#include "Kit/AcUiKitStyle.h"

#include "Components/PanelSlot.h"
#include "Components/TextBlock.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Input/SCheckBox.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

/** UCheckBox's Slate check box, which draws the shell focus edge just outside itself while it holds the keyboard. */
class SAcUiCheckBox final : public SCheckBox
{
public:
	void Construct(const SCheckBox::FArguments& InArgs)
	{
		SCheckBox::Construct(InArgs);
	}

	/** The focus it holds came from a pointer press: the edge is the keyboard's only (#7714). */
	bool WasFocusedByPointer() const { return bFocusedByPointer; }

	virtual FReply OnFocusReceived(const FGeometry& MyGeometry, const FFocusEvent& InFocusEvent) override
	{
		bFocusedByPointer = InFocusEvent.GetCause() == EFocusCause::Mouse;
		return SCheckBox::OnFocusReceived(MyGeometry, InFocusEvent);
	}

	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
	{
		// A key on a check box a click focused: the keyboard has it now, so its edge shows.
		if (bFocusedByPointer)
		{
			bFocusedByPointer = false;
			Invalidate(EInvalidateWidgetReason::Paint);
		}
		return SCheckBox::OnKeyDown(MyGeometry, InKeyEvent);
	}

	/** The edge below is its only focus mark (#9634). */
	virtual const FSlateBrush* GetFocusBrush() const override { return nullptr; }

	/** Classic's ring round the gem, at rest and under the pointer, for a box of BoxSide (unset: none). */
	void SetClassicRing(const TOptional<FSlateBrush>& InRing, const TOptional<FSlateBrush>& InRingHovered, float BoxSide)
	{
		ClassicRing = InRing;
		ClassicRingHovered = InRingHovered;
		ClassicRingBoxSide = BoxSide;
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	/** #8689: the look and its box (at the check box's leading edge, centred down it), and its painted mark. */
	void SetLook(EAcUiCheckBoxLook InLook, const FVector2D& InBoxExtent, const TOptional<AcUiKitStyle::FCheckBoxMark>& InMark)
	{
		Look = InLook;
		BoxExtent = FVector2f(InBoxExtent);
		Mark = InMark;
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override
	{
		const bool bEnabled = ShouldBeEnabled(bParentEnabled);
		const FVector2f BoxPosition(0.0f, (AllottedGeometry.GetLocalSize().Y - BoxExtent.Y) * 0.5f);
		const bool bOn = IsChecked();
		const AcUiKitSkin::EInteraction Interaction = AcUiKitSkin::GetInteraction(bEnabled, IsPressed(), IsHovered());
		if (const AcUiSkin::FPiece* Piece = AcUiSkin::Find(AcUiKitSkin::CheckFamily(Look),
			AcUiKitSkin::OnOffState(bOn, Interaction)))
		{
			// #8689: the skin's whole box for the state, under the label (the style draws nothing there).
			AcUiSkin::Draw(*Piece, OutDrawElements, LayerId, AllottedGeometry, BoxPosition, BoxExtent,
				ESlateDrawEffect::None, InWidgetStyle.GetColorAndOpacityTint());
			++LayerId;
		}
		int32 Layer = SCheckBox::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId,
			InWidgetStyle, bParentEnabled);
		if (Mark.IsSet())
		{
			Layer = PaintMark(AllottedGeometry, OutDrawElements, Layer, InWidgetStyle, BoxPosition, bOn, bEnabled);
		}
		const TOptional<FSlateBrush>& Ring = IsHovered() ? ClassicRingHovered : ClassicRing;
		if (Ring.IsSet())
		{
			// The box sits at the check box's leading edge, centred down it (SCheckBox's own layout); the ring sits just
			// outside it, where retail's gem art cannot cover it.
			const float Outset = AcUiKitMetrics::ClassicCheckRingOutset;
			const float Outer = ClassicRingBoxSide + 2.0f * Outset;
			const float Top = (AllottedGeometry.GetLocalSize().Y - ClassicRingBoxSide) * 0.5f - Outset;
			++Layer;
			FSlateDrawElement::MakeBox(OutDrawElements, Layer,
				AllottedGeometry.ToPaintGeometry(FVector2f(Outer, Outer), FSlateLayoutTransform(FVector2f(-Outset, Top))),
				&Ring.GetValue(), ESlateDrawEffect::None, Ring->GetTint(InWidgetStyle));
		}
		if ((!HasKeyboardFocus() && !HasAnyUserFocus().IsSet()) || bFocusedByPointer)
		{
			return Layer;
		}
		FocusOutline = AcUiKitStyle::MakeShellFocusOutline(AcUiPresentation::IsHighContrast());
		const float Outset = AcUiKitMetrics::ShellFocusOutset;
		FSlateDrawElement::MakeBox(OutDrawElements, Layer + 1,
			AllottedGeometry.ToInflatedPaintGeometry(FVector2f(Outset, Outset)), &FocusOutline,
			ESlateDrawEffect::None, FocusOutline.GetTint(InWidgetStyle));
		return Layer + 1;
	}

private:
	/** A radio's dot while it is on, or a toggle's knob at the left (off) or the right (on), over its track. */
	int32 PaintMark(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 Layer,
		const FWidgetStyle& InWidgetStyle, const FVector2f& BoxPosition, bool bOn, bool bEnabled) const
	{
		const ESlateDrawEffect Effect = bEnabled ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
		FVector2f DotSize;
		FVector2f DotPosition;
		if (Mark->Look == EAcUiCheckBoxLook::Radio)
		{
			if (!bOn)
			{
				return Layer;
			}
			const float Side = BoxExtent.Y * AcUiKitMetrics::RadioDotShare;
			DotSize = FVector2f(Side, Side);
			DotPosition = BoxPosition + (BoxExtent - DotSize) * 0.5f;
		}
		else
		{
			const float Inset = AcUiKitMetrics::ToggleKnobInset * BoxExtent.Y / AcUiKitMetrics::CheckBoxSize;
			const float Side = FMath::Max(BoxExtent.Y - 2.0f * Inset, 1.0f);
			DotSize = FVector2f(Side, Side);
			DotPosition = BoxPosition + FVector2f(bOn ? BoxExtent.X - Inset - Side : Inset, Inset);
		}
		++Layer;
		FSlateDrawElement::MakeBox(OutDrawElements, Layer,
			AllottedGeometry.ToPaintGeometry(DotSize, FSlateLayoutTransform(DotPosition)), &Mark->Dot, Effect,
			(bOn ? Mark->On : Mark->Off) * InWidgetStyle.GetColorAndOpacityTint());
		return Layer;
	}

	EAcUiCheckBoxLook Look = EAcUiCheckBoxLook::Check;
	FVector2f BoxExtent{FVector2f::ZeroVector};
	TOptional<AcUiKitStyle::FCheckBoxMark> Mark;
	/** The edge's brush, resolved each paint from the contrast in effect (a draw element keeps a pointer to it). */
	mutable FSlateBrush FocusOutline;
	TOptional<FSlateBrush> ClassicRing;
	TOptional<FSlateBrush> ClassicRingHovered;
	float ClassicRingBoxSide = 0.0f;
	bool bFocusedByPointer = false;
};

UAcUiCheckBox::UAcUiCheckBox(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Kit controls never take the keyboard: in-world it stays with the game, so Space (a game
	// key) never toggles a check box (ADR 0046 section 6).
	InitIsFocusable(false);
}

void UAcUiCheckBox::SetLabel(const FText& InLabel)
{
	Label = InLabel;
	EnsureLabel();
	LabelText->SetText(Label);
	ApplyTheme();
}

void UAcUiCheckBox::SetShellFocusable(bool bInShellFocusable, AcTextStyle::EAcTextSurface InShellSurface)
{
	if (MyCheckbox.IsValid())
	{
		// Focusability is the built Slate check box's (SCheckBox reads it once, at construction).
		UE_LOG(LogAcUi, Warning, TEXT("Kit: %s is already built; SetShellFocusable is build time only and was "
			"refused"), *GetPathName());
		return;
	}
	bShellFocusable = bInShellFocusable;
	ShellSurface = InShellSurface;
	InitIsFocusable(bInShellFocusable);
	ApplyTheme();
}

bool UAcUiCheckBox::IsShowingShellFocus() const
{
	return bShellFocusable && MyCheckbox.IsValid() &&
		(MyCheckbox->HasKeyboardFocus() || MyCheckbox->HasAnyUserFocus().IsSet()) &&
		!static_cast<const SAcUiCheckBox*>(MyCheckbox.Get())->WasFocusedByPointer();
}

void UAcUiCheckBox::SetBoxSize(EAcUiCheckBoxSize InBoxSize)
{
	BoxSize = InBoxSize;
	ApplyTheme();
}

void UAcUiCheckBox::SetLook(EAcUiCheckBoxLook InLook)
{
	Look = InLook;
	ApplyTheme();
}

void UAcUiCheckBox::SetPayload(const FAcUiPayload& InPayload)
{
	Payload = InPayload;
}

void UAcUiCheckBox::EnsureLabel()
{
	if (LabelText != nullptr)
	{
		return;
	}
	// Named after the check box (MagicSchool1Label), so text and layout checks say whose label it is.
	LabelText = NewObject<UTextBlock>(this, *FString::Printf(TEXT("%sLabel"), *GetName()), RF_Transient);
	LabelText->SetVisibility(ESlateVisibility::HitTestInvisible);
	if (UPanelSlot* LabelSlot = SetContent(LabelText))
	{
		// Built at run time from Label; never saved with a designer's tree.
		LabelSlot->SetFlags(RF_Transient);
	}
}

void UAcUiCheckBox::ApplyTheme()
{
	const AcUiKitStyle::FCheckBoxPaint Paint = AcUiKitStyle::ResolveCheckBox(AcUiPresentation::IsHighContrast());
	SetWidgetStyle(AcUiKitStyle::MakeCheckBoxStyle(Paint, BoxSize, Look));
	if (MyCheckbox.IsValid())
	{
		static_cast<SAcUiCheckBox*>(MyCheckbox.Get())->SetLook(Look, AcUiKitStyle::CheckBoxBoxExtent(BoxSize, Look),
			AcUiKitStyle::MakeCheckBoxMark(Paint, Look));
		static_cast<SAcUiCheckBox*>(MyCheckbox.Get())->SetClassicRing(
			AcUiKitStyle::MakeClassicCheckRing(Paint, BoxSize, false),
			AcUiKitStyle::MakeClassicCheckRing(Paint, BoxSize, true), AcUiKitStyle::CheckBoxBoxSize(BoxSize));
	}
	if (LabelText != nullptr)
	{
		LabelText->SetFont(AcTextStyle::Font(AcTextStyle::EAcTextRole::Body,
			bShellFocusable ? ShellSurface : AcTextStyle::EAcTextSurface::Hud));
		LabelText->SetColorAndOpacity(FSlateColor(Paint.Label));
	}
}

TSharedRef<SWidget> UAcUiCheckBox::RebuildWidget()
{
	if (!Label.IsEmpty())
	{
		EnsureLabel();
		LabelText->SetText(Label);
	}
	// UCheckBox::RebuildWidget's check box, except that the label fills the width beside the box
	// rather than taking only its own: a label that wraps (GetLabelText) then wraps at the row's
	// width instead of feeding its last wrapped width back as its room. The desired size is the
	// same either way.
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	MyCheckbox = SNew(SAcUiCheckBox)
		.OnCheckStateChanged(BIND_UOBJECT_DELEGATE(FOnCheckStateChanged, SlateOnCheckStateChangedCallback))
		.Style(&GetWidgetStyle())
		.HAlign(HorizontalAlignment)
		.ClickMethod(GetClickMethod())
		.TouchMethod(GetTouchMethod())
		.PressMethod(GetPressMethod())
		.IsFocusable(GetIsFocusable())
		.CheckBoxContentUsesAutoWidth(false);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	if (GetChildrenCount() > 0)
	{
		MyCheckbox->SetContent(GetContentSlot()->Content != nullptr ? GetContentSlot()->Content->TakeWidget()
			: SNullWidget::NullWidget);
	}
	TSharedRef<SWidget> Built = MyCheckbox.ToSharedRef();
	// Every real change comes through the built Slate check box; AddUnique keeps one binding
	// however often the widget is rebuilt.
	OnCheckStateChanged.AddUniqueDynamic(this, &UAcUiCheckBox::HandleCheckStateChanged);
	if (!IsTemplate() && !IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// Text Scale, High Contrast and a theme reload repaint the check box (AcTextStyle).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { ApplyTheme(); });
	}
	ApplyTheme();
	return Built;
}

void UAcUiCheckBox::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	// A designer edit to the label reaches a built check box here.
	if (LabelText != nullptr)
	{
		LabelText->SetText(Label);
	}
	ApplyTheme();
}

void UAcUiCheckBox::HandleCheckStateChanged(bool bIsChecked)
{
	// A copy: a handler may give the check box a new payload.
	const FAcUiPayload Changed = Payload;
	OnCheckChangedPayload.Broadcast(this, bIsChecked, Changed);
	PayloadCheckChanged.Broadcast(*this, bIsChecked, Changed);
}

#if WITH_EDITOR
const FText UAcUiCheckBox::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
