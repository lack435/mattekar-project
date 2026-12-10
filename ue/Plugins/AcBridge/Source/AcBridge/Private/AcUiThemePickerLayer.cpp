#include "AcUiThemePickerLayer.h"

#include "AcPreWorldScreenInternal.h"
#include "AcTextStyle.h"
#include "AcUiClassicArt.h"
#include "AcUiPresentation.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ProgressBar.h"
#include "Components/ScaleBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "GameFramework/PlayerController.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiWindowFrame.h"

static constexpr float ThemePickerWidth = 1500.0f;
static constexpr float ThemeCardWidth = 520.0f;
static constexpr float ThemePreviewWidth = 760.0f;

/** The colours a card's strip shows, so the cards differ where the themes do. */
static const TCHAR* const ThemeSwatchTokens[] = {TEXT("color.panel"), TEXT("color.accent"), TEXT("window.character"),
	TEXT("window.magic"), TEXT("color.positive"), TEXT("color.negative"), TEXT("meter.health"), TEXT("meter.mana")};

static constexpr EAcUiStyle ThemeStyles[AcUiThemePicker::StyleCount] = {
	EAcUiStyle::Mattekar, EAcUiStyle::Colorful, EAcUiStyle::Classic};

static const TCHAR* StyleKey(EAcUiStyle Style)
{
	return Style == EAcUiStyle::Colorful ? TEXT("colorful") : Style == EAcUiStyle::Classic ? TEXT("classic")
		: TEXT("mattekar");
}

namespace AcUiThemePicker
{
	bool ShouldOffer(const FGate& Gate)
	{
		return Gate.Mode == EAcPreWorldPresentationMode::CharacterList && Gate.bRosterReady && !Gate.bChosen
			&& Gate.bSettingsIdle && Gate.bAutoOpenAllowed && Gate.bKeybindPromptDone;
	}

	bool ShouldShowHint(const FHintGate& Gate)
	{
		return Gate.bInWorld && !Gate.bShown && Gate.bDefaultTheme && Gate.bSettingsIdle && Gate.bAutoOpenAllowed;
	}

	FText DisplayName(EAcUiStyle Style)
	{
		switch (Style)
		{
		case EAcUiStyle::Colorful:
			return NSLOCTEXT("MattekarTheme", "Colorful", "Colorful");
		case EAcUiStyle::Classic:
			return NSLOCTEXT("MattekarTheme", "Classic", "Classic");
		default:
			return NSLOCTEXT("MattekarTheme", "Mattekar", "Mattekar");
		}
	}
}

FName UAcUiThemePickerLayer::MakeName(const TCHAR* Suffix) const
{
	return FName(*(Host.NamePrefix + Suffix));
}

void UAcUiThemePickerLayer::Build(UUserWidget& InOwner, UWidgetTree& Tree, UOverlay& Stack, UWidget& InFrame,
	FAcUiThemePickerHost InHost)
{
	if (Layer)
	{
		return;
	}
	Owner = &InOwner;
	Frame = &InFrame;
	Host = MoveTemp(InHost);
	for (const EAcUiStyle Style : ThemeStyles)
	{
		StyleThemes.Add(AcUiTheme::LoadFromDisk(Style));
	}
	// Fitted to the screen as a whole, never scaled up: a small window shrinks it rather than clipping.
	UScaleBox* Fit = Tree.ConstructWidget<UScaleBox>(UScaleBox::StaticClass(), MakeName(TEXT("")));
	Fit->SetStretch(EStretch::ScaleToFit);
	Fit->SetStretchDirection(EStretchDirection::DownOnly);
	Fit->SetVisibility(ESlateVisibility::Collapsed);
	Layer = Fit;
	if (UOverlaySlot* LayerSlot = Stack.AddChildToOverlay(Fit))
	{
		LayerSlot->SetHorizontalAlignment(HAlign_Fill);
		LayerSlot->SetVerticalAlignment(VAlign_Fill);
	}
	USizeBox* Width = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), MakeName(TEXT("Width")));
	Width->SetWidthOverride(ThemePickerWidth);
	Fit->SetContent(Width);
	// The kit confirmation's dark plate, as the other first-run prompts'.
	Plate = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), MakeName(TEXT("Plate")));
	Plate->SetPadding(FMargin(48.0f, 36.0f));
	Width->SetContent(Plate);
	UVerticalBox* Column = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), MakeName(TEXT("Column")));
	Plate->SetContent(Column);

	UTextBlock* Title = AcTextStyle::MakeText(&Tree, MakeName(TEXT("Title")),
		NSLOCTEXT("MattekarTheme", "PickerTitle", "Interface Theme"), AcTextStyle::EAcTextRole::Title);
	Title->SetJustification(ETextJustify::Center);
	Column->AddChildToVerticalBox(Title)->SetHorizontalAlignment(HAlign_Center);
	USizeBox* RuleWidth = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), MakeName(TEXT("RuleWidth")));
	RuleWidth->SetWidthOverride(260.0f);
	RuleWidth->SetContent(AcPreWorldScreenPrivate::MakeBrandDoubleRule(Tree, MakeName(TEXT("Rule"))));
	UVerticalBoxSlot* RuleSlot = Column->AddChildToVerticalBox(RuleWidth);
	RuleSlot->SetHorizontalAlignment(HAlign_Center);
	RuleSlot->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 20.0f));
	UTextBlock* Prompt = AcTextStyle::MakeText(&Tree, MakeName(TEXT("Prompt")),
		NSLOCTEXT("MattekarTheme", "PickerPrompt",
			"How should your windows look? Pick a theme to try it: the whole screen shows it at once."),
		AcTextStyle::EAcTextRole::Body);
	Prompt->SetJustification(ETextJustify::Center);
	Prompt->SetAutoWrapText(true);
	UVerticalBoxSlot* PromptSlot = Column->AddChildToVerticalBox(Prompt);
	PromptSlot->SetHorizontalAlignment(HAlign_Fill);
	PromptSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 20.0f));

	// The cards on the left, the preview on the right.
	UHorizontalBox* Body = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), MakeName(TEXT("Body")));
	Column->AddChildToVerticalBox(Body);
	USizeBox* CardsWidth = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), MakeName(TEXT("CardsWidth")));
	CardsWidth->SetWidthOverride(ThemeCardWidth);
	UVerticalBox* Cards = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), MakeName(TEXT("Cards")));
	CardsWidth->SetContent(Cards);
	Body->AddChildToHorizontalBox(CardsWidth)->SetVerticalAlignment(VAlign_Top);
	BuildCards(Tree, *Cards);
	UHorizontalBoxSlot* PreviewSlot = Body->AddChildToHorizontalBox(BuildPreview(Tree));
	PreviewSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	PreviewSlot->SetHorizontalAlignment(HAlign_Right);
	PreviewSlot->SetPadding(FMargin(32.0f, 0.0f, 0.0f, 0.0f));

	UHorizontalBox* Actions = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), MakeName(TEXT("Actions")));
	UseButton = AcPreWorldScreenPrivate::MakeShellButton(Tree, MakeName(TEXT("Use")),
		NSLOCTEXT("MattekarTheme", "PickerUse", "Use this theme"), EAcUiButtonRole::Primary);
	UseButton->OnPayloadClicked().AddUObject(this, &UAcUiThemePickerLayer::HandleButton);
	DeclineButton = AcPreWorldScreenPrivate::MakeShellButton(Tree, MakeName(*Host.DeclineName), Host.DeclineLabel,
		EAcUiButtonRole::Secondary);
	DeclineButton->OnPayloadClicked().AddUObject(this, &UAcUiThemePickerLayer::HandleButton);
	for (UAcUiButton* Button : {UseButton.Get(), DeclineButton.Get()})
	{
		USizeBox* ButtonWidth = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(),
			MakeName(*(Button->GetName().RightChop(Host.NamePrefix.Len()) + TEXT("Width"))));
		ButtonWidth->SetWidthOverride(240.0f);
		ButtonWidth->SetContent(Button);
		Actions->AddChildToHorizontalBox(ButtonWidth)->SetPadding(FMargin(8.0f, 0.0f));
	}
	UVerticalBoxSlot* ActionsSlot = Column->AddChildToVerticalBox(Actions);
	ActionsSlot->SetHorizontalAlignment(HAlign_Center);
	ActionsSlot->SetPadding(FMargin(0.0f, 28.0f, 0.0f, 0.0f));

	UTextBlock* Note = AcTextStyle::MakeText(&Tree, MakeName(TEXT("Note")),
		NSLOCTEXT("MattekarTheme", "PickerNote", "You can change this later in Settings, under Interface."),
		AcTextStyle::EAcTextRole::Body);
	Note->SetJustification(ETextJustify::Center);
	Note->SetAutoWrapText(true);
	AcTextStyle::RegisterTextColor(Note, AcTextStyle::EAcPaletteRole::TextMuted);
	UVerticalBoxSlot* NoteSlot = Column->AddChildToVerticalBox(Note);
	NoteSlot->SetHorizontalAlignment(HAlign_Fill);
	NoteSlot->SetPadding(FMargin(0.0f, 16.0f, 0.0f, 0.0f));

	Paint();
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { Paint(); });
}

void UAcUiThemePickerLayer::BuildCards(UWidgetTree& Tree, UVerticalBox& Column)
{
	const FText Lines[AcUiThemePicker::StyleCount] = {
		NSLOCTEXT("MattekarTheme", "MattekarLine", "Mattekar's own look: dark panels, horn gold and quiet color."),
		NSLOCTEXT("MattekarTheme", "ColorfulLine",
			"Mattekar's look with more color: buffs in green, drains in red, a color for each window, and Asheron's Call's "
			"icons for attributes and skills."),
		NSLOCTEXT("MattekarTheme", "ClassicLine",
			"Closer to Asheron's Call: its window frames, vital bars and icons, drawn from your game files."),
	};
	for (int32 Index = 0; Index < AcUiThemePicker::StyleCount; ++Index)
	{
		const FString Card = FString::Printf(TEXT("Card%d"), Index);
		UVerticalBox* Box = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), MakeName(*(Card + TEXT("Box"))));
		UAcUiButton* Button = AcPreWorldScreenPrivate::MakeShellButton(Tree, MakeName(*Card),
			AcUiThemePicker::DisplayName(ThemeStyles[Index]), EAcUiButtonRole::Secondary);
		Button->OnPayloadClicked().AddUObject(this, &UAcUiThemePickerLayer::HandleButton);
		CardButtons.Add(Button);
		Box->AddChildToVerticalBox(Button)->SetHorizontalAlignment(HAlign_Fill);
		UTextBlock* Line = AcTextStyle::MakeText(&Tree, MakeName(*(Card + TEXT("Line"))), Lines[Index],
			AcTextStyle::EAcTextRole::Body);
		Line->SetAutoWrapText(true);
		Box->AddChildToVerticalBox(Line)->SetPadding(FMargin(4.0f, 6.0f, 4.0f, 6.0f));
		UHorizontalBox* Strip = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
			MakeName(*(Card + TEXT("Strip"))));
		for (int32 Token = 0; Token < UE_ARRAY_COUNT(ThemeSwatchTokens); ++Token)
		{
			UBorder* Swatch = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(),
				MakeName(*FString::Printf(TEXT("%sSwatch%d"), *Card, Token)));
			USizeBox* Size = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(),
				MakeName(*FString::Printf(TEXT("%sSwatchSize%d"), *Card, Token)));
			Size->SetWidthOverride(28.0f);
			Size->SetHeightOverride(14.0f);
			Size->SetContent(Swatch);
			Strip->AddChildToHorizontalBox(Size)->SetPadding(FMargin(0.0f, 0.0f, 4.0f, 0.0f));
			Swatches.Add(Swatch);
		}
		Box->AddChildToVerticalBox(Strip)->SetPadding(FMargin(4.0f, 0.0f, 4.0f, 0.0f));
		Column.AddChildToVerticalBox(Box)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 18.0f));
	}
}

UWidget* UAcUiThemePickerLayer::BuildPreview(UWidgetTree& Tree)
{
	USizeBox* PreviewWidth = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), MakeName(TEXT("PreviewWidth")));
	PreviewWidth->SetWidthOverride(ThemePreviewWidth);
	UVerticalBox* Preview = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), MakeName(TEXT("Preview")));
	PreviewWidth->SetContent(Preview);
	// The preview shows, takes no pointer and no focus: its rows are kit list rows, which are buttons.
	Preview->SetVisibility(ESlateVisibility::HitTestInvisible);

	struct FSampleRow
	{
		FText Name;
		FText Detail;
		FText Value;
	};
	const auto MakeWindow = [&](const TCHAR* Suffix, const FText& Title, FName PanelId,
		TConstArrayView<FSampleRow> Rows, const TArray<FAcUiListColumn>& Columns) -> UWidget*
	{
		UAcUiWindowFrame* Window = Tree.ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(),
			MakeName(*FString::Printf(TEXT("%sWindow"), Suffix)));
		Window->SetTitle(Title);
		Window->SetShowClose(false);
		Window->SetIdentityPanel(PanelId);
		UVerticalBox* RowsBox = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
			MakeName(*FString::Printf(TEXT("%sRows"), Suffix)));
		for (int32 Index = 0; Index < Rows.Num(); ++Index)
		{
			UAcUiListRow* Row = Tree.ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
				MakeName(*FString::Printf(TEXT("%sRow%d"), Suffix, Index)));
			Row->SetColumns(Columns);
			Row->SetCells({Rows[Index].Name, Rows[Index].Detail, Rows[Index].Value});
			Row->SetCellTone(1, EAcUiTone::Muted);
			RowsBox->AddChildToVerticalBox(Row)->SetPadding(FMargin(0.0f, 1.0f));
			StatRows.Add(Row);
		}
		Window->SetContent(RowsBox);
		return Window;
	};

	TArray<FAcUiListColumn> StatColumns;
	StatColumns.SetNum(3);
	StatColumns[0].FillWeight = 1.0f;
	StatColumns[1].FillWeight = 1.6f;
	StatColumns[2].FixedWidth = 64.0f;
	StatColumns[2].Align = HAlign_Right;
	StatColumns[2].Kind = EAcUiCellKind::Number;
	const FSampleRow Stats[] = {
		{NSLOCTEXT("MattekarTheme", "SampleStrength", "Strength"),
			NSLOCTEXT("MattekarTheme", "SampleStrengthDetail", "Base 100"), FText::AsNumber(100)},
		{NSLOCTEXT("MattekarTheme", "SampleFocus", "Focus"),
			NSLOCTEXT("MattekarTheme", "SampleFocusDetail", "Base 120, buffed +10"), FText::AsNumber(130)},
		{NSLOCTEXT("MattekarTheme", "SampleSelf", "Self"),
			NSLOCTEXT("MattekarTheme", "SampleSelfDetail", "Base 125, debuffed -10"), FText::AsNumber(115)},
		{NSLOCTEXT("MattekarTheme", "SampleHealth", "Health"),
			NSLOCTEXT("MattekarTheme", "SampleHealthDetail", "Base 150, buffed +10"), FText::AsNumber(160)},
		{NSLOCTEXT("MattekarTheme", "SampleWarMagicSkill", "War Magic"),
			NSLOCTEXT("MattekarTheme", "SampleWarMagicSkillDetail", "Base 200"), FText::AsNumber(200)},
	};
	Preview->AddChildToVerticalBox(MakeWindow(TEXT("Character"),
		NSLOCTEXT("MattekarTheme", "SampleCharacterTitle", "Character"), TEXT("CharacterSheet"), Stats, StatColumns));

	UHorizontalBox* Lower = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), MakeName(TEXT("PreviewLower")));
	UVerticalBoxSlot* LowerSlot = Preview->AddChildToVerticalBox(Lower);
	LowerSlot->SetPadding(FMargin(0.0f, 16.0f, 0.0f, 0.0f));

	// The vitals, as the HUD stacks them: the name and numbers over the bar.
	UVerticalBox* Vitals = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), MakeName(TEXT("Vitals")));
	const FText VitalNames[] = {NSLOCTEXT("MattekarTheme", "SampleVitalHealth", "Health  95 / 160"),
		NSLOCTEXT("MattekarTheme", "SampleVitalStamina", "Stamina  120 / 180"),
		NSLOCTEXT("MattekarTheme", "SampleVitalMana", "Mana  60 / 200")};
	const float VitalShares[] = {0.6f, 0.67f, 0.3f};
	const AcTextStyle::EAcPaletteRole FillRoles[] = {AcTextStyle::EAcPaletteRole::VitalHealth,
		AcTextStyle::EAcPaletteRole::VitalStamina, AcTextStyle::EAcPaletteRole::VitalMana};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(VitalNames); ++Index)
	{
		UTextBlock* Label = AcTextStyle::MakeText(&Tree, MakeName(*FString::Printf(TEXT("Vital%dLabel"), Index)),
			VitalNames[Index], AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud);
		Vitals->AddChildToVerticalBox(Label);
		VitalLabels.Add(Label);
		UProgressBar* Bar = Tree.ConstructWidget<UProgressBar>(UProgressBar::StaticClass(),
			MakeName(*FString::Printf(TEXT("Vital%dBar"), Index)));
		Bar->SetPercent(VitalShares[Index]);
		AcTextStyle::RegisterFill(Bar, FillRoles[Index]);
		USizeBox* BarHeight = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(),
			MakeName(*FString::Printf(TEXT("Vital%dBarSize"), Index)));
		BarHeight->SetHeightOverride(14.0f);
		BarHeight->SetContent(Bar);
		Vitals->AddChildToVerticalBox(BarHeight)->SetPadding(FMargin(0.0f, 1.0f, 0.0f, 8.0f));
		VitalBars.Add(Bar);
	}
	USizeBox* VitalsWidth = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), MakeName(TEXT("VitalsWidth")));
	VitalsWidth->SetWidthOverride(240.0f);
	VitalsWidth->SetContent(Vitals);
	Lower->AddChildToHorizontalBox(VitalsWidth)->SetVerticalAlignment(VAlign_Top);

	TArray<FAcUiListColumn> SpellColumns = StatColumns;
	SpellColumns[2].FixedWidth = 72.0f;
	SpellColumns[2].Kind = EAcUiCellKind::Text;
	const FSampleRow Spells[] = {
		{NSLOCTEXT("MattekarTheme", "SampleFlameBolt", "Flame Bolt I"),
			NSLOCTEXT("MattekarTheme", "SampleWarMagic", "War Magic"), NSLOCTEXT("MattekarTheme", "SampleLevel1", "Level 1")},
		{NSLOCTEXT("MattekarTheme", "SampleHealSelf", "Heal Self II"),
			NSLOCTEXT("MattekarTheme", "SampleLifeMagic", "Life Magic"), NSLOCTEXT("MattekarTheme", "SampleLevel2", "Level 2")},
	};
	UHorizontalBoxSlot* MagicSlot = Lower->AddChildToHorizontalBox(MakeWindow(TEXT("Magic"),
		NSLOCTEXT("MattekarTheme", "SampleMagicTitle", "Magic"), TEXT("Magic"), Spells, SpellColumns));
	MagicSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	MagicSlot->SetPadding(FMargin(24.0f, 0.0f, 0.0f, 0.0f));
	return PreviewWidth;
}

void UAcUiThemePickerLayer::Paint()
{
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	if (Plate)
	{
		Plate->SetBrush(AcUiKitStyle::MakeConfirmationPlate(AcUiKitStyle::ResolveConfirmation(bHighContrast)));
	}
	for (int32 Index = 0; Index < CardButtons.Num(); ++Index)
	{
		if (UAcUiButton* Button = CardButtons[Index])
		{
			Button->SetRole(ThemeStyles[Index] == Selected ? EAcUiButtonRole::Primary : EAcUiButtonRole::Secondary);
		}
	}
	constexpr int32 TokenCount = UE_ARRAY_COUNT(ThemeSwatchTokens);
	for (int32 Index = 0; Index < Swatches.Num(); ++Index)
	{
		const int32 Card = Index / TokenCount;
		if (Swatches[Index] && StyleThemes.IsValidIndex(Card) && StyleThemes[Card].IsValid())
		{
			FLinearColor Color = StyleThemes[Card]->Get(ThemeSwatchTokens[Index % TokenCount], bHighContrast);
			Color.A = 1.0f;
			Swatches[Index]->SetBrushColor(Color);
		}
	}
	// The preview follows the theme in effect, as the windows it stands for do: in Colorful a buff's or a drain's
	// tone reaches its "buffed +10" words, and each vital's name takes its bar's colour.
	const EAcUiStyle Style = AcUiTheme::GetStyle();
	const EAcUiTone StatTones[] = {EAcUiTone::Normal, EAcUiTone::Positive, EAcUiTone::Negative, EAcUiTone::Positive,
		EAcUiTone::Normal};
	// In Colorful and Classic, the Character window's rows lead with retail's icons as the sheet's do: Strength (1),
	// Focus (5) and Self (6), the Health vital (1), and the War Magic skill (34).
	struct FSampleIcon
	{
		uint32 Id = 0;
		bool bVital = false;
		bool bSkill = false;
	};
	const FSampleIcon Icons[] = {{1}, {5}, {6}, {1, true}, {34, false, true}};
	static_assert(UE_ARRAY_COUNT(Icons) == UE_ARRAY_COUNT(StatTones), "one icon per sample stat row");
	const bool bIcons = Style != EAcUiStyle::Mattekar;
	const int32 Offset = bIcons ? 1 : 0;
	for (int32 Index = 0; Index < StatRows.Num() && Index < UE_ARRAY_COUNT(StatTones); ++Index)
	{
		UAcUiListRow* Row = StatRows[Index];
		if (!Row)
		{
			continue;
		}
		const int32 HadIcons = Row->GetColumns().Num() > 3 ? 1 : 0;
		if (HadIcons != Offset)
		{
			// Moving the columns moves the cells: read the text where it was and set it where it goes.
			TArray<FText> Cells;
			for (int32 Column = 0; Column < 3; ++Column)
			{
				Cells.Add(Row->GetCellText(Column + HadIcons));
			}
			TArray<FAcUiListColumn> Columns = Row->GetColumns();
			if (bIcons)
			{
				FAcUiListColumn Icon;
				Icon.FixedWidth = 24.0f;
				Icon.Kind = EAcUiCellKind::Icon;
				Columns.Insert(Icon, 0);
				Cells.Insert(FText::GetEmpty(), 0);
			}
			else
			{
				Columns.RemoveAt(0);
			}
			Row->SetColumns(Columns);
			Row->SetCells(Cells);
		}
		if (bIcons)
		{
			const FSampleIcon& Icon = Icons[Index];
			Row->SetCellIcon(0, Icon.bSkill ? AcUiClassicArt::FindSkillIcon(Icon.Id, this)
				: AcUiClassicArt::FindAttributeIcon(Icon.Id, Icon.bVital, this));
		}
		Row->SetCellTone(2 + Offset, StatTones[Index]);
		const bool bToneDetail = Style == EAcUiStyle::Colorful && StatTones[Index] != EAcUiTone::Normal;
		Row->SetCellTone(1 + Offset, bToneDetail ? StatTones[Index] : EAcUiTone::Muted);
	}
	const TCHAR* const MeterTokens[] = {TEXT("meter.health"), TEXT("meter.stamina"), TEXT("meter.mana")};
	const AcUiClassicArt::EVital Vitals[] = {AcUiClassicArt::EVital::Health, AcUiClassicArt::EVital::Stamina,
		AcUiClassicArt::EVital::Mana};
	for (int32 Index = 0; Index < VitalBars.Num() && Index < UE_ARRAY_COUNT(Vitals); ++Index)
	{
		if (VitalLabels.IsValidIndex(Index) && VitalLabels[Index])
		{
			VitalLabels[Index]->SetColorAndOpacity(FSlateColor(Style == EAcUiStyle::Colorful
				? AcUiTheme::Get().Get(MeterTokens[Index], bHighContrast) : AcTextStyle::Text()));
		}
		if (UProgressBar* Bar = VitalBars[Index])
		{
			AcUiClassicArt::ApplyMeterStyle(*Bar, Vitals[Index], StockMeterStyles);
		}
	}
}

void UAcUiThemePickerLayer::Open(EAcUiStyle Current)
{
	if (!Layer || bOpen)
	{
		return;
	}
	bOpen = true;
	bAnswered = false;
	bLastSaved = false;
	Initial = Current;
	Selected = Current;
	if (Frame)
	{
		FrameVisibility = Frame->GetVisibility();
		Frame->SetVisibility(ESlateVisibility::Collapsed);
	}
	Layer->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Paint();
	Focus(CardButtons[static_cast<int32>(Selected)]);
	UGameplayStatics::AnnounceAccessibleString(
		TEXT("Interface theme. Mattekar, Colorful or Classic. Pick one to try it."));
}

bool UAcUiThemePickerLayer::Select(EAcUiStyle Style)
{
	if (!bOpen)
	{
		return false;
	}
	if (Style != Selected)
	{
		Selected = Style;
		if (Host.Preview)
		{
			// Repaints every registered widget, this layer's Paint among them.
			Host.Preview(Style);
		}
	}
	Paint();
	return true;
}

void UAcUiThemePickerLayer::Close()
{
	bOpen = false;
	if (Layer)
	{
		Layer->SetVisibility(ESlateVisibility::Collapsed);
	}
	if (Frame)
	{
		Frame->SetVisibility(FrameVisibility);
	}
	if (Host.OnClosed)
	{
		Host.OnClosed();
	}
}

void UAcUiThemePickerLayer::HandleButton(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Payload;
	if (&Button == UseButton)
	{
		Answer(true);
		return;
	}
	if (&Button == DeclineButton)
	{
		Answer(false);
		return;
	}
	const int32 Card = CardButtons.IndexOfByKey(&Button);
	if (Card != INDEX_NONE)
	{
		Select(ThemeStyles[Card]);
	}
}

bool UAcUiThemePickerLayer::Answer(bool bContinue)
{
	if (!bOpen)
	{
		return false;
	}
	// Declined: the theme it opened on comes back before the host hears the answer.
	if (!bContinue && Selected != Initial && Host.Preview)
	{
		Host.Preview(Initial);
	}
	bAnswered = true;
	bLastContinue = bContinue;
	bLastSaved = Host.Answer ? Host.Answer(bContinue, bContinue ? Selected : Initial) : false;
	Close();
	return true;
}

TArray<UAcUiButton*> UAcUiThemePickerLayer::FocusOrder() const
{
	TArray<UAcUiButton*> Buttons;
	for (UAcUiButton* Button : CardButtons)
	{
		Buttons.Add(Button);
	}
	Buttons.Add(UseButton);
	Buttons.Add(DeclineButton);
	return Buttons;
}

bool UAcUiThemePickerLayer::HandleKey(const FKeyEvent& KeyEvent)
{
	if (!bOpen)
	{
		return false;
	}
	const FKey Key = KeyEvent.GetKey();
	const bool bBack = Key == EKeys::Up || Key == EKeys::Left || Key == EKeys::Gamepad_DPad_Up ||
		Key == EKeys::Gamepad_DPad_Left || (Key == EKeys::Tab && KeyEvent.IsShiftDown());
	const bool bForward = Key == EKeys::Down || Key == EKeys::Right || Key == EKeys::Gamepad_DPad_Down ||
		Key == EKeys::Gamepad_DPad_Right || (Key == EKeys::Tab && !KeyEvent.IsShiftDown());
	if (!bBack && !bForward)
	{
		return false;
	}
	const TArray<UAcUiButton*> Buttons = FocusOrder();
	int32 Current = Buttons.IndexOfByPredicate([](const UAcUiButton* Button) { return Button && Button->HasKeyboardFocus(); });
	Current = Current == INDEX_NONE ? static_cast<int32>(Selected)
		: (Current + (bForward ? 1 : Buttons.Num() - 1)) % Buttons.Num();
	Focus(Buttons[Current]);
	// A card takes its theme as it takes the focus, so the keyboard tries them as the pointer does.
	if (Current < AcUiThemePicker::StyleCount)
	{
		Select(ThemeStyles[Current]);
	}
	return true;
}

void UAcUiThemePickerLayer::Focus(UWidget* Widget) const
{
	if (!Widget)
	{
		return;
	}
	const UUserWidget* OwnerWidget = Owner.Get();
	if (APlayerController* Player = OwnerWidget ? OwnerWidget->GetOwningPlayer() : nullptr)
	{
		Widget->SetUserFocus(Player);
	}
	else
	{
		// No player (the automation tests): Slate's own keyboard focus, as a player's would move.
		Widget->SetKeyboardFocus();
	}
}

FString UAcUiThemePickerLayer::GetFocusedControlName() const
{
	if (!bOpen)
	{
		return FString();
	}
	for (const UAcUiButton* Button : FocusOrder())
	{
		if (Button && Button->HasKeyboardFocus())
		{
			return Button->GetName();
		}
	}
	return FString();
}

bool UAcUiThemePickerLayer::RestoreFocus()
{
	if (!bOpen)
	{
		return false;
	}
	if (GetFocusedControlName().IsEmpty())
	{
		Focus(CardButtons[static_cast<int32>(Selected)]);
	}
	return true;
}

FString UAcUiThemePickerLayer::Describe() const
{
	return FString::Printf(TEXT("open=%d selected=%s answer=%s saved=%d"), bOpen ? 1 : 0, StyleKey(Selected),
		!bAnswered ? TEXT("none") : bLastContinue ? TEXT("use") : TEXT("decline"), bLastSaved ? 1 : 0);
}
