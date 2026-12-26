#include "AcExternalContainerWidget.h"

#include "AcGamepadLoot.h"
#include "AcGamepadWindow.h"
#include "AcInventoryDomain.h"
#include "AcUiInventoryModel.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiItemSlot.h"

#include "Components/ScrollBox.h"

#define LOCTEXT_NAMESPACE "MattekarLoot"

// What a gamepad does in the loot window (#9506).

void UAcExternalContainerWidget::DescribeForGamepad(FAcGamepadWindow& Out)
{
	if (!ItemScroll || !PackScroll || !LootAllButton)
	{
		return;
	}
	Out.Panes = {{PackScroll->GetCachedWidget(), Domain ? Domain->GetOpenExternalRootIid() : 0}, {ItemScroll->GetCachedWidget(), GetShownContainerIid()}};
	Out.StartPane = 1;
	if (LootAllButton->GetIsEnabled())
	{
		Out.MainLabel = LootAllButton->GetLabel();
		Out.Main = [this]()
		{
			HandleLootAllClicked();
			if (Domain && Domain->GetLootAllStatus().State == EAcInventoryLootAllState::Running)
			{
				Domain->GetGamepadLoot().FollowLootAll(*Domain);
			}
		};
	}
	Out.Stepped = [this]()
	{
		if (Domain)
		{
			Domain->GetGamepadLoot().DropWaiting(*Domain);
		}
	};
	Out.ItemPress = [this](const UAcUiItemSlot& Place) -> FAcGamepadWindow::FItemPress
	{
		// The container's own icon and its packs are opened; an item is taken.
		FAcUiInventoryItem Item;
		const int64 Iid = Place.GetPayload().Id;
		const bool bRoot = BoundModel && Iid == BoundModel->GetExternalContainer().RootIid;
		if (BoundModel && !bRoot && BoundModel->FindExternalItem(Iid, Item) && !Item.bContainerSlot)
		{
			FAcGamepadWindow::FItemPress Taking{LOCTEXT("GamepadTake", "Take")};
			Taking.bOnlyIfSeen = true;
			Taking.Act = [this, Iid]()
			{
				if (Domain)
				{
					Domain->GetGamepadLoot().Take(*Domain, Iid);
				}
			};
			return Taking;
		}
		FAcGamepadWindow::FItemPress Press{LOCTEXT("GamepadOpen", "Open"), true};
		Press.bOnlyPress = bRoot && !IsRootPickable(BoundModel->GetExternalContainer());
		return Press;
	};
}

#undef LOCTEXT_NAMESPACE
