#include "AcPortalAssetResolver.h"

#include "AcBridgeLog.h"
#include "AcRuntimeContentCacheDomain.h"
#include "MattekarRenditionSubsystem.h"
#include "Util/AcManifest.h" // AcUtil::AcManifestPath
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"

using AcUtil::AcAuthoredManifestPath;

static const TCHAR* const PortalBackdropMeshPath = TEXT("/Engine/BasicShapes/Sphere.Sphere");
static const TCHAR* const PortalShardMeshPath = TEXT("/Engine/BasicShapes/Cone.Cone");
static const TCHAR* const PortalSkyMasterPath =
	TEXT("/Game/Mattekar/RuntimeContent/Effects/PortalSpace/M_AcPortalNebulaCloud.M_AcPortalNebulaCloud");

namespace
{
	const TCHAR* PortalRenditionNames[AcPortalEffectsRenditionCount] =
	{
		TEXT("classic"), TEXT("restored"), TEXT("remastered")
	};

	uint32 ReadDid(const TSharedPtr<FJsonObject>& Root, const TCHAR* Field)
	{
		double Value = 0.0;
		return Root.IsValid() && Root->TryGetNumberField(Field, Value)
			&& Value > 0.0 && Value <= static_cast<double>(MAX_uint32)
			? static_cast<uint32>(Value) : 0u;
	}

	FAcPortalEffectsAssetDefinition ReadDefinition(const TSharedPtr<FJsonObject>& Root)
	{
		FAcPortalEffectsAssetDefinition Definition;
		if (!Root.IsValid())
		{
			return Definition;
		}
		Definition.SetupDid = ReadDid(Root, TEXT("setup_did"));
		Root->TryGetStringField(TEXT("tunnel_mesh"), Definition.TunnelMeshPath);
		Root->TryGetStringField(TEXT("backdrop_master"), Definition.BackdropMasterPath);
		Root->TryGetStringField(TEXT("composite_master"), Definition.CompositeMasterPath);
		Root->TryGetStringField(TEXT("warp_master"), Definition.WarpMasterPath);
		Root->TryGetStringField(TEXT("dissolve_master"), Definition.DissolveMasterPath);
		return Definition;
	}
}

int32 AcSelectPortalEffectsRendition(uint8 RequestedRendition, uint8 AvailableMask)
{
	if (RequestedRendition >= AcPortalEffectsRenditionCount)
	{
		return INDEX_NONE;
	}
	for (int32 Candidate = RequestedRendition; Candidate >= 0; --Candidate)
	{
		if ((AvailableMask & (1u << Candidate)) != 0)
		{
			return Candidate;
		}
	}
	return INDEX_NONE;
}

bool FAcPortalEffectsAssetDefinition::IsComplete() const
{
	const bool bHasSetup = SetupDid != 0;
	const bool bHasAuthoredMesh = !TunnelMeshPath.IsEmpty();
	return bHasSetup != bHasAuthoredMesh &&
		!BackdropMasterPath.IsEmpty() &&
		!CompositeMasterPath.IsEmpty() &&
		!WarpMasterPath.IsEmpty() &&
		!DissolveMasterPath.IsEmpty();
}

// Portal-space transition (ADR 0012 P2): Classic DAT Setup plus optional Effects renditions.
void UAcPortalAssetResolver::Load(
	UAcRuntimeContentCacheDomain* InRuntimeCache, bool bInRuntimeReady,
	const UMattekarRenditionSubsystem* RenditionSubsystem)
{
	RuntimeCache = InRuntimeCache;
	bRuntimeReady = bInRuntimeReady;
	bRemasteredProviderAvailable = false;
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *AcAuthoredManifestPath(TEXT("portalspace_assets.json"))))
	{
		return; // not imported -> UAcTeleportGate keeps its plain black fade
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> R = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(R, Root) || !Root.IsValid())
	{
		return;
	}
	FString Schema;
	if (Root->TryGetStringField(TEXT("schema"), Schema) &&
		Schema != TEXT("mattekar.effects.portal-space-assets.v2"))
	{
		UE_LOG(LogAcAssets, Error, TEXT("portal-space: unsupported asset manifest schema '%s'"), *Schema);
		return;
	}

	// The top-level row is the accepted Classic contract and remains readable by older tools.
	Definitions[0] = ReadDefinition(Root);
	const TSharedPtr<FJsonObject>* Renditions = nullptr;
	if (Root->TryGetObjectField(TEXT("renditions"), Renditions) &&
		Renditions != nullptr && Renditions->IsValid())
	{
		for (int32 Index = 1; Index < AcPortalEffectsRenditionCount; ++Index)
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			if ((*Renditions)->TryGetObjectField(PortalRenditionNames[Index], Row) &&
				Row != nullptr && Row->IsValid())
			{
				const FAcPortalEffectsAssetDefinition Candidate = ReadDefinition(*Row);
				if (!Candidate.IsComplete())
				{
					UE_LOG(LogAcAssets, Warning,
						TEXT("portal-space: ignoring incomplete %s Effects asset row"),
						PortalRenditionNames[Index]);
					continue;
				}
				Definitions[Index] = Candidate;
			}
		}
	}
	if (!Definitions[0].IsComplete())
	{
		UE_LOG(LogAcAssets, Error, TEXT("portal-space: Classic Effects asset row is incomplete"));
		return;
	}
	const FAcPortalEffectsAssetDefinition& Remastered = Definitions[2];
	if (RenditionSubsystem && Remastered.IsComplete())
	{
		const TArray<FString> Paths = {Remastered.TunnelMeshPath, Remastered.BackdropMasterPath,
			Remastered.CompositeMasterPath, Remastered.WarpMasterPath, Remastered.DissolveMasterPath};
		bRemasteredProviderAvailable = RenditionSubsystem->HasPortalSpaceProvider(Paths);
	}
}

uint8 UAcPortalAssetResolver::GetPublishedRendition(uint8 RequestedRendition) const
{
	// Only Remastered has a published portal provider; a future Restored provider
	// must add its own admission here. The preview override remains tier-generic.
	return RequestedRendition == 2 && bRemasteredProviderAvailable ? 2 : 0;
}

bool UAcPortalAssetResolver::ActivateDefinition(int32 RenditionIndex)
{
	if (RenditionIndex < 0 || RenditionIndex >= AcPortalEffectsRenditionCount ||
		!Definitions[RenditionIndex].IsComplete())
	{
		return false;
	}
	// The up-front async request normally made the row resident; a switch before it finishes loads it here, as before.
	if (!ResolveRendition(RenditionIndex, true))
	{
		UE_LOG(LogAcAssets, Warning,
			TEXT("portal-space: %s Effects assets are not resident; trying lower rendition"),
			PortalRenditionNames[RenditionIndex]);
		return false;
	}

	const FAcPortalEffectsResidentAssets& Assets = Resident[RenditionIndex];
	ActiveRenditionIndex = RenditionIndex;
	ActiveSetupDid = Definitions[RenditionIndex].SetupDid;
	PortalTunnelMesh = Assets.TunnelMesh;
	PortalBackdropMaster = Assets.BackdropMaster;
	PortalCompositeMaster = Assets.CompositeMaster;
	PortalWarpMaster = Assets.WarpMaster;
	PortalDissolveMaster = Assets.DissolveMaster;
	return true;
}

template <typename AssetType>
static void ResolvePortalAsset(TObjectPtr<AssetType>& Slot, const FString& Path, bool bLoad)
{
	if (Slot || Path.IsEmpty())
	{
		return;
	}
	Slot = bLoad ? LoadObject<AssetType>(nullptr, *Path) : Cast<AssetType>(FSoftObjectPath(Path).ResolveObject());
}

bool UAcPortalAssetResolver::ResolveRendition(int32 RenditionIndex, bool bLoad)
{
	const FAcPortalEffectsAssetDefinition& Definition = Definitions[RenditionIndex];
	FAcPortalEffectsResidentAssets& Assets = Resident[RenditionIndex];
	ResolvePortalAsset(Assets.TunnelMesh, Definition.TunnelMeshPath, bLoad);
	ResolvePortalAsset(Assets.BackdropMaster, Definition.BackdropMasterPath, bLoad);
	ResolvePortalAsset(Assets.CompositeMaster, Definition.CompositeMasterPath, bLoad);
	ResolvePortalAsset(Assets.WarpMaster, Definition.WarpMasterPath, bLoad);
	ResolvePortalAsset(Assets.DissolveMaster, Definition.DissolveMasterPath, bLoad);
	return (Definition.TunnelMeshPath.IsEmpty() || Assets.TunnelMesh) && Assets.BackdropMaster &&
		Assets.CompositeMaster && Assets.WarpMaster && Assets.DissolveMaster;
}

bool UAcPortalAssetResolver::SelectRendition(uint8 RequestedRendition)
{
	uint8 AvailableMask = 0;
	for (int32 Index = 0; Index < AcPortalEffectsRenditionCount; ++Index)
	{
		if (Definitions[Index].IsComplete())
		{
			AvailableMask |= 1u << Index;
		}
	}
	const double StartSeconds = FPlatformTime::Seconds();
	int32 Candidate = AcSelectPortalEffectsRendition(RequestedRendition, AvailableMask);
	while (Candidate != INDEX_NONE)
	{
		if (ActivateDefinition(Candidate))
		{
			// The time is the game-thread cost of the switch: near zero unless a row had to load synchronously.
			UE_LOG(LogAcAssets, Log,
				TEXT("portal-space: Effects requested=%s selected=%s source=%s in %.1f ms"),
				PortalRenditionNames[RequestedRendition], PortalRenditionNames[Candidate],
				ActiveSetupDid != 0 ? TEXT("DAT setup") : TEXT("authored mesh"),
				(FPlatformTime::Seconds() - StartSeconds) * 1000.0);
			return true;
		}
		AvailableMask &= ~(1u << Candidate);
		Candidate = AcSelectPortalEffectsRendition(RequestedRendition, AvailableMask);
	}
	ActiveRenditionIndex = INDEX_NONE;
	ActiveSetupDid = 0;
	PortalTunnelMesh = nullptr;
	PortalBackdropMaster = nullptr;
	PortalCompositeMaster = nullptr;
	PortalWarpMaster = nullptr;
	PortalDissolveMaster = nullptr;
	return false;
}

UStaticMesh* UAcPortalAssetResolver::PrepareDatTunnel(uint32 SetupDid)
{
	if (!SetupDid || !bRuntimeReady || !RuntimeCache)
	{
		return nullptr;
	}
	if (const TObjectPtr<UStaticMesh>* Mesh = DatTunnelMeshes.Find(SetupDid))
	{
		return Mesh->Get();
	}
	if (UStaticMesh* Mesh = RuntimeCache->AcquireBoundStaticMesh(SetupDid))
	{
		DatTunnelMeshes.Add(SetupDid, Mesh);
		UE_LOG(LogAcAssets, Log, TEXT("portal-space: DAT setup/native surface closure resident and pinned setup=0x%08X"), SetupDid);
		return Mesh;
	}
	RuntimeCache->RequestBoundStaticMesh(SetupDid);
	return nullptr;
}

void UAcPortalAssetResolver::Prepare(uint8 RequestedRendition)
{
	if (RequestedRendition >= AcPortalEffectsRenditionCount)
	{
		RequestedRendition = 0;
	}
	PrepareCompanions();
	// Original View can select Classic while a Remastered capture is on screen.
	const uint32 ClassicSetupDid = Definitions[0].SetupDid;
	UStaticMesh* ClassicTunnel = PrepareDatTunnel(ClassicSetupDid);
	// Asset load failures are stable until the request/content changes. Do not retry them every tick.
	if (LastRequestedRenditionIndex != RequestedRendition)
	{
		LastRequestedRenditionIndex = RequestedRendition;
		SelectRendition(RequestedRendition);
	}
	if (ActiveSetupDid && !PortalTunnelMesh)
	{
		PortalTunnelMesh = ActiveSetupDid == ClassicSetupDid ? ClassicTunnel : PrepareDatTunnel(ActiveSetupDid);
	}
}

void UAcPortalAssetResolver::Reset()
{
	if (RuntimeCache != nullptr)
	{
		for (const TPair<uint32, TObjectPtr<UStaticMesh>>& Entry : DatTunnelMeshes)
		{
			RuntimeCache->ReleaseBoundStaticMesh(Entry.Key);
		}
	}
	DatTunnelMeshes.Reset();
	for (FAcPortalEffectsAssetDefinition& Definition : Definitions) { Definition = {}; }
	for (FAcPortalEffectsResidentAssets& Assets : Resident) { Assets = {}; }
	PortalTunnelMesh = nullptr;
	PortalBackdropMaster = nullptr;
	PortalCompositeMaster = nullptr;
	PortalWarpMaster = nullptr;
	PortalDissolveMaster = nullptr;
	BackdropMesh = nullptr;
	ShardMesh = nullptr;
	SkyMaster = nullptr;
	CompanionLoad.Reset();
	bCompanionsRequested = false;
	ActiveRenditionIndex = INDEX_NONE;
	LastRequestedRenditionIndex = INDEX_NONE;
	ActiveSetupDid = 0;
	RuntimeCache = nullptr;
	bRuntimeReady = false;
	bRemasteredProviderAvailable = false;
}

UStaticMesh* UAcPortalAssetResolver::GetTunnelMesh(
	uint8 RequestedRendition, bool& bOutUsingAuthored)
{
	Prepare(RequestedRendition);
	bOutUsingAuthored = IsUsingAuthoredTunnel();
	return PortalTunnelMesh;
}

UMaterialInstanceDynamic* UAcPortalAssetResolver::MakeBackdropMID(UObject* Outer)
{
	if (PortalBackdropMaster == nullptr)
	{
		return nullptr;
	}
	return UMaterialInstanceDynamic::Create(PortalBackdropMaster, Outer);
}

UMaterialInstanceDynamic* UAcPortalAssetResolver::MakeDissolveMID(UObject* Outer)
{
	if (PortalDissolveMaster == nullptr)
	{
		return nullptr;
	}
	return UMaterialInstanceDynamic::Create(PortalDissolveMaster, Outer);
}

UMaterialInstanceDynamic* UAcPortalAssetResolver::MakeCompositeMID(UObject* Outer)
{
	if (PortalCompositeMaster == nullptr)
	{
		return nullptr;
	}
	return UMaterialInstanceDynamic::Create(PortalCompositeMaster, Outer);
}

UMaterialInstanceDynamic* UAcPortalAssetResolver::MakeWarpMID(UObject* Outer)
{
	if (PortalWarpMaster == nullptr)
	{
		return nullptr;
	}
	return UMaterialInstanceDynamic::Create(PortalWarpMaster, Outer);
}

void UAcPortalAssetResolver::PrepareCompanions()
{
	if (!bCompanionsRequested)
	{
		if (!UAssetManager::IsInitialized())
		{
			return; // asked again next tick; a spawn before then loads synchronously
		}
		bCompanionsRequested = true;
		TArray<FSoftObjectPath> Paths = {FSoftObjectPath(PortalBackdropMeshPath), FSoftObjectPath(PortalShardMeshPath)};
		// Only the Remastered provider ships the sky; Classic-only content never asks for it.
		if (bRemasteredProviderAvailable)
		{
			Paths.Add(FSoftObjectPath(PortalSkyMasterPath));
		}
		// Every complete rendition row too: Original View's entry selects Classic in the frame it shows (#7157).
		for (const FAcPortalEffectsAssetDefinition& Definition : Definitions)
		{
			if (!Definition.IsComplete())
			{
				continue;
			}
			for (const FString* Path : {&Definition.TunnelMeshPath, &Definition.BackdropMasterPath,
				&Definition.CompositeMasterPath, &Definition.WarpMasterPath, &Definition.DissolveMasterPath})
			{
				if (!Path->IsEmpty())
				{
					Paths.Add(FSoftObjectPath(*Path));
				}
			}
		}
		CompanionLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(MoveTemp(Paths));
		return;
	}
	if (CompanionLoad.IsValid() && CompanionLoad->HasLoadCompleted())
	{
		ResolveCompanions();
		CompanionLoad.Reset(); // the UPROPERTYs keep the assets alive from here
	}
}

void UAcPortalAssetResolver::ResolveCompanions()
{
	if (BackdropMesh == nullptr)
	{
		BackdropMesh = Cast<UStaticMesh>(FSoftObjectPath(PortalBackdropMeshPath).ResolveObject());
	}
	if (ShardMesh == nullptr)
	{
		ShardMesh = Cast<UStaticMesh>(FSoftObjectPath(PortalShardMeshPath).ResolveObject());
	}
	if (SkyMaster == nullptr)
	{
		SkyMaster = Cast<UMaterialInterface>(FSoftObjectPath(PortalSkyMasterPath).ResolveObject());
	}
	for (int32 Index = 0; Index < AcPortalEffectsRenditionCount; ++Index)
	{
		if (Definitions[Index].IsComplete())
		{
			ResolveRendition(Index, false);
		}
	}
}

UStaticMesh* UAcPortalAssetResolver::GetBackdropMesh()
{
	if (BackdropMesh == nullptr)
	{
		BackdropMesh = LoadObject<UStaticMesh>(nullptr, PortalBackdropMeshPath);
	}
	return BackdropMesh;
}

UStaticMesh* UAcPortalAssetResolver::GetShardMesh()
{
	if (ShardMesh == nullptr)
	{
		ShardMesh = LoadObject<UStaticMesh>(nullptr, PortalShardMeshPath);
	}
	return ShardMesh;
}

UMaterialInstanceDynamic* UAcPortalAssetResolver::MakeSkyMID(UObject* Outer)
{
	if (SkyMaster == nullptr)
	{
		SkyMaster = LoadObject<UMaterialInterface>(nullptr, PortalSkyMasterPath);
	}
	return SkyMaster != nullptr ? UMaterialInstanceDynamic::Create(SkyMaster, Outer) : nullptr;
}
