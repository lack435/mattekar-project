#pragma once

#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"
#include "Containers/ArrayView.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "AcRestingPropSettleComponent.generated.h"

class AActor;
class UPrimitiveComponent;
class UStaticMeshComponent;

/**
 * Issue #3966: small props (cups, bowls, bottles, books) often sit a little above the table or shelf they
 * rest on: retail placed them there, or a Remastered surface stands lower or higher than the retail one.
 * Retail drew no shadows, so the gap hardly showed; under Mattekar's lighting the contact shadow parts
 * from the prop. While World Art is Restored or Remastered, this traces down from the prop's drawn base
 * to the drawn surface under it and moves the prop's presentation onto it: down across a gap of up to
 * ac.PropSettle.MaxDropCm, up out of a surface standing proud by up to ac.PropSettle.MaxRaiseCm. Larger
 * gaps are left alone and reported (ac.PropSettle.Report). Terrain standing proud of a base is contact,
 * never a lift: retail sets stones into the ground, and the terrain drawn is its own (#4426). Presentation
 * only: the client keeps the placement, its collision and its use; Classic draws the prop where retail put
 * it. The counterpart of
 * UAcWallMountClearanceComponent (#3962), which moves a hanging out of the wall's relief.
 */
UCLASS(Transient)
class UAcRestingPropSettleComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcRestingPropSettleComponent();
	/** Attach to each small static among a realized env cell's actors (Shell, the cell's own, is skipped). */
	static void AttachCell(const AActor& Shell, TConstArrayView<TWeakObjectPtr<AActor>> Actors);
	/** Attach to a landblock static standing outdoors (in no building cell) if it is small (#4426). */
	static void AttachOutdoor(AActor& Actor);
	/** A surface began or stopped drawing, or moved (a late addition, a settled prop under another): the
	 *  props resting within reach above it measure again. */
	static void NotifySurfaceChanged(const UPrimitiveComponent& Surface);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	void ApplyWorldOffset(const FVector& InOffset, bool bWorldShift) override;

private:
	friend class FAcRestingPropSettleTest;
	friend struct FAcRestingPropSettleReport;
	/** Watch Actor if its static is prop-sized; null otherwise (furniture, hangings, animated scenery). */
	static UAcRestingPropSettleComponent* AttachIfResting(AActor& Actor);
	/**
	 * The smallest gap (cm) between the prop's drawn base, at its native place, and the drawn surface under
	 * it, over a grid of columns across its footprint: where it would touch first. Negative when a surface
	 * stands proud of the base. Unset when no drawn surface lies within reach below (a hanging lamp).
	 */
	TOptional<double> MeasureGapCm() const;
	/** Present the prop LiftCm above its native place (negative lowers it). */
	void Apply(double LiftCm);
	UStaticMeshComponent* GetMesh() const;
	/** The retail model the prop shows, for reports. */
	FString DescribeSource() const;

	/** Where the client placed it; every measurement and move starts from here. */
	FVector NativeLocation = FVector::ZeroVector;
	double SettleUntilSeconds = 0.0;
	double AppliedLiftCm = 0.0;
	TOptional<double> LastGapCm;
	/** The root and its attached components' mobility before a lift made them Movable; restored when the
	 *  prop goes back to its native place. Empty while it sits there. */
	TArray<TPair<TWeakObjectPtr<USceneComponent>, EComponentMobility::Type>> NativeMobility;
	/** The World Art rendition last seen (EMattekarRenditionChoiceV1); a change measures again. */
	uint8 ObservedWorldArt = 0;
	bool bObserved = false;
	bool bOverLimitReported = false;
};
