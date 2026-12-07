#include "AcRetailSpellbookDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcInventoryRetailLayout.h"
#include "AcMagicDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailWindowSurface.h"
#include "AcSpellbookRetailLayout.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "Algo/Sort.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"

namespace
{
	struct FHeldSpellComponent
	{
		FAcRetailSpellComponent Definition;
		FAcOriginalViewItemSlot Icon;
		uint32 WeenieClass = 0;
		int64 Count = 0;
		int64 FirstItem = 0;
	};
}

void UAcRetailSpellbookDomain::SyncComponents(const IAcOriginalViewUiAppearance& Appearance)
{
	using namespace AcSpellbookRetail;
	UAcMagicDomain* Magic = Subsystem->GetDomain<UAcMagicDomain>();
	const UAcUiInventoryModel* Inventory = Subsystem->GetInventoryModel();
	TArray<FHeldSpellComponent> Components;
	if (Inventory && Inventory->IsValid() && Inventory->GetPlayerIid() == PresentedPlayerIid)
	{
		TMap<uint32, int32> IndexByClass;
		for (const FAcUiInventoryItem& Item : Inventory->GetItems())
		{
			if (Item.Wcid <= 0 || Item.Wcid > MAX_uint32 || Item.Iid <= 0)
			{
				continue;
			}
			const uint32 WeenieClass = static_cast<uint32>(Item.Wcid);
			if (const int32* Index = IndexByClass.Find(WeenieClass))
			{
				Components[*Index].Count += FMath::Max(Item.StackSize, 1);
			}
			else
			{
				FAcRetailSpellComponent Definition;
				if (Appearance.FindRetailSpellComponent(WeenieClass, Definition) &&
					Definition.Category < UE_ARRAY_COUNT(ComponentCategoryText))
				{
					if (!Item.Name.IsEmpty())
					{
						Definition.Name = Item.Name;
					}
					FAcOriginalViewItemSlot Icon = AcInventoryRetail::MakeItemSlot(Item, 0);
					if (!Icon.Icon)
					{
						Icon.Icon = Definition.Icon;
					}
					IndexByClass.Add(WeenieClass, Components.Add({
						MoveTemp(Definition), MoveTemp(Icon), WeenieClass, FMath::Max(Item.StackSize, 1), Item.Iid,
					}));
				}
			}
		}
	}
	if (EditingComponentClass != 0u &&
		(!Magic || !Magic->CanEditSpellbook() || Magic->GetRetailSpellbookPlayerEpoch() != EditingComponentPlayerEpoch ||
		!Components.ContainsByPredicate([this](const FHeldSpellComponent& Component)
		{
			return Component.WeenieClass == EditingComponentClass;
		})))
	{
		FinishComponentEdit(false);
	}
	Algo::Sort(Components, [](const FHeldSpellComponent& Left, const FHeldSpellComponent& Right)
	{
		if (Left.Definition.Category != Right.Definition.Category)
		{
			return Left.Definition.Category < Right.Definition.Category;
		}
		const int32 NameOrder = Left.Definition.Name.Compare(Right.Definition.Name, ESearchCase::CaseSensitive);
		return NameOrder == 0 ? Left.Definition.Id < Right.Definition.Id : NameOrder < 0;
	});
	TArray<FAcRetailListRow> Rows;
	ComponentRows.Reset();
	uint32 PreviousCategory = MAX_uint32;
	for (const FHeldSpellComponent& Component : Components)
	{
		const FAcRetailSpellComponent& Definition = Component.Definition;
		if (Definition.Category != PreviousCategory)
		{
			PreviousCategory = Definition.Category;
			Rows.Add({ComponentHeader, {{ComponentHeader,
				Appearance.FormatRetailText(0x10000001u, ComponentCategoryText[PreviousCategory], {}), {}, {}}}, {}});
			ComponentRows.Add({});
		}
		const FString Level = EditingComponentClass == Component.WeenieClass ? ComponentEditText
			: FString::FromInt(Magic ? Magic->RefreshSpellbookComponentLevel(Component.WeenieClass) : 0);
		Rows.Add({ComponentRow, {
			{ComponentIcon, {}, {}, {}, Component.Icon},
			{ComponentName, Definition.Name, {}, {}},
			{ComponentCount, FString::Printf(TEXT("%lld"), static_cast<long long>(Component.Count)), {}, {}},
			{ComponentLevel, Level, {}, {}},
		}, SelectedComponentClass == Component.WeenieClass ? 6u : 0u});
		ComponentRows.Add({Component.WeenieClass, Component.FirstItem});
	}
	Window->SetLayoutList(ComponentList, ComponentsLayout, Rows, INDEX_NONE);
}

void UAcRetailSpellbookDomain::SelectComponent(int32 Row)
{
	FinishComponentEdit(true);
	if (ComponentRows.IsValidIndex(Row) && ComponentRows[Row].WeenieClass != 0u)
	{
		SelectedComponentClass = ComponentRows[Row].WeenieClass;
		if (UAcUiModel* UiModel = Subsystem->GetUiModel())
		{
			UiModel->Select(ComponentRows[Row].FirstItem);
		}
	}
}

bool UAcRetailSpellbookDomain::BeginComponentEdit(uint32 ListId, int32 Row, const FIntPoint& Pixel)
{
	using namespace AcSpellbookRetail;
	FIntRect Field;
	if (!bComponentsTab || ListId != ComponentList || !Window || !ComponentRows.IsValidIndex(Row) ||
		ComponentRows[Row].WeenieClass == 0u || !Window->FindListRowFieldRect(ComponentList, Row, ComponentLevel, Field) ||
		!Field.Contains(Pixel))
	{
		return false;
	}
	UAcMagicDomain* Magic = Subsystem->GetDomain<UAcMagicDomain>();
	if (!Magic || !Magic->CanEditSpellbook())
	{
		return false;
	}
	FinishComponentEdit(true);
	EditingComponentClass = ComponentRows[Row].WeenieClass;
	EditingComponentPlayerEpoch = Magic->GetRetailSpellbookPlayerEpoch();
	ComponentEditText = FString::FromInt(Magic->RefreshSpellbookComponentLevel(EditingComponentClass));
	bReplaceComponentText = true;
	Surface->BeginKeyboardEdit();
	return true;
}

bool UAcRetailSpellbookDomain::EditComponentCharacter(TCHAR Character)
{
	if (EditingComponentClass == 0u)
	{
		return false;
	}
	if (Character >= TEXT('0') && Character <= TEXT('9'))
	{
		if (bReplaceComponentText)
		{
			ComponentEditText.Reset();
			bReplaceComponentText = false;
		}
		if (ComponentEditText.Len() < 5)
		{
			ComponentEditText.AppendChar(Character);
		}
	}
	return true;
}

bool UAcRetailSpellbookDomain::EditComponentKey(const FKeyEvent& Event)
{
	if (EditingComponentClass == 0u)
	{
		return false;
	}
	const FKey Key = Event.GetKey();
	if (Key == EKeys::Enter || Key == EKeys::Tab || Key == EKeys::Escape)
	{
		FinishComponentEdit(Key != EKeys::Escape);
	}
	else if (Key == EKeys::BackSpace || Key == EKeys::Delete)
	{
		if (bReplaceComponentText || Key == EKeys::Delete)
		{
			ComponentEditText.Reset();
		}
		else if (!ComponentEditText.IsEmpty())
		{
			ComponentEditText.LeftChopInline(1, EAllowShrinking::No);
		}
		bReplaceComponentText = false;
	}
	else if (Key == EKeys::A && Event.IsControlDown())
	{
		bReplaceComponentText = true;
	}
	return true;
}

void UAcRetailSpellbookDomain::FinishComponentEdit(bool bCommit)
{
	const uint32 Edited = EditingComponentClass;
	const uint32 PlayerEpoch = EditingComponentPlayerEpoch;
	EditingComponentClass = 0u;
	EditingComponentPlayerEpoch = 0u;
	const FString Text = MoveTemp(ComponentEditText);
	ComponentEditText.Reset();
	bReplaceComponentText = false;
	// Returning focus can call FinishComponentEdit again. The draft is already cleared.
	if (Edited && Surface)
	{
		Surface->EndKeyboardEdit();
	}
	if (!bCommit || !bOpen || !bComponentsTab || !Edited || Text.IsEmpty() || !Subsystem ||
		!ComponentRows.ContainsByPredicate([Edited](const FComponentRow& Row) { return Row.WeenieClass == Edited; }))
	{
		return;
	}
	const int32 Level = FCString::Atoi(*Text);
	if (Level <= AC_SPELLBOOK_COMPONENT_MAX_LEVEL)
	{
		if (UAcMagicDomain* Magic = Subsystem->GetDomain<UAcMagicDomain>();
			Magic && Magic->GetRetailSpellbookPlayerEpoch() == PlayerEpoch)
		{
			Magic->SetSpellbookComponentLevel(Edited, Level);
		}
	}
}

void UAcRetailSpellbookDomain::ToggleTab(bool bComponents)
{
	if (bOpen && bComponentsTab == bComponents)
	{
		SetOpen(false);
		return;
	}
	SwitchTab(bComponents);
	SetOpen(true);
}

void UAcRetailSpellbookDomain::SwitchTab(bool bShowComponents)
{
	if (bComponentsTab != bShowComponents)
	{
		PressedSpellIdForDrag = 0;
		FinishComponentEdit(true);
		bComponentsTab = bShowComponents;
	}
}
