#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include <filesystem>

struct FAcRuntimeStaticMeshData;

namespace AcDatStaticModel
{
	bool ReadGeometry(const std::filesystem::path& Portal, uint32 ModelId, FAcRuntimeStaticMeshData& OutMesh);
	// Part swaps are indexed by Setup part, with zero for unchanged parts. Treat reported swaps as
	// effective until the Setup proves otherwise, including when a fallback mesh is needed.
	bool ReadSwappedGeometry(const std::filesystem::path& Portal, uint32 SetupId, uint32 PlacementId,
		TConstArrayView<uint32> PartSwaps, bool& bOutSwapped, FAcRuntimeStaticMeshData& OutMesh);
}
