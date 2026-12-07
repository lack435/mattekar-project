#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ShaderCore.h"

class FAcOriginalViewRenderModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
		AddShaderSourceDirectoryMapping(TEXT("/Plugin/AcOriginalView"),
			FPaths::Combine(IPluginManager::Get().FindPlugin(TEXT("AcBridge"))->GetBaseDir(), TEXT("Shaders")));
	}
};

IMPLEMENT_MODULE(FAcOriginalViewRenderModule, AcOriginalViewRender)
