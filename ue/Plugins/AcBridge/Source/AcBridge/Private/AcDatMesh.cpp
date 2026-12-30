#include "AcDatMesh.h"

#include "AcBridgeLog.h"
#include "AcDatRoomSurface.h"
#include "AcRuntimeStaticMesh.h"
#include "AcRuntimeTexture.h"
#include "Materials/MaterialInstanceDynamic.h"

void FAcDatMesh::Build(const UObject& Owner, const std::filesystem::path& Portal,
	const FAcRuntimeStaticMeshData& Geometry, uint32 RecordId, const FAcDatSurfaceLook* Look)
{
	bDrawsNothing = Geometry.Sections.IsEmpty();
	if (bDrawsNothing)
	{
		return;
	}
	TArray<UMaterialInterface*> Materials;
	TArray<TStrongObjectPtr<UMaterialInstanceDynamic>> MaterialPins;
	FString Error;
	for (const FAcRuntimeStaticMeshSection& Section : Geometry.Sections)
	{
		FSurface& Surface = Surfaces.AddDefaulted_GetRef();
		FAcRuntimeTextureData Texture;
		if (!AcDatRoom::LoadSurface(Portal, Section.SurfaceId, Surface.Binding, Texture, Look))
		{
			UE_LOG(LogAcWorldStream, Verbose, TEXT("DAT mesh 0x%08X: unavailable surface 0x%08X"),
				RecordId, Section.SurfaceId);
			Surface.Binding = {};
			Surface.Binding.SurfaceId = Section.SurfaceId;
			Surface.Binding.SurfaceType = 1;
			Surface.Binding.ColorArgb = 0xFF808080;
		}
		FAcRuntimeMaterialInstance Instance;
		FAcRuntimeMaterialBinding::CreateTransient(Surface.Binding,
			Surface.Binding.TextureSourceId ? &Texture : nullptr, Instance, Error);
		Materials.Add(Instance.Material);
		MaterialPins.Emplace(Instance.Material);
		Surface.Texture = Instance.Material ? Instance.Texture : nullptr;
	}
	Mesh.Reset(FAcRuntimeStaticMesh::CreateTransient(&Owner, Geometry, Materials, Error, true));
	if (Mesh)
	{
		UE_LOG(LogAcWorldStream, Log, TEXT("DAT mesh 0x%08X: built %d triangles and %d surfaces"),
			RecordId, Geometry.Indices.Num() / 3, Surfaces.Num());
	}
	else
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("DAT mesh 0x%08X: %s"), RecordId, *Error);
	}
}

bool FAcDatMesh::FindSurface(int32 Slot, FAcRuntimeMaterialBindingData& OutBinding, UTexture2D*& OutTexture) const
{
	if (!Mesh || !Surfaces.IsValidIndex(Slot))
	{
		return false;
	}
	OutBinding = Surfaces[Slot].Binding;
	OutTexture = Surfaces[Slot].Texture;
	return OutBinding.TextureSourceId == 0 || OutTexture;
}
