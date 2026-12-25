#include "AcSeasonCollisionGuard.h"

#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcPhysicsDat.h"
#include "AcDatRoomSurface.h"
#include "AcNativeDatDirectory.h"
#include "AcPrimitiveDataSlots.h"
#include "Components/PrimitiveComponent.h"
#include "Containers/Map.h"
#include "Engine/StaticMesh.h"
#include "Misc/Paths.h"
#include "StaticMeshResources.h"

#include <filesystem>
#include <vector>

bool AcSeasonCollisionGuard::SetupCollides(const AcCore::FDatSetup& Setup,
	TFunctionRef<bool(uint32 GfxObjId)> GfxObjHasPhysics)
{
	if (!Setup.Cylinders.empty() || !Setup.Spheres.empty())
	{
		return true;
	}
	for (const uint32 Part : Setup.Parts)
	{
		if ((Part >> 24) != 1 || GfxObjHasPhysics(Part))
		{
			return true;
		}
	}
	return false;
}

bool AcSeasonCollisionGuard::GfxObjRecordHasPhysics(TConstArrayView<uint8> Record, uint32 GfxObjId)
{
	// The whole record must decode as GfxObjId before its flags are trusted: bit 0 says a physics polygon set and BSP
	// follow.
	AcCore::FDatGfxObj Decoded;
	if (!AcCore::DecodeDatGfxObj(Record.GetData(), Record.Num(), Decoded) || Decoded.Id != GfxObjId)
	{
		return true;
	}
	return (Decoded.Flags & 1) != 0;
}

static bool ReadGfxObjHasPhysics(const std::filesystem::path& Portal, uint32 GfxObjId)
{
	std::vector<uint8> Bytes;
	if (!AcDatRoom::ReadPortalRecord(Portal, GfxObjId, Bytes))
	{
		return true;
	}
	return AcSeasonCollisionGuard::GfxObjRecordHasPhysics(
		TConstArrayView<uint8>(Bytes.data(), Bytes.size()), GfxObjId);
}

static bool ReadModelCollides(const std::filesystem::path& Portal, uint32 ModelId)
{
	switch (ModelId >> 24)
	{
	case 1:
		return ReadGfxObjHasPhysics(Portal, ModelId);
	case 2:
	{
		std::vector<uint8> Bytes;
		AcCore::FDatSetup Setup;
		if (!AcDatRoom::ReadPortalRecord(Portal, ModelId, Bytes) ||
			!AcCore::DecodeDatSetup(Bytes.data(), Bytes.size(), Setup) || Setup.Id != ModelId)
		{
			return true;
		}
		return AcSeasonCollisionGuard::SetupCollides(Setup,
			[&Portal](uint32 GfxObjId) { return ReadGfxObjHasPhysics(Portal, GfxObjId); });
	}
	default:
		return true;
	}
}

bool AcSeasonCollisionGuard::ModelCollidesIn(const FString& DatDirectory, uint32 ModelId)
{
	if (DatDirectory.IsEmpty())
	{
		return true;
	}
	// Game thread only (the streamers). A server DAT overlay can patch a model, so the Portal overlay's generation,
	// which rises with every activation and applied record, keys the cache too.
	static FString CachedDirectory;
	static uint64 CachedGeneration = 0;
	static TMap<uint32, bool> Cached;
	const uint64 Generation = AcCore::GetDatOverlayGeneration(AcCore::EDatOverlayFile::Portal);
	if (DatDirectory != CachedDirectory || Generation != CachedGeneration)
	{
		CachedDirectory = DatDirectory;
		CachedGeneration = Generation;
		Cached.Reset();
	}
	if (const bool* Known = Cached.Find(ModelId))
	{
		return *Known;
	}
	const std::filesystem::path Portal(*(DatDirectory / TEXT("client_portal.dat")));
	const bool bCollides = ReadModelCollides(Portal, ModelId);
	Cached.Add(ModelId, bCollides);
	return bCollides;
}

bool AcSeasonCollisionGuard::ModelCollides(const UAcBridgeSubsystem* Subsystem, uint32 ModelId)
{
	return ModelCollidesIn(AcResolveSessionDatDirectory(Subsystem), ModelId);
}

void AcSeasonCollisionGuard::BindVanishPermission(UPrimitiveComponent& Component, bool bMayVanish)
{
	Component.SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::SeasonVanishAllowed, bMayVanish ? 1.0f : 0.0f);
}

bool AcSeasonCollisionGuard::BindVanishPermission(
	UPrimitiveComponent& Component, const UAcBridgeSubsystem* Subsystem, uint32 ModelId)
{
	const bool bMayVanish = MayVanish(ModelCollides(Subsystem, ModelId));
	BindVanishPermission(Component, bMayVanish);
	return bMayVanish;
}

bool AcSeasonCollisionGuard::IsVisibleReplacement(const UStaticMesh& Mesh)
{
	const FStaticMeshRenderData* RenderData = Mesh.GetRenderData();
	return RenderData && !RenderData->LODResources.IsEmpty() && RenderData->LODResources[0].GetNumTriangles() > 0 &&
		Mesh.GetBounds().SphereRadius > UE_KINDA_SMALL_NUMBER;
}
