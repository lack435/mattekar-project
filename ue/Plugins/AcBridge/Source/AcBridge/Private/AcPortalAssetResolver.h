#pragma once

#include "Containers/Map.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "AcPortalAssetResolver.generated.h"

class UStaticMesh;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UAcRuntimeContentCacheDomain;
class UMattekarRenditionSubsystem;

inline constexpr uint8 AcPortalEffectsRenditionCount = 3;

/** Select the highest complete portal asset row at or below the requested Effects rendition. */
int32 AcSelectPortalEffectsRendition(uint8 RequestedRendition, uint8 AvailableMask);

struct FAcPortalEffectsAssetDefinition
{
	uint32 SetupDid = 0;
	FString TunnelMeshPath;
	FString BackdropMasterPath;
	FString CompositeMasterPath;
	FString WarpMasterPath;
	FString DissolveMasterPath;

	bool IsComplete() const;
};

/** One rendition row's loaded objects, kept referenced once loaded so a later switch back finds them resident. */
USTRUCT()
struct FAcPortalEffectsResidentAssets
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> TunnelMesh = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> BackdropMaster = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> CompositeMaster = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> WarpMaster = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> DissolveMaster = nullptr;
};

// Portal-space transition asset service (ADR 0012 P2). Classic uses the DAT mesh and native surface
// closure from the accepted cookless Local set. Optional complete Restored/Remastered rows may instead
// name an authored tunnel plus their own compositor/effect masters. Missing rows fall downward; missing
// Classic Local content or authored masters leaves the gate's existing plain black fallback.
UCLASS()
class UAcPortalAssetResolver : public UObject
{
	GENERATED_BODY()

public:
	// Load the source DIDs + authored material paths and bind the configured runtime cache.
	void Load(UAcRuntimeContentCacheDomain* InRuntimeCache, bool bInRuntimeReady,
		const UMattekarRenditionSubsystem* RenditionSubsystem);
	uint8 GetPublishedRendition(uint8 RequestedRendition) const;
	// Select and prewarm the requested Effects rendition. Safe to call every AssetLibrary tick.
	void Prepare(uint8 RequestedRendition);
	// Release the session pin before the shared runtime cache is torn down.
	void Reset();

	// The selected tunnel mesh, or null while unavailable/pending.
	UStaticMesh* GetTunnelMesh(uint8 RequestedRendition, bool& bOutUsingAuthored);
	bool IsUsingAuthoredTunnel() const { return ActiveRenditionIndex != INDEX_NONE && ActiveSetupDid == 0; }

	// A fresh MID off M_AcPortalBackdrop (unlit opaque black), or null.
	UMaterialInstanceDynamic* MakeBackdropMID(UObject* Outer);
	// A fresh MID off M_AcPortalDissolve (purple emissive particle dissolve), or null.
	UMaterialInstanceDynamic* MakeDissolveMID(UObject* Outer);
	// A fresh MID off M_AcPortalComposite (Slate UI compositor for PortalRT), or null.
	UMaterialInstanceDynamic* MakeCompositeMID(UObject* Outer);
	// A fresh MID off M_AcPortalWarp (world post-process radial warp), or null.
	UMaterialInstanceDynamic* MakeWarpMID(UObject* Outer);

	// The rig's fixed companions: the backdrop sphere, the Classic dissolve shard and the
	// Remastered sky master. Prepare requests them asynchronously and keeps them resident, because
	// loading one at portal spawn flushes every in-flight async package in the first hold frame
	// (#1864). A spawn that beats the request loads the asset synchronously, as before.
	UStaticMesh* GetBackdropMesh();
	UStaticMesh* GetShardMesh();
	// A fresh MID off the Remastered exterior-sky master, or null when it is absent.
	UMaterialInstanceDynamic* MakeSkyMID(UObject* Outer);

private:
	bool SelectRendition(uint8 RequestedRendition);
	bool ActivateDefinition(int32 RenditionIndex);
	// Fill the row's resident objects: from memory only, or loading what is missing (bLoad).
	bool ResolveRendition(int32 RenditionIndex, bool bLoad);
	UStaticMesh* PrepareDatTunnel(uint32 SetupDid);
	void PrepareCompanions();
	void ResolveCompanions();

	friend class FAcPortalRenditionResidentTest;

	FAcPortalEffectsAssetDefinition Definitions[AcPortalEffectsRenditionCount];
	// Original View selects Classic and Remastered selects its own row, so a G press switches rows (#7157): every
	// complete row is loaded asynchronously up front and held here, so a switch swaps pointers instead of loading.
	UPROPERTY(Transient)
	FAcPortalEffectsResidentAssets Resident[AcPortalEffectsRenditionCount];
	int32 ActiveRenditionIndex = INDEX_NONE;
	int32 LastRequestedRenditionIndex = INDEX_NONE;
	uint32 ActiveSetupDid = 0;
	UPROPERTY(Transient)
	TObjectPtr<UAcRuntimeContentCacheDomain> RuntimeCache;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> PortalTunnelMesh;
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<UStaticMesh>> DatTunnelMeshes;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> PortalBackdropMaster;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> PortalCompositeMaster;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> PortalWarpMaster;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> PortalDissolveMaster;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> BackdropMesh = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> ShardMesh = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> SkyMaster = nullptr;
	TSharedPtr<struct FStreamableHandle> CompanionLoad;
	bool bCompanionsRequested = false;
	bool bRuntimeReady = false;
	bool bRemasteredProviderAvailable = false;
};
