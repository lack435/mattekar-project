#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class UMaterialInterface;
class UStaticMeshComponent;

/**
 * Fills the hole a landblock leaves while the pipelines of its own ground compile (#9798): the engine draws nothing for a
 * component until they are ready, and a region's ground takes seconds the first time a graphics driver meets it. One of two
 * grounds that every region shares, and that are asked for at the first start, stands in:
 *  - the plain ground, on a second surface with the block's shape: close to every region's own but a volcano's;
 *  - the distant ground (UAcFarTerrainDomain), for the blocks that show volcanic ground and while the plain one is not ready.
 *
 * What stands in for a block stays until the block's own ground is there, so the player sees one change at most. The
 * block's own component is never touched: collision, plants, snow and water cutouts stay with it, and the plain ground only
 * copies its looks. With a full driver cache there is no hole, and nothing here is made. Game thread only.
 */
class FAcGroundStandIns final
{
public:
	enum class EKind : uint8 { None, Plain, Distant };
	struct FSources
	{
		/** Null until its pipelines are ready. */
		UMaterialInterface* Plain = nullptr;
		/** The distant ground is drawn in this world, and its pipelines are ready. */
		bool bDistantReady = false;
		/** Whether a landblock mostly shows volcanic ground. */
		TFunctionRef<bool(uint32)> IsVolcanic;
	};

	FAcGroundStandIns() = default;
	FAcGroundStandIns(const FAcGroundStandIns&) = delete;
	FAcGroundStandIns& operator=(const FAcGroundStandIns&) = delete;

	/** Asked every frame, after the blocks have their materials. bWorldHidden: portal space covers them. */
	void Update(const TMap<uint32, TWeakObjectPtr<AActor>>& Terrain, const FSources& Sources, bool bWorldHidden, double NowSeconds);
	void Reset();
	/** False while there is a hole that nothing can fill yet. */
	bool CoversHoles() const { return bCoversHoles; }
	int32 Num() const { return StandIns.Num(); }
	EKind Find(uint32 Landblock) const;
	/** Counts up whenever a block begins or stops wearing the distant ground. */
	uint64 GetDistantRevision() const { return DistantRevision; }

	/** Whether Surface is a hole: meant to be seen, and drawn by nothing until its pipelines are ready. */
	static bool IsHole(const UStaticMeshComponent& Surface);
	/** Whether at least half of a block's vertices are obsidian, lava or ash. Its snow looks as it does elsewhere. */
	static bool IsMostlyVolcanic(TConstArrayView<uint8> Types);
	static EKind Choose(bool bVolcanic, bool bPlainReady, bool bDistantReady);

private:
	friend class FAcGroundStandInTest;
	struct FStandIn
	{
		TWeakObjectPtr<UStaticMeshComponent> Surface;
		/** The surface with the plain ground; none for the distant one. */
		TWeakObjectPtr<UStaticMeshComponent> Copy;
		EKind Kind = EKind::None;
		/** When the player could first see it; 0 while portal space covers it. */
		double SeenSeconds = 0.0;
		double SyncedSeconds = 0.0;
	};

	static UStaticMeshComponent* Place(UStaticMeshComponent& Surface, UMaterialInterface& Plain);
	/** What has changed on the block since: season, snow, water. */
	static void CopyLooks(const UStaticMeshComponent& Surface, UStaticMeshComponent& Copy);
	/** Takes the stand-in away; the caller drops its entry. */
	void Clear(const FStandIn& StandIn);

	TMap<uint32, FStandIn> StandIns;
	/** Holes the last update left open. A component that is made again is one for a frame, too short to fill. */
	TSet<uint32> MissingBefore;
	uint64 DistantRevision = 0;
	bool bCoversHoles = true;
	/** What the player has seen since the log last said so. */
	int32 SeenPlain = 0;
	int32 SeenDistant = 0;
	double LongestSeenSeconds = 0.0;
};
