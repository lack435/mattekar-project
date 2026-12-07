#pragma once

#include "CoreMinimal.h"
#include "Blueprint/DragDropOperation.h"
#include "AcCursorLeasedDragOperation.generated.h"

class UMattekarCursorSubsystem;
class UAcRetailUiDomain;
class UTexture2D;
class UWorld;

/**
 * Shared operation-lifetime cursor ownership for every item drag family: the pointer stays visible for
 * the whole drag and shows the game's action cursor (the found-object variant of the current mode) above
 * every hover role, as retail's does with an item on the cursor (#1953; re/offsets/cursor-state.md
 * "Item drag"). With no transfer payload, a release only ends that presentation.
 */
UCLASS()
class ACBRIDGE_API UAcCursorLeasedDragOperation : public UDragDropOperation
{
	GENERATED_BODY()
public:
	void BeginCursorLease(UMattekarCursorSubsystem& InCursorSubsystem, FName LeaseFamily);
	void SetRetailDragIcon(UTexture2D* Icon);
	void StartRetailDrag(UWorld* World, const FVector2D& PointerScreen);
	void Dragged_Implementation(const FPointerEvent& PointerEvent) override;
	/** The drag's role/visibility lease owner (none once the lease ends); the cursor cert observes it. */
	FName GetCursorLeaseOwner() const { return CursorLeaseOwner; }

protected:
	void BeginDestroy() override;

private:
	UFUNCTION() void HandleDragFinished(UDragDropOperation* Operation);
	void EndCursorLease();
	void HideRetailDrag();
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> RetailDragIcon = nullptr;
	UPROPERTY(Transient)
	TWeakObjectPtr<UAcRetailUiDomain> RetailDragHost;
	UPROPERTY(Transient)
	TWeakObjectPtr<UMattekarCursorSubsystem> CursorLeaseSubsystem;
	FName CursorLeaseOwner;
};
