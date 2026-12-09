#include "AcRetailCombatPanelDomain.h"

#include "AcActionBarDomain.h"
#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterDomain.h"
#include "AcCharacterModel.h"
#include "AcCombatPanelRetailLayout.h"
#include "AcCore/AcClientRuleProfile.h"
#include "AcCore/AcSpellRules.h"
#include "AcFrameContext.h"
#include "AcHudVisibility.h"
#include "AcInventoryRetailLayout.h"
#include "AcLegacyViewDomain.h"
#include "AcLobbyDomain.h"
#include "AcMessageShadowDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcPlayerOptionCatalog.h"
#include "AcRetailExaminationDomain.h"
#include "AcRetailSpellbookDomain.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "AcSettingsDomain.h"
#include "AcSpellDragOperation.h"
#include "AcSpellIconArt.h"
#include "AcTargetedUseDomain.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "Algo/Compare.h"
#include "Algo/Transform.h"
#include "Blueprint/UserWidget.h"
#include "Engine/World.h"
#include "Kit/AcUiItemSlot.h"
#include "ac_bridge_protocol.h"

namespace Retail = AcCombatPanelRetail;

struct FCombatOptionCheckbox
{
	uint32 Element = 0;
	uint32 Option = 0;
	const char* Label = nullptr;
	const char* Help = nullptr;
};

static constexpr FCombatOptionCheckbox CombatOptions[] = {
	{Retail::RepeatAttacks, AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK, "ID_CombatPanelOption_AutoRepeatAttack",
		"ID_PlayerOption_AutoRepeatAttack_Help"},
	{Retail::AutoTarget, AC_PLAYER_OPTION_AUTO_TARGET, "ID_CombatPanelOption_AutoTarget",
		"ID_PlayerOption_AutoTarget_Help"},
	{Retail::KeepTargetInView, AC_PLAYER_OPTION_KEEP_TARGET_IN_VIEW, "ID_CombatPanelOption_ViewCombatTarget",
		"ID_PlayerOption_ViewCombatTarget_Help"},
};

static bool RequiresTarget(const FAcUiActionBarSpell& Spell)
{
	return Spell.TargetType != 0 && (Spell.Bitfield & 0x8) == 0;
}

static const FAcUiActionBarTab* FindOpenTab(const FAcUiActionBarState& Bar)
{
	return Bar.Tabs.IsValidIndex(Bar.ActiveTab) ? &Bar.Tabs[Bar.ActiveTab] : nullptr;
}

/** The spell in the open tab's favorite at Index; 0 for an empty place. */
static uint32 FindTabSpell(const FAcUiActionBarState& Bar, int32 Index)
{
	const FAcUiActionBarTab* Tab = FindOpenTab(Bar);
	const int64 SpellId = Tab && Tab->Spells.IsValidIndex(Index) ? Tab->Spells[Index].SpellId : 0;
	return SpellId > 0 && SpellId <= MAX_uint32 ? static_cast<uint32>(SpellId) : 0u;
}

TArray<FAcOriginalViewItemSlot> AcCombatPanelRetail::BuildFavoriteSlots(const FAcUiActionBarState& Bar,
	bool bNumberEmptyPlaces)
{
	TArray<FAcOriginalViewItemSlot> Slots;
	const FAcUiActionBarTab* Tab = FindOpenTab(Bar);
	if (!Tab)
	{
		return Slots;
	}
	const int32 FavoriteCount = Tab->Spells.Num();
	const int32 SlotCount = bNumberEmptyPlaces ? FMath::Max(FavoriteCount, NumberedSpells) : FavoriteCount;
	Slots.Reserve(SlotCount);
	const bool bEndowmentSelected = Bar.Endowment.IsSelectedOn(Bar.ActiveTab);
	for (const FAcUiActionBarSpell& Spell : Tab->Spells)
	{
		FAcOriginalViewItemSlot& Slot = Slots.AddDefaulted_GetRef();
		Slot.bHasItem = Spell.IconId > 0 && Spell.IconId <= MAX_uint32;
		Slot.Icon = static_cast<uint32>(Spell.IconId);
		Slot.bSpell = true;
		Slot.SpellPowerLevel = static_cast<uint32>(FMath::Max(Spell.IconPowerLevel, 0));
		Slot.SpellBitfield = static_cast<uint32>(Spell.Bitfield);
		Slot.bSelected = !bEndowmentSelected && Spell.SpellId == Tab->SelectedSpellId;
		if (Spell.bMetadataValid && !Spell.Name.IsEmpty())
		{
			Slot.Tooltip = Spell.Name + TEXT("\nDouble-click to cast this spell");
		}
	}
	Slots.SetNum(SlotCount);
	for (int32 Index = 0; Index < FMath::Min(SlotCount, NumberedSpells); ++Index)
	{
		Slots[Index].ShortcutNumber = Index;
	}
	return Slots;
}

static const FAcUiActionBarSpell* FindSelectedSpell(const FAcUiActionBarTab& Tab)
{
	return Tab.SelectedSpellId > 0 ? Tab.Spells.FindByPredicate(
		[&Tab](const FAcUiActionBarSpell& Spell) { return Spell.SpellId == Tab.SelectedSpellId; }) : nullptr;
}

static AcCore::ESpellCastOutcome CheckPanelCast(const UAcBridgeSubsystem& Subsystem, const FAcUiActionBarSpell& Spell,
	const FAcUiSelection& Selection, bool bEndowmentSelected)
{
	using AcCore::ESpellCastOutcome;
	if (!RequiresTarget(Spell))
	{
		return ESpellCastOutcome::SendUntargeted;
	}
	const uint32 TargetId = Selection.bValid && Selection.bHasTarget ? static_cast<uint32>(Selection.SelectedIid) : 0u;
	if (bEndowmentSelected)
	{
		// Wielded casters go through targeted item use.
		return TargetId ? ESpellCastOutcome::SendTargeted : ESpellCastOutcome::SelectTarget;
	}
	const UAcUiInventoryModel* Inventory = Subsystem.GetInventoryModel();
	const uint32 PlayerId = Inventory ? static_cast<uint32>(Inventory->GetPlayerIid()) : 0u;
	const AcCore::FSpellTargetFacts Target{Selection.ItemType, (Selection.CastFlags & AC_SEL_CAST_STACKED) != 0,
		(Selection.CastFlags & AC_SEL_CAST_PLAYER_OR_ATTACKABLE) != 0, (Selection.CastFlags & AC_SEL_CAST_PET) != 0};
	return AcCore::CheckSpellTarget(static_cast<uint32>(Spell.TargetType), PlayerId, TargetId,
		Selection.bUseMetadataValid ? &Target : nullptr);
}

static bool CanCast(AcCore::ESpellCastOutcome Outcome)
{
	return Outcome == AcCore::ESpellCastOutcome::SendUntargeted || Outcome == AcCore::ESpellCastOutcome::SendTargeted;
}

void UAcRetailCombatPanelDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
}

void UAcRetailCombatPanelDomain::Deinitialize()
{
	Release();
	PanelSurface = nullptr;
	PowerBarSurface = nullptr;
	Subsystem = nullptr;
}

void UAcRetailCombatPanelDomain::OnBridgeLost()
{
	Release();
	InitialFavoriteIds.Reset();
	InitialFavoriteTab = INDEX_NONE;
	bNumberEmptyFavoritePlaces = false;
}

void UAcRetailCombatPanelDomain::Release()
{
	HidePanel();
	HidePowerBar();
	if (PanelSurface)
	{
		PanelSurface->Bind(nullptr);
	}
	if (PowerBarSurface)
	{
		PowerBarSurface->Bind(nullptr);
	}
	PanelWindow.Reset();
	PowerBarWindow.Reset();
	WindowAppearance.Reset();
	LastSpellListTab = INDEX_NONE;
	LastSpellListSelection = 0;
}

void UAcRetailCombatPanelDomain::HidePanel()
{
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	if (Host && PanelSurface && Host->IsHosted(*PanelSurface))
	{
		Host->ReleaseWindow(*PanelSurface);
	}
	bPanelShown = false;
	ShownPage = EPage::None;
}

void UAcRetailCombatPanelDomain::HidePowerBar()
{
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	if (Host && PowerBarSurface && Host->IsHosted(*PowerBarSurface))
	{
		Host->ReleaseWindow(*PowerBarSurface);
	}
	bPowerBarShown = false;
}

bool UAcRetailCombatPanelDomain::EnsureWindows(const TSharedPtr<const IAcOriginalViewUiAppearance>& Appearance)
{
	if (PanelWindow && PowerBarWindow && WindowAppearance.Pin() == Appearance)
	{
		return true;
	}
	Release();
	PanelWindow = Appearance->CreateRetailWindow(Retail::LayoutId, Retail::RootKey);
	PowerBarWindow = Appearance->CreateRetailWindow(Retail::PowerBarLayoutId, Retail::PowerBarRootKey);
	WindowAppearance = Appearance;
	if (!PanelWindow || !PowerBarWindow)
	{
		return false;
	}
	// The panel's set-up hides both pages (gmCombatPanelUI::SetupChildren); a page shows itself by the combat mode.
	PanelWindow->SetVisible(Retail::RootKey, true);
	PanelWindow->SetVisible(Retail::CombatPage, false);
	PanelWindow->SetVisible(Retail::SpellPage, false);
	for (const uint32 Tab : Retail::Tabs)
	{
		PanelWindow->RegisterTabButton(Tab);
	}
	for (const FCombatOptionCheckbox& Checkbox : CombatOptions)
	{
		PanelWindow->SetText(Checkbox.Element, Appearance->FormatRetailText(Retail::OptionStringTable, Checkbox.Label, {}));
		PanelWindow->SetElementTooltip(Checkbox.Element,
			Appearance->FormatRetailText(Retail::OptionStringTable, Checkbox.Help, {}));
	}
	PowerBarWindow->SetVisible(Retail::PowerBarRootKey, true);
	PanelWindow->SetVisible(Retail::EndowmentIcon, false);
	return true;
}

UAcRetailWindowSurface* UAcRetailCombatPanelDomain::EnsurePanelSurface()
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (PanelSurface || !World)
	{
		return PanelSurface;
	}
	PanelSurface = CreateWidget<UAcRetailWindowSurface>(World, UAcRetailWindowSurface::StaticClass());
	const TWeakObjectPtr<UAcRetailCombatPanelDomain> Weak(this);
	PanelSurface->OnButtonClicked = [Weak](uint32 ElementId)
	{
		if (UAcRetailCombatPanelDomain* Domain = Weak.Get())
		{
			Domain->HandleButtonClicked(ElementId);
		}
	};
	PanelSurface->OnButtonPressed = [Weak](uint32 ElementId)
	{
		if (UAcRetailCombatPanelDomain* Domain = Weak.Get())
		{
			Domain->HandleButtonPressed(ElementId);
		}
	};
	PanelSurface->OnButtonReleased = [Weak](uint32 ElementId)
	{
		if (UAcRetailCombatPanelDomain* Domain = Weak.Get())
		{
			Domain->HandleButtonReleased(ElementId);
		}
	};
	PanelSurface->OnSlotPressed = [Weak](uint32 ListId, int32 Index)
	{
		if (UAcRetailCombatPanelDomain* Domain = Weak.Get())
		{
			Domain->HandleSlotPressed(ListId, Index);
		}
	};
	PanelSurface->OnSlotDoubleClicked = [Weak](uint32 ListId, int32 Index)
	{
		if (UAcRetailCombatPanelDomain* Domain = Weak.Get())
		{
			Domain->HandleSlotDoubleClicked(ListId, Index);
		}
	};
	PanelSurface->OnSlotDrag = [Weak](uint32 ListId, int32 Index) -> UDragDropOperation*
	{
		UAcRetailCombatPanelDomain* Domain = Weak.Get();
		return Domain ? Domain->BeginFavoriteDrag(ListId, Index) : nullptr;
	};
	PanelSurface->OnDragOver = [Weak](UDragDropOperation& Operation, const FIntPoint& Pixel)
	{
		const UAcRetailCombatPanelDomain* Domain = Weak.Get();
		const UAcSpellDragOperation* Drag = Cast<UAcSpellDragOperation>(&Operation);
		return Domain && Drag && Domain->FindFavoriteDropPosition(*Drag, Pixel) != INDEX_NONE;
	};
	PanelSurface->OnDrop = [Weak](UDragDropOperation& Operation, const FIntPoint& Pixel)
	{
		UAcRetailCombatPanelDomain* Domain = Weak.Get();
		UAcSpellDragOperation* Drag = Cast<UAcSpellDragOperation>(&Operation);
		return Domain && Drag && Domain->DropFavorite(*Drag, Pixel);
	};
	PanelSurface->OnDragCancelled = [Weak](UDragDropOperation& Operation, bool bReleased)
	{
		UAcRetailCombatPanelDomain* Domain = Weak.Get();
		const UAcSpellDragOperation* Drag = Cast<UAcSpellDragOperation>(&Operation);
		if (Domain && Drag)
		{
			Domain->FinishFavoriteDrag(*Drag, bReleased);
		}
	};
	PanelSurface->OnPressed = [Weak](const FIntPoint& Pixel)
	{
		UAcRetailCombatPanelDomain* Domain = Weak.Get();
		return Domain && Domain->HandlePressed(Pixel);
	};
	PanelSurface->OnDoubleClicked = [Weak](const FIntPoint& Pixel)
	{
		UAcRetailCombatPanelDomain* Domain = Weak.Get();
		return Domain && Domain->HandleDoubleClicked(Pixel);
	};
	PanelSurface->OnRightPressed = [Weak](const FIntPoint& Pixel)
	{
		UAcRetailCombatPanelDomain* Domain = Weak.Get();
		return Domain && Domain->HandleRightPressed(Pixel);
	};
	PanelSurface->OnHold = [Weak](const FIntPoint& Pixel)
	{
		UAcRetailCombatPanelDomain* Domain = Weak.Get();
		return Domain && Domain->HandleHold(Pixel);
	};
	PanelSurface->OnHeldMove = [Weak](const FIntPoint& Pixel)
	{
		if (UAcRetailCombatPanelDomain* Domain = Weak.Get())
		{
			Domain->HandleHeldMove(Pixel);
		}
	};
	return PanelSurface;
}

void UAcRetailCombatPanelDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance =
		Legacy && Host && Host->IsHosting() && Ctx.bInWorld ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	const UAcUiModel* UiModel = Subsystem ? Subsystem->GetUiModel() : nullptr;
	if (UiModel && Ctx.bInWorld)
	{
		ObserveSpellShortcuts(UiModel->GetActionBar());
	}
	if (!Appearance || !UiModel || !EnsureWindows(Appearance))
	{
		Release();
		return;
	}
	const FAcUiActionBarState& Bar = UiModel->GetActionBar();
	const bool bShowCombatBand = Bar.Presentation == EAcUiActionBarPresentation::Melee &&
		ShouldShowCombatBand(Ctx.PlayerGuid);
	SyncPanel(Bar, bShowCombatBand);
	SyncPowerBar(Bar, bShowCombatBand);
}

void UAcRetailCombatPanelDomain::ObserveSpellShortcuts(const FAcUiActionBarState& Bar)
{
	if (bNumberEmptyFavoritePlaces || !Bar.bValid || !Bar.bSpellsValid ||
		Bar.Presentation != EAcUiActionBarPresentation::Spell)
	{
		return;
	}
	const FAcUiActionBarTab* Tab = FindOpenTab(Bar);
	if (!Tab)
	{
		return;
	}
	if (InitialFavoriteTab == INDEX_NONE)
	{
		InitialFavoriteTab = Bar.ActiveTab;
		Algo::Transform(Tab->Spells, InitialFavoriteIds, &FAcUiActionBarSpell::SpellId);
		return;
	}
	// A changed tab or order refreshes the overlays. Selecting a spell or leaving magic stance alone does not.
	if (Bar.ActiveTab != InitialFavoriteTab || !Algo::Compare(Tab->Spells, InitialFavoriteIds,
		[](const FAcUiActionBarSpell& Spell, int64 SpellId) { return Spell.SpellId == SpellId; }))
	{
		bNumberEmptyFavoritePlaces = true;
		InitialFavoriteIds.Reset();
	}
}

void UAcRetailCombatPanelDomain::SyncPanel(const FAcUiActionBarState& Bar, bool bShowCombatBand)
{
	// Each page shows itself by the combat mode (RecvNotice_SetCombatMode): the spellcasting bar in magic, the combat
	// bar in melee and missile; in peace neither does, and the panel hides with its last page.
	EPage Page = EPage::None;
	if (Bar.bValid && Bar.Presentation == EAcUiActionBarPresentation::Spell && Bar.bSpellsValid)
	{
		Page = EPage::Spell;
	}
	else if (Bar.bValid && Bar.bCombatValid && (Bar.Presentation == EAcUiActionBarPresentation::Melee ||
		Bar.Presentation == EAcUiActionBarPresentation::Missile))
	{
		Page = EPage::Combat;
	}
	UAcRetailWindowSurface* Surface = Page == EPage::None ? nullptr : EnsurePanelSurface();
	if (!Surface)
	{
		HidePanel();
		return;
	}
	Surface->Bind(PanelWindow);
	ShownPage = Page;
	PanelWindow->SetVisible(Retail::SpellPage, Page == EPage::Spell);
	PanelWindow->SetVisible(Retail::CombatPage, Page == EPage::Combat);
	if (Page == EPage::Spell)
	{
		SyncEndowment(Bar);
		SyncSpellPage(Bar);
	}
	else
	{
		SyncCombatPage(Bar, bShowCombatBand);
	}
	Surface->Present();
	bPanelShown = true;
	UAcRetailUiDomain* Host = Subsystem->GetDomain<UAcRetailUiDomain>();
	if (Host && !Host->IsHosted(*Surface))
	{
		Host->HostWindow(AcRetailUiWindow::CombatPanel, *Surface, PanelWindow);
	}
}

void UAcRetailCombatPanelDomain::SyncSpellPage(const FAcUiActionBarState& Bar)
{
	// UIElement_Panel::OpenTab: the open tab at 0x0C, the others at 0x0B. Every bank holds a list of the same id, so
	// the first bank shows the open tab's favorites and the others stay hidden; the banks share one box.
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Retail::Tabs); ++Index)
	{
		PanelWindow->SetState(Retail::Tabs[Index], Index == Bar.ActiveTab ? Retail::TabOpenState : Retail::TabClosedState);
		PanelWindow->SetVisible(Retail::Banks[Index], Index == 0);
	}
	const FAcUiActionBarTab* Tab = FindOpenTab(Bar);
	const bool bEndowmentSelected = Bar.Endowment.IsSelectedOn(Bar.ActiveTab);
	PanelWindow->SetItemList(Retail::SpellList, Retail::BuildFavoriteSlots(Bar, bNumberEmptyFavoritePlaces));
	const int64 SelectedSpellId = Tab && !bEndowmentSelected ? Tab->SelectedSpellId : 0;
	if (LastSpellListTab != Bar.ActiveTab || LastSpellListSelection != SelectedSpellId)
	{
		LastSpellListTab = Bar.ActiveTab;
		LastSpellListSelection = SelectedSpellId;
		if (Tab && SelectedSpellId > 0)
		{
			const int32 SelectedIndex = Tab->Spells.IndexOfByPredicate(
				[SelectedSpellId](const FAcUiActionBarSpell& Spell) { return Spell.SpellId == SelectedSpellId; });
			PanelWindow->RevealItemListRow(Retail::SpellList, SelectedIndex);
		}
	}

	// UpdateCastButtonTooltip: the selected spell's name, and the Cast button ghosted unless it can cast now.
	const UAcUiModel* UiModel = Subsystem->GetUiModel();
	const FAcUiSelection Selection = UiModel ? UiModel->GetSelection() : FAcUiSelection();
	const FAcUiActionBarSpell* SelectedSpell = bEndowmentSelected ? &Bar.Endowment.Spell
		: Tab ? FindSelectedSpell(*Tab) : nullptr;
	FString Name;
	FString Tooltip;
	bool bCastable = false;
	if (SelectedSpell)
	{
		Name = SelectedSpell->Name;
		if (bEndowmentSelected)
		{
			const UAcActionBarDomain* ActionBar = Subsystem->GetDomain<UAcActionBarDomain>();
			const FString ItemName = ActionBar ? ActionBar->GetEndowmentItemName(Bar.Endowment.ItemIid) : FString();
			Name = FString::Printf(TEXT("%s (%s)"), *ItemName, *Name);
		}
		const bool bRequiresTarget = RequiresTarget(*SelectedSpell);
		const AcCore::ESpellCastOutcome Outcome = CheckPanelCast(*Subsystem, *SelectedSpell, Selection, bEndowmentSelected);
		bCastable = CanCast(Outcome);
		if (!Name.IsEmpty())
		{
			if (bCastable)
			{
				Tooltip = (bEndowmentSelected ? TEXT("USE the ") : TEXT("CAST ")) + Name;
				if (bRequiresTarget && !Selection.Name.IsEmpty())
				{
					Tooltip += TEXT(" on ") + Selection.Name;
				}
			}
			else if (Outcome != AcCore::ESpellCastOutcome::SelectTarget)
			{
				Tooltip = TEXT("You must select an appropriate target for ") + Name;
			}
			else
			{
				Tooltip = (bEndowmentSelected ? TEXT("You must select a target for the ")
					: TEXT("You must select a target for ")) + Name;
			}
		}
	}
	else
	{
		Tooltip = Bar.Endowment.bPresent || (Tab && !Tab->Spells.IsEmpty()) ? TEXT("Select a spell to cast")
			: TEXT("You have no spells ready to cast");
	}
	PanelWindow->SetText(Retail::SpellName, Name);
	PanelWindow->SetGhosted(Retail::CastButton, !bCastable);
	PanelWindow->SetElementTooltip(Retail::CastButton, Tooltip);
}

void UAcRetailCombatPanelDomain::SyncEndowment(const FAcUiActionBarState& Bar)
{
	const FAcUiSpellEndowment& Endowment = Bar.Endowment;
	PanelWindow->SetVisible(Retail::EndowmentIcon, Endowment.bPresent);
	if (!Endowment.bPresent)
	{
		return;
	}

	FAcOriginalViewItemSlot SpellIcon;
	SpellIcon.bHasItem = Endowment.Spell.IconId > 0 && Endowment.Spell.IconId <= MAX_uint32;
	SpellIcon.Icon = static_cast<uint32>(Endowment.Spell.IconId);
	SpellIcon.bSpell = true;
	SpellIcon.SpellPowerLevel = static_cast<uint32>(FMath::Max(Endowment.Spell.IconPowerLevel, 0));
	SpellIcon.SpellBitfield = static_cast<uint32>(Endowment.Spell.Bitfield);
	PanelWindow->SetElementItemIcon(Retail::EndowmentUnderlay, SpellIcon);

	const UAcUiInventoryModel* Inventory = Subsystem->GetInventoryModel();
	FAcUiInventoryItem Caster;
	FAcOriginalViewItemSlot CasterIcon;
	if (Inventory && Inventory->FindItem(Endowment.ItemIid, Caster))
	{
		CasterIcon = AcInventoryRetail::MakeItemSlot(Caster, 0);
		// Drag art has the base icon, front overlay and effect colour. The inventory underlay stays in its slot.
		CasterIcon.Underlay = 0u;
	}
	PanelWindow->SetElementItemIcon(Retail::EndowmentOverlay, CasterIcon);
	PanelWindow->SetVisible(Retail::EndowmentSelected, Endowment.IsSelectedOn(Bar.ActiveTab));
	PanelWindow->SetElementTooltip(Retail::EndowmentIcon, Caster.Name.IsEmpty() ? FString() :
		FString::Printf(TEXT("%s (%s)\nDouble-click to cast this spell"), *Caster.Name, *Endowment.Spell.Name));
}

void UAcRetailCombatPanelDomain::SyncCombatPage(const FAcUiActionBarState& Bar, bool bShowCombatBand)
{
	// gmCombatUI::RecvNotice_SetCombatMode: the stance's state names the right label Power or Accuracy; the
	// recklessness band shows in melee when the skill is trained.
	const bool bMelee = Bar.Presentation == EAcUiActionBarPresentation::Melee;
	const uint32 State = bMelee ? Retail::MeleeState : Retail::MissileState;
	PanelWindow->SetState(Retail::CombatPage, State);
	PanelWindow->SetState(Retail::PowerLabel, State);
	PanelWindow->SetVisible(Retail::RecklessnessBand, bShowCombatBand);
	// The slider holds the power you ask for; the meter the attack's charge as it builds (SetPowerbarLevel).
	PanelWindow->SetSliderPosition(Retail::PowerSlider, FMath::Clamp(Bar.Combat.DesiredPower, 0.0f, 1.0f));
	// gmCombatUI takes the level only for the ordinary combat bar; the advanced interface's build is the power bar's.
	if (Bar.Combat.PowerBarMode == AC_POWER_BAR_COMBAT)
	{
		PanelWindow->SetMeterValue(Retail::PowerMeter, FMath::Clamp(Bar.Combat.ChargePower, 0.0f, 1.0f));
	}
	// The button group's selection follows the requested height (RecvNotice_AttackHeightChanged).
	PanelWindow->SetHighlighted(Retail::HighAttack, Bar.Combat.AttackHeight == AC_ATK_HEIGHT_HIGH);
	PanelWindow->SetHighlighted(Retail::MediumAttack, Bar.Combat.AttackHeight == AC_ATK_HEIGHT_MEDIUM);
	PanelWindow->SetHighlighted(Retail::LowAttack, Bar.Combat.AttackHeight == AC_ATK_HEIGHT_LOW);
	const UAcSettingsDomain* Settings = Subsystem->GetDomain<UAcSettingsDomain>();
	for (const FCombatOptionCheckbox& Checkbox : CombatOptions)
	{
		bool bEnabled = false;
		if (Settings && Settings->ReadPlayerOption(Checkbox.Option, bEnabled))
		{
			PanelWindow->SetHighlighted(Checkbox.Element, bEnabled);
		}
	}
}

void UAcRetailCombatPanelDomain::SyncPowerBar(const FAcUiActionBarState& Bar, bool bShowCombatBand)
{
	// gmPowerbarUI shows from BeginPowerbar to FinishPowerbar: a jump's charge, or an attack's when the advanced combat
	// interface carries it (the combat bar's own meter does otherwise).
	const uint32 Mode = Bar.bValid && Bar.bCombatValid ? static_cast<uint32>(Bar.Combat.PowerBarMode) : 0u;
	const bool bJump = Mode == AC_POWER_BAR_JUMP;
	const bool bAdvanced = Mode == AC_POWER_BAR_ADVANCED_COMBAT;
	UWorld* World = Subsystem->GetWorld();
	if ((!bJump && !bAdvanced) || !World)
	{
		HidePowerBar();
		return;
	}
	if (!PowerBarSurface)
	{
		PowerBarSurface = CreateWidget<UAcRetailWindowSurface>(World, UAcRetailWindowSurface::StaticClass());
	}
	if (!PowerBarSurface)
	{
		return;
	}
	PowerBarSurface->Bind(PowerBarWindow);
	const bool bMelee = Bar.Presentation == EAcUiActionBarPresentation::Melee;
	PowerBarWindow->SetState(Retail::PowerBarRootKey, bJump ? Retail::PowerBarJumpState
		: bMelee ? Retail::PowerBarMeleeState : Retail::PowerBarMissileState);
	PowerBarWindow->SetVisible(Retail::PowerBarRecklessnessBand, bAdvanced && bShowCombatBand);
	PowerBarWindow->SetMeterValue(Retail::PowerBarMeter, FMath::Clamp(Bar.Combat.ChargePower, 0.0f, 1.0f));
	PowerBarSurface->Present();
	bPowerBarShown = true;
	UAcRetailUiDomain* Host = Subsystem->GetDomain<UAcRetailUiDomain>();
	if (Host && !Host->IsHosted(*PowerBarSurface))
	{
		Host->HostWindow(AcRetailUiWindow::PowerBar, *PowerBarSurface, PowerBarWindow);
	}
}

bool UAcRetailCombatPanelDomain::ShouldShowCombatBand(uint32 PlayerId) const
{
	const UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>();
	const AcCore::FClientRuleProfile& Rules = Lobby ? Lobby->GetNativeClientRules() : AcCore::RetailClientRules;
	if (Rules.CombatBand.SkillId != AcCore::RetailClientRules.CombatBand.SkillId ||
		Rules.CombatBand.MinimumAdvancementClass != AcCore::RetailClientRules.CombatBand.MinimumAdvancementClass)
	{
		// The character model normalizes wire advancement classes to the retail range.
		const UAcMessageShadowDomain* Shadow = Subsystem->GetDomain<UAcMessageShadowDomain>();
		const AcCore::FPlayerDescriptionQualities* Qualities = Shadow ? Shadow->FindPlayerQualities(PlayerId) : nullptr;
		return Qualities && Rules.CombatBand.IsVisible(*Qualities);
	}
	const UAcCharacterDomain* Character = Subsystem->GetDomain<UAcCharacterDomain>();
	const UAcCharacterModel* Model = Character ? Character->GetModel() : nullptr;
	FAcCharacterSkillValue Skill;
	return Model && Model->FindSkill(Retail::RecklessnessSkill, Skill) &&
		Skill.AdvancementClass >= EAcCharacterAdvancementClass::Trained;
}

void UAcRetailCombatPanelDomain::HandleButtonClicked(uint32 ElementId)
{
	UAcUiModel* UiModel = Subsystem ? Subsystem->GetUiModel() : nullptr;
	if (ElementId == Retail::CastButton && ShownPage == EPage::Spell && UiModel)
	{
		const FAcUiActionBarState& Bar = UiModel->GetActionBar();
		const FAcUiActionBarTab* Tab = FindOpenTab(Bar);
		const bool bEndowmentSelected = Bar.Endowment.IsSelectedOn(Bar.ActiveTab);
		const FAcUiActionBarSpell* Spell = bEndowmentSelected ? &Bar.Endowment.Spell : Tab ? FindSelectedSpell(*Tab) : nullptr;
		if (Spell && CanCast(CheckPanelCast(*Subsystem, *Spell, UiModel->GetSelection(), bEndowmentSelected)))
		{
			UiModel->CastSelectedSpell();
		}
		return;
	}
	if (ShownPage == EPage::Spell && Subsystem)
	{
		UAcActionBarDomain* ActionBar = Subsystem->GetDomain<UAcActionBarDomain>();
		if (ActionBar)
		{
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(Retail::Tabs); ++Index)
			{
				if (ElementId == Retail::Tabs[Index])
				{
					ActionBar->RequestSelectSpellTab(Index);
					return;
				}
			}
		}
	}
	if (ShownPage != EPage::Combat)
	{
		return;
	}
	UAcSettingsDomain* Settings = Subsystem ? Subsystem->GetDomain<UAcSettingsDomain>() : nullptr;
	if (!Settings)
	{
		return;
	}
	for (const FCombatOptionCheckbox& Checkbox : CombatOptions)
	{
		if (ElementId == Checkbox.Element)
		{
			bool bEnabled = false;
			const FAcPlayerOptionDefinition* Option = AcPlayerOptionCatalog::FindNative(Checkbox.Option);
			if (Option && Settings->ReadPlayerOption(Checkbox.Option, bEnabled))
			{
				Settings->RequestGameplayOption(Option->Id, !bEnabled);
			}
			return;
		}
	}
}

static int32 GetAttackHeight(uint32 ElementId)
{
	switch (ElementId)
	{
	case Retail::HighAttack:
		return AC_ATK_HEIGHT_HIGH;
	case Retail::MediumAttack:
		return AC_ATK_HEIGHT_MEDIUM;
	case Retail::LowAttack:
		return AC_ATK_HEIGHT_LOW;
	default:
		return 0;
	}
}

void UAcRetailCombatPanelDomain::HandleButtonPressed(uint32 ElementId)
{
	// A press on an attack button asks for that height and builds the attack (SetRequestedAttackHeight).
	UAcUiModel* UiModel = Subsystem ? Subsystem->GetUiModel() : nullptr;
	const int32 Height = GetAttackHeight(ElementId);
	if (Height != 0 && ShownPage == EPage::Combat && UiModel)
	{
		UiModel->SetCombatHeightHeld(Height, true);
	}
}

void UAcRetailCombatPanelDomain::HandleButtonReleased(uint32 ElementId)
{
	// Its release lets the attack go (EndAttackRequest), wherever the pointer is.
	UAcUiModel* UiModel = Subsystem ? Subsystem->GetUiModel() : nullptr;
	const int32 Height = GetAttackHeight(ElementId);
	if (Height != 0 && UiModel)
	{
		UiModel->SetCombatHeightHeld(Height, false);
	}
}

void UAcRetailCombatPanelDomain::HandleSlotPressed(uint32 ListId, int32 Index)
{
	UAcUiModel* UiModel = Subsystem ? Subsystem->GetUiModel() : nullptr;
	if (ListId != Retail::SpellList || ShownPage != EPage::Spell || !UiModel)
	{
		return;
	}
	// In the examine target mode the press examines the favorite's spell (HandleTargetedUseLeftClick); otherwise it
	// selects the favorite (SpellCastSubMenu::SetSelected).
	UAcTargetedUseDomain* TargetedUse = Subsystem->GetDomain<UAcTargetedUseDomain>();
	if (TargetedUse && TargetedUse->AcquireSpell(FindTabSpell(UiModel->GetActionBar(), Index)))
	{
		return;
	}
	UiModel->SelectActionBarSlot(Index);
}

void UAcRetailCombatPanelDomain::HandleSlotDoubleClicked(uint32 ListId, int32 Index)
{
	// A double-click casts it.
	UAcUiModel* UiModel = Subsystem ? Subsystem->GetUiModel() : nullptr;
	if (ListId == Retail::SpellList && ShownPage == EPage::Spell && UiModel)
	{
		UiModel->CastActionBarSlot(Index);
	}
}

UDragDropOperation* UAcRetailCombatPanelDomain::BeginFavoriteDrag(uint32 ListId, int32 Index)
{
	const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
	if (ListId != Retail::SpellList || !bPanelShown || ShownPage != EPage::Spell || !Model)
	{
		return nullptr;
	}
	const FAcUiActionBarState& Bar = Model->GetActionBar();
	const uint32 SpellId = FindTabSpell(Bar, Index);
	if (!SpellId)
	{
		return nullptr;
	}
	const FAcUiActionBarSpell& Spell = Bar.Tabs[Bar.ActiveTab].Spells[Index];
	const bool bHasIcon = Spell.IconId > 0 && Spell.IconId <= MAX_uint32;
	const UWorld* World = Subsystem->GetWorld();
	const bool bOriginalView = AcHudVisibility::IsOriginalViewPresented(World);
	FAcUiItemArt Art{};
	if (UAcAssetLibrary* Assets = Subsystem->GetDomain<UAcAssetLibrary>(); Assets && bHasIcon && !bOriginalView)
	{
		Art = AcSpellIconArt::SpellArt(static_cast<uint32>(Spell.IconId), Spell.IconPowerLevel,
			static_cast<uint32>(Spell.Bitfield), [Assets](uint32 Did, bool bReversed)
			{
				return bReversed ? Assets->ResolveSpellIconTexture(Did, true) : Assets->ResolveSpellChromeTexture(Did);
			}, [Assets](uint32 Did) { return Assets->ResolveSpellChromeTexture(Did); });
	}
	UAcSpellDragOperation* Drag = AcSpellDrag::MakeOperation(*this, World, SpellId,
		Spell.IconId, Spell.IconPowerLevel, Spell.Name, Art);
	if (const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance = WindowAppearance.Pin();
		Appearance && bHasIcon && bOriginalView)
	{
		FAcOriginalViewItemSlot Icon;
		Icon.bHasItem = true;
		Icon.bSpell = true;
		Icon.Icon = static_cast<uint32>(Spell.IconId);
		Icon.SpellPowerLevel = static_cast<uint32>(FMath::Max(Spell.IconPowerLevel, 0));
		Icon.SpellBitfield = static_cast<uint32>(Spell.Bitfield);
		Drag->SetRetailDragIcon(Appearance->CreateRetailDragIcon(Icon));
	}
	Drag->Source = EAcSpellDragSource::ActionBar;
	Drag->SourceTab = Bar.ActiveTab;
	Drag->SourceIndex = Index;
	return Drag;
}

const FAcUiActionBarTab* UAcRetailCombatPanelDomain::FindFavoriteDragTab(const UAcSpellDragOperation& Drag) const
{
	const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
	if (Drag.bDropHandled || !bPanelShown || ShownPage != EPage::Spell || !Model)
	{
		return nullptr;
	}
	const FAcUiActionBarState& Bar = Model->GetActionBar();
	if (Drag.Source == EAcSpellDragSource::Spellbook)
	{
		const UAcActionBarDomain* ActionBar = Subsystem->GetDomain<UAcActionBarDomain>();
		return Drag.GetOuter() == Subsystem->GetDomain<UAcRetailSpellbookDomain>() &&
			ActionBar && ActionBar->GetSpellLearnedState(Drag.SpellId) == 1 ? FindOpenTab(Bar) : nullptr;
	}
	return Drag.GetOuter() == this && Bar.ActiveTab == Drag.SourceTab && FindTabSpell(Bar, Drag.SourceIndex) == Drag.SpellId
		? FindOpenTab(Bar) : nullptr;
}

int32 UAcRetailCombatPanelDomain::FindFavoriteDropPosition(const UAcSpellDragOperation& Drag,
	const FIntPoint& Pixel) const
{
	const FAcUiActionBarTab* Tab = FindFavoriteDragTab(Drag);
	FIntRect Strip;
	if (!Tab || !PanelWindow || !PanelWindow->FindElementRect(Retail::SpellList, Strip) || !Strip.Contains(Pixel))
	{
		return INDEX_NONE;
	}
	uint32 ListId = 0u;
	int32 Index = INDEX_NONE;
	return PanelWindow->FindItemSlotAt(Pixel, ListId, Index) && ListId == Retail::SpellList && Tab->Spells.IsValidIndex(Index)
		? Index : Tab->Spells.Num();
}

bool UAcRetailCombatPanelDomain::DropFavorite(UAcSpellDragOperation& Drag, const FIntPoint& Pixel)
{
	const bool bFromOwnStrip = Drag.Source == EAcSpellDragSource::ActionBar && Drag.GetOuter() == this;
	const int32 Position = FindFavoriteDropPosition(Drag, Pixel);
	if (!bFromOwnStrip && Position == INDEX_NONE)
	{
		return false;
	}
	if (Position != INDEX_NONE && (!bFromOwnStrip || (Position != Drag.SourceIndex && Position != Drag.SourceIndex + 1)))
	{
		if (UAcActionBarDomain* ActionBar = Subsystem->GetDomain<UAcActionBarDomain>())
		{
			ActionBar->RequestPlaceFavorite(Drag.SpellId, Position);
		}
	}
	// Only an unclaimed release outside this surface removes a favorite.
	Drag.bDropHandled = true;
	return true;
}

void UAcRetailCombatPanelDomain::FinishFavoriteDrag(const UAcSpellDragOperation& Drag, bool bReleased)
{
	if (bReleased && Drag.Source == EAcSpellDragSource::ActionBar && FindFavoriteDragTab(Drag))
	{
		if (UAcActionBarDomain* ActionBar = Subsystem->GetDomain<UAcActionBarDomain>())
		{
			ActionBar->RequestRemoveFavorite(Drag.SpellId);
		}
	}
}

bool UAcRetailCombatPanelDomain::HandlePressed(const FIntPoint& Pixel)
{
	UAcActionBarDomain* ActionBar = Subsystem ? Subsystem->GetDomain<UAcActionBarDomain>() : nullptr;
	if (ShownPage != EPage::Spell || !PanelWindow || !ActionBar)
	{
		return false;
	}
	if (FindEndowmentAt(Pixel))
	{
		ActionBar->SendEndowmentSelection(Subsystem->GetUiModel()->GetActionBar().ActiveTab);
		return true;
	}
	return false;
}

const FAcUiSpellEndowment* UAcRetailCombatPanelDomain::FindEndowmentAt(const FIntPoint& Pixel) const
{
	const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
	FIntRect Rect;
	if (!Model || ShownPage != EPage::Spell || !PanelWindow ||
		!PanelWindow->FindElementRect(Retail::EndowmentIcon, Rect) || !Rect.Contains(Pixel))
	{
		return nullptr;
	}
	const FAcUiActionBarState& Bar = Model->GetActionBar();
	return Bar.bValid && Bar.Endowment.bPresent ? &Bar.Endowment : nullptr;
}

bool UAcRetailCombatPanelDomain::HandleDoubleClicked(const FIntPoint& Pixel)
{
	if (!FindEndowmentAt(Pixel))
	{
		return false;
	}
	if (UAcActionBarDomain* ActionBar = Subsystem->GetDomain<UAcActionBarDomain>())
	{
		ActionBar->SendEndowmentCast();
	}
	return true;
}

bool UAcRetailCombatPanelDomain::HandleRightPressed(const FIntPoint& Pixel)
{
	if (const FAcUiSpellEndowment* Endowment = FindEndowmentAt(Pixel))
	{
		Subsystem->GetUiModel()->Examine(Endowment->ItemIid);
		return true;
	}
	// The item list's examine message on a favorite examines its spell (ClientUISystem::ExamineSpell). A right press in a
	// target mode only leaves the mode.
	const UAcTargetedUseDomain* TargetedUse = Subsystem ? Subsystem->GetDomain<UAcTargetedUseDomain>() : nullptr;
	const UAcUiModel* UiModel = Subsystem ? Subsystem->GetUiModel() : nullptr;
	UAcRetailExaminationDomain* Examination = Subsystem ? Subsystem->GetDomain<UAcRetailExaminationDomain>() : nullptr;
	uint32 ListId = 0;
	int32 Index = INDEX_NONE;
	if (ShownPage != EPage::Spell || !PanelWindow || !UiModel || !Examination || (TargetedUse && TargetedUse->IsArmed()) ||
		!PanelWindow->FindItemSlotAt(Pixel, ListId, Index) || ListId != Retail::SpellList)
	{
		return false;
	}
	if (const uint32 SpellId = FindTabSpell(UiModel->GetActionBar(), Index))
	{
		Examination->ExamineSpell(SpellId);
	}
	return true;
}

bool UAcRetailCombatPanelDomain::HandleHold(const FIntPoint& Pixel)
{
	FIntRect Slider;
	if (ShownPage != EPage::Combat || !PanelWindow || !PanelWindow->FindElementRect(Retail::PowerSlider, Slider) ||
		!Slider.Contains(Pixel))
	{
		return false;
	}
	HandleHeldMove(Pixel);
	return true;
}

void UAcRetailCombatPanelDomain::HandleHeldMove(const FIntPoint& Pixel)
{
	// The slider's value is the power you ask for (gmCombatUI's slider message), the thumb centred on the pointer.
	UAcUiModel* UiModel = Subsystem ? Subsystem->GetUiModel() : nullptr;
	FIntRect Slider;
	if (!UiModel || !PanelWindow || !PanelWindow->FindElementRect(Retail::PowerSlider, Slider))
	{
		return;
	}
	const int32 Travel = FMath::Max(1, Slider.Width() - Retail::SliderThumbWidth);
	const int32 Offset = Pixel.X - Slider.Min.X - Retail::SliderThumbWidth / 2;
	UiModel->SetCombatPower(FMath::Clamp(static_cast<float>(Offset) / static_cast<float>(Travel), 0.0f, 1.0f));
}
