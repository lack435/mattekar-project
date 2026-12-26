#include "AcRetailSpellbookDomain.h"

#include "AcActionBarDomain.h"
#include "AcActionBarSpellDrop.h"
#include "AcBridgeSubsystem.h"
#include "AcCore/AcUiDialog.h"
#include "AcFrameContext.h"
#include "AcLegacyViewDomain.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailDialogSurface.h"
#include "AcRetailExaminationDomain.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "AcServerFeatures.h"
#include "AcSpellDragOperation.h"
#include "AcSpellbookRetailLayout.h"
#include "AcTargetedUseDomain.h"
#include "AcUiModel.h"
#include "Algo/StableSort.h"
#include "Blueprint/UserWidget.h"
#include "Engine/World.h"
#include "Kit/AcUiItemSlot.h"

void UAcRetailSpellbookDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
}

void UAcRetailSpellbookDomain::Deinitialize()
{
	Release();
	Surface = nullptr;
	Subsystem = nullptr;
}

void UAcRetailSpellbookDomain::OnBridgeLost()
{
	Release();
	bOpen = false;
}

void UAcRetailSpellbookDomain::SetOpen(bool bInOpen)
{
	bOpen = bInOpen;
	if (!bOpen)
	{
		PressedSpellIdForDrag = 0;
		DeletePrompt = {};
		FinishComponentEdit(false);
	}
}

void UAcRetailSpellbookDomain::Release()
{
	// Cancel before unhosting so a resulting focus loss cannot commit the draft.
	FinishComponentEdit(false);
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	if (Host && Surface)
	{
		Host->ReleasePanelPage(*Surface);
	}
	if (DeleteQuestion)
	{
		DeleteQuestion->HideDialog();
	}
	DeletePrompt = {};
	if (Surface)
	{
		Surface->Bind(nullptr);
	}
	Window.Reset();
	WindowAppearance.Reset();
	RowSpells.Reset();
	PressedSpellIdForDrag = 0;
	LastSpellFilters.Reset();
	bRevealSelectedSpell = false;
	ComponentRows.Reset();
}

void UAcRetailSpellbookDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (!Ctx.bInWorld || Ctx.PlayerGuid != PresentedPlayerIid || Ctx.BridgeEpoch != PresentedBridgeEpoch)
	{
		SelectedSpellId = 0;
		SelectedComponentClass = 0;
		DeletePrompt = {};
		FinishComponentEdit(false);
		PresentedPlayerIid = Ctx.PlayerGuid;
		PresentedBridgeEpoch = Ctx.BridgeEpoch;
	}
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance =
		Legacy && Host && Host->IsHosting() && Ctx.bInWorld ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	if (!Appearance)
	{
		// The page keeps its open state for the next time Original View shows retail's UI.
		Release();
		return;
	}
	if (!bOpen)
	{
		if (Surface)
		{
			Host->ReleasePanelPage(*Surface);
		}
		if (DeleteQuestion)
		{
			DeleteQuestion->HideDialog();
		}
		return;
	}
	if (!Window || WindowAppearance.Pin() != Appearance)
	{
		Release();
		Window = Appearance->CreateRetailWindow(AcSpellbookRetail::LayoutId, AcSpellbookRetail::RootKey);
		WindowAppearance = Appearance;
		if (!Window)
		{
			return;
		}
		Window->SetVisible(AcSpellbookRetail::RootKey, true);
		Window->RegisterTabButton(AcSpellbookRetail::SpellbookTab);
		Window->RegisterTabButton(AcSpellbookRetail::ComponentsTab);
	}
	UAcRetailWindowSurface* PageSurface = EnsureSurfaceOrNull();
	if (!PageSurface)
	{
		return;
	}
	PageSurface->Bind(Window);
	// The tab panel: the open tab's page shows and the tab takes state 0x0C (re/wire/ui-panels.md, "Tab panels").
	Window->SetVisible(AcSpellbookRetail::SpellbookPage, !bComponentsTab);
	Window->SetVisible(AcSpellbookRetail::ComponentsPage, bComponentsTab);
	Window->SetState(AcSpellbookRetail::SpellbookTab, bComponentsTab ? AcSpellbookRetail::TabClosedState : AcSpellbookRetail::TabOpenState);
	Window->SetState(AcSpellbookRetail::ComponentsTab, bComponentsTab ? AcSpellbookRetail::TabOpenState : AcSpellbookRetail::TabClosedState);
	if (bComponentsTab)
	{
		SyncComponents(*Appearance);
	}
	else
	{
		SyncSpellbook();
	}
	SyncDeleteQuestion(*Appearance);
	PageSurface->Present();
	// The panels window shows this page; another page opened over it closes it, as gmPanelUI's one page at a time.
	const TWeakObjectPtr<UAcRetailSpellbookDomain> Weak(this);
	FAcRetailPanelPageActions Actions;
	Actions.Close = [Weak]()
	{
		if (UAcRetailSpellbookDomain* Domain = Weak.Get())
		{
			Domain->SetOpen(false);
		}
	};
	Actions.Reopen = [Weak]()
	{
		if (UAcRetailSpellbookDomain* Domain = Weak.Get())
		{
			Domain->SetOpen(true);
		}
	};
	Host->HostPanelPage(*PageSurface, Window, MoveTemp(Actions));
}

UAcRetailWindowSurface* UAcRetailSpellbookDomain::EnsureSurfaceOrNull()
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (Surface || !World)
	{
		return Surface;
	}
	Surface = CreateWidget<UAcRetailWindowSurface>(World, UAcRetailWindowSurface::StaticClass());
	const TWeakObjectPtr<UAcRetailSpellbookDomain> Weak(this);
	Surface->OnButtonClicked = [Weak](uint32 ElementId)
	{
		if (UAcRetailSpellbookDomain* Domain = Weak.Get())
		{
			Domain->HandleButton(ElementId);
		}
	};
	Surface->OnPressed = [Weak](const FIntPoint& Pixel)
	{
		UAcRetailSpellbookDomain* Domain = Weak.Get();
		return Domain && Domain->HandlePressed(Pixel);
	};
	Surface->OnSlotPressed = [Weak](uint32 ListId, int32 Index)
	{
		if (UAcRetailSpellbookDomain* Domain = Weak.Get())
		{
			Domain->HandleSlotPressed(ListId, Index);
		}
	};
	Surface->OnSlotEditPressed = [Weak](uint32 ListId, int32 Index, const FIntPoint& Pixel)
	{
		UAcRetailSpellbookDomain* Domain = Weak.Get();
		return Domain && Domain->BeginComponentEdit(ListId, Index, Pixel);
	};
	Surface->OnEditCharacter = [Weak](TCHAR Character)
	{
		UAcRetailSpellbookDomain* Domain = Weak.Get();
		return Domain && Domain->EditComponentCharacter(Character);
	};
	Surface->OnEditKey = [Weak](const FKeyEvent& Event)
	{
		UAcRetailSpellbookDomain* Domain = Weak.Get();
		return Domain && Domain->EditComponentKey(Event);
	};
	Surface->OnEditFocusLost = [Weak]()
	{
		if (UAcRetailSpellbookDomain* Domain = Weak.Get())
		{
			Domain->FinishComponentEdit(true);
		}
	};
	Surface->OnSlotDoubleClicked = [Weak](uint32 ListId, int32 Index)
	{
		if (UAcRetailSpellbookDomain* Domain = Weak.Get())
		{
			Domain->HandleSlotDoubleClicked(ListId, Index);
		}
	};
	Surface->OnSlotDrag = [Weak](uint32 ListId, int32 Index) -> UDragDropOperation*
	{
		UAcRetailSpellbookDomain* Domain = Weak.Get();
		return Domain ? Domain->BeginSpellDrag(ListId, Index) : nullptr;
	};
	Surface->OnRightPressed = [Weak](const FIntPoint& Pixel)
	{
		UAcRetailSpellbookDomain* Domain = Weak.Get();
		return Domain && Domain->HandleRightPressed(Pixel);
	};
	return Surface;
}

bool UAcRetailSpellbookDomain::IsShown(const FAcMagicSpellValue& Spell, uint32 Filters)
{
	if (Spell.School < 1 || Spell.School > UE_ARRAY_COUNT(AcSpellbookRetail::SchoolBits) || Spell.Level < 1 ||
		Spell.Level > AcSpellbookRetail::MaxLevel)
	{
		return false;
	}
	return (Filters & AcSpellbookRetail::SchoolBits[Spell.School - 1]) != 0u &&
		(Filters & (AcSpellbookRetail::FirstLevelBit << (Spell.Level - 1))) != 0u;
}

static FAcOriginalViewItemSlot MakeSpellbookSlot(const FAcMagicSpellValue& Spell)
{
	FAcOriginalViewItemSlot Slot;
	Slot.bHasItem = Spell.IconId > 0 && Spell.IconId <= MAX_uint32;
	Slot.Icon = static_cast<uint32>(Spell.IconId);
	Slot.bSpell = true;
	Slot.SpellPowerLevel = static_cast<uint32>(FMath::Max(Spell.ScarabLevel, 0));
	Slot.SpellBitfield = static_cast<uint32>(Spell.Bitfield);
	Slot.Name = Spell.Name;
	return Slot;
}

void UAcRetailSpellbookDomain::SyncSpellbook()
{
	const UAcMagicDomain* Magic = Subsystem->GetDomain<UAcMagicDomain>();
	const UAcMagicModel* Model = Magic ? Magic->GetModel() : nullptr;
	const uint32 Filters = Magic ? Magic->GetSpellbookFilterMask() : 0u;
	// UpdateFromPlayerDesc: every learned spell the filter word shows, in ascending display order, ties in order.
	TArray<const FAcMagicSpellValue*> Spells;
	if (Model && Model->IsValid())
	{
		const FAcMagicSpellValue* SelectedSpell = Model->FindSpell(SelectedSpellId);
		if (!SelectedSpell || !SelectedSpell->bLearned)
		{
			SelectedSpellId = 0;
		}
		for (const FAcMagicSpellValue& Spell : Model->GetSpellValues())
		{
			if (Spell.bLearned && IsShown(Spell, Filters))
			{
				Spells.Add(&Spell);
			}
		}
	}
	Algo::StableSortBy(Spells, [](const FAcMagicSpellValue* Spell) { return Spell->DisplayOrder; });
	TArray<FAcOriginalViewItemSlot> Slots;
	RowSpells.Reset();
	for (const FAcMagicSpellValue* Spell : Spells)
	{
		FAcOriginalViewItemSlot& Slot = Slots.Add_GetRef(MakeSpellbookSlot(*Spell));
		Slot.bSelected = Spell->SpellId == SelectedSpellId;
		RowSpells.Add(Spell->SpellId);
	}
	Window->SetItemList(AcSpellbookRetail::SpellList, Slots);
	const uint32 VisibleFilters = Filters & 0x3fffu;
	if (LastSpellFilters.IsSet() && LastSpellFilters.GetValue() != VisibleFilters)
	{
		Window->RevealItemListRow(AcSpellbookRetail::SpellList, 0);
	}
	else if (bRevealSelectedSpell)
	{
		Window->RevealItemListRow(AcSpellbookRetail::SpellList, RowSpells.IndexOfByKey(SelectedSpellId));
	}
	LastSpellFilters = VisibleFilters;
	bRevealSelectedSpell = false;
	// ResetFilterButtons: a check box is checked while its bit is set. The panel repaints a button
	// from its highlighted flag on every pointer enter and leave, so the flag carries the check (#6727).
	for (const AcSpellbookRetail::FFilter& Filter : AcSpellbookRetail::Filters)
	{
		Window->SetVisible(Filter.ElementId, IsFilterOffered(Filter.Bit));
		Window->SetHighlighted(Filter.ElementId, (Filters & Filter.Bit) != 0u);
	}
}

void UAcRetailSpellbookDomain::SyncDeleteQuestion(const IAcOriginalViewUiAppearance& Appearance)
{
	const bool bAsked = DeletePrompt.SpellId != 0;
	if (!DeleteQuestion && bAsked && Subsystem->GetWorld())
	{
		DeleteQuestion = CreateWidget<UAcRetailDialogSurface>(Subsystem->GetWorld(), UAcRetailDialogSurface::StaticClass());
		const TWeakObjectPtr<UAcRetailSpellbookDomain> Weak(this);
		DeleteQuestion->OnClicked = [Weak](uint32 Button)
		{
			UAcRetailSpellbookDomain* Domain = Weak.Get();
			if (!Domain || (Button != AcCore::UiDialogYes && Button != AcCore::UiDialogNo))
			{
				return;
			}
			// DeleteSpellDialogCallback: yes sends RemoveSpell; the list loses the spell when the server confirms it.
			UAcMagicDomain* Magic = Domain->Subsystem ? Domain->Subsystem->GetDomain<UAcMagicDomain>() : nullptr;
			const FDeletePrompt Prompt = Domain->DeletePrompt;
			Domain->DeletePrompt = {};
			if (Button == AcCore::UiDialogYes && Magic && Magic->CanEditSpellbook() &&
				Prompt.PlayerIid == Domain->PresentedPlayerIid && Prompt.BridgeEpoch == Domain->PresentedBridgeEpoch &&
				Prompt.PlayerEpoch == Magic->GetRetailSpellbookPlayerEpoch())
			{
				Magic->ForgetSpellbookSpell(Prompt.SpellId);
			}
		};
	}
	if (!DeleteQuestion)
	{
		return;
	}
	const UAcMagicDomain* Magic = Subsystem->GetDomain<UAcMagicDomain>();
	const FAcMagicSpellValue* Spell = Magic && Magic->GetModel() ? Magic->GetModel()->FindSpell(DeletePrompt.SpellId) : nullptr;
	DeleteQuestion->Sync(Subsystem->GetDomain<UAcRetailUiDomain>(), &Appearance,
		bAsked && Spell && Magic->CanEditSpellbook() && DeletePrompt.PlayerEpoch == Magic->GetRetailSpellbookPlayerEpoch(),
		AcCore::UiConfirmationDialogRoot, FString::Printf(TEXT("Are you sure you want to remove %s from your spellbook? "
		"You will no longer be able to cast this spell unless you learn it again!"), Spell ? *Spell->Name : TEXT("")));
}

void UAcRetailSpellbookDomain::HandleButton(uint32 ElementId)
{
	if (ElementId == AcSpellbookRetail::CloseButton)
	{
		SetOpen(false);
		return;
	}
	// A tab opens its page through UIElement_Panel::OpenTab.
	if (ElementId == AcSpellbookRetail::SpellbookTab || ElementId == AcSpellbookRetail::ComponentsTab)
	{
		SwitchTab(ElementId == AcSpellbookRetail::ComponentsTab);
		return;
	}
	if (ElementId == AcSpellbookRetail::DeleteButton)
	{
		const UAcMagicDomain* Magic = Subsystem ? Subsystem->GetDomain<UAcMagicDomain>() : nullptr;
		const FAcMagicSpellValue* Spell = Magic && Magic->GetModel() ? Magic->GetModel()->FindSpell(SelectedSpellId) : nullptr;
		if (Spell && Spell->bLearned && Magic->CanEditSpellbook())
		{
			DeletePrompt = {SelectedSpellId, PresentedPlayerIid, PresentedBridgeEpoch, Magic->GetRetailSpellbookPlayerEpoch()};
		}
		return;
	}
	for (const AcSpellbookRetail::FFilter& Filter : AcSpellbookRetail::Filters)
	{
		if (Filter.ElementId == ElementId)
		{
			ToggleFilter(Filter.Bit);
			return;
		}
	}
}

bool UAcRetailSpellbookDomain::HandlePressed(const FIntPoint& Pixel)
{
	if (!Window)
	{
		return false;
	}
	const auto Hits = [this, &Pixel](uint32 ElementId)
	{
		FIntRect Rect;
		return Window->FindElementRect(ElementId, Rect) && Rect.Contains(Pixel);
	};
	if (bComponentsTab)
	{
		return false;
	}
	for (const AcSpellbookRetail::FFilter& Filter : AcSpellbookRetail::Filters)
	{
		if (IsFilterOffered(Filter.Bit) && Hits(Filter.ElementId))
		{
			ToggleFilter(Filter.Bit);
			return true;
		}
	}
	return false;
}

bool UAcRetailSpellbookDomain::IsFilterOffered(uint32 Bit) const
{
	constexpr uint32 LevelEightBit = AcSpellbookRetail::FirstLevelBit << 7;
	return Bit == AcSpellbookRetail::SchoolBits[4] ? AcServerFeatures::IsSpellSchoolSupported(Subsystem, 5)
		: Bit != LevelEightBit || AcServerFeatures::IsSpellLevelSupported(Subsystem, 8);
}

void UAcRetailSpellbookDomain::ToggleFilter(uint32 Bit)
{
	if (UAcMagicDomain* Magic = Subsystem ? Subsystem->GetDomain<UAcMagicDomain>() : nullptr)
	{
		Magic->ToggleSpellbookFilter(Bit);
	}
}

int64 UAcRetailSpellbookDomain::FindSlotSpell(int32 Index) const
{
	return RowSpells.IsValidIndex(Index) ? RowSpells[Index] : 0;
}

void UAcRetailSpellbookDomain::HandleSlotPressed(uint32 ListId, int32 Index)
{
	PressedSpellIdForDrag = 0;
	if (ListId == AcSpellbookRetail::ComponentList && bComponentsTab)
	{
		SelectComponent(Index);
		return;
	}
	// SetSelected: the row's overlay shows and the spell is the one Delete asks about. In the examine target mode the
	// press examines the spell instead (HandleTargetedUseLeftClick).
	if (ListId == AcSpellbookRetail::SpellList && !bComponentsTab)
	{
		if (const int64 SpellId = FindSlotSpell(Index))
		{
			UAcTargetedUseDomain* TargetedUse = Subsystem ? Subsystem->GetDomain<UAcTargetedUseDomain>() : nullptr;
			if (TargetedUse && SpellId <= MAX_uint32 && TargetedUse->AcquireSpell(static_cast<uint32>(SpellId)))
			{
				return;
			}
			SelectedSpellId = SpellId;
			PressedSpellIdForDrag = SpellId;
			bRevealSelectedSpell = true;
		}
	}
}

bool UAcRetailSpellbookDomain::HandleRightPressed(const FIntPoint& Pixel)
{
	// A right press in a target mode only leaves the mode.
	const UAcTargetedUseDomain* TargetedUse = Subsystem ? Subsystem->GetDomain<UAcTargetedUseDomain>() : nullptr;
	UAcRetailExaminationDomain* Examination = Subsystem ? Subsystem->GetDomain<UAcRetailExaminationDomain>() : nullptr;
	uint32 ListId = 0;
	int32 Index = INDEX_NONE;
	if (bComponentsTab || !Window || !Examination || (TargetedUse && TargetedUse->IsArmed()) ||
		!Window->FindItemSlotAt(Pixel, ListId, Index) || ListId != AcSpellbookRetail::SpellList)
	{
		return false;
	}
	const int64 SpellId = FindSlotSpell(Index);
	if (SpellId > 0 && SpellId <= MAX_uint32)
	{
		Examination->ExamineSpell(static_cast<uint32>(SpellId));
	}
	return true;
}

void UAcRetailSpellbookDomain::HandleSlotDoubleClicked(uint32 ListId, int32 Index)
{
	// AddSpellShortcut: the spell goes at the end of the open spell bar tab, unless it is already there.
	const int64 SpellId = ListId == AcSpellbookRetail::SpellList && !bComponentsTab ? FindSlotSpell(Index) : 0;
	UAcActionBarDomain* ActionBar = Subsystem ? Subsystem->GetDomain<UAcActionBarDomain>() : nullptr;
	const UAcUiModel* UiModel = Subsystem ? Subsystem->GetUiModel() : nullptr;
	if (SpellId == 0 || !ActionBar || !UiModel)
	{
		return;
	}
	SelectedSpellId = SpellId;
	const FAcUiActionBarState& Bar = UiModel->GetActionBar();
	const FAcUiActionBarTab* Tab = Bar.Tabs.IsValidIndex(Bar.ActiveTab) ? &Bar.Tabs[Bar.ActiveTab] : nullptr;
	if (Tab && !Tab->Spells.ContainsByPredicate([SpellId](const FAcUiActionBarSpell& Spell) { return Spell.SpellId == SpellId; }))
	{
		ActionBar->RequestPlaceFavorite(SpellId, Tab->Spells.Num());
	}
}

int64 UAcRetailSpellbookDomain::TakePressedSpellForDrag(uint32 ListId, int32 Index)
{
	const int64 PressedSpellId = PressedSpellIdForDrag;
	PressedSpellIdForDrag = 0;
	// The surface remembers the row index. The list may change before Slate detects a drag.
	if (ListId != AcSpellbookRetail::SpellList || bComponentsTab || !bOpen || FindSlotSpell(Index) != PressedSpellId)
	{
		return 0;
	}
	return PressedSpellId;
}

UDragDropOperation* UAcRetailSpellbookDomain::BeginSpellDrag(uint32 ListId, int32 Index)
{
	const int64 SpellId = TakePressedSpellForDrag(ListId, Index);
	if (!Subsystem || SpellId <= 0 || SpellId > MAX_uint32)
	{
		return nullptr;
	}
	const UAcMagicDomain* Magic = Subsystem->GetDomain<UAcMagicDomain>();
	const UAcMagicModel* Model = Magic ? Magic->GetModel() : nullptr;
	const FAcMagicSpellValue* Spell = Model && Model->IsValid() ? Model->FindSpell(SpellId) : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance = WindowAppearance.Pin();
	if (!Spell || !Spell->bLearned || !Appearance)
	{
		return nullptr;
	}
	const FAcOriginalViewItemSlot Slot = MakeSpellbookSlot(*Spell);
	UTexture2D* Icon = Slot.bHasItem ? Appearance->CreateRetailDragIcon(Slot) : nullptr;
	if (!Icon)
	{
		return nullptr;
	}
	UAcSpellDragOperation* Drag = AcSpellDrag::MakeOperation(*this, Subsystem->GetWorld(), SpellId,
		Spell->IconId, Spell->ScarabLevel, Spell->Name, {});
	Drag->SetRetailDragIcon(Icon);
	return Drag;
}
