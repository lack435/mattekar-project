#include "AcExternalInventoryDragOperation.h"

#include "AcCore/AcCreateObject.h"
#include "AcCore/AcItemNames.h"
#include "AcHudPanel.h"
#include "AcInventoryDomain.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"

void UAcExternalInventoryDragOperation::ArmWorldRelease(UAcInventoryDomain& Inventory, UAcUiModel& UiModel)
{
	WorldReleaseInventory = &Inventory;
	WorldReleaseUiModel = &UiModel;
}

bool UAcExternalInventoryDragOperation::HandleWorldRelease(const FVector2D& ScreenPosition)
{
	const UAcInventoryDomain* Inventory = WorldReleaseInventory.Get();
	UAcUiModel* UiModel = WorldReleaseUiModel.Get();
	const UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	if (!Model || !UiModel)
	{
		return false;
	}
	if (bWorldReleaseHandled)
	{
		return true;
	}
	bWorldReleaseHandled = true;
	if (UAcHudPanel::IsPointerOverHud(ScreenPosition))
	{
		return true;
	}
	const FAcUiExternalContainer Container = Model->GetExternalContainer();
	FAcUiInventoryItem Item;
	if (Container.bActive && Container.bValid && Container.bComplete && Container.RootIid == SourceRootIid &&
		Container.SessionGeneration == SourceSessionGeneration && Model->FindExternalItem(SourceIid, Item))
	{
		FString Name = Item.Name;
		if (Item.StackSize > 1)
		{
			Name = Inventory->FindStackPluralName(SourceIid);
			if (Name.IsEmpty())
			{
				AcCore::FPublicWeenieDesc Description{};
				Description.Name.Text = TCHAR_TO_UTF8(*Item.Name);
				Name = UTF8_TO_TCHAR(AcCore::FormatItemStackName(Description, Item.StackSize).c_str());
			}
		}
		UiModel->ShowLocalNotice(Name.IsEmpty() ? TEXT("You must first pick up that item") :
			FString::Printf(TEXT("You must first pick up the %s"), *Name));
	}
	return true;
}

void UAcExternalInventoryDragOperation::DragCancelled_Implementation(const FPointerEvent& PointerEvent)
{
	// Slate also cancels when a mouse release finds no drop target.
	if (PointerEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		HandleWorldRelease(PointerEvent.GetScreenSpacePosition());
	}
	Super::DragCancelled_Implementation(PointerEvent);
}
