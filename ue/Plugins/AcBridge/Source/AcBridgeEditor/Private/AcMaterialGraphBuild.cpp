#include "AcMaterialGraphBuild.h"

#include "Materials/Material.h"

bool UAcMaterialGraphBuild::SetDefersGraphRecompile(UMaterial* Material, bool bDefer)
{
	if (!Material)
	{
		return false;
	}
	const bool bPrevious = Material->bIsPreviewMaterial;
	Material->bIsPreviewMaterial = bDefer;
	return bPrevious;
}
