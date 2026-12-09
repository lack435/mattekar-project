#include "AcDatStaticModel.h"

#include "AcCore/AcPhysicsDat.h"
#include "AcDatRoomGeometry.h"
#include "AcDatRoomSurface.h"
#include "AcRuntimeStaticMesh.h"
#include "Util/AcFrameMath.h"

static void AppendGfxPart(const std::filesystem::path& Portal, uint32 GfxId, const FTransform& Transform,
	FAcRuntimeStaticMeshData& OutMesh, AcDatMeshGeometry::FSections& OutSections)
{
	std::vector<uint8> Bytes;
	AcCore::FDatGfxObjDrawing GfxObj;
	AcCore::FDatGfxObjSurfaceData Surfaces;
	if (AcDatRoom::ReadPortalRecord(Portal, GfxId, Bytes) &&
		AcCore::DecodeDatGfxObjDrawing(Bytes.data(), Bytes.size(), GfxObj, &Surfaces) && GfxObj.Id == GfxId)
	{
		AcDatMeshGeometry::AppendGfxObj(GfxObj, Surfaces, Transform, OutMesh, OutSections);
	}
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

bool AcDatStaticModel::ReadGeometry(const std::filesystem::path& Portal, uint32 ModelId,
	FAcRuntimeStaticMeshData& OutMesh)
{
	OutMesh = {};
	AcDatMeshGeometry::FSections Sections;
	if ((ModelId >> 24) == 1)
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
		// Outdoor statics use the Setup's default placement frame (or identity for an unposed part).
		const auto Placement = Setup.Placements.find(0);
		const std::vector<AcCore::FDatFrame>* Frames =
			Placement == Setup.Placements.end() ? nullptr : &Placement->second;
		for (size_t Index = 0; Index < Setup.Parts.size(); ++Index)
		{
			FTransform Part = FTransform::Identity;
			if ((Setup.Parts[Index] >> 24) == 1 && ReadPartTransform(Setup, Frames, Index, Part))
			{
				AppendGfxPart(Portal, Setup.Parts[Index], Part, OutMesh, Sections);
			}
		}
	}
	AcDatMeshGeometry::FinishSections(Sections, OutMesh);
	return !OutMesh.Indices.IsEmpty();
}
