#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "Math/Box.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "AcWinterSpindrift.h"
#include "AcWinterRoofSnow.generated.h"

class AActor;
class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;
struct FAcWinterRoofSnowResult;

/**
 * Winter's lying snow on streamed outdoor placements as geometry (ADR 0062, #7940), owned by the world streamer.
 * A placement whose top takes winter cover registers at stream-in. While Winter is in effect, once its dressing has
 * settled (the generated building detail and the authored kit attach over later ticks), its visible opaque triangles
 * are copied in its own space and a worker builds the slab (AcWinterRoofSnowMesh); the slab attaches under the
 * placement. Default never builds one and hides any built, so Winter Off draws exactly what it did.
 */
UCLASS()
class UAcWinterRoofSnow final : public UObject
{
	GENERATED_BODY()

public:
	/** One realized room's oriented box for interior roof-snow exclusion (#8228). */
	struct FInteriorRoom
	{
		FBox WorldBounds{ForceInit};
		FVector Center = FVector::ZeroVector;
		FVector Axes[3] = {FVector::ForwardVector, FVector::RightVector, FVector::UpVector};
		FVector HalfExtents = FVector::ZeroVector;

		static FInteriorRoom FromLocalBox(const FTransform& Transform, const FBox& LocalBox);
	};

	/** Occupied building interior to exclude from exterior roof snow slabs (#8228). */
	struct FInteriorExclusion
	{
		bool bActive = false;
		FVector BuildingOrigin = FVector::ZeroVector;
		TArray<FInteriorRoom> Rooms;
	};

	/** Whether a placement keeps its finish's own winter snow and never takes a slab. */
	static bool WearsNoSlab(uint32 ModelId, uint32 FullCellId);
	/** Game thread: a streamed outdoor placement whose top takes Affinity of winter cover. bBuilding: one of the
	 *  landblock's buildings, whose leaning stone sheds its snow (#9504). A prop or a deck keeps its own. */
	void Register(AActor& Placement, float Affinity, uint32 Seed, float DockDistanceM = -1.0f, bool bBridge = false,
		bool bBuilding = false);
	/** Game thread, every streamer tick. OtherViewers: the character scenes standing beside the one shown (#9476),
	 *  whose placements are dressed as well. bWorldHidden: a portal or the login covers the world, so slabs come and
	 *  go at once. */
	void Tick(float WinterWeight, double NowSeconds, const FVector& Viewer,
		const FInteriorExclusion& Interior = FInteriorExclusion(), TConstArrayView<FVector> OtherViewers = {},
		bool bWorldHidden = false);
	/** Whether the next Tick has a slab to hide from inside its building: only then does it read its Interior. */
	bool NeedsInterior() const { return bHoldsSlabs || ResidentSlabs > 0 || InFlight > 0; }
	/** As of the last Tick, no placement in reach waits for a slab it could take. */
	bool IsSettled() const { return !bPending; }
	/**
	 * The slab's share of the season ease (#8097). It follows the ground's patch reveal, which starts about a
	 * third of the way in, instead of switching on with the first frame of Winter.
	 */
	static float SeasonCover(float WinterWeight) { return FMath::SmoothStep(0.3f, 0.9f, WinterWeight); }

	/**
	 * Whether a finish can carry a slab. Hidden shell slots, leaf cards, transparent effects and the ground
	 * surround cannot. A clipped hedge can: it is one solid, one-sided body of leaves.
	 */
	static bool HoldsSlab(const UMaterialInterface& Finish);

	static constexpr const TCHAR* SlabTag = TEXT("MattekarWinterRoofSnow");
	/** A piece that stays bare, and keeps the snow off the roof behind it. */
	static constexpr const TCHAR* ShedsSnowTag = TEXT("MattekarShedsSnow");

private:
	friend class UAcWinterSpindrift;
#if WITH_DEV_AUTOMATION_TESTS
	friend class FAcWinterRoofInteriorAndFallbackTest;
	friend class FAcWinterRoofLightingTest;
	friend class FAcWinterRoofRestTest;
	friend class FAcWinterFinishCoverTest;
	friend class FAcWinterRoofRedressedTest;
	friend class FAcWinterRoofSceneBudgetTest;
	friend class FAcWinterRoofNearerWinsTest;
	friend class FAcWinterRoofDetailTest;
	friend class FAcWinterRoofFinishAllowanceTest;
	friend class FAcWinterRoofOnLampTest;
	friend class FAcWinterMildRoofBreakupTest;
#endif
	// Only resident slabs have powder sites, keyed like Placements (at most 90).
	TMap<uint32, AcSpindrift::FRoofRun> PowderSites;
	enum class EState : uint8
	{
		Settling,
		Building,
		Built,
		Leaving, // gave way to a nearer one: out of the budget, its slab fading
		Bare, // nothing on it holds snow, or it could not be read
	};
	struct FPlacement
	{
		struct FCoveredPart
		{
			TWeakObjectPtr<UStaticMeshComponent> Component;
			float Affinity = 0.0f;
			/** Under the full slab the paint stays only where the roof is too steep for it (#9645). */
			void SetPaint(bool bUnderSlab) const;
		};
		void SetCoverWeight(float Weight);
		void SetInteriorHidden(bool bHidden);
		void SuppressCaps(bool bSuppress);
		/** SkyFill: what snow painted on a mesh with walls must add to the light that mesh takes (GetSnowSkyFill). */
		void SetRoofLighting(bool bWinter, float SkyFill);
		/** Whether the original model has given way to a replacement, or come back, since the placement was read. */
		bool IsRedressed() const;
		/** Whether it has its slab before the other one when there is not enough for both: the nearer to the viewer. */
		bool ComesBefore(const FPlacement& Other) const;
		bool HasSlab() const { return State == EState::Built || State == EState::Leaving; }
		bool bWinterLighting = false;
		float WinterSkyFill = 0.0f;
		/** How many components the actor had when its roofs were last looked up. */
		int32 LitComponents = 0;
		bool bInteriorHidden = false;
		bool bUsedShellFallback = false;
		bool bDrewOriginal = false;
		bool bBuiltLowDetail = false;
		bool bBuiltMildBreakup = false;
		bool bBuiltMildCVar = false;
		TArray<TWeakObjectPtr<UStaticMeshComponent>> SnowLitRoofs;
		/** Meshes of walls and roof together: their light stays, and the snow on them adds WinterSkyFill. */
		TArray<TWeakObjectPtr<UStaticMeshComponent>> SnowFilledRoofs;
		TArray<TWeakObjectPtr<const UStaticMeshComponent>> CapturedComponents;
		float CoverWeight = 0.0f;
		/** Its own share of the cover, as it comes and goes in the player's sight. */
		float Fade = 1.0f;
		TArray<FCoveredPart> CoveredParts;
		TWeakObjectPtr<AActor> Actor;
		TWeakObjectPtr<UStaticMeshComponent> Slab;
		float Affinity = 0.0f;
		uint32 Seed = 0;
		/** As drawn now: FullTriangles, or FarTriangles while it is drawn coarsely. */
		int32 Triangles = 0;
		int32 FullTriangles = 0;
		/** Zero where the slab is too small to have a coarse mesh. */
		int32 FarTriangles = 0;
		int32 MaxRetryTriangles = MAX_int32;
		/** The viewer it stands nearest to, as of the last Tick: 0 the player or the scene shown, then the scenes beside it. */
		int32 View = 0;
		double DistanceSquared = 0.0;
		FVector Location = FVector::ZeroVector;
		float RangeCm = 0.0f;
		float DockDistanceM = -1.0f;
		bool bBridge = false;
		bool bBuilding = false;
		double ReadyAt = 0.0;
		double NextDressCheckAt = 0.0;
		EState State = EState::Settling;
	};

	/** What the slabs around one viewer take of its budget. */
	struct FViewUse
	{
		int32 Triangles = 0;
		int32 Slabs = 0;
	};

	static constexpr int32 MaxSlabs = 90;
	static constexpr double FadeSeconds = 1.5;
	/** A slab is drawn finely from inside the first distance until it is past the second. */
	static constexpr double FineWithinCm = 5000.0;
	static constexpr double CoarseBeyondCm = 6000.0;
	/** A slab of fewer triangles saves too little by a second mesh. */
	static constexpr int32 MinCoarsenedTriangles = 3000;
	using FResidents = TArray<const FPlacement*, TInlineAllocator<MaxSlabs>>;

	/** The placements with a slab, out of the thousands around: good until Placements gains one. */
	FResidents FindResidents() const;
	void MeasureViews(const FVector& Viewer, TConstArrayView<FVector> OtherViewers);
	FViewUse GetViewUse(int32 View) const;
	/** Whether Resident keeps its slab when Newcomer needs the room. */
	bool KeepsPlaceFrom(const FPlacement& Resident, const FPlacement& Newcomer) const;
	/** What the slabs that keep their place from the placement take of its viewer's budget. */
	FViewUse GetUseBefore(const FPlacement& Placement, const FResidents& Residents) const;
	/** Draw a slab finely near the viewer, where the budget allows it, and coarsely from afar. */
	void UpdateDetail(FPlacement& Placement, int32 TriangleBudget);
	void ReleaseBudget(uint32 Key, const FPlacement& Placement);
	void DropSlab(uint32 Key, FPlacement& Placement);
	/** Whether a slab of Triangles fits its viewer's budget; farther ones give way to it. */
	bool MakeRoom(const FPlacement& Placement, int32 Triangles, int32 TriangleBudget);
	void Start(uint32 Key, FPlacement& Placement);
	void Finish(uint32 Key, FAcWinterRoofSnowResult& Result);
	/** Attach what came back while places are built ahead, as far as the frame's allowance goes (#9552). */
	void FinishBuilds();
	UMaterialInterface* ResolveMaterial();
	/** What Remastered architecture leaves of the sky light: 0 where nothing is shared out. */
	static float GetSnowSkyFill();

	TMap<uint32, FPlacement> Placements;
	uint32 NextKey = 1;
	/** NextKey as of a Tick outside Winter that left no placement with a trace of it, else 0. */
	uint32 RestingKey = 0;
	/** As of the last full Tick, some placement has a slab, one fading out included. */
	bool bHoldsSlabs = false;
	int32 InFlight = 0;
	TArray<TPair<uint32, TSharedPtr<FAcWinterRoofSnowResult>>> Finished;
	bool bPending = false;
	int32 ResidentTriangles = 0;
	int32 ResidentSlabs = 0;
	int32 ViewCount = 1;
	bool bLowDetail = false;
	/** As of the last Tick, nobody sees a slab come or go: a character scene, or a world behind a portal. */
	bool bUnseen = false;
	double LastTickSeconds = 0.0;
	bool bMaterialResolved = false;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> Material = nullptr;
};
