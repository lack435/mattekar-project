#include "Modules/ModuleManager.h"
#include "AcAuthoredMeshCollision.h"
#include "AcReducedLodSectionsSaveGuard.h"
#include "AcSurfaceTierSaveHook.h"
#include "AcRenditionCommandletLog.h"

#include "Engine/StaticMesh.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY(LogAcRenditionCommandlet);

/**
 * Issue #3891: an authored mesh saves with the collision LOD the rule wants, whichever importer or
 * editor action wrote it. Dozens of importers recreate their meshes at LOD 0 and only some called
 * ue/Tools/collision_lod.py's apply, so a rebuild silently undid #3510's coarser camera bodies. A cook
 * reads what the editor saved and is left alone.
 */
static void AcApplyCollisionLodOnSave(UObject* Object, FObjectPreSaveContext Context)
{
	UStaticMesh* Mesh = Cast<UStaticMesh>(Object);
	if (!Mesh || Context.IsCooking())
	{
		return;
	}
	const FString PackageName = Mesh->GetPackage()->GetName();
	// #4807: no navigation system reads it, so an authored mesh saves without navigation collision.
	if (AcAuthoredMeshCollision::IsInNavigationScope(PackageName) && AcAuthoredMeshCollision::ClearNavigationData(*Mesh))
	{
		UE_LOG(LogAcRenditionCommandlet, Display, TEXT("%s saves without navigation data (#4807)."), *Mesh->GetPathName());
	}
	if (!AcAuthoredMeshCollision::IsInScope(PackageName))
	{
		return;
	}
	const int32 Before = Mesh->LODForCollision;
	if (AcAuthoredMeshCollision::ApplyWantedCollisionLod(*Mesh))
	{
		UE_LOG(LogAcRenditionCommandlet, Display, TEXT("%s saves its camera body from LOD %d, not LOD %d (#3510)."),
			*Mesh->GetPathName(), Mesh->LODForCollision, Before);
	}
}

class FAcBridgeCommandletsModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
		PreSaveHandle = FCoreUObjectDelegates::OnObjectPreSave.AddStatic(&AcApplyCollisionLodOnSave);
		AcReducedLodSectionsSaveGuard::Install();
		AcSurfaceTierSaveHook::Install();
	}

	void ShutdownModule() override
	{
		AcSurfaceTierSaveHook::Uninstall();
		AcReducedLodSectionsSaveGuard::Uninstall();
		FCoreUObjectDelegates::OnObjectPreSave.Remove(PreSaveHandle);
	}

private:
	FDelegateHandle PreSaveHandle;
};

IMPLEMENT_MODULE(FAcBridgeCommandletsModule, AcBridgeCommandlets)
