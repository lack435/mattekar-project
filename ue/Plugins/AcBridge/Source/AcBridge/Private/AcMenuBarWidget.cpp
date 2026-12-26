#include "AcMenuBarWidget.h"

#include "AcBridgeLog.h"
#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcUiHudZones.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitSkin.h"
#include "Kit/AcUiKitTypes.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Image.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Containers/Set.h"
#include "Engine/Texture2D.h"
#include "UObject/SoftObjectPath.h"

#define LOCTEXT_NAMESPACE "MattekarMenuBar"

static const FName GAcMenuBarCharacterId(TEXT("CharacterSheet"));
/** Where the glyphs are imported from ue/SourceArt/Mattekar/UI/MenuBarIcons (its README). */
static const TCHAR* const GAcMenuBarGlyphRoot = TEXT("/Game/Mattekar/UI/MenuBarIcons");
static const FName GAcMenuBarStanceButtonName(TEXT("MenuBarStance"));

UAcMenuBarWidget::UAcMenuBarWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("MenuBar");
}

void UAcMenuBarWidget::SetMenuBarDomain(UAcMenuBarDomain* InDomain)
{
	Domain = InDomain;
}

/** The glyph T_MenuBar_<Icon>, reporting a missing one once. */
static UTexture2D* AcMenuBarLoadGlyph(const TCHAR* Icon)
{
	if (!Icon)
	{
		return nullptr;
	}
	const FString Name = FString::Printf(TEXT("T_MenuBar_%s"), Icon);
	const FSoftObjectPath Path(FString::Printf(TEXT("%s/%s.%s"), GAcMenuBarGlyphRoot, *Name, *Name));
	UTexture2D* Texture = Cast<UTexture2D>(Path.TryLoad());
	if (!Texture)
	{
		static TSet<FString> Reported;
		bool bAlreadyReported = false;
		Reported.Add(Path.ToString(), &bAlreadyReported);
		if (!bAlreadyReported)
		{
			UE_LOG(LogAcUi, Warning, TEXT("MenuBar: the glyph %s did not load; its button shows no glyph"), *Path.ToString());
		}
	}
	return Texture;
}

UTexture2D* UAcMenuBarWidget::LoadGlyph(const FAcMenuBarEntry& Entry)
{
	return AcMenuBarLoadGlyph(Entry.Icon);
}

UTexture2D* UAcMenuBarWidget::LoadStanceGlyph(EAcMenuBarStance Stance)
{
	switch (Stance)
	{
	case EAcMenuBarStance::Melee:
		return AcMenuBarLoadGlyph(TEXT("StanceMelee"));
	case EAcMenuBarStance::Missile:
		return AcMenuBarLoadGlyph(TEXT("StanceMissile"));
	case EAcMenuBarStance::Magic:
		return AcMenuBarLoadGlyph(TEXT("StanceMagic"));
	default:
		return AcMenuBarLoadGlyph(TEXT("StancePeace"));
	}
}

float UAcMenuBarWidget::GetPendingGlyphOpacity()
{
	return AcUiKitMetrics::ItemSlotPendingArtAlpha;
}

TSharedRef<SWidget> UAcMenuBarWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;

		// The MenuBar zone, bottom-right (ADR 0046 section 4). The frame is the layout root, so the
		// whole bar blocks world presses (gaps included) while it shows.
		FAcUiHudZoneSlot Zone;
		AcUiHudZones::FindSlot(GetHudPanelId(), AcUiHudZones::GReferenceViewport, Zone);
		USizeBox* Frame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("MenuBarFrame"));
		BarFrame = Frame;
		Frame->SetWidthOverride(static_cast<float>(Zone.Reserved.X));
		Frame->SetHeightOverride(static_cast<float>(Zone.Reserved.Y));
		Frame->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			AcUiHudZones::ApplySlot(*FrameSlot, GetHudPanelId(), AcUiHudZones::GReferenceViewport);
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);

		// One row (#2247): square buttons a gap apart, filling the zone's width; the stance button first, at the
		// mouse end (#7432), then the panels.
		UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("MenuBarRow"));
		BarRow = Row;
		Row->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Frame->AddChild(Row);
		const auto AddCell = [Row](UWidget* Cell, bool bFirst)
		{
			if (UHorizontalBoxSlot* CellSlot = Row->AddChildToHorizontalBox(Cell))
			{
				CellSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
				CellSlot->SetPadding(FMargin(bFirst ? 0.0f : ButtonGap, 0.0f, 0.0f, 0.0f));
				CellSlot->SetVerticalAlignment(VAlign_Center);
			}
		};
		UAcUiButton* NewStanceButton = nullptr;
		AddCell(BuildSquareButton(GAcMenuBarStanceButtonName, NewStanceButton), true);
		StanceButton = NewStanceButton;
		StanceGlyphShown.Reset();
		if (StanceButton)
		{
			// Named before its glyph arrives (PaintStance), so the kit never sees a glyph button with nothing to say.
			StanceButton->SetTooltip(LOCTEXT("StanceUnknown", "Combat Mode"), true);
			StanceButton->SetAccessibleLabel(LOCTEXT("StanceUnknown", "Combat Mode"));
			StanceButton->OnPayloadClicked().AddUObject(this, &UAcMenuBarWidget::HandleStanceClicked);
		}
		Buttons.Reset();
		for (const FAcMenuBarEntry& Entry : UAcMenuBarDomain::GetEntries())
		{
			AddCell(BuildButton(Entry), false);
		}
	}
	TSharedRef<SWidget> Built = Super::RebuildWidget();
	ApplyThemeSpacing();
	Paint();
	PaintStance();
	return Built;
}

void UAcMenuBarWidget::NativeConstruct()
{
	Super::NativeConstruct();
	ApplyThemeSpacing();
	if (!PresentationRefreshHandle.IsValid())
	{
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]()
		{
			ApplyThemeSpacing();
		});
	}
}

void UAcMenuBarWidget::NativeDestruct()
{
	if (PresentationRefreshHandle.IsValid())
	{
		AcTextStyle::OnPresentationRefresh().Remove(PresentationRefreshHandle);
		PresentationRefreshHandle.Reset();
	}
	Super::NativeDestruct();
}

void UAcMenuBarWidget::ApplyThemeSpacing()
{
	// #8689: ACUI gems carry soft glow overhang; give them breathing room so adjacent hover glows do not collide,
	// while keeping Mattekar and Classic on exact ButtonGap (3u) and zone width (348u).
	static constexpr float AcuiGemGap = 6.0f;
	const bool bSkinGem = AcUiKitSkin::HasFamily(TEXT("gem"));
	const float Gap = bSkinGem ? AcuiGemGap : ButtonGap;
	if (BarRow)
	{
		const int32 Count = BarRow->GetChildrenCount();
		for (int32 Index = 1; Index < Count; ++Index)
		{
			if (UWidget* Child = BarRow->GetChildAt(Index))
			{
				if (UHorizontalBoxSlot* CellSlot = Cast<UHorizontalBoxSlot>(Child->Slot))
				{
					CellSlot->SetPadding(FMargin(Gap, 0.0f, 0.0f, 0.0f));
				}
			}
		}
		if (BarFrame && Count > 0)
		{
			const float Width = static_cast<float>(Count) * ButtonSize + static_cast<float>(Count - 1) * Gap;
			BarFrame->SetWidthOverride(Width);
		}
	}
}

UWidget* UAcMenuBarWidget::BuildSquareButton(FName ButtonName, UAcUiButton*& OutButton)
{
	const FString Name = ButtonName.ToString();
	USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), *(Name + TEXT("Box")));
	Box->SetWidthOverride(ButtonSize);
	Box->SetHeightOverride(ButtonSize);
	Box->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	UOverlay* Overlay = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), *(Name + TEXT("Overlay")));
	Overlay->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Box->AddChild(Overlay);

	UAcUiButton* Button = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), ButtonName);
	Button->SetRole(EAcUiButtonRole::Compact);
	if (UOverlaySlot* ButtonSlot = Overlay->AddChildToOverlay(Button))
	{
		ButtonSlot->SetHorizontalAlignment(HAlign_Fill);
		ButtonSlot->SetVerticalAlignment(VAlign_Fill);
	}
	OutButton = Button;
	return Box;
}

UWidget* UAcMenuBarWidget::BuildButton(const FAcMenuBarEntry& Entry)
{
	// #2247: the panel's glyph on the Compact plate (lit while its panel is open); its name and key are the
	// tooltip and accessible label (Paint).
	UAcUiButton* Button = nullptr;
	UWidget* Box = BuildSquareButton(Entry.ButtonName, Button);
	Button->SetImageLabel(LoadGlyph(Entry), GlyphSize);
	// #8689: under a skin with a sign for the panel (ACUI's target-window gems), the sign over the gem.
	static const TPair<FName, FName> Signs[] = {
		{TEXT("CharacterSheet"), TEXT("sym_character_xs")},
		{TEXT("Magic"), TEXT("sym_spells_xs")},
		{TEXT("Social"), TEXT("sym_community_xs")},
		{TEXT("Map"), TEXT("sym_world_xs")},
		{TEXT("SystemMenu"), TEXT("sym_settings_xs")},
	};
	for (const TPair<FName, FName>& Sign : Signs)
	{
		if (Sign.Key == Entry.PanelId)
		{
			Button->SetSkinSign(Sign.Value);
		}
	}
	// #2318: a "Name (Key)" tooltip fits its words, with no minimum width.
	Button->SetTooltip(Entry.Label, true);
	Button->SetAccessibleLabel(Entry.Label);
	Button->OnPayloadClicked().AddUObject(this, &UAcMenuBarWidget::HandleButtonClicked, Entry.PanelId);
	Buttons.Add(Button);
	return Box;
}

void UAcMenuBarWidget::HandleButtonClicked(UAcUiButton& Button, const FAcUiPayload& Payload, FName PanelId)
{
	(void)Button;
	(void)Payload;
	if (Domain)
	{
		Domain->ToggleFromBar(PanelId);
	}
}

void UAcMenuBarWidget::HandleStanceClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	if (Domain)
	{
		Domain->ToggleStanceFromBar();
	}
}

void UAcMenuBarWidget::ShowStance(const FAcMenuBarStanceState& InStance)
{
	Stance = InStance;
	PaintStance();
}

void UAcMenuBarWidget::PaintStance()
{
	if (!StanceButton)
	{
		return;
	}
	// The glyph: the stance shown, its texture swapped only on a change (a refresh runs five times a second).
	if (!StanceGlyphShown.IsSet() || StanceGlyphShown.GetValue() != Stance.Shown)
	{
		StanceButton->SetImageLabel(LoadStanceGlyph(Stance.Shown), GlyphSize);
		StanceGlyphShown = Stance.Shown;
	}
	if (UImage* Glyph = StanceButton->GetLabelImage())
	{
		const float Opacity = Stance.bPending ? GetPendingGlyphOpacity() : 1.0f;
		if (!FMath::IsNearlyEqual(Glyph->GetRenderOpacity(), Opacity))
		{
			Glyph->SetRenderOpacity(Opacity);
		}
	}
	StanceButton->SetIsEnabled(Stance.bEnabled);

	// Retail's stance names; the key the stance hotkey is bound to; then what a click does.
	FText Name;
	switch (Stance.Shown)
	{
	case EAcMenuBarStance::Melee:
		Name = LOCTEXT("StanceMelee", "Melee Mode");
		break;
	case EAcMenuBarStance::Missile:
		Name = LOCTEXT("StanceMissile", "Missile Mode");
		break;
	case EAcMenuBarStance::Magic:
		Name = LOCTEXT("StanceMagic", "Magic Mode");
		break;
	default:
		Name = LOCTEXT("StancePeace", "Peace Mode");
		break;
	}
	const FText Key = AcShellGamepad::ForDevice(FText::FromString(Stance.KeyHint), FText::GetEmpty());
	FText Headline;
	FText Action;
	if (!Stance.bEnabled)
	{
		Headline = LOCTEXT("StanceUnknown", "Combat Mode");
	}
	else if (Stance.bPending)
	{
		Headline = FText::Format(LOCTEXT("StanceChanging", "Changing to {0}..."), Name.ToLower());
	}
	else
	{
		Headline = Name;
		Action = Stance.Shown == EAcMenuBarStance::Peace
			? AcShellGamepad::ForDevice(LOCTEXT("StanceEnter", "Click to enter combat."),
				LOCTEXT("StanceEnterPad", "Press A to enter combat."))
			: AcShellGamepad::ForDevice(LOCTEXT("StanceLeave", "Click to return to peace."),
				LOCTEXT("StanceLeavePad", "Press A to return to peace."));
	}
	// An unknown stance has nothing to toggle, so it names no key.
	const FText WithKey = Key.IsEmpty() || !Stance.bEnabled ? Headline : FText::Format(LOCTEXT("StanceWithKey", "{0} ({1})"), Headline, Key);
	const FText Tooltip = Action.IsEmpty() ? WithKey : FText::Format(LOCTEXT("StanceWithAction", "{0}\n{1}"), WithKey, Action);
	StanceButton->SetTooltip(Tooltip, true);
	if (!StanceButton->GetAccessibleLabel().EqualTo(Tooltip))
	{
		StanceButton->SetAccessibleLabel(Tooltip);
	}
}

void UAcMenuBarWidget::ShowButtons(TConstArrayView<FAcMenuBarButtonState> InStates, int32 InSkillCredits)
{
	States = TArray<FAcMenuBarButtonState>(InStates);
	SkillCredits = FMath::Max(0, InSkillCredits);
	Paint();
}

const FAcMenuBarButtonState* UAcMenuBarWidget::FindState(FName PanelId) const
{
	return States.FindByPredicate([PanelId](const FAcMenuBarButtonState& Candidate) { return Candidate.PanelId == PanelId; });
}

void UAcMenuBarWidget::Paint()
{
	const TConstArrayView<FAcMenuBarEntry> Entries = UAcMenuBarDomain::GetEntries();
	for (int32 Index = 0; Index < Entries.Num() && Index < Buttons.Num(); ++Index)
	{
		UAcUiButton* Button = Buttons[Index];
		if (!Button)
		{
			continue;
		}
		const FAcMenuBarEntry& Entry = Entries[Index];
		const FAcMenuBarButtonState* State = FindState(Entry.PanelId);
		const bool bOpen = State && State->bOpen;
		const bool bEnabled = State && State->bEnabled;
		const FText HintText = State ? AcShellGamepad::ForDevice(FText::FromString(State->KeyHint), FText::GetEmpty()) : FText::GetEmpty();
		// A refresh runs five times a second: the button repaints only on a change.
		Button->SetToggled(bOpen);
		Button->SetIsEnabled(bEnabled);

		// The tooltip: the name, its key, and the credits (in words only: a dot on Character stayed lit for a
		// single credit, while most skills cost several). Whether the panel is open is the lit plate's to show, not
		// the tooltip's words (#2318, review 23); a screen reader, which does not see the plate, hears it.
		FText Tooltip = HintText.IsEmpty() ? Entry.Label
			: FText::Format(LOCTEXT("WithKey", "{0} ({1})"), Entry.Label, HintText);
		FText Accessible = bOpen ? FText::Format(LOCTEXT("Open", "{0}, open"), Tooltip) : Tooltip;
		if (Entry.PanelId == GAcMenuBarCharacterId && SkillCredits > 0)
		{
			const FText CreditsFormat = LOCTEXT("Credits", "{0}\n{1} unspent skill {1}|plural(one=credit,other=credits)");
			Tooltip = FText::Format(CreditsFormat, Tooltip, SkillCredits);
			Accessible = FText::Format(CreditsFormat, Accessible, SkillCredits);
		}
		// SetTooltip and SetAccessibleLabel repaint nothing when unchanged.
		Button->SetTooltip(Tooltip, true);
		if (!Button->GetAccessibleLabel().EqualTo(Accessible))
		{
			Button->SetAccessibleLabel(Accessible);
		}
	}
}

UAcUiButton* UAcMenuBarWidget::GetButton(FName PanelId) const
{
	const int32 Index = UAcMenuBarDomain::FindEntryIndex(PanelId);
	return Buttons.IsValidIndex(Index) ? Buttons[Index].Get() : nullptr;
}

FText UAcMenuBarWidget::GetHintText(FName PanelId) const
{
	const FAcMenuBarButtonState* State = FindState(PanelId);
	return State ? FText::FromString(State->KeyHint) : FText::GetEmpty();
}

#undef LOCTEXT_NAMESPACE
