#pragma once

#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Box.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "AcRestingPropSettleComponent.generated.h"

class AActor;
struct FHitResult;
class UPrimitiveComponent;
class UStaticMeshComponent;
class UWorld;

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
 * it. Reviewed large outdoor props can only lower, up to 45 cm at first contact (#9849).
 * The counterpart of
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
	/** Outdoor statics also admit reviewed large ground props (#9849). */
	static void AttachOutdoor(AActor& Actor, uint32 ModelId, uint32 LandblockWord = 0);
	/** A surface began or stopped drawing, or moved (a late addition, a settled prop under another): the
	 *  props resting within reach above it measure again. */
	static void NotifySurfaceChanged(const UPrimitiveComponent& Surface);
	/** Re-open Owner's settle window after its own authored presentation parts finish streaming in (#10305). */
	static void WakeOwner(AActor& Owner);
	/** Visual correction for a small mirrored prop above a drawn Remastered support. */
	static double MeasureMirroredSupportLift(const AActor& Owner, const FBox& NativeBox, const FVector& PosedSize,
		bool bTableware);
	static bool IsMirroredSupportSettleEnabled(const UWorld& World);
	/** World Art is Restored or Remastered here, not Classic. */
	static bool IsWorldArtRedrawn(const UWorld& World);
	/** The highest drawn surface over LowestZ under Item, over a grid of columns across DrawnBox (in the item's frame) at
	 *  Native: where it would touch first. A pile's other items are none. Unset when there is none (#10202). */
	static TOptional<double> FindHighestSurface(const AActor& Item, const FBox& DrawnBox, const FTransform& Native,
		double LowestZ);
	/** Rises whenever a surface began or stopped drawing, or moved (NotifySurfaceChanged). */
	static uint32 GetSurfaceRevision();
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	void ApplyWorldOffset(const FVector& InOffset, bool bWorldShift) override;

private:
	friend class FAcRestingPropSettleTest;
	friend class FAcLanternSettleTest;
	friend struct FAcRestingPropSettleReport;
	static UAcRestingPropSettleComponent* AttachIfResting(AActor& Actor, uint32 OutdoorModelId = 0);
	/** Keep the whole placement fixed if water, a load or a side support makes lowering unsafe. */
	TOptional<double> MeasureLargeGapCm();
	/**
	 * The smallest gap (cm) between the prop's drawn base, at its native place, and the drawn surface under
	 * it, over a grid of columns across its footprint: where it would touch first. Negative when a surface
	 * stands proud of the base. Unset when no drawn surface lies within reach below (a hanging lamp).
	 */
	TOptional<double> MeasureGapCm() const;
	/** The prop's drawn geometry bounds at its native placement (and optionally its drawn mesh parts). */
	bool ComputeNativeDrawnBounds(FBox& OutNativeBox,
		TArray<UStaticMeshComponent*, TInlineAllocator<4>>* OutDrawn = nullptr) const;
	/** Lowest Z of the prop's drawn geometry at its native placement; unset when nothing is drawn. */
	TOptional<double> GetNativeBaseZ() const;
	/** The top of the first drawn, opaque surface on From -> To, skipping Owner and any peer resting prop
	 *  whose native base is not strictly below OwnerNativeBaseZ. */
	static FHitResult TraceSurfaceTop(const UWorld& World, const AActor& Owner, double OwnerNativeBaseZ,
		const FVector& From, const FVector& To);
	/** Present the prop LiftCm above its native place (negative lowers it). */
	void Apply(double LiftCm);
	/** Run one settle tick for the given effective WorldArt choice (shared by TickComponent and tests). */
	void StepSettle(uint8 WorldArt);
	UStaticMeshComponent* GetMesh() const;
	/** The retail model the prop shows, for reports. */
	FString DescribeSource() const;

	/** Where the client placed it; every measurement and move starts from here. */
	FVector NativeLocation = FVector::ZeroVector;
	double SettleUntilSeconds = 0.0;
	double AppliedLiftCm = 0.0;
	double NextMeasureSeconds = 0.0;
	uint32 LargeModelId = 0;
	uint32 Landblock = 0;
	const TCHAR* LargeSkipReason = TEXT("pending");
	TOptional<double> LastGapCm;
	/** The root and its attached components' mobility before a lift made them Movable; restored when the
	 *  prop goes back to its native place. Empty while it sits there. */
	TArray<TPair<TWeakObjectPtr<USceneComponent>, EComponentMobility::Type>> NativeMobility;
	/** The World Art rendition last seen (EMattekarRenditionChoiceV1); a change measures again. */
	uint8 ObservedWorldArt = 0;
	bool bObserved = false;
	bool bOverLimitReported = false;
};
