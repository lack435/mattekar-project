#pragma once

#include "AcRuntimeMaterialBinding.h"
#include "Engine/StaticMesh.h"
#include "UObject/StrongObjectPtr.h"
#include <filesystem>

class UTexture2D;
struct FAcRuntimeStaticMeshData;

class FAcDatMesh
{
public:
	void Build(const UObject& Owner, const std::filesystem::path& Portal, const FAcRuntimeStaticMeshData& Geometry,
		uint32 RecordId);
	UStaticMesh* GetMesh() const { return Mesh.Get(); }
	bool FindSurface(int32 Slot, FAcRuntimeMaterialBindingData& OutBinding, UTexture2D*& OutTexture) const;

private:
	struct FSurface
	{
		FAcRuntimeMaterialBindingData Binding;
		UTexture2D* Texture = nullptr; // Held by the mesh material.
	};

	TStrongObjectPtr<UStaticMesh> Mesh;
	TArray<FSurface> Surfaces;
};
