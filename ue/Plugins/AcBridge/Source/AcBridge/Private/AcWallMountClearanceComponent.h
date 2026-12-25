#pragma once

#include "Components/ActorComponent.h"
#include "Containers/ArrayView.h"
#include "Templates/SharedPointer.h"
#include "Math/Vector.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "AcWallMountClearanceComponent.generated.h"

struct AcObject;
class AActor;
class FAcWallReliefDepth;
class UAcObjectMirror;
class UPrimitiveComponent;
class UStaticMesh;
class UStaticMeshComponent;

/**
 * Issue #3962: Remastered architecture adds relief a flat retail wall never had (trim, rails, panelling),
 * and a hanging the client placed flush against that wall ends up inside it. While Remastered World Art
 * draws that relief, this moves the hanging's presentation out from the wall by however far the drawn
 * authored geometry stands in front of its back, so it hangs in front of the trim. Presentation only: the
 * client keeps the placement, its collision and its use; Classic draws it where retail put it.
 * #9097: a Remastered cloth on a rod is deeper than the flat card it replaces, so its room's stone, or a bare
 * native wall, can hide part of its face. It comes out by the least that shows all of it again; its brackets
 * stay in the wall. A push beyond ac.WallClearance.MaxCm is reported (ac.WallClearance.Report) and left as an art fault.
 */
UCLASS(Transient)
class UAcWallMountClearanceComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcWallMountClearanceComponent();
	/** Attach to each wall-hanging-shaped static among a realized env cell's actors (Shell is the cell's own). */
	static void AttachCell(const AActor& Shell, TConstArrayView<TWeakObjectPtr<AActor>> Actors);
	/** Authored relief began or stopped drawing (a late addition, a rendition change): the hangings it
	 *  could reach measure again. */
	static void NotifyReliefChanged(const UPrimitiveComponent& Relief);
	/**
	 * #3973: an item hung on a house hook is a mirrored object, not a cell static. Called every frame for a
	 * mirrored static mesh: while the object sits at a hook placement in a room Remastered presents, it is
	 * watched like a hanging and pushed through the mirror's presentation-transform override (the mirror
	 * settles a static placement back to the client transform each tick); off the hook, or moved by the
	 * client, it is let go and, still hooked, watched afresh from the client transform on the next frame.
	 */
	static void AttachHooked(UStaticMeshComponent& Mesh, const AcObject& Object, bool bMeshPending, UAcObjectMirror& Mirror);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	void ApplyWorldOffset(const FVector& InOffset, bool bWorldShift) override;

private:
	friend class FAcWallMountClearanceTest;
	friend class FAcClothClearanceTest;
	friend class FAcClothClearanceUnloadTest;
	friend struct FAcWallMountClearanceReport;
	using FWalls = TArray<TWeakObjectPtr<UPrimitiveComponent>>;
	/** Watch Actor if it is shaped like a hanging in Shell's room; null otherwise. A room static must be thin,
	 *  wide and upright; an item on a wall hook (bOnWallHook) is known to hang, so thin and broad either way
	 *  will do (a sword hangs long and low). */
	static UAcWallMountClearanceComponent* AttachIfHanging(const AActor& Shell, AActor& Actor, bool bOnWallHook = false);
	/** How far (cm) drawn authored geometry stands in front of the hanging's own back where it crosses the
	 *  hanging, at its native place; an untraceable hanging is measured by its bounding box. */
	double MeasureBehindCm(const FWalls& Walls) const;
	/** Where the cloth's face stands in its own frame: one reading, begun by the first and gone on with by all, for
	 *  every hanging that shows the same mesh the same way round, while any of them lives. */
	TSharedRef<FAcWallReliefDepth> FindFace() const;
	/** The grid that measures the cloth and its walls: square to the wall, at the hanging's native place. */
	TSharedRef<FAcWallReliefDepth> MakeGrid() const;
	/** Start measuring for these walls in front of a cloth's face. */
	void BeginHidden(const FWalls& Walls);
	/** Read the cloth's face and the walls before it until UntilSeconds; true once both are read. */
	bool ReadHidden(double UntilSeconds);
	/** How far (cm) the walls read stand in front of the cloth's face where they hide it. */
	double GetHiddenCm() const;
	/** Measure in one go. */
	double MeasureReliefCm(const FWalls& Walls);
	double MeasureReliefCm() { return MeasureReliefCm(FindWalls()); }
	/** The drawn walls near the hanging: relief the camera query finds, and for a cloth every drawn addition
	 *  (the stone of many rooms has no query body, #9097) and the native walls that are drawn themselves. */
	FWalls FindWalls() const;
	/** Remastered cloth on a rod whose brackets run back into the wall behind it. */
	static bool IsRodHungCloth(const UStaticMesh& Mesh);
	/** A mirrored hanging's pushed transform, handed to its mirror (#3973). */
	void PushMirrorOverride() const;
	void Apply(double OffsetCm);
	UStaticMeshComponent* GetMesh() const;
	/** The retail model the hanging shows, for reports. */
	FString DescribeSource() const;

	/** The hanging's flat axis in its mesh space, pointing into the room. */
	FVector OutwardLocal = FVector::ZeroVector;
	/** Where the client placed it; every measurement and push starts from here. */
	FVector NativeLocation = FVector::ZeroVector;
	/** A hooked item's mirror and object id (#3973); unset for a cell static, which moves itself. */
	TWeakObjectPtr<UAcObjectMirror> Mirror;
	uint32 MirroredObjectId = 0;
	/** The client cell and cell-local origin the hooked item was watched at; a change re-watches it. */
	uint32 HookCellId = 0;
	FVector HookOrigin = FVector::ZeroVector;
	double SettleUntilSeconds = 0.0;
	double AppliedOffsetCm = 0.0;
	double LastReliefCm = 0.0;
	double LastMeasureMs = 0.0;
	TSharedPtr<FAcWallReliefDepth> Face;
	/** The walls before a cloth, while they are being read. */
	TSharedPtr<FAcWallReliefDepth> Front;
	/** What the last measurement looked at, or the one under way looks at. */
	FWalls Measured;
	bool bMeasured = false;
	bool bCloth = false;
	bool bRemastered = false;
	bool bObserved = false;
	bool bOverCapReported = false;
};
