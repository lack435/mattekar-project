#pragma once

#include "Async/TaskGraphInterfaces.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "PipelineStateCache.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UMaterialInterface;
class UMeshComponent;
class UStaticMeshComponent;

/**
 * Which landblocks' ground Lumen takes pictures of, for bounced light (#10099). It takes them only near the camera, but the
 * pipeline that takes them is one of a ground's two slow ones, and a landblock that affects Lumen asks for it however far
 * it stands. So a landblock starts without, and joins Lumen once it is near and that pipeline is compiled: it never waits
 * undrawn for it. A ground whose pipeline is compiled once is ready for every later landblock that wears it.
 */
class FAcGroundCards final
{
public:
	/** Lumen takes no picture farther from the camera than the end of its outermost distance field level: four levels from
	 *  25 m, at every quality. */
	static constexpr double RangeCm = 20000.0;
	/** One landblock farther a ground is asked for ahead, once nothing else compiles. */
	static constexpr double AheadCm = RangeCm + 19200.0;

	/** ac.Terrain.NearGroundCards; off, every landblock affects Lumen from the start. */
	static bool IsNearOnly();
	/** From Camera to the nearest point of Block's bounds. */
	static double FindDistanceSquared(const UStaticMeshComponent& Block, const FVector& Camera);

	/** Every frame, with the landblocks that wear their final ground. At most one joins Lumen each time: it gets a new
	 *  scene proxy. */
	void Update(TConstArrayView<UStaticMeshComponent*> Blocks, const FVector& Camera);
	/** Whether Block could join Lumen now. */
	bool IsReady(const UStaticMeshComponent& Block) const;
	/** Whether Block may change to a ground with this parent and stay in Lumen; asks for what that needs. */
	bool Prepare(UMaterialInterface& Parent, const UStaticMeshComponent& Block);
	/** Before Surface gets materials with these parents: it leaves Lumen where their pipelines are still to compile. */
	void PrepareChange(UMeshComponent& Surface, TConstArrayView<const UMaterialInterface*> Parents) const;

private:
	friend class FAcGroundCardsTest;
	struct FGround
	{
		FGraphEventArray Compiling;
		bool bShadersMissing = false;
		bool bReady = false;
	};

	void Ask(UMaterialInterface& Parent, const UStaticMeshComponent& Block);
	/** Returns whether any still compile. */
	bool UpdateRequests();
	bool AreReady(TConstArrayView<const UMaterialInterface*> Parents) const;

	TMap<TWeakObjectPtr<UMaterialInterface>, FGround> Grounds;
};
