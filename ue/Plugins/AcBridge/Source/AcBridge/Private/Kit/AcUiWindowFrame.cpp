#include "Kit/AcUiWindowFrame.h"

#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/SAcUiWindowFrame.h"

#include "Components/PanelSlot.h"
#include "Components/PanelWidget.h"
#include "Components/TextBlock.h"
#include "Engine/Texture2D.h"
#include "UObject/SoftObjectPath.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

/** The close glyph: the multiplication sign, which every shipped face carries. */
static constexpr TCHAR GAcUiCloseGlyph = static_cast<TCHAR>(0x00D7);

const FName UAcUiWindowFrame::HeaderActionsSlotName(TEXT("HeaderActions"));
const FName UAcUiWindowFrame::FooterActionsSlotName(TEXT("FooterActions"));

UAcUiWindowFrame::UAcUiWindowFrame(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	TabStrip = CreateDefaultSubobject<UAcUiTabStrip>(TEXT("TabStrip"));
	// The strip sits under the title.
	TabStrip->SetClassicHeadroom(true);
}

void UAcUiWindowFrame::SetHeaderActions(UWidget* InHeaderActions)
{
	SetContentForSlot(HeaderActionsSlotName, InHeaderActions);
}

bool UAcUiWindowFrame::SetLayoutWidth(float Width)
{
	return MyFrame.IsValid() && MyFrame->SetLayoutWidth(Width);
}

void UAcUiWindowFrame::SetFooterActions(UWidget* InFooterActions)
{
	SetContentForSlot(FooterActionsSlotName, InFooterActions);
}

void UAcUiWindowFrame::GetSlotNames(TArray<FName>& SlotNames) const
{
	SlotNames.Add(HeaderActionsSlotName);
	SlotNames.Add(FooterActionsSlotName);
}

UWidget* UAcUiWindowFrame::GetContentForSlot(FName SlotName) const
{
	if (SlotName == HeaderActionsSlotName)
	{
		return HeaderActions.Get();
	}
	return SlotName == FooterActionsSlotName ? FooterActions.Get() : nullptr;
}

void UAcUiWindowFrame::SetContentForSlot(FName SlotName, UWidget* Content)
{
	const bool bHeader = SlotName == HeaderActionsSlotName;
	if (!bHeader && SlotName != FooterActionsSlotName)
	{
		return;
	}
	TObjectPtr<UWidget>& Held = bHeader ? HeaderActions : FooterActions;
	if (Held != nullptr && Held != Content)
	{
		Held->ReleaseSlateResources(true);
	}
	Held = Content;
	if (bHeader)
	{
		// #7687: the header actions' buttons are title-bar controls, as the close is (Classic draws them on bar art).
		MarkTitleBarControls(Content);
	}
	if (MyFrame.IsValid())
	{
		const TSharedRef<SWidget> Slate = Held != nullptr ? Held->TakeWidget() : SNullWidget::NullWidget;
		if (bHeader)
		{
			MyFrame->SetHeaderActions(Slate);
		}
		else
		{
			MyFrame->SetFooterActions(Slate);
		}
	}
}

void UAcUiWindowFrame::MarkTitleBarControls(UWidget* Widget)
{
	if (UAcUiButton* Button = Cast<UAcUiButton>(Widget))
	{
		Button->SetTitleBarControl(true);
		return;
	}
	if (const UPanelWidget* Panel = Cast<UPanelWidget>(Widget))
	{
		for (int32 Index = 0; Index < Panel->GetChildrenCount(); ++Index)
		{
			MarkTitleBarControls(Panel->GetChildAt(Index));
		}
	}
}

void UAcUiWindowFrame::SetTitle(const FText& InTitle)
{
	Title = InTitle;
	if (TitleText != nullptr)
	{
		TitleText->SetText(Title);
	}
	ApplyCloseAccessibleLabel();
}

void UAcUiWindowFrame::SetStatus(const FText& InStatus, EAcUiTone InTone)
{
	Status = InStatus;
	StatusTone = InTone;
	ApplyStatus();
}

void UAcUiWindowFrame::SetStatusTooltip(const FText& InTooltip)
{
	StatusTooltip = InTooltip;
	ApplyStatus();
}

void UAcUiWindowFrame::SetShowClose(bool bInShowClose)
{
	bShowClose = bInShowClose;
	if (CloseButton != nullptr)
	{
		CloseButton->SetVisibility(bShowClose ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
}

void UAcUiWindowFrame::SetShowResizeGrip(bool bShow)
{
	bShowResizeGrip = bShow;
	if (MyFrame.IsValid())
	{
		MyFrame->SetShowResizeGrip(bShowResizeGrip);
	}
}

void UAcUiWindowFrame::SetDockedEdges(TConstArrayView<FAcUiFrameSeam> InSeams, bool bInDrawsSeamLine)
{
	Seams = TArray<FAcUiFrameSeam>(InSeams);
	bDrawsSeamLine = bInDrawsSeamLine;
	if (MyFrame.IsValid())
	{
		MyFrame->SetSeams(Seams, bDrawsSeamLine);
	}
}

void UAcUiWindowFrame::SetDockTarget(const FAcUiFrameSeam& Target)
{
	DockTarget = Target;
	bHasDockTarget = true;
	if (MyFrame.IsValid())
	{
		MyFrame->SetDockTarget(&DockTarget);
	}
}

void UAcUiWindowFrame::ClearDockTarget()
{
	bHasDockTarget = false;
	if (MyFrame.IsValid())
	{
		MyFrame->SetDockTarget(nullptr);
	}
}

bool UAcUiWindowFrame::GetDockTarget(FAcUiFrameSeam& OutTarget) const
{
	OutTarget = DockTarget;
	return bHasDockTarget;
}

namespace AcUiWindowFrameIdentity
{
	/** A window's `window.*` token and menu bar glyph (null: none); a panel not listed has neither. */
	struct FIdentity
	{
		const TCHAR* Token = nullptr;
		const TCHAR* Glyph = nullptr;
	};

	static FIdentity Find(FName PanelId)
	{
		static const TMap<FName, FIdentity> Identities = {
			{TEXT("Inventory"), {TEXT("window.inventory"), TEXT("Inventory")}},
			{TEXT("ExternalContainer"), {TEXT("window.inventory"), nullptr}},
			{TEXT("CraftingSalvage"), {TEXT("window.inventory"), nullptr}},
			{TEXT("Trade"), {TEXT("window.inventory"), nullptr}},
			{TEXT("CharacterSheet"), {TEXT("window.character"), TEXT("Character")}},
			{TEXT("Magic"), {TEXT("window.magic"), TEXT("Magic")}},
			{TEXT("Social"), {TEXT("window.social"), TEXT("Social")}},
			{TEXT("Vendor"), {TEXT("window.vendor"), TEXT("Inventory")}},
			{TEXT("Journal"), {TEXT("window.journal"), TEXT("Journal")}},
			{TEXT("Map"), {TEXT("window.map"), TEXT("Map")}},
		};
		const FIdentity* Found = Identities.Find(PanelId);
		return Found ? *Found : FIdentity();
	}

	/** The header icon's size in layout units. */
	static constexpr float GlyphSize = 18.0f;
}

void UAcUiWindowFrame::SetIdentityPanel(FName InPanelId)
{
	if (IdentityPanelId != InPanelId)
	{
		IdentityPanelId = InPanelId;
		ApplyTheme();
	}
}

FAcUiWindowFramePaint UAcUiWindowFrame::ResolvePaint(bool bHighContrast, FName PanelId)
{
	FAcUiWindowFramePaint Paint = ResolvePaint(bHighContrast);
	const AcUiWindowFrameIdentity::FIdentity Identity = AcUiWindowFrameIdentity::Find(PanelId);
	if (Identity.Token)
	{
		const FLinearColor Accent = AcUiTheme::Get().Get(Identity.Token, bHighContrast);
		Paint.Rule = Accent;
		// #7636: Mattekar sets the title in the window's own colour too. Classic keeps its gold title.
		if (AcUiTheme::GetStyle() != EAcUiStyle::Classic)
		{
			Paint.Title = Accent;
		}
	}
	return Paint;
}

FAcUiWindowFramePaint UAcUiWindowFrame::ResolvePaint(bool bHighContrast)
{
	using AcTextStyle::EAcPaletteRole;
	const auto Role = [bHighContrast](EAcPaletteRole InRole, float Alpha = -1.0f)
	{
		FLinearColor Color = AcTextStyle::PaletteColor(InRole, bHighContrast);
		Color.A = Alpha >= 0.0f ? Alpha : Color.A;
		return Color;
	};
	FAcUiWindowFramePaint Paint;
	Paint.Fill = Role(EAcPaletteRole::Panel);
	Paint.Edge = Role(EAcPaletteRole::Accent, 0.35f);
	Paint.Rule = Role(EAcPaletteRole::Accent);
	Paint.Title = Role(EAcPaletteRole::Text);
	Paint.Grip = Role(EAcPaletteRole::Accent, 0.84f);
	Paint.DockTarget = AcUiTheme::Get().Get(TEXT("color.selectionEdge"), bHighContrast);
	// The close control paints as the kit's Icon role: closing a window is not dangerous, so it
	// never uses red (ADR 0046 section 3).
	const AcUiKitStyle::FButtonPaint Close = AcUiKitStyle::ResolveButton(EAcUiButtonRole::Icon, bHighContrast);
	Paint.CloseGlyph = Close.Label;
	Paint.CloseGlyphHovered = Close.LabelHovered;
	Paint.CloseHoverFill = Close.HoverFill;
	return Paint;
}

void UAcUiWindowFrame::EnsureChrome()
{
	if (TitleText == nullptr)
	{
		TitleText = NewObject<UTextBlock>(this, TEXT("WindowTitle"), RF_Transient);
		TitleText->SetVisibility(ESlateVisibility::HitTestInvisible);
	}
	if (CloseButton == nullptr)
	{
		// A kit button in the Icon role: it never takes the keyboard, which in-world stays with
		// the game, and repaints itself. Tooling and the tests find it by this name.
		CloseButton = NewObject<UAcUiButton>(this, TEXT("WindowClose"), RF_Transient);
		CloseButton->SetRole(EAcUiButtonRole::Icon);
		CloseButton->SetTitleBarControl(true);
		CloseButton->SetLabel(FText::FromString(FString::Chr(GAcUiCloseGlyph)));
		CloseButton->OnClicked.AddUniqueDynamic(this, &UAcUiWindowFrame::HandleCloseClicked);
		ApplyCloseAccessibleLabel();
	}
	if (StatusText == nullptr)
	{
		StatusText = NewObject<UTextBlock>(this, TEXT("WindowStatus"), RF_Transient);
		StatusText->SetAutoWrapText(true);
		ApplyStatus();
	}
}

void UAcUiWindowFrame::ApplyCloseAccessibleLabel()
{
	if (CloseButton == nullptr || IsTemplate())
	{
		return;
	}
	CloseButton->SetAccessibleLabel(Title.IsEmpty() ? LOCTEXT("CloseWindow", "Close")
		: FText::Format(LOCTEXT("CloseNamedWindow", "Close {0}"), Title));
}

void UAcUiWindowFrame::ApplyStatus()
{
	if (StatusText == nullptr)
	{
		return;
	}
	StatusText->SetText(Status);
	// Hit-testable only for its tooltip: otherwise the pointer passes through to the frame.
	StatusText->SetVisibility(Status.IsEmpty() ? ESlateVisibility::Collapsed
		: StatusTooltip.IsEmpty() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Visible);
	if (!IsTemplate())
	{
		UAcTooltipWidget::Apply(StatusText, Status.IsEmpty() ? FText::GetEmpty() : StatusTooltip);
	}
	StatusText->SetFont(AcTextStyle::Font(AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud));
	StatusText->SetColorAndOpacity(FSlateColor(AcUiKitStyle::ToneColor(StatusTone, AcUiPresentation::IsHighContrast())));
	if (MyFrame.IsValid())
	{
		MyFrame->SetStatusShown(!Status.IsEmpty());
	}
}

TSharedRef<SWidget> UAcUiWindowFrame::RebuildWidget()
{
	EnsureChrome();
	TSharedPtr<SWidget> Tabs;
	if (TabStrip != nullptr)
	{
		Tabs = TabStrip->TakeWidget();
	}
	// #7636: the header icon before the title (collapsed unless the style shows one).
	const TSharedRef<SWidget> TitleRow = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.0f, 0.0f, 6.0f, 0.0f)
		[
			SAssignNew(IdentityImage, SImage)
			.Image(&IdentityBrush)
			.Visibility(EVisibility::Collapsed)
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.VAlign(VAlign_Center)
		[
			TitleText->TakeWidget()
		];
	MyFrame = SNew(SAcUiWindowFrame)
		.Title(TitleRow)
		.HeaderActions(HeaderActions != nullptr ? HeaderActions->TakeWidget() : TSharedPtr<SWidget>())
		.FooterActions(FooterActions != nullptr ? FooterActions->TakeWidget() : TSharedPtr<SWidget>())
		.Close(CloseButton->TakeWidget())
		.Tabs(Tabs)
		.Status(StatusText->TakeWidget());
	if (const UPanelSlot* ContentSlot = GetContentSlot();
		ContentSlot != nullptr && ContentSlot->Content != nullptr)
	{
		MyFrame->SetBody(ContentSlot->Content->TakeWidget());
	}
	MyFrame->SetSeams(Seams, bDrawsSeamLine);
	MyFrame->SetDockTarget(bHasDockTarget ? &DockTarget : nullptr);
	MyFrame->SetStatusShown(!Status.IsEmpty());
	if (!PresentationRefreshHandle.IsValid() && !IsTemplate())
	{
		// Text Scale, High Contrast and a theme reload repaint the frame (AcTextStyle).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { ApplyTheme(); });
	}
	return MyFrame.ToSharedRef();
}

void UAcUiWindowFrame::OnSlotAdded(UPanelSlot* InSlot)
{
	if (MyFrame.IsValid() && InSlot != nullptr && InSlot->Content != nullptr)
	{
		MyFrame->SetBody(InSlot->Content->TakeWidget());
	}
}

void UAcUiWindowFrame::OnSlotRemoved(UPanelSlot* InSlot)
{
	(void)InSlot;
	if (MyFrame.IsValid())
	{
		MyFrame->SetBody(SNullWidget::NullWidget);
	}
}

void UAcUiWindowFrame::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	if (TitleText != nullptr)
	{
		TitleText->SetText(Title);
	}
	ApplyCloseAccessibleLabel();
	SetShowClose(bShowClose);
	SetShowResizeGrip(bShowResizeGrip);
	ApplyTheme();
}

void UAcUiWindowFrame::ApplyTheme()
{
	const FAcUiWindowFramePaint Paint = ResolvePaint(AcUiPresentation::IsHighContrast(), IdentityPanelId);
	if (TitleText != nullptr)
	{
		TitleText->SetFont(AcTextStyle::Font(AcTextStyle::EAcTextRole::WindowTitle, AcTextStyle::EAcTextSurface::Hud));
		TitleText->SetColorAndOpacity(FSlateColor(Paint.Title));
		// #7636: retail centres a window's title in its box.
		TitleText->SetJustification(AcUiTheme::GetStyle() == EAcUiStyle::Classic ? ETextJustify::Center : ETextJustify::Left);
	}
	if (IdentityImage.IsValid())
	{
		const AcUiWindowFrameIdentity::FIdentity Identity = AcUiWindowFrameIdentity::Find(IdentityPanelId);
		IdentityGlyph = nullptr;
		if (Identity.Glyph && AcUiTheme::GetStyle() != EAcUiStyle::Classic)
		{
			const FString Name = FString::Printf(TEXT("T_MenuBar_%s"), Identity.Glyph);
			IdentityGlyph = Cast<UTexture2D>(FSoftObjectPath(FString::Printf(TEXT("/Game/Mattekar/UI/MenuBarIcons/%s.%s"),
				*Name, *Name)).TryLoad());
		}
		IdentityBrush.SetResourceObject(IdentityGlyph);
		IdentityBrush.ImageSize = FVector2D(AcUiWindowFrameIdentity::GlyphSize, AcUiWindowFrameIdentity::GlyphSize);
		IdentityBrush.DrawAs = ESlateBrushDrawType::Image;
		IdentityBrush.TintColor = FSlateColor(Paint.Rule);
		IdentityImage->SetVisibility(IdentityGlyph ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
		IdentityImage->Invalidate(EInvalidateWidgetReason::Paint);
	}
	// The close control (a kit button) repaints itself.
	ApplyStatus();
	if (MyFrame.IsValid())
	{
		MyFrame->SetPaint(Paint);
		MyFrame->SetClassicPanel(IdentityPanelId);
	}
}

void UAcUiWindowFrame::HandleCloseClicked()
{
	OnCloseClicked.Broadcast();
	CloseRequested.Broadcast();
}

FSlateRect UAcUiWindowFrame::GetTitleBarRect() const
{
	return MyFrame.IsValid() ? MyFrame->GetTitleBarRect() : FSlateRect(0.0f, 0.0f, 0.0f, 0.0f);
}

bool UAcUiWindowFrame::IsUnder(const UWidget* Widget, const FVector2D& ScreenPosition)
{
	return Widget != nullptr && Widget->IsVisible() && Widget->GetCachedGeometry().GetLocalSize().X > 0.0f &&
		Widget->GetCachedGeometry().IsUnderLocation(ScreenPosition);
}

bool UAcUiWindowFrame::LeftEdgeOf(const UWidget* Widget, double& OutLeft)
{
	if (Widget == nullptr || !Widget->IsVisible() || Widget->GetCachedGeometry().GetLocalSize().X <= 0.0f)
	{
		return false;
	}
	OutLeft = Widget->GetCachedGeometry().GetAbsolutePosition().X;
	return true;
}

bool UAcUiWindowFrame::IsTitleDragHit(const FVector2D& ScreenPosition) const
{
	const FSlateRect Rect = GetTitleBarRect();
	if (Rect.GetSize().X <= 0.0f || !Rect.ContainsPoint(ScreenPosition))
	{
		return false;
	}
	// The header actions and the close control sit in the title row and keep their own presses:
	// the whole header actions widget, gaps between its buttons included.
	return !IsUnder(HeaderActions, ScreenPosition) && !IsUnder(CloseButton, ScreenPosition);
}

bool UAcUiWindowFrame::IsResizeGripHit(const FVector2D& ScreenPosition) const
{
	const FSlateRect Rect = MyFrame.IsValid() ? MyFrame->GetResizeGripRect() : FSlateRect(0.0f, 0.0f, 0.0f, 0.0f);
	return Rect.GetSize().X > 0.0f && Rect.ContainsPoint(ScreenPosition);
}

bool UAcUiWindowFrame::FindTitleDragPoint(FVector2D& OutScreenPosition) const
{
	const FSlateRect Rect = GetTitleBarRect();
	if (Rect.GetSize().X <= 0.0f || Rect.GetSize().Y <= 0.0f)
	{
		return false;
	}
	double Right = Rect.Right;
	for (const UWidget* Control : {static_cast<const UWidget*>(HeaderActions.Get()),
		static_cast<const UWidget*>(CloseButton.Get())})
	{
		double Left = 0.0;
		if (LeftEdgeOf(Control, Left))
		{
			Right = FMath::Min(Right, Left);
		}
	}
	// Three quarters of the way across: past the title text, short of the header actions and close.
	OutScreenPosition = FVector2D(Rect.Left + (Right - Rect.Left) * 0.75, Rect.Top + Rect.GetSize().Y * 0.4);
	return IsTitleDragHit(OutScreenPosition);
}

bool UAcUiWindowFrame::FindResizeGripPoint(FVector2D& OutScreenPosition) const
{
	const FSlateRect Rect = MyFrame.IsValid() ? MyFrame->GetResizeGripRect() : FSlateRect(0.0f, 0.0f, 0.0f, 0.0f);
	if (Rect.GetSize().X <= 0.0f || Rect.GetSize().Y <= 0.0f)
	{
		return false;
	}
	OutScreenPosition = FVector2D(Rect.GetCenter());
	return IsResizeGripHit(OutScreenPosition);
}

void UAcUiWindowFrame::ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const
{
	for (UWidget* Widget : {static_cast<UWidget*>(TitleText.Get()), static_cast<UWidget*>(CloseButton.Get()),
		static_cast<UWidget*>(StatusText.Get())})
	{
		if (Widget != nullptr)
		{
			Visitor(*Widget);
		}
	}
	// The strip's tabs are listed as the frame's own, so a plain Tab0 means the frame's tab.
	if (TabStrip != nullptr)
	{
		TabStrip->ForEachTabButton([&Visitor](UButton& Button) { Visitor(Button); });
	}
}

void UAcUiWindowFrame::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	if (bReleaseChildren)
	{
		for (UWidget* Widget : {static_cast<UWidget*>(TitleText.Get()), static_cast<UWidget*>(CloseButton.Get()),
			static_cast<UWidget*>(StatusText.Get()), static_cast<UWidget*>(TabStrip.Get()),
			static_cast<UWidget*>(HeaderActions.Get()), static_cast<UWidget*>(FooterActions.Get())})
		{
			if (Widget != nullptr)
			{
				Widget->ReleaseSlateResources(true);
			}
		}
	}
	MyFrame.Reset();
	IdentityImage.Reset();
}

#if WITH_EDITOR
const FText UAcUiWindowFrame::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
