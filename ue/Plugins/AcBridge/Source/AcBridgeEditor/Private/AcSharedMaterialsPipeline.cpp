#include "AcSharedMaterialsPipeline.h"

#include "InterchangeMaterialFactoryNode.h"
#include "InterchangeMeshFactoryNode.h"
#include "InterchangeTextureFactoryNode.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Nodes/InterchangeBaseNodeContainer.h"

namespace
{
	// "/Game/AcAssets/Shared/Materials" + "surface_0x0800051C" -> object path string
	FString SharedObjectPath(const FString& Folder, const FString& AssetName)
	{
		return FString::Printf(TEXT("%s/%s.%s"), *Folder, *AssetName, *AssetName);
	}

	// Does a package for this asset already exist on disk? Harvest runs chunk-by-chunk
	// (saved between chunks), so a disk check is enough to make re-harvest idempotent and
	// to dedup a texture shared by surfaces that landed in different harvest chunks.
	// NOTE: if Harvest mode disables EVERY factory node in a chunk, Interchange logs
	// "There was nothing to import" as an Error and the commandlet exits 1 -- so
	// import_assets.py's chunk_missing_shared_assets mirrors these existence checks
	// (material = glTF material name, texture = image uri stem) and skips submitting
	// fully-existing chunks. Keep the naming/check logic here and there in sync.
	bool SharedAssetExists(const FString& Folder, const FString& AssetName)
	{
		return FPackageName::DoesPackageExist(Folder / AssetName);
	}
}

void UAcSharedMaterialsPipeline::ExecutePipeline(UInterchangeBaseNodeContainer* BaseNodeContainer,
                                                 const TArray<UInterchangeSourceData*>& SourceDatas,
                                                 const FString& ContentBasePath)
{
	Super::ExecutePipeline(BaseNodeContainer, SourceDatas, ContentBasePath);
	if (!BaseNodeContainer)
	{
		return;
	}

	const FString SharedRoot = FPaths::GetPath(SharedMaterialsPath);   // .../Shared
	const FString TexturesPath = SharedRoot / TEXT("Textures");

	if (bHarvestMode)
	{
		// The synthesized shared_materials glTFs exist only to carry materials: drop their quad meshes.
		BaseNodeContainer->IterateNodesOfType<UInterchangeMeshFactoryNode>(
			[](const FString&, UInterchangeMeshFactoryNode* Node)
			{
				Node->SetEnabled(false);
			});

		// Land materials flat under Shared/Materials (the stock pipeline sandboxes them under
		// <SourceName>/Materials). Skip ones a previous harvest chunk/run already created.
		BaseNodeContainer->IterateNodesOfType<UInterchangeBaseMaterialFactoryNode>(
			[&](const FString&, UInterchangeBaseMaterialFactoryNode* Node)
			{
				const FString Name = Node->GetAssetName();
				if (SharedAssetExists(SharedMaterialsPath, Name))
				{
					Node->SetCustomReferenceObject(FSoftObjectPath(SharedObjectPath(SharedMaterialsPath, Name)));
					Node->SetEnabled(false);
				}
				else
				{
					Node->SetCustomSubPath(TEXT("Materials"));
				}
			});

		// Same for textures; a texture referenced by surfaces in two different chunks is created by
		// the first and reference-resolved by the second (the material factory follows
		// CustomReferenceObject on disabled texture nodes).
		BaseNodeContainer->IterateNodesOfType<UInterchangeTextureFactoryNode>(
			[&](const FString&, UInterchangeTextureFactoryNode* Node)
			{
				const FString Name = Node->GetAssetName();
				if (SharedAssetExists(TexturesPath, Name))
				{
					Node->SetCustomReferenceObject(FSoftObjectPath(SharedObjectPath(TexturesPath, Name)));
					Node->SetEnabled(false);
				}
				else
				{
					Node->SetCustomSubPath(TEXT("Textures"));
				}
			});
		return;
	}

	// Reference mode. Only materials whose shared MIC actually exists are deduped; a surface
	// missing from the harvest (e.g. a machine whose harvest predates a new export family) keeps
	// the stock per-asset import instead of silently binding a dead path. UID -> surface name for
	// the deduped ones.
	TMap<FString, FString> MaterialUidToName;
	TSet<FString> KeepTextureUids;   // textures still needed by materials we did NOT dedup
	BaseNodeContainer->IterateNodesOfType<UInterchangeBaseMaterialFactoryNode>(
		[&](const FString& NodeUid, UInterchangeBaseMaterialFactoryNode* Node)
		{
			const FString Name = Node->GetAssetName();
			if (SharedAssetExists(SharedMaterialsPath, Name))
			{
				MaterialUidToName.Add(NodeUid, Name);
				Node->SetEnabled(false);
			}
			else
			{
				KeepTextureUids.Append(Node->GetFactoryDependencies());
			}
		});

	BaseNodeContainer->IterateNodesOfType<UInterchangeTextureFactoryNode>(
		[&](const FString& NodeUid, UInterchangeTextureFactoryNode* Node)
		{
			if (!KeepTextureUids.Contains(NodeUid))
			{
				Node->SetEnabled(false);
			}
		});

	// Point every deduped mesh slot at the harvested shared MIC by content path. The mesh
	// factories accept a content path in place of a factory node UID (InterchangeMeshHelper.cpp),
	// but resolve it with ResolveObject -- the import script keeps the shared MICs loaded.
	BaseNodeContainer->IterateNodesOfType<UInterchangeMeshFactoryNode>(
		[&](const FString&, UInterchangeMeshFactoryNode* Node)
		{
			TMap<FString, FString> SlotDependencies;
			Node->GetSlotMaterialDependencies(SlotDependencies);
			for (const TPair<FString, FString>& Slot : SlotDependencies)
			{
				if (const FString* SurfaceName = MaterialUidToName.Find(Slot.Value))
				{
					Node->SetSlotMaterialDependencyUid(
						Slot.Key, SharedObjectPath(SharedMaterialsPath, *SurfaceName));
				}
			}
		});
}
