#pragma once

#include "AcDomain.h"
#include "AcFindTargetNearby.h"
#include "AcUiNearbyTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Math/Quat.h"
#include "Misc/Optional.h"
#include "UObject/ObjectPtr.h"
#include "AcUiNearby.generated.h"

class UAcBridgeSubsystem;
struct FAcNativeNearbyObject;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FAcUiOnNearbyObject, const FAcUiNearbyObject&, Object);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FAcUiOnNearbyLoadedChanged, bool, bLoaded);

/**
 * #10580, UiModelVersion 18: the named objects around the character for mods (UAcUiModel::GetNearby). Published like
 * UAcUiModel: additive only.
 *
 * The list holds what the session knows near the character (up to 240 m on the native client, capped at 512 nearest
 * objects; on retail, what the radar knows), never the whole world. Each getter answers false while the list is not
 * loaded (before the first gather, during a portal transition, or outside the world), and true with an empty list when
 * nothing is nearby. Movement alone never broadcasts; Distance and Relative are computed as of the call.
 *
 * Also owns the one shared nearby gather used by both Find Target and all mods, running only while the window or a mod
 * wants it.
 */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcUiNearby final : public UAcDomain
{
	GENERATED_BODY()

public:
	/** How often the shared gather refreshes while a mod wants nearby data. */
	static constexpr double ModGatherIntervalSeconds = 0.25;
	/** Request the next native gather this long before it is due so it lands on time. */
	static constexpr double GatherLeadSeconds = 0.1;
	/** How long a getter call keeps the gather active when no event delegate is bound. */
	static constexpr double ModPollLeaseSeconds = 5.0;
	/** An object absent from this many consecutive gathers leaves the list; a shorter gap keeps it. */
	static constexpr int32 ForgetAfterMisses = 2;

	//~ UAcDomain
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/**
	 * Whether the nearby list is loaded for the current place. False before the first gather, during a portal, or
	 * outside the world. Calling this arms the gather for polling mods.
	 */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Nearby")
	bool IsLoaded() const;

	// Callable, not pure: Blueprint evaluates a pure node again for every step of a loop over its list.

	/**
	 * Every currently known nearby object, nearest first, with Distance and Relative as of this call. Returns false
	 * while not loaded; returns true with an empty list when loaded and nothing is nearby.
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Nearby")
	bool GetObjects(TArray<FAcUiNearbyObject>& OutObjects) const;

	/**
	 * One nearby object by id, with Distance and Relative as of this call. Returns false while not loaded or when no
	 * live nearby object has that id.
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Nearby")
	bool FindObject(int64 Iid, FAcUiNearbyObject& OutObject) const;

	/** An object entered the nearby list. Movement alone never fires this. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI|Nearby")
	FAcUiOnNearbyObject OnObjectAppeared;

	/** An object left the nearby list (including on portal or logoff). Movement alone never fires this. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI|Nearby")
	FAcUiOnNearbyObject OnObjectLeft;

	/** A live object's name, kind, stack size, or flags changed. Movement alone never fires this. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI|Nearby")
	FAcUiOnNearbyObject OnObjectChanged;

	/** The nearby list transitioned between unloaded and loaded (initial load, portal, logoff). */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI|Nearby")
	FAcUiOnNearbyLoadedChanged OnLoadedChanged;

	// --- Internal C++ seams (not UFUNCTION, not part of the mod contract) ---

	/** Remove every delegate binding owned by Object (called by UAcHudPanel::NativeDestruct). */
	void UnbindObject(const UObject* Object);
	/** Ask the shared gather to refresh by DueSeconds (platform seconds), for Find Target. */
	void RequestConsumerGather(double DueSeconds);
	/** True when the last shared gather came from the native session rather than retail radar. */
	bool HasSharedNativeObjects() const { return bHasSharedNative; }
	/** The last native gather's objects (in the player's frame as of that gather), for Find Target. */
	TConstArrayView<AcFindTarget::FNearbyObject> GetSharedNativeObjects() const { return SharedNativeObjects; }
	/** Published kind for a nearby object: Find Target's ClassifyNearby with Fellow -> Player and Container/Item. */
	static EAcUiNearbyKind ClassifyObject(const AcFindTarget::FNearbyObject& Object, bool bHook = false);

private:
	/** Automation tests drive it without a bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;

	struct FSourceObject
	{
		FAcUiNearbyObject Value;
		float East = 0.0f;
		float North = 0.0f;
		float Up = 0.0f;
		uint16 Instance = 0;
		bool bHasWorldOffset = false;
		bool bHasInstance = false;
	};

	struct FTrackedObject
	{
		FAcUiNearbyObject Object;
		float East = 0.0f;
		float North = 0.0f;
		float Up = 0.0f;
		uint16 Instance = 0;
		int32 Misses = 0;
		bool bHasWorldOffset = false;
		bool bHasInstance = false;
	};

	void NoteModPoll() const;
	bool HasLiveBoundListener();
	bool IsModWanted(double Now);
	void IngestNativeObjects(TConstArrayView<FAcNativeNearbyObject> Native, float HeadingDegrees);
	void IngestSourceObjects(TConstArrayView<FSourceObject> Incoming);
	void Clear(bool bBroadcast);
	void ForgetSharedNative();
	void InvalidateFrameCache() const;
	void RefreshFrameCache() const;
	void ResolveLivePose(const FTrackedObject& Entry, FVector& OutRelative, float& OutDistance) const;
	bool ObserveWorldEdge(uint32 BridgeEpoch, int64 PlayerIid, bool bHaveTeleport, bool bTeleportActive,
		uint32 TeleportSeq, uint32 NativeTeleportSeq);
	static bool ResolvePoseInFrame(const struct AcBridgeFrame& Frame, uint32 ObjectId,
		const TMap<uint32, uint32>& IndexByIid, uint32 PlayerCellId, const FVector3f& PlayerOrigin,
		const FQuat4f& PlayerRotation, bool bHasInstance, uint16 Instance,
		const TMap<uint32, uint16>* ObjectInstances, FVector& OutRelative, float& OutDistance);
	static bool IsSameIdentity(const FTrackedObject& Existing, const FSourceObject& Incoming);
	static bool HasMetadataChanged(const FAcUiNearbyObject& Old, const FAcUiNearbyObject& New);

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;

	bool bInWorld = false;
	bool bInPortal = false;
	bool bLoaded = false;
	uint32 LastBridgeEpoch = 0;
	int64 LastPlayerIid = 0;
	TOptional<uint32> LastTeleportSeq;
	uint32 LastNativeTeleportSeq = 0;

	/** Shared native gather state consumed by both UAcUiNearby and UAcFindTargetDomain. */
	TArray<AcFindTarget::FNearbyObject> SharedNativeObjects;
	uint32 NativeSerial = 0;
	bool bHasSharedNative = false;
	double ConsumerGatherDueSeconds = -1.0;
	double NextModGatherSeconds = 0.0;
	mutable double ModPollLeaseUntilSeconds = -1.0;

	/** Live nearby objects keyed by Iid. */
	TMap<int64, FTrackedObject> TrackedObjects;

	/** Lazily populated per-frame index into the subsystem's current AcBridgeFrame for O(1) live pose lookup. */
	mutable uint64 CachedFrameIndex = MAX_uint64;
	mutable uint32 CachedPlayerCellId = 0;
	mutable FVector3f CachedPlayerOrigin = FVector3f::ZeroVector;
	mutable FQuat4f CachedPlayerRotation = FQuat4f::Identity;
	mutable TMap<uint32, uint32> FrameIndexByIid;
};
