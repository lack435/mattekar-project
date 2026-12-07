// Interchange pipeline that dedups AC materials/textures across imports.
//
// Why: datpipe names every glTF material by its globally-unique AC surface id
// (surface_0x08XXXXXX) and every image by its globally-unique texture id
// (06XXXXXX.png), and a full-world scan (24,887 glTFs) found ZERO conflicting
// definitions per name. Stock Interchange re-imports each glTF's materials and
// textures into that asset's own folder, so a full import creates ~85k MICs and
// ~67k textures for only ~5k distinct surfaces and ~4.6k distinct images --
// duplicated packages were ~50% of a measured fresh-machine import (the save
// phase). See docs/asset-pipeline.md.
//
// Two modes, one class (appended after the stock glTF pipelines in the stack):
//
//   Harvest (bHarvestMode=true): used ONCE on synthesized shared_materials_*.gltf
//   (ue/Tools/gen_shared_materials.py) imported with destination /Game/AcAssets/
//   Shared. Retargets material/texture factory nodes to flat Materials/ and
//   Textures/ subfolders and disables the carrier quad meshes, creating each
//   surface MIC and each texture exactly once.
//
//   Reference (bHarvestMode=false): used by every model import. Rewrites each
//   mesh factory node's slot material dependencies to the harvested MIC's
//   content path (the mesh factories resolve a content path directly -- see
//   InterchangeMeshHelper.cpp InternalMeshFactorySetupAssetMaterialArray,
//   shared by the static and skeletal wrappers) and
//   disables all material and texture factory nodes, so the import creates the
//   mesh and nothing else. NOTE: resolution uses ResolveObject (no loading), so
//   the importer script must keep the shared MICs loaded in memory.

#pragma once

#include "CoreMinimal.h"
#include "InterchangePipelineBase.h"

#include "AcSharedMaterialsPipeline.generated.h"

UCLASS(BlueprintType)
class UAcSharedMaterialsPipeline : public UInterchangePipelineBase
{
	GENERATED_BODY()

public:
	// Harvest: retarget materials/textures into shared subfolders, drop meshes.
	// Reference: point mesh slots at already-harvested MICs, drop materials/textures.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "AC")
	bool bHarvestMode = false;

	// Content folder holding the harvested per-surface MICs (Reference mode).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "AC")
	FString SharedMaterialsPath = TEXT("/Game/AcAssets/Shared/Materials");

protected:
	virtual void ExecutePipeline(UInterchangeBaseNodeContainer* BaseNodeContainer,
	                             const TArray<UInterchangeSourceData*>& SourceDatas,
	                             const FString& ContentBasePath) override;

	// Pure node-container manipulation; safe off the game thread.
	virtual bool CanExecuteOnAnyThread(EInterchangePipelineTask PipelineTask) override
	{
		return true;
	}
};
