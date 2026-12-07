#include "Modules/ModuleManager.h"
#include "MattekarRenditionSubsystemInternal.h"
#include "Misc/CoreDelegates.h"

class FMattekarRenditionModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
		PreExitHandle = FCoreDelegates::OnEnginePreExit.AddStatic(
			&MattekarRenditionSubsystemInternal::ShutdownStartupDiscoveryPrewarm);
		MattekarRenditionSubsystemInternal::StartStartupDiscoveryPrewarm();
	}

	void ShutdownModule() override
	{
		if (PreExitHandle.IsValid())
		{
			FCoreDelegates::OnEnginePreExit.Remove(PreExitHandle);
			PreExitHandle.Reset();
		}
		MattekarRenditionSubsystemInternal::ShutdownStartupDiscoveryPrewarm();
	}

private:
	FDelegateHandle PreExitHandle;
};

IMPLEMENT_MODULE(FMattekarRenditionModule, MattekarRendition)
