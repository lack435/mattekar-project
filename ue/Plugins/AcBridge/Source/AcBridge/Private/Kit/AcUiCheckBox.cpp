#include "Kit/AcUiCheckBox.h"

#include "AcBridgeLog.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiKitMetrics.h"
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

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override
	{
		const int32 Layer = SCheckBox::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId,
			InWidgetStyle, bParentEnabled);
		if (!HasKeyboardFocus() && !HasAnyUserFocus().IsSet())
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
	/** The edge's brush, resolved each paint from the contrast in effect (a draw element keeps a pointer to it). */
	mutable FSlateBrush FocusOutline;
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
		(MyCheckbox->HasKeyboardFocus() || MyCheckbox->HasAnyUserFocus().IsSet());
}

void UAcUiCheckBox::SetBoxSize(EAcUiCheckBoxSize InBoxSize)
{
	BoxSize = InBoxSize;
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
	SetWidgetStyle(AcUiKitStyle::MakeCheckBoxStyle(Paint, BoxSize));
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
