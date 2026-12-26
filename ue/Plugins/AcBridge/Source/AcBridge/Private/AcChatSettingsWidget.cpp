#include "AcChatSettingsWidget.h"

#include "AcChatDomain.h"
#include "AcServerFeatures.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "AcUiThemeLegibility.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiColorWheel.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Framework/Application/SlateApplication.h"

#define LOCTEXT_NAMESPACE "MattekarChatSettings"

static const FName GAcChatSettingsId(TEXT("ChatSettings"));
/** The size before the registry gives one (it always does for ChatSettings). */
static const FVector2D GAcChatSettingsFallbackSize(640.0, 480.0);
/** The editor column's width: the wheel and its strip, with room around them. */
static constexpr float GAcChatSettingsEditorWidth = 220.0f;

UAcChatSettingsWidget::UAcChatSettingsWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = GAcChatSettingsId;
}

void UAcChatSettingsWidget::SetChatDomain(UAcChatDomain* InDomain)
{
	if (Domain != nullptr)
	{
		Domain->OnChatColorsChanged().RemoveAll(this);
	}
	Domain = InDomain;
	if (Domain != nullptr)
	{
		Domain->OnChatColorsChanged().AddUObject(this, &UAcChatSettingsWidget::Refresh);
	}
	Refresh();
}

void UAcChatSettingsWidget::SetSettingsOpen(bool bOpen)
{
	if (!bOpen && bSettingsOpen)
	{
		// Closing answers a pending Reset all no, and gives back a field still typing.
		if (ResetPrompt != nullptr)
		{
			ResetPrompt->Dismiss();
		}
		if (ColorField != nullptr && ColorField->HasKeyboardFocus() && FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().SetAllUserFocusToGameViewport();
		}
	}
	bSettingsOpen = bOpen;
	// Only the frame takes clicks; the viewport-sized root passes the rest through (ADR 0046 P2).
	SetVisibility(bSettingsOpen ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	if (bSettingsOpen)
	{
		Refresh();
	}
}

void UAcChatSettingsWidget::SelectKind(EAcChatKind Kind)
{
	SelectedKind = Kind;
	Refresh();
}

void UAcChatSettingsWidget::NativeConstruct()
{
	Super::NativeConstruct();
	ApplyScrollBarTheme();
	ApplyFooterSpacing();
	// #2475: both lists keep their scroll bar's room (the editor scrolls only while its warning shows).
	for (UScrollBox* Scroll : {KindsScroll.Get(), EditorScroll.Get()})
	{
		if (Scroll)
		{
			KeepScrollBarRoom(*Scroll);
		}
	}
	if (!PresentationRefreshHandle.IsValid())
	{
		// A contrast or theme change repaints the swatches, the preview, the warning and the scroll bars.
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]()
		{
			ApplyFooterSpacing();
			if (ApplyScrollBarTheme())
			{
				for (UScrollBox* Scroll : {KindsScroll.Get(), EditorScroll.Get()})
				{
					if (Scroll)
					{
						KeepScrollBarRoom(*Scroll);
					}
				}
			}
			RequestLayoutSettle();
			Refresh();
		});
	}
	SetSettingsOpen(bSettingsOpen);
}

void UAcChatSettingsWidget::NativeDestruct()
{
	AcTextStyle::OnPresentationRefresh().Remove(PresentationRefreshHandle);
	PresentationRefreshHandle.Reset();
	Super::NativeDestruct();
}

bool UAcChatSettingsWidget::ApplyScrollBarTheme()
{
	bool bChanged = false;
	const auto SyncScroll = [&bChanged](UScrollBox* Scroll, bool& bSkinned)
	{
		if (!Scroll)
		{
			return;
		}
		if (AcUiKitStyle::ApplyScrollBarSkin(*Scroll, EAcUiScrollLook::Standard))
		{
			bChanged |= !bSkinned;
			bSkinned = true;
			return;
		}
		if (!bSkinned)
		{
			return;
		}
		bSkinned = false;
		bChanged = true;
		const UScrollBox* Defaults = GetDefault<UScrollBox>();
		Scroll->SetWidgetBarStyle(Defaults->GetWidgetBarStyle());
		Scroll->SetScrollbarThickness(Defaults->GetScrollbarThickness());
	};
	SyncScroll(KindsScroll, bKindsScrollSkinned);
	SyncScroll(EditorScroll, bEditorScrollSkinned);
	return bChanged;
}

TSharedRef<SWidget> UAcChatSettingsWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("ChatSettingsCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(GAcChatSettingsId);
		const FVector2D DefaultSize = Descriptor != nullptr && Descriptor->DefaultSize.X > 0.0
			? Descriptor->DefaultSize : GAcChatSettingsFallbackSize;
		const FVector2D MinSize = Descriptor != nullptr && Descriptor->MinSize.X > 0.0 ? Descriptor->MinSize : DefaultSize;
		Frame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ChatSettingsFrame"));
		Frame->SetWidthOverride(static_cast<float>(DefaultSize.X));
		Frame->SetHeightOverride(static_cast<float>(DefaultSize.Y));
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			// Where the window manager has no placement for it: the middle of the viewport.
			FrameSlot->SetAnchors(FAnchors(0.5f, 0.5f));
			FrameSlot->SetAlignment(FVector2D(0.5, 0.5));
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);
		SetHudResizableRoot(Frame, MinSize);
		WindowChrome = WidgetTree->ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(),
			TEXT("ChatSettingsWindowFrame"));
		WindowChrome->SetTitle(LOCTEXT("Title", "Chat Settings"));
		Frame->AddChild(WindowChrome);
		// The colours over the combat options, which stay in view whatever the kind list scrolls to.
		UVerticalBox* Content = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ChatSettingsContent"));
		WindowChrome->AddChild(Content);
		UHorizontalBox* Body = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("ChatSettingsBody"));
		if (UVerticalBoxSlot* BodySlot = Content->AddChildToVerticalBox(Body))
		{
			BodySlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		if (UHorizontalBoxSlot* ListSlot = Body->AddChildToHorizontalBox(BuildKindList()))
		{
			ListSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		if (UHorizontalBoxSlot* EditorSlot = Body->AddChildToHorizontalBox(BuildEditor()))
		{
			EditorSlot->SetPadding(FMargin(12.0f, 0.0f, 0.0f, 0.0f));
		}
		if (UVerticalBoxSlot* OptionsSlot = Content->AddChildToVerticalBox(BuildCombatOptions()))
		{
			OptionsSlot->SetPadding(FMargin(0.0f, 10.0f, 0.0f, 0.0f));
		}
		WindowChrome->SetFooterActions(BuildFooter());
	}
	TSharedRef<SWidget> Built = Super::RebuildWidget();
	ApplyScrollBarTheme();
	ApplyFooterSpacing();
	Refresh();
	return Built;
}

bool UAcChatSettingsWidget::NativeSettleMeasure()
{
	if (!Frame || !EditorScroll || !EditorBox)
	{
		return false;
	}
	FGeometry FrameGeometry;
	FGeometry ScrollGeometry;
	if (!FindSettleGeometry(*Frame, FrameGeometry) || !FindSettleGeometry(*EditorScroll, ScrollGeometry))
	{
		return false;
	}
	const float FrameHeight = static_cast<float>(FrameGeometry.GetLocalSize().Y);
	const float ScrollHeight = static_cast<float>(ScrollGeometry.GetLocalSize().Y);
	if (FrameHeight <= 1.0f || ScrollHeight <= 1.0f)
	{
		return false;
	}
	const float Overhead = FMath::Max(0.0f, FrameHeight - ScrollHeight);
	const float EditorDesired = static_cast<float>(EditorBox->GetDesiredSize().Y);
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(GAcChatSettingsId);
	const float DefaultHeight = static_cast<float>(Descriptor != nullptr && Descriptor->DefaultSize.Y > 0.0
		? Descriptor->DefaultSize.Y : GAcChatSettingsFallbackSize.Y);
	// Keep Mattekar and Classic at their exact default height at 1.0 Text Scale; under ACUI or elevated Text Scale,
	// grow up to 680 units when the editor (including the chat preview) would otherwise clip in EditorScroll.
	if (AcUiTheme::Get().Refs.Size.QuestionPaddingY <= 0.0f && AcUiPresentation::GetTextScale() <= 1.01f)
	{
		return ApplyContentFittedHeight(DefaultHeight);
	}
	const float NeededHeight = FMath::CeilToFloat(Overhead + EditorDesired + 4.0f);
	const float TargetHeight = FMath::Clamp(FMath::Max(DefaultHeight, NeededHeight), DefaultHeight, 680.0f);
	return ApplyContentFittedHeight(TargetHeight);
}

UWidget* UAcChatSettingsWidget::BuildKindList()
{
	KindsScroll = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("ChatSettingsKinds"));
	KindsScroll->SetAnimateWheelScrolling(false);
	UVerticalBox* List = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ChatSettingsKindList"));
	KindsScroll->AddChild(List);
	TArray<FAcUiListColumn> Columns;
	FAcUiListColumn& Swatch = Columns.AddDefaulted_GetRef();
	Swatch.Kind = EAcUiCellKind::Icon;
	Swatch.FixedWidth = AcUiKitMetrics::ListIconSize + 6.0f;
	Columns.AddDefaulted();
	FAcUiListColumn& Note = Columns.AddDefaulted_GetRef();
	Note.FixedWidth = 64.0f;
	Note.Align = HAlign_Right;
	KindRows.Reset();
	RowKinds.Reset();
	// The filter menu's sections, in one column: Chat, Game, Channels, Combat.
	for (const TArray<FAcChatKindSection>& Sections : AcChatTabs::KindColumns())
	{
		for (const FAcChatKindSection& Section : Sections)
		{
			if (!Section.bHasColors)
			{
				continue;
			}
			FString HeadingName = Section.HeadingName;
			HeadingName.ReplaceInline(TEXT("ChatFilter"), TEXT("ChatSettings"));
			UTextBlock* Heading = AcTextStyle::MakeText(WidgetTree, FName(*HeadingName), Section.Heading,
				AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud);
			AcTextStyle::RegisterTextColor(Heading, AcTextStyle::EAcPaletteRole::TextMuted);
			if (UVerticalBoxSlot* HeadingSlot = List->AddChildToVerticalBox(Heading))
			{
				HeadingSlot->SetPadding(FMargin(0.0f, KindRows.IsEmpty() ? 0.0f : 8.0f, 0.0f, 2.0f));
			}
			for (const FAcChatKindRow& Kind : Section.Rows)
			{
				UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
					FName(*FString::Printf(TEXT("ChatSettingsRow%d"), KindRows.Num())));
				Row->SetColumns(Columns);
				Row->SetCells({FText::GetEmpty(), Kind.Label, FText::GetEmpty()});
				Row->SetCellTone(2, EAcUiTone::Muted);
				FAcUiPayload Payload;
				Payload.Aux = static_cast<int32>(Kind.Kind);
				Row->SetPayload(Payload);
				Row->OnPayloadClicked().AddUObject(this, &UAcChatSettingsWidget::HandleRowClicked);
				if (UVerticalBoxSlot* RowSlot = List->AddChildToVerticalBox(Row))
				{
					RowSlot->SetPadding(FMargin(0.0f, 0.0f, 4.0f, 2.0f));
				}
				KindRows.Add(Row);
				RowKinds.Add(Kind.Kind);
			}
		}
	}
	return KindsScroll;
}

UWidget* UAcChatSettingsWidget::BuildEditor()
{
	USizeBox* Width = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ChatSettingsEditorWidth"));
	Width->SetWidthOverride(GAcChatSettingsEditorWidth);
	// A large Text Scale makes the editor taller than a small window: it scrolls, never spills onto the footer.
	EditorScroll = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("ChatSettingsEditorScroll"));
	EditorScroll->SetAnimateWheelScrolling(false);
	Width->AddChild(EditorScroll);
	EditorBox = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ChatSettingsEditor"));
	EditorScroll->AddChild(EditorBox);
	KindName = AcTextStyle::MakeText(WidgetTree, TEXT("ChatSettingsKindName"), FText::GetEmpty(),
		AcTextStyle::EAcTextRole::Heading, AcTextStyle::EAcTextSurface::Hud);
	EditorBox->AddChildToVerticalBox(KindName);
	Wheel = WidgetTree->ConstructWidget<UAcUiColorWheel>(UAcUiColorWheel::StaticClass(), TEXT("ChatSettingsWheel"));
	Wheel->OnColorChanged().AddUObject(this, &UAcChatSettingsWidget::HandleWheelChanged);
	if (UVerticalBoxSlot* WheelSlot = EditorBox->AddChildToVerticalBox(Wheel))
	{
		WheelSlot->SetHorizontalAlignment(HAlign_Center);
		WheelSlot->SetPadding(FMargin(0.0f, 8.0f));
	}
	// The keyboard's (and tooling's) way to a colour: "#rrggbb", applied on Enter.
	ColorField = WidgetTree->ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(), TEXT("ChatSettingsColor"));
	ColorField->SetPlaceholder(LOCTEXT("ColorPlaceholder", "#rrggbb"));
	ColorField->OnTextCommitted.AddUniqueDynamic(this, &UAcChatSettingsWidget::HandleFieldCommitted);
	EditorBox->AddChildToVerticalBox(ColorField);
	// The warning right under the field, where a large Text Scale still shows it; then the preview.
	Warning = AcTextStyle::MakeText(WidgetTree, TEXT("ChatSettingsWarning"),
		LOCTEXT("HardToRead", "This color may be hard to read on the chat background."),
		AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud);
	AcTextStyle::RegisterTextColor(Warning, AcTextStyle::EAcPaletteRole::Warning);
	Warning->SetAutoWrapText(true);
	Warning->SetVisibility(ESlateVisibility::Collapsed);
	if (UVerticalBoxSlot* WarningSlot = EditorBox->AddChildToVerticalBox(Warning))
	{
		WarningSlot->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 0.0f));
	}
	// A line in the colour, on the chat log's own ground.
	PreviewGround = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("ChatSettingsPreview"));
	AcTextStyle::RegisterBrushColor(PreviewGround, AcTextStyle::EAcPaletteRole::PanelInset, AcUiThemeLegibility::ChatGroundAlpha);
	PreviewGround->SetPadding(FMargin(8.0f, 6.0f));
	PreviewText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("ChatSettingsPreviewText"));
	AcTextStyle::RegisterControlFont(PreviewText, AcTextStyle::EAcTextRole::Chat, AcTextStyle::EAcTextSurface::Hud, 12);
	PreviewText->SetText(LOCTEXT("Preview", "This is how these messages look in Chat."));
	PreviewText->SetAutoWrapText(true);
	PreviewGround->AddChild(PreviewText);
	if (UVerticalBoxSlot* PreviewSlot = EditorBox->AddChildToVerticalBox(PreviewGround))
	{
		PreviewSlot->SetPadding(FMargin(0.0f, 8.0f, 0.0f, 0.0f));
	}
	return Width;
}

UWidget* UAcChatSettingsWidget::BuildCombatOptions()
{
	UVerticalBox* Options = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ChatSettingsCombatOptions"));
	UTextBlock* Heading = AcTextStyle::MakeText(WidgetTree, TEXT("ChatSettingsCombatHeading"),
		LOCTEXT("CombatHeading", "Combat Messages"), AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud);
	AcTextStyle::RegisterTextColor(Heading, AcTextStyle::EAcPaletteRole::TextMuted);
	if (UVerticalBoxSlot* HeadingSlot = Options->AddChildToVerticalBox(Heading))
	{
		HeadingSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 2.0f));
	}
	const auto AddOption = [this, Options](const TCHAR* Name, const FText& Label, const FText& Tip)
	{
		UAcUiCheckBox* Check = WidgetTree->ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), Name);
		Check->SetLabel(Label);
		UAcTooltipWidget::Apply(Check, Tip);
		Check->OnPayloadCheckChanged().AddUObject(this, &UAcChatSettingsWidget::HandleCombatOptionChanged);
		if (UVerticalBoxSlot* CheckSlot = Options->AddChildToVerticalBox(Check))
		{
			CheckSlot->SetPadding(FMargin(0.0f, 2.0f));
			CheckSlot->SetHorizontalAlignment(HAlign_Left);
		}
		return Check;
	};
	HideZeroDamageCheck = AddOption(TEXT("ChatSettingsHideZeroDamage"), LOCTEXT("HideZeroDamage", "Hide Hits on You for 0 Damage"),
		LOCTEXT("HideZeroDamageTip", "Chat leaves out attacks on you that land but do no damage."));
	HideEvadesCheck = AddOption(TEXT("ChatSettingsHideEvades"), LOCTEXT("HideEvades", "Hide Attacks You Evade"),
		LOCTEXT("HideEvadesTip", "Chat leaves out attacks on you that you evade, and spells you resist."));
	return Options;
}

UWidget* UAcChatSettingsWidget::BuildFooter()
{
	// Reset all asks in place of the footer's buttons (a Confirmation claim while it asks).
	ResetPrompt = WidgetTree->ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(), TEXT("ChatSettingsResetPrompt"));
	ResetPrompt->SetCancelLabel(LOCTEXT("Keep", "Keep"));
	ResetPrompt->OnPayloadConfirmed().AddUObject(this, &UAcChatSettingsWidget::HandleResetAllConfirmed);
	UHorizontalBox* Actions = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("ChatSettingsActions"));
	ResetPrompt->AddChild(Actions);
	ResetButton = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("ChatSettingsReset"));
	ResetButton->SetRole(EAcUiButtonRole::Secondary);
	ResetButton->SetLabel(LOCTEXT("Reset", "Reset"));
	ResetButton->OnPayloadClicked().AddUObject(this, &UAcChatSettingsWidget::HandleResetClicked);
	if (UHorizontalBoxSlot* ResetSlot = Actions->AddChildToHorizontalBox(ResetButton))
	{
		ResetSlot->SetVerticalAlignment(VAlign_Center);
	}
	ResetAllButton = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("ChatSettingsResetAll"));
	ResetAllButton->SetRole(EAcUiButtonRole::Secondary);
	ResetAllButton->SetLabel(LOCTEXT("ResetAll", "Reset All"));
	ResetAllButton->OnPayloadClicked().AddUObject(this, &UAcChatSettingsWidget::HandleResetAllClicked);
	if (UHorizontalBoxSlot* ResetAllSlot = Actions->AddChildToHorizontalBox(ResetAllButton))
	{
		ResetAllSlot->SetVerticalAlignment(VAlign_Center);
	}
	ApplyFooterSpacing();
	return ResetPrompt;
}

void UAcChatSettingsWidget::ApplyFooterSpacing()
{
	const float BottomPad = AcUiKitStyle::FooterBottomExtra();
	if (ResetButton)
	{
		if (UHorizontalBoxSlot* ResetSlot = Cast<UHorizontalBoxSlot>(ResetButton->Slot))
		{
			ResetSlot->SetPadding(FMargin(0.0f, 0.0f, AcUiKitStyle::ButtonGap(), BottomPad));
		}
	}
	if (ResetAllButton)
	{
		if (UHorizontalBoxSlot* ResetAllSlot = Cast<UHorizontalBoxSlot>(ResetAllButton->Slot))
		{
			ResetAllSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, BottomPad));
		}
	}
}

FColor UAcChatSettingsWidget::GetShownColor() const
{
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	const FLinearColor Color = Domain != nullptr ? Domain->GetLineColor(SelectedKind, -1, bHighContrast)
		: AcUiTheme::GetShared()->Get(AcChatColors::TokenFor(SelectedKind, -1), bHighContrast);
	return Color.ToFColor(true);
}

void UAcChatSettingsWidget::Refresh()
{
	if (KindRows.IsEmpty())
	{
		return;
	}
	if (!AcServerFeatures::IsChatKindOffered(*this, SelectedKind))
	{
		// Selected on another server: its row is not here to change or leave.
		SelectedKind = EAcChatKind::Speech;
	}
	RequestLayoutSettle();
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	for (int32 Index = 0; Index < KindRows.Num(); ++Index)
	{
		const EAcChatKind Kind = RowKinds[Index];
		const bool bCustom = Domain != nullptr && Domain->FindKindColor(Kind) != nullptr;
		const FLinearColor Color = Domain != nullptr ? Domain->GetLineColor(Kind, -1, bHighContrast)
			: AcUiTheme::GetShared()->Get(AcChatColors::TokenFor(Kind, -1), bHighContrast);
		KindRows[Index]->SetCellSwatch(0, Color);
		KindRows[Index]->SetCellText(2, bCustom ? LOCTEXT("Custom", "Custom") : FText::GetEmpty());
		KindRows[Index]->SetSelected(Kind == SelectedKind);
		KindRows[Index]->SetVisibility(AcServerFeatures::IsChatKindOffered(*this, Kind)
			? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	const FColor Shown = GetShownColor();
	KindName->SetText(AcChatTabs::LabelFor(SelectedKind));
	Wheel->SetColor(Shown);
	if (!ColorField->HasKeyboardFocus())
	{
		ColorField->SetText(FText::FromString(AcChatColors::ToHex(Shown)));
	}
	PreviewText->SetColorAndOpacity(FSlateColor(FLinearColor(Shown)));
	Warning->SetVisibility(IsLegibilityWarningShown() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	const bool bCanReset = Domain && Domain->HasKindColorToReset(SelectedKind);
	ResetButton->SetIsEnabled(bCanReset);
	UAcTooltipWidget::Apply(ResetButton, bCanReset ? LOCTEXT("ResetTip", "Use this message type's default color.")
		: LOCTEXT("ResetOff", "This message type already uses its default color."));
	const FAcChatCombatOptions Options = Domain != nullptr ? Domain->GetCombatOptions() : FAcChatCombatOptions();
	HideZeroDamageCheck->SetIsChecked(Options.bHideZeroDamageHitsOnYou);
	HideEvadesCheck->SetIsChecked(Options.bHideEvadesOnYou);
	const bool bCanResetAll = Domain && Domain->HasKindColorsToReset();
	ResetAllButton->SetIsEnabled(bCanResetAll);
	UAcTooltipWidget::Apply(ResetAllButton, bCanResetAll ? LOCTEXT("ResetAllTip", "Use the default color for every message type.")
		: LOCTEXT("ResetAllOff", "Every message type already uses its default color."));
}

bool UAcChatSettingsWidget::IsLegibilityWarningShown() const
{
	// Only a colour the player chose can read poorly: the theme's own pass the legibility rules.
	const FColor* Custom = Domain != nullptr ? Domain->FindKindColor(SelectedKind) : nullptr;
	if (Custom == nullptr)
	{
		return false;
	}
	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::GetShared();
	for (const bool bHighContrast : {false, true})
	{
		const double Ratio = AcUiThemeLegibility::ContrastOn(FLinearColor(*Custom), TEXT("color.panelInset"),
			AcUiThemeLegibility::ChatGroundAlpha, *Theme, bHighContrast);
		if (Ratio > 0.0 && Ratio < AcUiThemeLegibility::TextRatio)
		{
			return true;
		}
	}
	return false;
}

void UAcChatSettingsWidget::HandleRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	(void)Row;
	SelectKind(static_cast<EAcChatKind>(Payload.Aux));
}

void UAcChatSettingsWidget::HandleWheelChanged(UAcUiColorWheel& InWheel, const FColor& Color, bool bCommitted)
{
	(void)InWheel;
	if (Domain != nullptr)
	{
		// Every chat window follows the pointer; the colour is saved when the press ends.
		Domain->SetKindColor(SelectedKind, Color, bCommitted);
	}
	// The field shows the wheel's colour even while it has the keyboard, so Enter never puts back an older one.
	ColorField->SetText(FText::FromString(AcChatColors::ToHex(Color)));
}

void UAcChatSettingsWidget::HandleFieldCommitted(const FText& Text, ETextCommit::Type CommitMethod)
{
	FColor Color;
	if (CommitMethod == ETextCommit::OnEnter && Domain != nullptr && AcChatColors::ParseHex(Text.ToString(), Color))
	{
		Domain->SetKindColor(SelectedKind, Color, true);
	}
	// Anything else (Escape, a click away, a colour it can't read) puts back the colour shown.
	ColorField->SetText(FText::FromString(AcChatColors::ToHex(GetShownColor())));
	if (CommitMethod == ETextCommit::OnCleared && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetAllUserFocusToGameViewport();
	}
}

void UAcChatSettingsWidget::HandleCombatOptionChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload)
{
	(void)Payload;
	if (Domain == nullptr)
	{
		return;
	}
	FAcChatCombatOptions Options = Domain->GetCombatOptions();
	if (&CheckBox == HideZeroDamageCheck)
	{
		Options.bHideZeroDamageHitsOnYou = bChecked;
	}
	else if (&CheckBox == HideEvadesCheck)
	{
		Options.bHideEvadesOnYou = bChecked;
	}
	Domain->SetCombatOptions(Options);
}

void UAcChatSettingsWidget::HandleResetClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	if (Domain != nullptr)
	{
		Domain->ResetKindColor(SelectedKind);
	}
}

void UAcChatSettingsWidget::HandleResetAllClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	ResetPrompt->Ask(LOCTEXT("ResetAllQuestion", "Use the default color for every message type?"),
		LOCTEXT("ResetAllConfirm", "Reset All"), EAcUiButtonRole::Destructive);
}

void UAcChatSettingsWidget::HandleResetAllConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload)
{
	(void)Prompt;
	(void)Payload;
	if (Domain != nullptr)
	{
		Domain->ResetAllKindColors();
	}
}

#undef LOCTEXT_NAMESPACE
