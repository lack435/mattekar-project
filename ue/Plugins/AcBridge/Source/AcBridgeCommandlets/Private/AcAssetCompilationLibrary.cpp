#include "AcAssetCompilationLibrary.h"

#include "AssetCompilingManager.h"
#include "ShaderCompiler.h"

void UAcAssetCompilationLibrary::FinishPendingCompilation()
{
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	FAssetCompilingManager::Get().FinishAllCompilation();
}
