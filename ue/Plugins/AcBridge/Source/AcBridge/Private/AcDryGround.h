#pragma once

#include "Async/TaskGraphInterfaces.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "PipelineStateCache.h"
#include "Math/IntVector.h"
#include "Templates/UniquePtr.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UAcRegionalScenerySubsystem;
class UAcWorldStreamer;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UMeshComponent;
class UStaticMesh;
class UStaticMeshComponent;
struct FStreamableHandle;

/**
 * Grounds without their water code (#9989): over a third of a ground's shader, and of what the driver compiles for it,
 * draws water that a landblock without a water type never shows. Both versions draw dry ground the same.
 *
 * A block keeps the ground that regions, water and quality know in its first slot, which draws nothing, and draws with a
 * slot of its own (DrawnSlot) that wears either version. Where a window needs the water version of a ground anyway, its dry
 * blocks wear that one too, so no place compiles more before it can be shown. The dry version of such a ground is
 * compiled later, once nothing else is, and the blocks move to it one after another (ac.Terrain.DryGroundFill).
 *
 * Off unless ac.Terrain.DryGround is on when blocks stream in: by default on the test channel only (#10274). Game thread only.
 */
class FAcDryGround final
{
public:
	static constexpr int32 DrawnSlot = 2;

	explicit FAcDryGround(UAcRegionalScenerySubsystem& InScenery) : Scenery(InScenery) {}

	static bool IsEnabled();
	/** The dry version is compiled in the background where a window needs the water one. */
	static bool IsFillEnabled();
	/** As the module starts: both switches on for an install on the test channel, never over what the player set, and a line
	 *  in the log says what they are, then and whenever one is changed. */
	static void ApplyStartupDefaults();
	static void ApplyChannelDefaults(const FString& Channel);
	/** Ground without its water code; an invalid path for the grounds that have no such version. */
	static FSoftObjectPath FindVariantPath(const FSoftObjectPath& Ground);
	/** Whether any of these terrain types (0-31) draws water code. */
	static bool HasWaterType(TConstArrayView<uint8> Types);

	/** Lets a new block's ground draw from DrawnSlot. */
	static void MoveToDrawnSlot(UStaticMesh& Mesh);
	/** Whether any triangle of Surface draws with Slot. */
	static bool DrawsSlot(const UMeshComponent& Surface, int32 Slot);

	/** Every frame, before blocks get their materials: which grounds the window needs with water. */
	static void UpdateWindow(const UAcWorldStreamer& Streamer, uint32 PlayerLandblock);
	/** Before a block gets its first ground. Does nothing for one that draws with its first slot. */
	static void RegisterBlock(const UAcWorldStreamer& Streamer, UMeshComponent& Surface, uint32 Landblock);
	/** The parent of what Surface is to draw with while Full is its ground: Full's own, or the dry version. */
	UMaterialInterface* Choose(UMeshComponent& Surface, UMaterialInstanceDynamic& Full);
	/** The ground for what stands on Surface and is drawn as part of it (hillside outcrops). Regions, water and quality keep
	 *  the first slot's own current; a block that is never wet keeps its dry one as long. */
	UMaterialInterface* FindShared(const UMeshComponent& Surface) const;
	/** Every frame, after blocks have their materials. */
	void Update(const FVector& Camera, double NowSeconds);

private:
	friend class FAcDryGroundTest;
	void SetWindow(const UAcWorldStreamer& Streamer, uint32 PlayerLandblock);
	/** bWet: a water type shows in the block. */
	void Register(UMeshComponent& Surface, bool bWet);
	struct FVersion
	{
		TWeakObjectPtr<UMaterialInterface> Material;
		FGraphEventArray Compiling;
		bool bAsked = false;
		bool bInBackground = false;
		bool bReady = false;
	};
	struct FGround
	{
		FSoftObjectPath Path;
		/** Keeps the dry version loaded. */
		TStrongObjectPtr<UMaterialInterface> Loaded;
		FVersion Water;
		FVersion Dry;
		TWeakObjectPtr<UStaticMeshComponent> Surface;
	};
	struct FBlock
	{
		bool bWet = false;
	};
	struct FWindow
	{
		uint32 PlayerLandblock = 0;
		uint32 SceneRevision = 0;
		int32 Radius = -1;
		uint64 Terrain = 0;
		TWeakObjectPtr<UMaterialInterface> Native;
		bool operator==(const FWindow&) const = default;
	};

	FGround& FindGround(UMaterialInterface& Full, UStaticMeshComponent& Surface);
	static void Ask(FVersion& Version, const UStaticMeshComponent& Surface, bool bInBackground);
	static void Poll(FVersion& Version, const UStaticMeshComponent& Surface);
	/** What Block is to wear, and asks for it. Null in place of the dry version for grounds that have none. */
	FVersion& ChooseVersion(const FBlock& Block, FGround& Ground, UStaticMeshComponent& Surface);
	void Swap(UStaticMeshComponent& Surface, UMaterialInstanceDynamic& Full, UMaterialInterface& Parent);

	UAcRegionalScenerySubsystem& Scenery;
	TMap<TWeakObjectPtr<UMaterialInterface>, TUniquePtr<FGround>> Grounds;
	TMap<TWeakObjectPtr<UMeshComponent>, FBlock> Blocks;
	FWindow Window;
	/** Dry versions loaded ahead, and kept. */
	TMap<FSoftObjectPath, TSharedPtr<FStreamableHandle>> Loads;
	/** The grounds that a block with water wears in the window. */
	TSet<FSoftObjectPath> NeedWater;
	double SwappedSeconds = 0.0;
	/** The switch at the last update: turned over with blocks standing, it moves all of them at once, to compare. */
	bool bWasEnabled = true;
	static void LogSwitches();
	/** What the log last said. */
	FIntVector Logged = FIntVector::ZeroValue;
	double LoggedSeconds = 0.0;
};
