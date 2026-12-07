#include "AcMenuBarWidget.h"

#include "AcBridgeLog.h"
#include "AcUiHudZones.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitTypes.h"

#include "Blueprint/WidgetTree.h"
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

UAcMenuBarWidget::UAcMenuBarWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("MenuBar");
}

void UAcMenuBarWidget::SetMenuBarDomain(UAcMenuBarDomain* InDomain)
{
	Domain = InDomain;
}

UTexture2D* UAcMenuBarWidget::LoadGlyph(const FAcMenuBarEntry& Entry)
{
	if (!Entry.Icon)
	{
		return nullptr;
	}
	const FString Name = FString::Printf(TEXT("T_MenuBar_%s"), Entry.Icon);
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
		Frame->SetWidthOverride(static_cast<float>(Zone.Reserved.X));
		Frame->SetHeightOverride(static_cast<float>(Zone.Reserved.Y));
		Frame->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			AcUiHudZones::ApplySlot(*FrameSlot, GetHudPanelId(), AcUiHudZones::GReferenceViewport);
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);

		// One row (#2247): eight square buttons a gap apart, filling the zone's width.
		UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("MenuBarRow"));
		Row->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Frame->AddChild(Row);
		const TConstArrayView<FAcMenuBarEntry> Entries = UAcMenuBarDomain::GetEntries();
		Buttons.Reset();
		for (int32 Index = 0; Index < Entries.Num(); ++Index)
		{
			if (UHorizontalBoxSlot* CellSlot = Row->AddChildToHorizontalBox(BuildButton(Entries[Index])))
			{
				CellSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
				CellSlot->SetPadding(FMargin(Index == 0 ? 0.0f : ButtonGap, 0.0f, 0.0f, 0.0f));
				CellSlot->SetVerticalAlignment(VAlign_Center);
			}
		}
	}
	TSharedRef<SWidget> Built = Super::RebuildWidget();
	Paint();
	return Built;
}

UWidget* UAcMenuBarWidget::BuildButton(const FAcMenuBarEntry& Entry)
{
	const FString Name = Entry.ButtonName.ToString();
	USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), *(Name + TEXT("Box")));
	Box->SetWidthOverride(ButtonSize);
	Box->SetHeightOverride(ButtonSize);
	Box->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	UOverlay* Overlay = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), *(Name + TEXT("Overlay")));
	Overlay->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Box->AddChild(Overlay);

	// #2247: the panel's glyph on the Compact plate (lit while its panel is open); its name and key are the
	// tooltip and accessible label (Paint).
	UAcUiButton* Button = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), Entry.ButtonName);
	Button->SetRole(EAcUiButtonRole::Compact);
	Button->SetImageLabel(LoadGlyph(Entry), GlyphSize);
	// #2318: a "Name (Key)" tooltip fits its words, with no minimum width.
	Button->SetTooltip(Entry.Label, true);
	Button->SetAccessibleLabel(Entry.Label);
	Button->OnPayloadClicked().AddUObject(this, &UAcMenuBarWidget::HandleButtonClicked, Entry.PanelId);
	if (UOverlaySlot* ButtonSlot = Overlay->AddChildToOverlay(Button))
	{
		ButtonSlot->SetHorizontalAlignment(HAlign_Fill);
		ButtonSlot->SetVerticalAlignment(VAlign_Fill);
	}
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
		const FText HintText = State ? FText::FromString(State->KeyHint) : FText::GetEmpty();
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
