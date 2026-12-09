#pragma once

#include "CoreTypes.h"
#include <filesystem>

struct FAcRuntimeStaticMeshData;

namespace AcDatStaticModel
{
	bool ReadGeometry(const std::filesystem::path& Portal, uint32 ModelId, FAcRuntimeStaticMeshData& OutMesh);
}
