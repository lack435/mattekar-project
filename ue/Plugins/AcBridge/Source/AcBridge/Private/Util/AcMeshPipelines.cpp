#include "Util/AcMeshPipelines.h"

#include "LocalVertexFactory.h"
#include "Materials/MaterialInterface.h"
#include "PSOPrecacheComponent.h"

FGraphEventArray AcUtil::RequestMeshPipelines(UMaterialInterface& Material, FPSOPrecacheParams Params, EPSOPrecachePriority Priority)
{
	Params.bStaticLighting = false;
	FPSOPrecacheVertexFactoryDataList VertexFactories;
	VertexFactories.Add(FPSOPrecacheVertexFactoryData(&FLocalVertexFactory::StaticType));
	TArray<FMaterialPSOPrecacheRequestID> RequestIDs;
	return Material.PrecachePSOs(VertexFactories, Params, Priority, RequestIDs);
}
