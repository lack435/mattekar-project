#include "HAL/IConsoleManager.h"
#include "Misc/DelayedAutoRegister.h"
#include "RHI.h"

DEFINE_LOG_CATEGORY_STATIC(LogMattekarUploadMemory, Log, All);

/**
 * On AMD, keep the upload memory a creature's detailed textures need (#10139). They need more than one 32 MB block (the
 * engine's default). The engine takes the extra blocks from Windows and hands them back 20 frames later, and on an
 * RX 9070 XT each block costs Windows about 1 ms per MB while the picture waits: 45-67 ms every time a creature came close.
 * One 128 MB block and 16 spare 4 MB pages stay in use instead, for 100 to 180 MB more video memory in a quiet place.
 * NVIDIA showed no such freeze, so other cards keep the engine's values.
 */
static void KeepUploadMemoryOnAmd()
{
	// A module at PostConfigInit has already made the engine choose its adapter (MattekarGpuPreflight.h).
	if (GRHIVendorId != static_cast<uint32>(EGpuVendorId::Amd))
	{
		return;
	}
	struct FSetting
	{
		const TCHAR* Name;
		int32 Value;
	};
	const FSetting Settings[] = {
		{TEXT("d3d12.UploadHeap.BigBlock.PoolSize"), 128 * 1024 * 1024},
		{TEXT("d3d12.FastAllocator.MinPagesToRetain"), 16},
	};
	for (const FSetting& Setting : Settings)
	{
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Setting.Name);
		if (!Variable)
		{
			UE_LOG(LogMattekarUploadMemory, Warning, TEXT("%s does not exist; creatures may freeze the picture as they come close"),
				Setting.Name);
			continue;
		}
		// Below an ini's or the command line's priority, so either can still set another value.
		Variable->Set(Setting.Value, ECVF_SetByProjectSetting);
		UE_LOG(LogMattekarUploadMemory, Log, TEXT("AMD card: %s = %d"), Setting.Name, Variable->GetInt());
	}
}

// The D3D12 memory pools read the settings when the RHI starts, right after this phase.
static FDelayedAutoRegisterHelper GKeepUploadMemoryOnAmd(EDelayedRegisterRunPhase::PreRHIInit, &KeepUploadMemoryOnAmd);
