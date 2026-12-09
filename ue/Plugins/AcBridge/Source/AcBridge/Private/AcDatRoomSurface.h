#pragma once

#include "CoreTypes.h"
#include <filesystem>
#include <vector>

struct FAcRuntimeMaterialBindingData;
struct FAcRuntimeTextureData;

namespace AcDatRoom
{
	bool ReadPortalRecord(const std::filesystem::path& Portal, uint32 Id, std::vector<uint8>& OutBytes);
	bool LoadSurface(const std::filesystem::path& Portal, uint32 Id, FAcRuntimeMaterialBindingData& OutBinding,
		FAcRuntimeTextureData& OutTexture);
}
