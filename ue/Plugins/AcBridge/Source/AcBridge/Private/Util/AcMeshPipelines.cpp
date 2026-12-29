#include "Util/AcMeshPipelines.h"

#include "LocalVertexFactory.h"
#include "Materials/MaterialInterface.h"
#include "PSOPrecacheComponent.h"
#include "PSOPrecacheMaterial.h"

FGraphEventArray AcUtil::RequestMeshPipelines(UMaterialInterface& Material, FPSOPrecacheParams Params, EPSOPrecachePriority Priority)
{
	Params.bStaticLighting = false;
	FPSOPrecacheVertexFactoryDataList VertexFactories;
	VertexFactories.Add(FPSOPrecacheVertexFactoryData(&FLocalVertexFactory::StaticType));
	TArray<FMaterialPSOPrecacheRequestID> RequestIDs;
	FGraphEventArray Compiling = Material.PrecachePSOs(VertexFactories, Params, Priority, RequestIDs);
	// One asked for before keeps the priority it was first asked with, or that it was last raised to (#9989).
	BoostPSOPriority(Priority, RequestIDs);
	return Compiling;
}
