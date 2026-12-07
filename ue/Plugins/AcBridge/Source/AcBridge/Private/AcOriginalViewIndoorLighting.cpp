#include "AcOriginalViewIndoorLighting.h"

#include "AcOriginalViewIndoor.h"
#include "AcPresentationFrame.h"
#include "AcWorldStreamer.h"
#include "Util/AcFrameMath.h"

AcOriginalView::FLocalLight AcOriginalView::PlaceLocalLight(const FAcLight& Light,
	const FTransform& Transform, const FVector& Camera)
{
	const FVector Offset(Light.AcOffset.X, -Light.AcOffset.Y, Light.AcOffset.Z);
	const FVector AcDirection = Light.AcOrientation.GetAxisY();
	const FVector Direction(AcDirection.X, -AcDirection.Y, AcDirection.Z);
	FLocalLight Placed;
	Placed.Type = Light.Type;
	Placed.Position = FVector3f(Transform.TransformPosition(Offset * AcUtil::AcToUe) - Camera);
	Placed.Direction = FVector3f(Transform.TransformVectorNoScale(Direction).GetSafeNormal());
	Placed.Color = FVector3f(Light.Color.R, Light.Color.G, Light.Color.B);
	Placed.Intensity = Light.Intensity;
	Placed.Falloff = Light.FalloffM;
	Placed.Cone = Light.ConeAngleRad;
	return Placed;
}

TArray<uint32> AcOriginalView::OriginalViewLightCells(const UAcWorldStreamer& Streamer, const FRoomViews& Views)
{
	TArray<uint32> Cells;
	for (const AcOriginalView::FVisibleRoom& Room : Views.Rooms)
	{
		Cells.AddUnique(Room.CellId);
	}
	if (const FAcEnvCell* ViewCell = Streamer.FindEnvCellData(Views.ViewerCell))
	{
		for (const int32 Candidate : ViewCell->Visible)
		{
			Cells.AddUnique((Views.ViewerCell & 0xffff0000u) | static_cast<uint16>(Candidate));
		}
	}
	return Cells;
}

void AcOriginalView::GatherOriginalViewStaticLights(const UAcWorldStreamer& Streamer, const UAcAssetLibrary& Assets,
	TConstArrayView<uint32> Cells, const FIntVector& Origin, const FVector& Camera,
	TArray<AcOriginalView::FLocalLight>& OutLights)
{
	for (const uint32 CellId : Cells)
	{
		if (const FAcEnvCell* Data = Streamer.FindEnvCellData(CellId))
		{
			for (const FAcScenePlacement& Placement : Data->Statics)
			{
				if (const TArray<FAcLight>* Lights = Assets.SetupLightDefs.Find(Placement.ModelId))
				{
					const FTransform Transform = AcUtil::PlacementWorldTransform(CellId >> 16, Placement, Origin);
					for (const FAcLight& Light : *Lights)
					{
						OutLights.Add(AcOriginalView::PlaceLocalLight(Light, Transform, Camera));
					}
				}
			}
		}
	}
}

TArray<AcOriginalView::FLocalLight> AcOriginalView::CollectOriginalViewDeviceLights(const UAcAssetLibrary& Assets,
	const FAcCoherentPresentationFrameV1& Presentation, TConstArrayView<uint32> Cells,
	const FIntVector& Origin, const FVector& Camera)
{
	TArray<AcOriginalView::FLocalLight> DeviceLights;
	AcOriginalView::FLocalLight& Viewer = DeviceLights.AddDefaulted_GetRef();
	Viewer.Position = Presentation.bHavePlayerPose
		? FVector3f(Presentation.PlayerUeLocation - Camera + FVector(0.0, 0.0, 200.0)) : FVector3f::ZeroVector;
	Viewer.Intensity = 2.25f;
	Viewer.Falloff = 10.0f;
	for (const FAcAnimatedObjectPresentationFrameV1& Presented : Presentation.Objects)
	{
		const AcObject& Object = Presented.Object;
		if ((Object.flags & AC_OBJ_LIGHTS_ACTIVE) == 0 || !Cells.Contains(Object.cell_id))
		{
			continue;
		}
		if (const TArray<FAcLight>* Definitions = Assets.SetupLightDefs.Find(Object.setup_id))
		{
			const FVector Position(Object.origin.x, Object.origin.y, Object.origin.z);
			const FQuat Rotation(Object.rotation.x, Object.rotation.y, Object.rotation.z, Object.rotation.w);
			const FTransform Transform = AcUtil::PlacementWorldTransform(Object.cell_id >> 16,
				FAcScenePlacement{0, Object.setup_id, Position, Rotation, Object.scale}, Origin);
			for (const FAcLight& Light : *Definitions)
			{
				DeviceLights.Add(AcOriginalView::PlaceLocalLight(Light, Transform, Camera));
			}
		}
	}
	return DeviceLights;
}

static float AcOriginalViewShellPoint(float Distance, float Cosine, float Falloff, float Intensity)
{
	const float Range = Falloff * 1.3f;
	if (!(Distance > UE_SMALL_NUMBER && Distance < Range))
	{
		return 0.0f;
	}
	const float Wrap = FMath::Max(0.0f, (Cosine + 0.5f) / 1.5f);
	const float Attenuation = Wrap / FMath::Max(1.0f, Distance * Distance);
	return FMath::Min(Intensity * (1.0f - Distance / Range) * Attenuation, 1.0f);
}

static float AcOriginalViewDeviceLight(const AcOriginalView::FLocalLight& Light, const AcOriginalView::FVertex& Vertex)
{
	if (Light.Type == EAcSetupLightType::Directional)
	{
		return FMath::Max(0.0f, FVector3f::DotProduct(Vertex.Normal, -Light.Direction)) * Light.Intensity;
	}
	const FVector3f Offset = (Light.Position - Vertex.CameraRelativePosition) / AcUtil::AcToUe;
	const float Distance = Offset.Size();
	if (!(Distance > UE_SMALL_NUMBER && Distance <= Light.Falloff * 1.5f))
	{
		return 0.0f;
	}
	const FVector3f Direction = Offset / Distance;
	const float Cosine = FMath::Max(0.0f, FVector3f::DotProduct(Vertex.Normal, Direction));
	const bool bOutsideCone = Light.Type == EAcSetupLightType::Spot &&
		FVector3f::DotProduct(-Direction, Light.Direction) < FMath::Cos(Light.Cone * 0.5f);
	return bOutsideCone ? 0.0f : Light.Intensity * Cosine / Distance;
}

FVector3f AcOriginalView::LightIndoorVertex(const FVertex& Vertex, const FDraw& Draw, const FVector3f& Ambient,
	TConstArrayView<FLocalLight> DeviceLights, TConstArrayView<FLocalLight> ShellStaticLights)
{
	FVector3f Diffuse = Ambient + FVector3f(Draw.Emissive);
	for (const FLocalLight& Light : DeviceLights)
	{
		Diffuse += Light.Color * AcOriginalViewDeviceLight(Light, Vertex) * Draw.Diffuse;
	}
	FVector3f StaticEmissive(FVector3f::ZeroVector);
	for (const FLocalLight& Light : ShellStaticLights)
	{
		if (Light.Type == EAcSetupLightType::Point)
		{
			const FVector3f Offset = (Light.Position - Vertex.CameraRelativePosition) / AcUtil::AcToUe;
			const float Distance = Offset.Size();
			const float Cosine = FVector3f::DotProduct(Vertex.Normal, Offset.GetSafeNormal());
			StaticEmissive += Light.Color * AcOriginalViewShellPoint(Distance, Cosine, Light.Falloff, Light.Intensity);
		}
	}
	return Diffuse + StaticEmissive.BoundToCube(1.0f);
}
