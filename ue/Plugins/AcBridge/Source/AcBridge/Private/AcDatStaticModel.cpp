#include "AcDatStaticModel.h"

#include "AcCore/AcPhysicsDat.h"
#include "AcDatRoomGeometry.h"
#include "AcDatRoomSurface.h"
#include "AcRuntimeStaticMesh.h"
#include "Util/AcFrameMath.h"

static bool AppendGfxPart(const std::filesystem::path& Portal, uint32 GfxId, const FTransform& Transform,
	FAcRuntimeStaticMeshData& OutMesh, AcDatMeshGeometry::FSections& OutSections)
{
	std::vector<uint8> Bytes;
	AcCore::FDatGfxObjDrawing GfxObj;
	AcCore::FDatGfxObjSurfaceData Surfaces;
	if (AcDatRoom::ReadPortalRecord(Portal, GfxId, Bytes) &&
		AcCore::DecodeDatGfxObjDrawing(Bytes.data(), Bytes.size(), GfxObj, &Surfaces) && GfxObj.Id == GfxId)
	{
		AcDatMeshGeometry::AppendGfxObj(GfxObj, Surfaces, Transform, OutMesh, OutSections);
		return true;
	}
	return false;
}

static bool ReadPartTransform(const AcCore::FDatSetup& Setup, const std::vector<AcCore::FDatFrame>* Frames,
	size_t Index, FTransform& Out)
{
	const AcCore::FDatFrame Frame = Frames && Index < Frames->size() ?
		(*Frames)[Index] : AcCore::FDatFrame{{}, 1.0f, 0.0f, 0.0f, 0.0f};
	const AcCore::FDatVector Scale = Index < Setup.PartScales.size() ?
		Setup.PartScales[Index] : AcCore::FDatVector{1.0f, 1.0f, 1.0f};
	const FVector Position = FVector(Frame.Origin.X, -Frame.Origin.Y, Frame.Origin.Z) * AcUtil::AcToUe;
	const FVector PartScale(Scale.X, Scale.Y, Scale.Z);
	const FQuat Rotation(Frame.X, -Frame.Y, Frame.Z, -Frame.W);
	if (Position.ContainsNaN() || PartScale.ContainsNaN() || Rotation.ContainsNaN() ||
		PartScale.GetAbsMin() <= UE_SMALL_NUMBER || Rotation.SizeSquared() <= UE_SMALL_NUMBER)
	{
		return false;
	}
	Out = FTransform(Rotation.GetNormalized(), Position, PartScale);
	return true;
}

static bool ReadGeometryInternal(const std::filesystem::path& Portal, uint32 ModelId, uint32 PlacementId,
	TConstArrayView<uint32> PartSwaps, bool* bOutSwapped, FAcRuntimeStaticMeshData& OutMesh)
{
	OutMesh = {};
	AcDatMeshGeometry::FSections Sections;
	if ((ModelId >> 24) == 1 && !bOutSwapped)
	{
		AppendGfxPart(Portal, ModelId, FTransform::Identity, OutMesh, Sections);
	}
	else if ((ModelId >> 24) == 2)
	{
		std::vector<uint8> Bytes;
		AcCore::FDatSetup Setup;
		if (!AcDatRoom::ReadPortalRecord(Portal, ModelId, Bytes) ||
			!AcCore::DecodeDatSetup(Bytes.data(), Bytes.size(), Setup) || Setup.Id != ModelId)
		{
			return false;
		}
		if (bOutSwapped)
		{
			*bOutSwapped = false;
			for (int32 Index = 0; Index < PartSwaps.Num() && static_cast<size_t>(Index) < Setup.Parts.size(); ++Index)
			{
				const uint32 GfxId = PartSwaps[Index];
				if ((GfxId >> 24) == 1 && Setup.Parts[Index] != GfxId)
				{
					Setup.Parts[Index] = GfxId;
					*bOutSwapped = true;
				}
			}
			if (!*bOutSwapped)
			{
				return false;
			}
		}
		auto Placement = Setup.Placements.find(PlacementId);
		if (Placement == Setup.Placements.end())
		{
			Placement = Setup.Placements.find(0);
		}
		const std::vector<AcCore::FDatFrame>* Frames =
			Placement == Setup.Placements.end() ? nullptr : &Placement->second;
		for (size_t Index = 0; Index < Setup.Parts.size(); ++Index)
		{
			FTransform Part = FTransform::Identity;
			if ((Setup.Parts[Index] >> 24) == 1 && ReadPartTransform(Setup, Frames, Index, Part))
			{
				if (!AppendGfxPart(Portal, Setup.Parts[Index], Part, OutMesh, Sections) && bOutSwapped)
				{
					return false;
				}
			}
		}
	}
	AcDatMeshGeometry::FinishSections(Sections, OutMesh);
	return !OutMesh.Indices.IsEmpty();
}

bool AcDatStaticModel::ReadGeometry(const std::filesystem::path& Portal, uint32 ModelId,
	FAcRuntimeStaticMeshData& OutMesh)
{
	return ReadGeometryInternal(Portal, ModelId, 0, {}, nullptr, OutMesh);
}

bool AcDatStaticModel::ReadSwappedGeometry(const std::filesystem::path& Portal, uint32 SetupId, uint32 PlacementId,
	TConstArrayView<uint32> PartSwaps, bool& bOutSwapped, FAcRuntimeStaticMeshData& OutMesh)
{
	bOutSwapped = !PartSwaps.IsEmpty();
	return ReadGeometryInternal(Portal, SetupId, PlacementId, PartSwaps, &bOutSwapped, OutMesh);
}
