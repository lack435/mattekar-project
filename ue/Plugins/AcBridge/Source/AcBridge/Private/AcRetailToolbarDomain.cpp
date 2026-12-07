#include "AcRetailToolbarDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcInputActionCatalog.h"
#include "AcInventoryDomain.h"
#include "AcInventoryRetailLayout.h"
#include "AcItemShortcutDomain.h"
#include "AcLegacyViewDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailOptionsDomain.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "AcTargetHud.h"
#include "AcTargetedUseDomain.h"
#include "AcToolbarRetailLayout.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "AcUiPanelRegistry.h"
#include "AcWorldNameQuery.h"
#include "AcWorldTooltipDomain.h"
#include "Blueprint/UserWidget.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"

// The Mattekar panel each strip button opens (re/wire/ui-toolbar.md, "Panel buttons").
struct FAcRetailToolbarPanelButton
{
	uint32 ElementId = 0;
	const TCHAR* PanelId = nullptr;
};

static const FAcRetailToolbarPanelButton GAcRetailToolbarPanelButtons[] = {
	{AcToolbarRetail::SocialButton, TEXT("Social")},
	{AcToolbarRetail::SpellbookButton, TEXT("Magic")},
	{AcToolbarRetail::SkillsButton, TEXT("CharacterSheet")},
	{AcToolbarRetail::QuestButton, TEXT("Journal")},
	{AcToolbarRetail::WorldButton, TEXT("Map")},
	{AcToolbarRetail::InventoryButton, TEXT("Inventory")},
};

void UAcRetailToolbarDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
}

void UAcRetailToolbarDomain::Deinitialize()
{
	Release();
	Surface = nullptr;
	Subsystem = nullptr;
}

void UAcRetailToolbarDomain::OnBridgeLost()
{
	Release();
}

void UAcRetailToolbarDomain::Release()
{
	// The window going away takes the box's focus: its text is read (then the split goes with the window).
	FinishSplitEdit(true);
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	if (Host && Surface && Host->IsHosted(*Surface))
	{
		Host->ReleaseWindow(*Surface);
	}
	if (Surface)
	{
		Surface->Bind(nullptr);
	}
	// Only the shown toolbar keeps a split: without it a drag carries the whole stack, as in Remastered.
	ResetSplit(0);
	Window.Reset();
	WindowAppearance.Reset();
	ShownSelection.Reset();
	MarkedSlotList = 0;
	bBackpackMarked = false;
	TargetPickList = 0;
}

void UAcRetailToolbarDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance =
		Legacy && Host && Host->IsHosting() && Ctx.bInWorld ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	if (!Appearance)
	{
		Release();
		return;
	}
	if (!Window || WindowAppearance.Pin() != Appearance)
	{
		Release();
		Window = Appearance->CreateRetailWindow(AcToolbarRetail::LayoutId, AcToolbarRetail::RootKey);
		WindowAppearance = Appearance;
		if (!Window)
		{
			return;
		}
	}
	if (UWorld* World = Subsystem->GetWorld())
	{
		EnsureSurface(*World);
	}
	if (!Surface)
	{
		return;
	}
	Surface->Bind(Window);
	SyncCombat();
	SyncPanels();
	SyncSelection();
	SyncShortcuts();
	Surface->Present();
	if (!Host->IsHosted(*Surface))
	{
		Host->HostWindow(AcRetailUiWindow::Toolbar, *Surface, Window);
	}
	if (UAcBridgeInput* Input = Subsystem->GetInputSource();
		Input && Input->ConsumeActionPressed(TEXT("selected.split_stack")))
	{
		BeginSplitEdit();
	}
}

UAcRetailWindowSurface* UAcRetailToolbarDomain::EnsureSurface(UWorld& World)
{
	if (Surface)
	{
		return Surface;
	}
	Surface = CreateWidget<UAcRetailWindowSurface>(&World, UAcRetailWindowSurface::StaticClass());
	if (!Surface)
	{
		return nullptr;
	}
	const TWeakObjectPtr<UAcRetailToolbarDomain> Weak(this);
	Surface->OnButtonClicked = [Weak](uint32 ElementId)
	{
		if (UAcRetailToolbarDomain* Domain = Weak.Get())
		{
			Domain->HandleButton(ElementId);
		}
	};
	Surface->OnSlotPressed = [Weak](uint32 ListId, int32)
	{
		if (UAcRetailToolbarDomain* Domain = Weak.Get())
		{
			Domain->SelectShortcut(ListId);
		}
	};
	Surface->OnSlotHovered = [Weak](uint32 ListId, int32)
	{
		if (UAcRetailToolbarDomain* Domain = Weak.Get())
		{
			Domain->NoteShortcutHovered(ListId);
		}
	};
	Surface->OnSlotClicked = [Weak](uint32 ListId, int32)
	{
		if (UAcRetailToolbarDomain* Domain = Weak.Get())
		{
			Domain->HandleShortcut(ListId);
		}
	};
	Surface->OnSlotDrag = [Weak](uint32 ListId, int32) -> UDragDropOperation*
	{
		UAcRetailToolbarDomain* Domain = Weak.Get();
		return Domain ? Domain->BeginShortcutDrag(ListId) : nullptr;
	};
	Surface->OnDragOver = [Weak](UDragDropOperation& Operation, const FIntPoint& Pixel)
	{
		UAcRetailToolbarDomain* Domain = Weak.Get();
		return Domain && Domain->HandleDragOver(Operation, Pixel);
	};
	Surface->OnDrop = [Weak](UDragDropOperation& Operation, const FIntPoint& Pixel)
	{
		UAcRetailToolbarDomain* Domain = Weak.Get();
		return Domain && Domain->HandleDrop(Operation, Pixel);
	};
	Surface->OnDragCancelled = [Weak](UDragDropOperation& Operation, bool bReleased)
	{
		if (UAcRetailToolbarDomain* Domain = Weak.Get())
		{
			Domain->HandleDragCancelled(Operation, bReleased);
		}
	};
	Surface->OnDragLeave = [Weak]()
	{
		if (UAcRetailToolbarDomain* Domain = Weak.Get())
		{
			Domain->ClearDragMarks();
		}
	};
	Surface->OnHold = [Weak](const FIntPoint& Pixel)
	{
		UAcRetailToolbarDomain* Domain = Weak.Get();
		return Domain && Domain->HandleHold(Pixel);
	};
	Surface->OnHeldMove = [Weak](const FIntPoint& Pixel)
	{
		if (UAcRetailToolbarDomain* Domain = Weak.Get())
		{
			Domain->HandleHeldMove(Pixel);
		}
	};
	Surface->OnEditPressed = [Weak](const FIntPoint& Pixel)
	{
		UAcRetailToolbarDomain* Domain = Weak.Get();
		return Domain && Domain->HandleEditPress(Pixel);
	};
	Surface->OnEditCharacter = [Weak](TCHAR Character)
	{
		UAcRetailToolbarDomain* Domain = Weak.Get();
		return Domain && Domain->EditSplitCharacter(Character);
	};
	Surface->OnEditKey = [Weak](const FKeyEvent& Event)
	{
		UAcRetailToolbarDomain* Domain = Weak.Get();
		return Domain && Domain->EditSplitKey(Event);
	};
	Surface->OnEditFocusLost = [Weak]()
	{
		if (UAcRetailToolbarDomain* Domain = Weak.Get())
		{
			Domain->FinishSplitEdit(true);
		}
	};
	return Surface;
}

void UAcRetailToolbarDomain::SyncCombat()
{
	namespace Retail = AcToolbarRetail;
	const UAcUiModel* Model = Subsystem->GetUiModel();
	// RecvNotice_SetCombatMode: the button for the mode shows and the other three hide.
	const uint32 Mode = Model && Model->GetActionBar().bValid
		? static_cast<uint32>(Model->GetActionBar().CombatMode) : Retail::NonCombatMode;
	Window->SetVisible(Retail::PeaceButton, Mode != Retail::MeleeMode && Mode != Retail::MissileMode &&
		Mode != Retail::MagicMode);
	Window->SetVisible(Retail::MeleeButton, Mode == Retail::MeleeMode);
	Window->SetVisible(Retail::MissileButton, Mode == Retail::MissileMode);
	Window->SetVisible(Retail::MagicButton, Mode == Retail::MagicMode);
	// UpdateAmmoID and UpdateAmmoNumber: a thrown weapon (a stack) in the missile weapon slot, else the ammo slot's
	// item; its stack size (1 for none), and nothing without one.
	const UAcUiInventoryModel* Inventory = Subsystem->GetInventoryModel();
	const FAcUiInventoryItem* Ammo = nullptr;
	TArray<FAcUiInventoryItem> Equipped = Inventory ? Inventory->GetEquippedItems() : TArray<FAcUiInventoryItem>();
	for (const FAcUiInventoryItem& Item : Equipped)
	{
		if (Item.CurrentWieldLocation == static_cast<int32>(Retail::MissileWeaponLocation) && Item.MaxStackSize > 1)
		{
			Ammo = &Item;
		}
	}
	for (const FAcUiInventoryItem& Item : Equipped)
	{
		if (!Ammo && Item.CurrentWieldLocation == static_cast<int32>(Retail::MissileAmmoLocation))
		{
			Ammo = &Item;
		}
	}
	Window->SetText(Retail::MissileButton, Ammo ? FString::FromInt(FMath::Max(Ammo->StackSize, 1)) : FString());
}

void UAcRetailToolbarDomain::SyncPanels()
{
	UWorld* World = Subsystem->GetWorld();
	if (!World)
	{
		return;
	}
	// RecvNotice_SetPanelVisibility: a strip button's on image follows its panel. One snapshot serves every button: it
	// describes every panel, so taking one per button cost the toolbar most of its tick (#6004).
	FAcUiSnapshot Panels;
	const bool bHaveSnapshot = AcUiPanels::Snapshot(*World, Panels);
	for (const FAcRetailToolbarPanelButton& Button : GAcRetailToolbarPanelButtons)
	{
		const FName PanelId(Button.PanelId);
		const FAcUiPanelState* State = bHaveSnapshot
			? Panels.Panels.FindByPredicate([&PanelId](const FAcUiPanelState& Panel) { return Panel.Id == PanelId; })
			: nullptr;
		Window->SetHighlighted(Button.ElementId, State && State->bOpen);
	}
	const UAcRetailOptionsDomain* Options = Subsystem->GetDomain<UAcRetailOptionsDomain>();
	Window->SetHighlighted(AcToolbarRetail::OptionsButton, Options && Options->IsOpen());
}

void UAcRetailToolbarDomain::SyncSelection()
{
	namespace Retail = AcToolbarRetail;
	const UAcUiModel* Model = Subsystem->GetUiModel();
	const FAcUiSelection Selection = Model ? Model->GetSelection() : FAcUiSelection();
	const int64 Iid = Selection.bValid && Selection.bHasTarget ? Selection.SelectedIid : 0;
	if (!ShownSelection || *ShownSelection != Iid)
	{
		// HandleSelectionChanged, a new selection: the name clears, the field returns to its embedded state and the
		// meters, the entry box and the slider hide.
		ShownSelection = Iid;
		ResetSplit(0);
		Window->SetText(Retail::SelectedName, FString());
		Window->SetState(Retail::SelectedField, 0u);
		Window->SetVisible(Retail::HealthMeter, false);
		Window->SetVisible(Retail::ManaMeter, false);
		Window->SetVisible(Retail::StackEntry, false);
		Window->SetVisible(Retail::StackSlider, false);
	}
	if (Iid == 0)
	{
		ResetSplit(0);
		// With nothing selected the Use button is normal (its click enters the use target mode in retail).
		Window->SetState(Retail::UseButton, Retail::NormalState);
		return;
	}
	const UAcWorldTooltipDomain* WorldTooltip = Subsystem->GetDomain<UAcWorldTooltipDomain>();
	const FAcWorldNameEntry* Entry = WorldTooltip && Iid <= 0xFFFFFFFFll
		? WorldTooltip->GetNameQuery().Find(static_cast<uint32>(Iid)) : nullptr;
	const UAcUiInventoryModel* Inventory = Subsystem->GetInventoryModel();
	// The name: "%d %hs (of %d)" for the player's own coins, "%d %hs" for another stack, else the name alone. The
	// numbers are plain "%d", ungrouped ("1000 Arrows", #6566).
	Window->SetText(Retail::SelectedName, AcTargetHud::MakeSelectionTitle(Selection.Name, Entry, Inventory, Iid,
		AcTargetHud::ETitleDigits::Plain).ToString());
	FAcUiInventoryItem Owned;
	const bool bOwned = Inventory && Inventory->FindItem(Iid, Owned);
	Window->SetState(Retail::UseButton, IsUseGhosted(Selection, bOwned ? &Owned : nullptr) ? Retail::GhostedState
		: Retail::NormalState);
	const int32 Stack = bOwned ? Owned.StackSize
		: Entry && Entry->IsNamed() ? static_cast<int32>(FMath::Min<uint32>(Entry->StackSize, MAX_int32)) : 0;
	if (Stack > 1)
	{
		// A stack shows the split box and slider. A change of stack size resets the split to the retail default.
		if (SplitStack != Stack)
		{
			ResetSplit(Stack);
		}
		const UAcInventoryDomain* InventoryDomain = Subsystem->GetInventoryDomain();
		const int32 Split = InventoryDomain ? GetSplitQuantity(*InventoryDomain) : Stack;
		Window->SetState(Retail::SelectedField, Retail::StackedItemSelectedState);
		Window->SetVisible(Retail::StackEntry, true);
		Window->SetVisible(Retail::StackSlider, true);
		// The box shows the split, or what is typed while it has focus, with its caret blinking at the end.
		Window->SetText(Retail::StackEntry, bEditingSplit ? SplitEditText : FString::Printf(TEXT("%d"), Split));
		constexpr double CaretBlinkSeconds = 0.53;
		const bool bCaretOn = bEditingSplit &&
			FMath::FloorToInt64((FPlatformTime::Seconds() - SplitCaretPhaseStart) / CaretBlinkSeconds) % 2 == 0;
		Window->SetTextCaret(Retail::StackEntry, bCaretOn ? TOptional<int32>(SplitEditText.Len()) : TOptional<int32>());
		// The slider sits at split / stack, or where the player left its thumb.
		Window->SetSliderPosition(Retail::StackSlider,
			DraggedSliderPosition.Get(static_cast<float>(Split) / static_cast<float>(Stack)));
		Window->SetVisible(Retail::HealthMeter, false);
		Window->SetVisible(Retail::ManaMeter, false);
		Window->SetVisible(Retail::FieldOverlay, true);
		return;
	}
	ResetSplit(0);
	Window->SetState(Retail::SelectedField, Retail::ObjectSelectedState);
	Window->SetVisible(Retail::StackEntry, false);
	Window->SetVisible(Retail::StackSlider, false);
	Retail::ShowObjectMeters(*Window, Selection);
}

void AcToolbarRetail::ShowObjectMeters(IAcOriginalViewRetailWindow& Window, const FAcUiSelection& Selection)
{
	// RecvNotice_UpdateObjectHealth: the health meter shows once the selected object's health is known; the client draws
	// it over the field's overlay (the overlay's Z is lower; why it lands underneath was not traced). RecvNotice_
	// UpdateItemMana shows the mana meter, at the same Z, once the selected item's mana query succeeded (a failed one
	// leaves it hidden). Each meter covers the whole field, so the overlay shows only without one.
	Window.SetVisible(HealthMeter, Selection.bHealthValid);
	Window.SetVisible(ManaMeter, Selection.bItemManaValid);
	Window.SetVisible(FieldOverlay, !Selection.bHealthValid && !Selection.bItemManaValid);
	if (Selection.bHealthValid)
	{
		Window.SetMeterValue(HealthMeter, Selection.HealthFraction);
	}
	if (Selection.bItemManaValid)
	{
		Window.SetMeterValue(ManaMeter, Selection.ItemManaFraction);
	}
}

bool UAcRetailToolbarDomain::IsUseGhosted(const FAcUiSelection& Selection, const FAcUiInventoryItem* Owned)
{
	if (Selection.bUseMetadataValid)
	{
		return AcToolbarRetail::IsUseGhosted(Selection.ItemType, Selection.Useability, Selection.CombatUse);
	}
	// Keep the inventory decision while the selected weenie is unresolved.
	if (Owned)
	{
		constexpr uint32 Wearable = 0x2u | 0x4u | 0x8u;
		constexpr uint32 CombatItem = 0x1u | 0x100u | 0x8000u;
		constexpr int32 UseableNo = 1;
		const uint32 ItemType = static_cast<uint32>(Owned->ItemType);
		return (ItemType & (Wearable | CombatItem)) == 0u && Owned->Useability <= UseableNo;
	}
	return false;
}

bool UAcRetailToolbarDomain::MakeShortcutSlot(int32 SlotIndex, FAcOriginalViewItemSlot& OutSlot) const
{
	const UAcItemShortcutDomain* Shortcuts = Subsystem->GetDomain<UAcItemShortcutDomain>();
	const UAcUiModel* Model = Subsystem->GetUiModel();
	OutSlot = FAcOriginalViewItemSlot();
	OutSlot.ShortcutNumber = SlotIndex;
	// RecvNotice_SetCombatMode: the numbers are ghosted while the player is in magic mode.
	OutSlot.bShortcutGhosted = Model && Model->GetActionBar().bValid &&
		static_cast<uint32>(Model->GetActionBar().CombatMode) == AcToolbarRetail::MagicMode;
	if (!Shortcuts || !Shortcuts->GetState().bValid || !Shortcuts->GetState().Slots.IsValidIndex(SlotIndex))
	{
		return false;
	}
	const FAcItemShortcutSlotState& Shortcut = Shortcuts->GetState().Slots[SlotIndex];
	FAcUiInventoryItem Item;
	if (Shortcut.Kind != AC_ITEM_SHORTCUT_ITEM || Shortcut.ObjectIid == 0u || !Shortcuts->FindItem(Shortcut.ObjectIid, Item))
	{
		return true;
	}
	// The item's slot as every item list shows it (its icon, structure, tooltip and cooldown), never ringed as selected.
	const UAcInventoryDomain* Inventory = Subsystem->GetInventoryDomain();
	const int32 Number = OutSlot.ShortcutNumber;
	const bool bGhosted = OutSlot.bShortcutGhosted;
	OutSlot = AcInventoryRetail::MakeItemSlot(Item, 0, Inventory ? Inventory->FindStackPluralName(Item.Iid) : FString(),
		Inventory ? &Inventory->GetItemCooldowns() : nullptr);
	OutSlot.ShortcutNumber = Number;
	OutSlot.bShortcutGhosted = bGhosted;
	return true;
}

void UAcRetailToolbarDomain::NoteShortcutHovered(uint32 ListId)
{
	UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetInventoryDomain() : nullptr;
	const UAcItemShortcutDomain* Shortcuts = Subsystem ? Subsystem->GetDomain<UAcItemShortcutDomain>() : nullptr;
	if (!Inventory)
	{
		return;
	}
	const int32 SlotIndex = FindShortcutSlot(ListId);
	const bool bValid = Shortcuts && Shortcuts->GetState().bValid && Shortcuts->GetState().Slots.IsValidIndex(SlotIndex);
	const FAcItemShortcutSlotState* Shortcut = bValid ? &Shortcuts->GetState().Slots[SlotIndex] : nullptr;
	FAcUiInventoryItem Item;
	const bool bOccupied = Shortcut && Shortcut->Kind == AC_ITEM_SHORTCUT_ITEM &&
		Shortcuts->FindItem(Shortcut->ObjectIid, Item);
	Inventory->NoteRetailSlotHovered(bOccupied ? Item.Iid : 0);
}

void UAcRetailToolbarDomain::SyncShortcuts()
{
	// UpdateFromPlayerDesc: each of the 18 lists holds its slot's item, with the slot's number.
	for (int32 SlotIndex = 0; SlotIndex < UE_ARRAY_COUNT(AcToolbarRetail::ShortcutLists); ++SlotIndex)
	{
		FAcOriginalViewItemSlot Slot;
		MakeShortcutSlot(SlotIndex, Slot);
		Window->SetItemList(AcToolbarRetail::ShortcutLists[SlotIndex], {Slot});
	}
}

void UAcRetailToolbarDomain::HandleButton(uint32 ElementId)
{
	namespace Retail = AcToolbarRetail;
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World)
	{
		return;
	}
	// The combat-mode button toggles the mode (ClientCombatSystem::ToggleCombatMode).
	if (ElementId == Retail::PeaceButton || ElementId == Retail::MeleeButton || ElementId == Retail::MissileButton ||
		ElementId == Retail::MagicButton)
	{
		if (UAcBridgeInput* Input = Subsystem->GetInputSource())
		{
			Input->RequestCombatToggle(6);
		}
		return;
	}
	// A panel button does what its toggle key does.
	if (ElementId == Retail::OptionsButton)
	{
		if (UAcRetailOptionsDomain* Options = Subsystem->GetDomain<UAcRetailOptionsDomain>())
		{
			Options->Toggle();
		}
		return;
	}
	for (const FAcRetailToolbarPanelButton& Button : GAcRetailToolbarPanelButtons)
	{
		if (Button.ElementId == ElementId)
		{
			FAcUiControlOutcome Outcome;
			AcUiPanels::Control(*World, FName(Button.PanelId), EAcUiPanelOp::Toggle, INDEX_NONE, Outcome);
			return;
		}
	}
	UAcUiModel* Model = Subsystem->GetUiModel();
	const FAcUiSelection Selection = Model ? Model->GetSelection() : FAcUiSelection();
	const int64 Iid = Selection.bValid && Selection.bHasTarget ? Selection.SelectedIid : 0;
	if (ElementId == Retail::UseButton && Iid > 0 && Iid <= 0xFFFFFFFFll)
	{
		// ItemHolder::UseObject: the player's own item through the Inventory, anything else as a use of it.
		const UAcUiInventoryModel* Inventory = Subsystem->GetInventoryModel();
		FAcUiInventoryItem Owned;
		UAcInventoryDomain* InventoryDomain = Subsystem->GetInventoryDomain();
		if (Inventory && InventoryDomain && Inventory->FindItem(Iid, Owned))
		{
			InventoryDomain->UseItem(Iid);
		}
		else if (UAcBridgeInput* Input = Subsystem->GetInputSource())
		{
			Input->SendObjectCommand(AC_USE_VERB_USE, static_cast<uint32>(Iid), true);
		}
	}
	else if (ElementId == Retail::ExamineButton && Model && Iid != 0)
	{
		Model->ExamineSelected();
	}
	else if ((ElementId == Retail::UseButton || ElementId == Retail::ExamineButton) && Iid == 0)
	{
		// With nothing selected, UseObject(0) and ExamineObject(0) enter the use and examine target modes: the next
		// pick is used or examined (re/wire/ui-target-modes.md).
		if (UAcTargetedUseDomain* TargetedUse = Subsystem->GetDomain<UAcTargetedUseDomain>())
		{
			TargetedUse->BeginPick(ElementId == Retail::UseButton ? EAcTargetMode::Use : EAcTargetMode::Examine);
		}
	}
}

bool UAcRetailToolbarDomain::PickShortcutTarget(uint32 ListId)
{
	// gmToolbarUI::UseShortcut with a target mode pending: the slot's item completes it, and an empty slot only leaves it
	// (the press does, as any press). The slot's click then neither selects nor uses.
	UAcTargetedUseDomain* TargetedUse = Subsystem ? Subsystem->GetDomain<UAcTargetedUseDomain>() : nullptr;
	if (!TargetedUse)
	{
		return false;
	}
	const UAcItemShortcutDomain* Shortcuts = Subsystem->GetDomain<UAcItemShortcutDomain>();
	const int32 SlotIndex = FindShortcutSlot(ListId);
	int64 Iid = 0;
	if (Shortcuts && Shortcuts->GetState().Slots.IsValidIndex(SlotIndex))
	{
		const FAcItemShortcutSlotState& Shortcut = Shortcuts->GetState().Slots[SlotIndex];
		Iid = Shortcut.Kind == AC_ITEM_SHORTCUT_ITEM ? static_cast<int64>(Shortcut.ObjectIid) : 0;
	}
	if (TargetedUse->IsArmed())
	{
		if (Iid != 0)
		{
			TargetedUse->Acquire(Iid);
		}
		// UseShortcut ends the target mode after acting, whatever it did: a kit the Use mode picked from a shortcut
		// arms nothing, and a target that did not take the waiting item leaves the mode too.
		if (TargetedUse->IsArmed())
		{
			TargetedUse->Cancel();
		}
	}
	else if (Iid == 0 || !TargetedUse->ShouldSwallowDoubleClick(Iid))
	{
		// No mode pending, and not the pick's own second click (a double-click habit): the press is the slot's.
		return false;
	}
	TargetPickList = ListId;
	return true;
}

void UAcRetailToolbarDomain::SelectShortcut(uint32 ListId)
{
	// A press on a shortcut selects its item, as a press on any item slot does; a drag may follow (live on the retail
	// client: a shortcut dragged off its slot was selected and not used). With a target mode pending the press picks.
	TargetPickList = 0;
	if (PickShortcutTarget(ListId))
	{
		return;
	}
	const int32 SlotIndex = FindShortcutSlot(ListId);
	const UAcItemShortcutDomain* Shortcuts = Subsystem ? Subsystem->GetDomain<UAcItemShortcutDomain>() : nullptr;
	if (SlotIndex == INDEX_NONE || !Shortcuts || !Shortcuts->GetState().Slots.IsValidIndex(SlotIndex))
	{
		return;
	}
	const FAcItemShortcutSlotState& Shortcut = Shortcuts->GetState().Slots[SlotIndex];
	if (Shortcut.Kind == AC_ITEM_SHORTCUT_ITEM && Shortcut.ObjectIid != 0u)
	{
		Subsystem->SendObjectCommand(AC_USE_VERB_SELECT, Shortcut.ObjectIid);
	}
}

void UAcRetailToolbarDomain::HandleShortcut(uint32 ListId)
{
	// A click on a shortcut uses its item (UseShortcut); the shortcuts are inactive in magic mode
	// (RecvNotice_SetCombatMode). The click of a press that picked a target does nothing more.
	if (TargetPickList != 0 && TargetPickList == ListId)
	{
		TargetPickList = 0;
		return;
	}
	const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
	if (Model && Model->GetActionBar().bValid &&
		static_cast<uint32>(Model->GetActionBar().CombatMode) == AcToolbarRetail::MagicMode)
	{
		return;
	}
	for (int32 SlotIndex = 0; SlotIndex < UE_ARRAY_COUNT(AcToolbarRetail::ShortcutLists); ++SlotIndex)
	{
		if (AcToolbarRetail::ShortcutLists[SlotIndex] == ListId)
		{
			if (UAcItemShortcutDomain* Shortcuts = Subsystem ? Subsystem->GetDomain<UAcItemShortcutDomain>() : nullptr)
			{
				Shortcuts->UseSlot(SlotIndex);
			}
			return;
		}
	}
}

void UAcRetailToolbarDomain::ResetSplit(int32 Stack)
{
	// A new selection's display (or none) resets the box: an edit of it is dropped.
	EndSplitEdit();
	SplitStack = Stack;
	DraggedSliderPosition.Reset();
	if (UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetInventoryDomain() : nullptr)
	{
		Inventory->ClearStackSplit();
	}
}

int32 UAcRetailToolbarDomain::GetSplitQuantity(const UAcInventoryDomain& Inventory) const
{
	const int64 Iid = ShownSelection.Get(0);
	const UAcUiInventoryModel* Model = Inventory.GetModel();
	FAcUiVendorItem Good;
	if (Model && Model->FindVendorGoods(Iid, Good))
	{
		return Inventory.GetRetailVendorPurchaseQuantity(Good, SplitStack);
	}
	return Inventory.GetDragQuantity(Iid, SplitStack);
}

bool UAcRetailToolbarDomain::HandleHold(const FIntPoint& Pixel)
{
	FIntRect Slider;
	if (SplitStack <= 1 || !Window || !Window->FindElementRect(AcToolbarRetail::StackSlider, Slider) ||
		!Slider.Contains(Pixel))
	{
		return false;
	}
	HandleHeldMove(Pixel);
	return true;
}

void UAcRetailToolbarDomain::HandleHeldMove(const FIntPoint& Pixel)
{
	// The slider jumps to the pointer, the thumb centred on it; its move sets the split (re/wire/ui-toolbar.md, "The split
	// box"), and the entry box and the thumb show it at the next sync.
	namespace Retail = AcToolbarRetail;
	UAcInventoryDomain* InventoryDomain = Subsystem ? Subsystem->GetInventoryDomain() : nullptr;
	const int64 Iid = ShownSelection.Get(0);
	FIntRect Slider;
	if (SplitStack <= 1 || Iid == 0 || !InventoryDomain || !Window || !Window->FindElementRect(Retail::StackSlider, Slider))
	{
		return;
	}
	const int32 Travel = FMath::Max(1, Slider.Width() - Retail::StackSliderThumbWidth);
	const int32 Offset = Pixel.X - Slider.Min.X - Retail::StackSliderThumbWidth / 2;
	const float Position = FMath::Clamp(static_cast<float>(Offset) / static_cast<float>(Travel), 0.0f, 1.0f);
	DraggedSliderPosition = Position;
	InventoryDomain->SetStackSplit(Iid, Retail::SplitFromSlider(Position, SplitStack));
}

bool UAcRetailToolbarDomain::HandleEditPress(const FIntPoint& Pixel)
{
	// The entry box takes focus on a press while it shows (a stack is selected); a press anywhere else takes it away.
	FIntRect Box;
	if (Window && Window->FindElementRect(AcToolbarRetail::StackEntry, Box) && Box.Contains(Pixel) && BeginSplitEdit())
	{
		return true;
	}
	FinishSplitEdit(true);
	return false;
}

bool UAcRetailToolbarDomain::BeginSplitEdit()
{
	UAcInventoryDomain* InventoryDomain = Subsystem ? Subsystem->GetInventoryDomain() : nullptr;
	const int64 Iid = ShownSelection.Get(0);
	if (SplitStack <= 1 || Iid == 0 || !InventoryDomain || !Window || !Surface)
	{
		return false;
	}
	if (!bEditingSplit)
	{
		// Gaining focus selects the box's text, so the first digit typed replaces it.
		bEditingSplit = true;
		SplitEditText = FString::FromInt(GetSplitQuantity(*InventoryDomain));
		bReplaceSplitText = true;
		SplitCaretPhaseStart = FPlatformTime::Seconds();
		Surface->BeginKeyboardEdit();
	}
	return true;
}

bool UAcRetailToolbarDomain::EditSplitCharacter(TCHAR Character)
{
	if (!bEditingSplit)
	{
		return false;
	}
	// The box's input filter takes digits only.
	if (Character >= TEXT('0') && Character <= TEXT('9'))
	{
		if (bReplaceSplitText)
		{
			SplitEditText.Reset();
			bReplaceSplitText = false;
		}
		if (SplitEditText.Len() < AcToolbarRetail::SplitEntryMaxDigits)
		{
			SplitEditText.AppendChar(Character);
		}
		SplitCaretPhaseStart = FPlatformTime::Seconds();
	}
	return true;
}

bool UAcRetailToolbarDomain::EditSplitKey(const FKeyEvent& Event)
{
	if (!bEditingSplit)
	{
		return false;
	}
	// Every key stays with the box (no movement or shortcut while typing digits); the toolbar acts on three.
	const FKey Key = Event.GetKey();
	if (Key == EKeys::Enter || Key == AcInputKeys::NumPadEnter)
	{
		// Accept drops the box's focus.
		FinishSplitEdit(true);
	}
	else if (Key == EKeys::Escape)
	{
		// Escape restores the current split and drops focus.
		FinishSplitEdit(false);
	}
	else if (Key == EKeys::BackSpace)
	{
		if (bReplaceSplitText)
		{
			SplitEditText.Reset();
		}
		else if (!SplitEditText.IsEmpty())
		{
			SplitEditText.LeftChopInline(1, EAllowShrinking::No);
		}
		bReplaceSplitText = false;
		SplitCaretPhaseStart = FPlatformTime::Seconds();
	}
	return true;
}

void UAcRetailToolbarDomain::EndSplitEdit()
{
	if (!bEditingSplit)
	{
		return;
	}
	bEditingSplit = false;
	SplitEditText.Reset();
	bReplaceSplitText = false;
	if (Window)
	{
		Window->SetTextCaret(AcToolbarRetail::StackEntry, TOptional<int32>());
	}
	// Cleared first: the focus this moves away ends no second edit.
	if (Surface)
	{
		Surface->EndKeyboardEdit();
	}
}

void UAcRetailToolbarDomain::FinishSplitEdit(bool bCommit)
{
	namespace Retail = AcToolbarRetail;
	if (!bEditingSplit)
	{
		return;
	}
	const FString Text = SplitEditText;
	EndSplitEdit();
	UAcInventoryDomain* InventoryDomain = Subsystem ? Subsystem->GetInventoryDomain() : nullptr;
	const int64 Iid = ShownSelection.Get(0);
	if (SplitStack <= 1 || Iid == 0 || !InventoryDomain || !Window)
	{
		return;
	}
	// Losing focus reads the text (wcstoul) within [1, stack]; Escape keeps the split. The box shows the split again,
	// rewritten when the clamp changed what was typed.
	const int32 Current = GetSplitQuantity(*InventoryDomain);
	const int32 Split = bCommit ? Retail::SplitFromText(*Text, SplitStack) : Current;
	Window->SetText(Retail::StackEntry, FString::Printf(TEXT("%d"), Split));
	if (Split != Current)
	{
		// A changed split moves the slider to split / stack (StackSliderChanged).
		DraggedSliderPosition.Reset();
		Window->SetSliderPosition(Retail::StackSlider, static_cast<float>(Split) / static_cast<float>(SplitStack));
		InventoryDomain->SetStackSplit(Iid, Split);
	}
}
