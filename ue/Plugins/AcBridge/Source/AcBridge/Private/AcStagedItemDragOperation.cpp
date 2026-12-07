// #2009: a staged item dragged out of Salvage's or Housing's list. Retail takes the item out of its list
// as the drag starts (gmSalvageUI / gmSlumlordUI RecvNotice_ItemListBeginDrag) and a drop back on the list
// stages it again; here it comes out when the drag is released anywhere but its own window, so a cancelled
// drag (Escape) leaves the list as it was.

#include "AcStagedItemDragOperation.h"

#include "AcHudPanel.h"
#include "AcInventoryDomain.h"
#include "AcInventoryHelpers.h"
#include "AcUiWindowManager.h"
#include "Components/Widget.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "InputCoreTypes.h"
#include "MattekarCursorSubsystem.h"

UAcStagedItemDragOperation* UAcStagedItemDragOperation::Begin(UObject& Outer, UWidget& Source,
	UAcInventoryDomain* Inventory, const FAcUiInventoryItem& Item, int32 TileSize, FAcStagedItemTakeBack TakeBack)
{
	if (Item.Iid <= 0)
	{
		return nullptr;
	}
	UAcStagedItemDragOperation* Operation = NewObject<UAcStagedItemDragOperation>(&Outer);
	Operation->Iid = Item.Iid;
	Operation->SourceWidget = &Source;
	Operation->ArtSource = Inventory;
	Operation->OnTakeBack = MoveTemp(TakeBack);
	if (UWorld* World = Source.GetWorld())
	{
		if (UGameInstance* GameInstance = World->GetGameInstance())
		{
			if (UMattekarCursorSubsystem* CursorSubsystem = GameInstance->GetSubsystem<UMattekarCursorSubsystem>())
			{
				Operation->BeginCursorLease(*CursorSubsystem, TEXT("staged_item_drag"));
			}
		}
	}
	if (Inventory)
	{
		// The picture's verdict shows its art from the first frame.
		Inventory->PrewarmDropVerdictArt();
	}
	// Retail's picture (F5), up-left of the pointer as every item drag's is (#2032), at the staged tile's size.
	const AcInventoryHelpers::FDragPicture Picture = AcInventoryHelpers::MakeDragPicture(*Operation,
		MakeArrayView(&Item, 1), 1, [Inventory](int64 Did, bool bRequired)
		{
			return Inventory && Did > 0 && Did <= 0xFFFFFFFFll
				? Inventory->ResolveItemIcon(static_cast<uint32>(Did), bRequired) : nullptr;
		}, TileSize);
	Operation->FrontArt = Picture.Front;
	AcInventoryHelpers::AttachDragPicture(*Operation, Picture);
	// It starts over its own list: nothing to show until it leaves.
	Operation->ShowVerdict(EAcUiItemSlotDrop::None);
	return Operation;
}

EAcUiItemSlotDrop UAcStagedItemDragOperation::VerdictAt(const FVector2D& ScreenPosition) const
{
	const UWidget* Widget = SourceWidget.Get();
	if (!Widget)
	{
		return EAcUiItemSlotDrop::None;
	}
	const UAcHudPanel* Source = Cast<UAcHudPanel>(Widget);
	if (!Source)
	{
		return Widget->GetCachedGeometry().IsUnderLocation(ScreenPosition) ? EAcUiItemSlotDrop::None
			: EAcUiItemSlotDrop::Accept;
	}
	// The topmost window under the pointer takes the release: its own window keeps the item, anything else
	// (another window, the world) takes it back out.
	if (const UAcUiWindowManager* WindowManager = Source->GetPresentingWindowManager())
	{
		const TArray<UAcHudPanel*> BottomFirst = WindowManager->GetStack();
		for (int32 Index = BottomFirst.Num() - 1; Index >= 0; --Index)
		{
			const UAcHudPanel* Panel = BottomFirst[Index];
			if (Panel && Panel->IsPointerOverShownFrame(ScreenPosition))
			{
				return Panel == Source ? EAcUiItemSlotDrop::None : EAcUiItemSlotDrop::Accept;
			}
		}
		return EAcUiItemSlotDrop::Accept;
	}
	return Source->IsPointerOverShownFrame(ScreenPosition) ? EAcUiItemSlotDrop::None : EAcUiItemSlotDrop::Accept;
}

void UAcStagedItemDragOperation::ShowVerdict(EAcUiItemSlotDrop Verdict)
{
	ShownVerdict = Verdict;
	if (!FrontArt)
	{
		return;
	}
	UAcInventoryDomain* Inventory = ArtSource.Get();
	// Retail's accept ring over the carried art (the kit's ring while it loads): a release takes it back.
	FrontArt->SetDropFeedback(Verdict, Inventory && Verdict != EAcUiItemSlotDrop::None
		? Inventory->ResolveDropVerdictArt(Verdict) : nullptr);
}

void UAcStagedItemDragOperation::Dragged_Implementation(const FPointerEvent& PointerEvent)
{
	Super::Dragged_Implementation(PointerEvent);
	const EAcUiItemSlotDrop Verdict = VerdictAt(PointerEvent.GetScreenSpacePosition());
	if (Verdict != ShownVerdict || (Verdict != EAcUiItemSlotDrop::None && FrontArt && !FrontArt->GetDropArt()))
	{
		// A change, or retail's art arriving after the kit's ring stood in for it.
		ShowVerdict(Verdict);
	}
}

void UAcStagedItemDragOperation::Drop_Implementation(const FPointerEvent& PointerEvent)
{
	// Another window took the release (none moves a staged item): it comes back out. Its own window keeps it.
	if (!bKept)
	{
		TakeBackOnce();
	}
	Super::Drop_Implementation(PointerEvent);
}

void UAcStagedItemDragOperation::DragCancelled_Implementation(const FPointerEvent& PointerEvent)
{
	// A left-button release nothing took (over the world, or a window's ground that takes no item) takes it
	// back out; a true cancellation (Escape, a closing window: no effecting button) keeps it.
	if (!bKept && PointerEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		TakeBackOnce();
	}
	Super::DragCancelled_Implementation(PointerEvent);
}

void UAcStagedItemDragOperation::TakeBackOnce()
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	OnTakeBack.ExecuteIfBound(Iid);
}
