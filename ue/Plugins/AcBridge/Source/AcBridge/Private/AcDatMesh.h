#pragma once

#include "AcRuntimeMaterialBinding.h"
#include "Engine/StaticMesh.h"
#include "UObject/StrongObjectPtr.h"
#include <filesystem>

class UTexture2D;
struct FAcDatSurfaceLook;
struct FAcRuntimeStaticMeshData;

class FAcDatMesh
{
public:
	void Build(const UObject& Owner, const std::filesystem::path& Portal, const FAcRuntimeStaticMeshData& Geometry,
		uint32 RecordId, const FAcDatSurfaceLook* Look = nullptr);
	UStaticMesh* GetMesh() const { return Mesh.Get(); }
	/** True once Build got geometry without one triangle. False when it never ran: the record was not there. */
	bool DrawsNothing() const { return bDrawsNothing; }
	bool FindSurface(int32 Slot, FAcRuntimeMaterialBindingData& OutBinding, UTexture2D*& OutTexture) const;

private:
	struct FSurface
	{
		FAcRuntimeMaterialBindingData Binding;
		UTexture2D* Texture = nullptr; // Held by the mesh material.
	};

	bool bDrawsNothing = false;
	TStrongObjectPtr<UStaticMesh> Mesh;
	TArray<FSurface> Surfaces;
};
