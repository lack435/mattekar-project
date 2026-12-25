#pragma once

#include "PSOPrecache.h"
#include "PipelineStateCache.h"

class UMaterialInterface;

namespace AcUtil
{
	// Compile the pipelines a mesh with this material will draw with, in the background, before it is first drawn.
	// For meshes that never ask themselves: UProceduralMeshComponent does not report its pipelines to the engine, so
	// each is otherwise compiled in the frame that first draws it, and that frame waits (#9432). Params must match the
	// component that draws it (shadow, mobility); every such mesh draws with the local vertex factory. Returns what is
	// still compiling. Asking again is cheap: the engine keeps one request per material and params. Game thread only.
	FGraphEventArray RequestMeshPipelines(UMaterialInterface& Material, FPSOPrecacheParams Params, EPSOPrecachePriority Priority);
}
