#pragma once

#include "Containers/Array.h"

class UStaticMesh;
struct FAcEnvCellRegion;
struct FProcMeshSection;

namespace AcDungeonRegionMesh
{
	/** Game thread: read the saved floor's reduced LODs, retaining its basis, UVs and selectors. */
	bool Read(const UStaticMesh& Mesh, TArray<TArray<FProcMeshSection>>& OutLods);
	/** Worker: clip authored triangles to an extracted convex region in the cell frame. */
	void Clip(const TArray<FProcMeshSection>& Source, const FAcEnvCellRegion& Region, TArray<FProcMeshSection>& OutSections);
	/** Worker: clip only the listed triangles (index into the section's triangle list) of one section, appending to Out. */
	void Clip(const FProcMeshSection& Section, TConstArrayView<int32> Triangles, const FAcEnvCellRegion& Region, FProcMeshSection& Out);
}
