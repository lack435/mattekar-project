#include "AcEffectPinsWidget.h"

#include "AcEditHudDomain.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcMagicWidgetParts.h"
#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiHudZones.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitTypes.h"
#include "Kit/AcUiRichTooltip.h"

#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"

#define LOCTEXT_NAMESPACE "MattekarEffectPins"

static const FName GAcEffectPinKey(TEXT("EffectPin"));
static const FName GAcEffectPinUnpinKey(TEXT("Unpin"));
/** A pin's tile: retail's 32 px spell art, the tiles abutting as the kit's item slots do. */
static constexpr int32 GAcEffectPinTileSize = 32;

UAcEffectPinsWidget::UAcEffectPinsWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("EffectPins");
}

void UAcEffectPinsWidget::SetMagicDomain(UAcMagicDomain* InDomain)
{
	if (Domain)
	{
		if (UAcMagicModel* Model = Domain->GetModel())
		{
			Model->OnMagicChanged.RemoveDynamic(this, &UAcEffectPinsWidget::HandleModelChanged);
		}
		Domain->OnEffectPinsChanged().Remove(PinsChangedHandle);
	}
	PinsChangedHandle.Reset();
	Domain = InDomain;
	if (Domain)
	{
		if (UAcMagicModel* Model = Domain->GetModel())
		{
			Model->OnMagicChanged.AddUniqueDynamic(this, &UAcEffectPinsWidget::HandleModelChanged);
		}
		PinsChangedHandle = Domain->OnEffectPinsChanged().AddWeakLambda(this, [this]() { Refresh(); });
	}
	Refresh();
}

void UAcEffectPinsWidget::NativeConstruct()
{
	Super::NativeConstruct();
	if (!PresentationRefreshHandle.IsValid())
	{
		// A contrast toggle or theme reload repaints the slots' art and scrims (the slots repaint their own states).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { Paint(); });
	}
	if (!EditHudChangedHandle.IsValid())
	{
		// A collapsed panel does not tick: entering or leaving Edit HUD shows or drops the placeholder.
		EditHudChangedHandle = UAcEditHudDomain::OnEditHudChanged().AddWeakLambda(this, [this](const UWorld* World, bool bEditing)
		{
			(void)bEditing;
			if (World == GetWorld())
			{
				Refresh();
			}
		});
	}
	Refresh();
}

void UAcEffectPinsWidget::NativeDestruct()
{
	if (PresentationRefreshHandle.IsValid())
	{
		AcTextStyle::OnPresentationRefresh().Remove(PresentationRefreshHandle);
		PresentationRefreshHandle.Reset();
	}
	if (EditHudChangedHandle.IsValid())
	{
		UAcEditHudDomain::OnEditHudChanged().Remove(EditHudChangedHandle);
		EditHudChangedHandle.Reset();
	}
	if (PinMenu)
	{
		PinMenu->Close();
	}
	Super::NativeDestruct();
}

void UAcEffectPinsWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (!Domain)
	{
		return;
	}
	// A timed pin drains once a second; a newly resident icon, bubble or mark reaches its slot.
	const int32 Second = FMath::FloorToInt(Domain->GetEffectElapsedSeconds());
	const uint64 IconGeneration = Domain->GetSpellIconResidencyGeneration();
	const bool bTimed = Resolved.ContainsByPredicate([](const AcMagicEffectPins::FResolvedPin& Pin)
	{
		return Pin.IsActive() && Pin.Lifetime == EAcMagicEffectLifetime::Timed;
	});
	if ((bTimed && Second != PaintedSecond) || IconGeneration != PaintedIconGeneration)
	{
		Refresh();
	}
}

TSharedRef<SWidget> UAcEffectPinsWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;

		// Its zone under the effects indicator (ADR 0046 section 4); the frame passes the pointer through between
		// the slots.
		FAcUiHudZoneSlot Zone;
		AcUiHudZones::FindSlot(GetHudPanelId(), AcUiHudZones::GReferenceViewport, Zone);
		USizeBox* Frame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("EffectPinsFrame"));
		Frame->SetHeightOverride(static_cast<float>(Zone.Reserved.Y));
		Frame->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			AcUiHudZones::ApplySlot(*FrameSlot, GetHudPanelId(), AcUiHudZones::GReferenceViewport);
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);

		UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("EffectPinsRow"));
		Row->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Frame->AddChild(Row);
		for (int32 Index = 0; Index < AcLayoutProfileFormat::MaxEffectPins; ++Index)
		{
			UAcUiItemSlot* PinSlot = WidgetTree->ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(),
				FName(*FString::Printf(TEXT("EffectPin%d"), Index)));
			PinSlot->SetTileSize(GAcEffectPinTileSize);
			// A pin drains from the top (#2408, review 25), the spent band in greys and lightly darkened rather
			// than under the dark scrim, so the drain ends where an inactive pin's look begins (#2486, review 27).
			PinSlot->SetCooldownEdge(EAcUiItemSlotCooldownEdge::Top);
			PinSlot->SetCooldownGreyed(true);
			FAcUiPayload Payload;
			Payload.Key = GAcEffectPinKey;
			Payload.Id = Index;
			PinSlot->SetPayload(Payload);
			PinSlot->OnSlotClicked().AddUObject(this, &UAcEffectPinsWidget::HandleSlotClicked);
			PinSlot->OnSlotRightPressed().AddUObject(this, &UAcEffectPinsWidget::HandleSlotRightPressed);
			UAcTooltipWidget::ApplyRich(PinSlot, FAcUiRichTooltipProvider::CreateWeakLambda(this, [this, Index]()
			{
				return GetPinTooltip(Index);
			}));
			if (UHorizontalBoxSlot* BoxSlot = Row->AddChildToHorizontalBox(PinSlot))
			{
				BoxSlot->SetVerticalAlignment(VAlign_Top);
			}
			Slots.Add(PinSlot);
		}

		PinMenu = WidgetTree->ConstructWidget<UAcUiContextMenu>(UAcUiContextMenu::StaticClass(), TEXT("EffectPinMenu"));
		PinMenu->OnItemChosen().AddUObject(this, &UAcEffectPinsWidget::HandleMenuChosen);
		if (UCanvasPanelSlot* MenuSlot = Canvas->AddChildToCanvas(PinMenu))
		{
			MenuSlot->SetAutoSize(false);
			MenuSlot->SetSize(FVector2D::ZeroVector);
		}
	}
	TSharedRef<SWidget> Built = Super::RebuildWidget();
	Paint();
	return Built;
}

UAcUiItemSlot* UAcEffectPinsWidget::GetPinSlot(int32 Index) const
{
	return Slots.IsValidIndex(Index) ? Slots[Index].Get() : nullptr;
}

void UAcEffectPinsWidget::HandleModelChanged()
{
	Refresh();
}

void UAcEffectPinsWidget::HandleSlotClicked(UAcUiItemSlot& PinSlot, const FAcUiPayload& Payload)
{
	(void)PinSlot;
	if (Domain && Payload.Key == GAcEffectPinKey && !IsHudLayoutUnlocked())
	{
		Domain->OpenEffectPin(static_cast<int32>(Payload.Id));
	}
}

void UAcEffectPinsWidget::HandleSlotRightPressed(UAcUiItemSlot& PinSlot, const FAcUiPayload& Payload,
	const FVector2D& ScreenPosition)
{
	(void)PinSlot;
	if (Payload.Key == GAcEffectPinKey && !IsHudLayoutUnlocked())
	{
		OpenPinMenu(static_cast<int32>(Payload.Id), ScreenPosition);
	}
}

void UAcEffectPinsWidget::OpenPinMenu(int32 Index, const FVector2D& ScreenPosition)
{
	if (!PinMenu || !Resolved.IsValidIndex(Index))
	{
		return;
	}
	MenuPinIndex = Index;
	FAcUiMenuItem Unpin;
	Unpin.Label = LOCTEXT("Unpin", "Unpin");
	Unpin.Payload.Key = GAcEffectPinUnpinKey;
	Unpin.Payload.Id = Index;
	PinMenu->SetItems({Unpin});
	PinMenu->OpenAt(ScreenPosition);
}

void UAcEffectPinsWidget::HandleMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload)
{
	Menu.Close();
	if (Domain && Payload.Key == GAcEffectPinUnpinKey && Payload.Id == MenuPinIndex)
	{
		Domain->UnpinEffect(MenuPinIndex);
	}
	MenuPinIndex = INDEX_NONE;
}

FAcUiRichTooltipContent UAcEffectPinsWidget::GetPinTooltip(int32 Index) const
{
	FAcUiRichTooltipContent Content;
	const UAcMagicModel* Model = Domain ? Domain->GetModel() : nullptr;
	if (!Model || !Domain->GetEffectPins().IsValidIndex(Index))
	{
		return Content;
	}
	// Resolved afresh, so the time left is the second's.
	const TArray<AcMagicEffectPins::FResolvedPin> Fresh = AcMagicEffectPins::Resolve(
		MakeArrayView(&Domain->GetEffectPins()[Index], 1), Model->GetEffectValues(),
		[Model](int64 SpellId) { return Model->FindSpell(SpellId); }, Domain->GetEffectElapsedSeconds());
	const AcMagicEffectPins::FResolvedPin& Pin = Fresh[0];
	Content.AddTitle(Pin.Name.IsEmpty() ? LOCTEXT("Unnamed", "Pinned effect") : FText::FromString(Pin.Name));
	if (Pin.IsActive())
	{
		Content.AddSubtitle(AcMagicWidgetParts::EffectMetaText(Pin.Classification,
			Pin.Lifetime == EAcMagicEffectLifetime::Timed, Pin.RemainingSeconds));
	}
	else
	{
		Content.AddSubtitle(LOCTEXT("NotActive", "Not active"));
	}
	if (!Pin.Description.IsEmpty())
	{
		Content.AddNote(FText::FromString(Pin.Description), EAcUiTone::Normal);
	}
	Content.AddNote(Pin.IsActive()
		? AcShellGamepad::ForDevice(LOCTEXT("HintActive", "Click to see it in your effects. Right-click to unpin."),
			LOCTEXT("HintActivePad", "Press A to see it in your effects, X to unpin."))
		: Pin.bLearned
		? AcShellGamepad::ForDevice(LOCTEXT("HintLearned", "Click to find it in your spellbook. Right-click to unpin."),
			LOCTEXT("HintLearnedPad", "Press A to find it in your spellbook, X to unpin."))
		: AcShellGamepad::ForDevice(LOCTEXT("HintUnpin", "Right-click to unpin."), LOCTEXT("HintUnpinPad", "Press X to unpin.")));
	return Content;
}

void UAcEffectPinsWidget::Refresh()
{
	const UAcMagicModel* Model = Domain ? Domain->GetModel() : nullptr;
	const bool bValid = Model && Model->IsValid();
	Resolved = bValid ? AcMagicEffectPins::Resolve(Domain->GetEffectPins(), Model->GetEffectValues(),
		[Model](int64 SpellId) { return Model->FindSpell(SpellId); }, Domain->GetEffectElapsedSeconds()) : TArray<AcMagicEffectPins::FResolvedPin>();
	// Nothing pinned, or nothing to resolve against: hidden, except as Edit HUD's placeholder (ADR 0046 P5-1).
	SetVisibility(!Resolved.IsEmpty() || IsHudLayoutUnlocked() ? ESlateVisibility::SelfHitTestInvisible
		: ESlateVisibility::Collapsed);
	if (Resolved.IsEmpty() && PinMenu && PinMenu->IsOpen())
	{
		PinMenu->Close();
	}
	Paint();
}

void UAcEffectPinsWidget::Paint()
{
	PaintedSecond = Domain ? FMath::FloorToInt(Domain->GetEffectElapsedSeconds()) : INDEX_NONE;
	PaintedIconGeneration = Domain ? Domain->GetSpellIconResidencyGeneration() : 0u;
	// Edit HUD with nothing pinned: the whole row as empty wells, so the player sees what they place.
	const bool bPlaceholder = Resolved.IsEmpty() && IsHudLayoutUnlocked();
	for (int32 Index = 0; Index < Slots.Num(); ++Index)
	{
		UAcUiItemSlot* PinSlot = Slots[Index];
		if (!PinSlot)
		{
			continue;
		}
		if (!Resolved.IsValidIndex(Index))
		{
			PinSlot->ClearArt();
			PinSlot->SetDesaturated(false);
			PinSlot->SetCooldown(0.0f, 0.0f);
			PinSlot->SetVisibility(bPlaceholder ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
			continue;
		}
		const AcMagicEffectPins::FResolvedPin& Pin = Resolved[Index];
		const FAcUiItemArt Art = Domain ? Domain->SpellArt(Pin.IconId, Pin.ScarabLevel, Pin.Bitfield) : FAcUiItemArt();
		// Filled even while its icon is not resident yet (or never resolves): a pin stays clickable and unpinnable.
		PinSlot->SetArt(Art);
		// Active: filled by its time left (the spent share, from the top, in greys and lightly darkened); inactive:
		// the whole art so, exactly a fully spent drain, still readable on the dark ground (#2408, #2486).
		PinSlot->SetDesaturated(!Pin.IsActive());
		PinSlot->SetCooldown(Pin.IsActive() ? 1.0f - Pin.Fill : 0.0f, 0.0f);
		PinSlot->SetVisibility(ESlateVisibility::Visible);
	}
}

#undef LOCTEXT_NAMESPACE
