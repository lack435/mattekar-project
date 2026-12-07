#include "MattekarSwapchainProviderArbiter.h"

#include "Features/IModularFeatures.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "MattekarSettingsBootstrap.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#if PLATFORM_WINDOWS
#include "Windows/IDXGISwapchainProvider.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogMattekarSwapchainArbiter, Log, All);

namespace
{
	const TCHAR* const FsrSwapchainProviderName = TEXT("FSRSwapchainProvider");
	const TCHAR* const StreamlineSwapchainProviderName = TEXT("FStreamlineD3D12DXGISwapchainProvider");
	// FSR's read-only start-up switch for its D3D12 proxy swapchain; DefaultEngine.ini pins it 0.
	const TCHAR* const CVarFsrOverrideSwapChain = TEXT("r.FidelityFX.FI.OverrideSwapChainDX12");
	// The player's saved settings branch and the row the choice reads (MattekarPlayerSettings).
	const TCHAR* const PlayerSettingsSection = TEXT("/Script/AcBridge.MattekarPlayerSettings");
	const TCHAR* const UpscalerKey = TEXT("Upscaler");

	FDelegateHandle GRegisteredHandle;
	IModularFeature* GFsrProvider = nullptr;
	IModularFeature* GStreamlineProvider = nullptr;
	EMattekarSwapchainProviderOwner GOwner = EMattekarSwapchainProviderOwner::Undecided;
	bool GbFsrRetired = false;
	bool GbStreamlineRetired = false;
	bool GbStreamlineRetiredByOverride = false;

	bool FsrSwapchainOverrideRequested()
	{
		const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(CVarFsrOverrideSwapChain);
		return (Var != nullptr && Var->GetInt() != 0) ||
			FParse::Param(FCommandLine::Get(), TEXT("fsrswapchain"));
	}

	/**
	 * The player's saved Upscaler, read straight from MattekarUser.ini: the choice is made during
	 * engine pre-init, before the player-settings object exists, and the settings bootstrap has
	 * already recovered the file by then. Missing file or row means the class default, Auto.
	 */
	FString ReadSavedUpscaler()
	{
		FString Root;
		FString Error;
		if (!FMattekarSettingsBootstrap::ResolveGeneratedConfigRoot(Root, Error))
		{
			return TEXT("Auto");
		}
		const FString Path = FPaths::Combine(Root, TEXT("MattekarUser.ini"));
		if (!IFileManager::Get().FileExists(*Path))
		{
			return TEXT("Auto");
		}
		FConfigFile File;
		File.Read(Path);
		FString Value;
		if (!File.GetString(PlayerSettingsSection, UpscalerKey, Value) || Value.IsEmpty())
		{
			return TEXT("Auto");
		}
		return Value;
	}

#if PLATFORM_WINDOWS
	/** Both vendors registered: pick the player's, unregister the other. Runs once. */
	void Decide()
	{
		if (GOwner != EMattekarSwapchainProviderOwner::Undecided ||
			GFsrProvider == nullptr || GStreamlineProvider == nullptr)
		{
			return;
		}
		const FString SavedUpscaler = ReadSavedUpscaler();
		const bool bOverride = FsrSwapchainOverrideRequested();
		GOwner = FMattekarSwapchainProviderArbiter::ChooseOwner(SavedUpscaler, bOverride);
		const FName Type = IDXGISwapchainProvider::GetModularFeatureName();
		// Unregistering here is safe: RegisterModularFeature broadcasts after its map insert. The
		// loser's own destructor unregisters again at shutdown; that second RemoveSingle finds
		// nothing and only re-broadcasts the removal, which nothing here listens for.
		if (GOwner == EMattekarSwapchainProviderOwner::Fsr)
		{
			IModularFeatures::Get().UnregisterModularFeature(Type, GStreamlineProvider);
			GbStreamlineRetired = true;
			GbStreamlineRetiredByOverride = bOverride;
		}
		else
		{
			IModularFeatures::Get().UnregisterModularFeature(Type, GFsrProvider);
			GbFsrRetired = true;
		}
		UE_LOG(LogMattekarSwapchainArbiter, Log,
			TEXT("Both vendor swapchain providers registered; saved Upscaler=%s%s -> %s keeps the RHI slot, %s retired (its frame generation needs a restart after switching upscaler)"),
			*SavedUpscaler, bOverride ? TEXT(" (FSR swapchain override requested)") : TEXT(""),
			GOwner == EMattekarSwapchainProviderOwner::Fsr ? FsrSwapchainProviderName : StreamlineSwapchainProviderName,
			GOwner == EMattekarSwapchainProviderOwner::Fsr ? StreamlineSwapchainProviderName : FsrSwapchainProviderName);
	}

	void OnFeatureRegistered(const FName& Type, IModularFeature* Feature)
	{
		if (Type != IDXGISwapchainProvider::GetModularFeatureName() || Feature == nullptr)
		{
			return;
		}
		// IDXGISwapchainProvider derives from IModularFeature alone, so this is the registered object.
		const FString Name = static_cast<IDXGISwapchainProvider*>(Feature)->GetProviderName();
		if (Name == FsrSwapchainProviderName)
		{
			GFsrProvider = Feature;
		}
		else if (Name == StreamlineSwapchainProviderName)
		{
			GStreamlineProvider = Feature;
		}
		UE_LOG(LogMattekarSwapchainArbiter, Log, TEXT("Swapchain provider '%s' registered"), *Name);
		Decide();
	}
#endif
}

EMattekarSwapchainProviderOwner FMattekarSwapchainProviderArbiter::ChooseOwner(
	const FString& SavedUpscaler, bool bFsrSwapchainOverrideRequested)
{
	// A developer asking for FSR's proxy swapchain gets FSR whatever the player saved. Otherwise
	// the player's explicit FSR keeps FSR's provider; DLSS, TSR and Auto keep Streamline's (both
	// vendors registering means an NVIDIA GPU with DLSS-FG, where Auto resolves to DLSS, and TSR
	// leaves DLSS-FG one menu change away rather than one restart away).
	if (bFsrSwapchainOverrideRequested || SavedUpscaler.Equals(TEXT("FSR"), ESearchCase::IgnoreCase))
	{
		return EMattekarSwapchainProviderOwner::Fsr;
	}
	return EMattekarSwapchainProviderOwner::Streamline;
}

EMattekarSwapchainProviderOwner FMattekarSwapchainProviderArbiter::GetSessionOwner()
{
	if (GOwner != EMattekarSwapchainProviderOwner::Undecided)
	{
		return GOwner;
	}
	if (GFsrProvider != nullptr)
	{
		return EMattekarSwapchainProviderOwner::Fsr;
	}
	if (GStreamlineProvider != nullptr)
	{
		return EMattekarSwapchainProviderOwner::Streamline;
	}
	return EMattekarSwapchainProviderOwner::None;
}

bool FMattekarSwapchainProviderArbiter::IsFsrProviderRetired()
{
	return GbFsrRetired;
}

bool FMattekarSwapchainProviderArbiter::IsStreamlineProviderRetired()
{
	return GbStreamlineRetired;
}

bool FMattekarSwapchainProviderArbiter::IsStreamlineRetiredByFsrOverride()
{
	return GbStreamlineRetiredByOverride;
}

const TCHAR* FMattekarSwapchainProviderArbiter::FsrProviderName()
{
	return FsrSwapchainProviderName;
}

const TCHAR* FMattekarSwapchainProviderArbiter::StreamlineProviderName()
{
	return StreamlineSwapchainProviderName;
}

void FMattekarSwapchainProviderArbiter::Install()
{
#if PLATFORM_WINDOWS
	if (GRegisteredHandle.IsValid())
	{
		return;
	}
	IModularFeatures& Features = IModularFeatures::Get();
	// Anything registered before this module loaded (not expected: EarliestPossible precedes the
	// vendor RHI modules) is taken into account the same way.
	const FName Type = IDXGISwapchainProvider::GetModularFeatureName();
	TArray<IDXGISwapchainProvider*> Existing =
		Features.GetModularFeatureImplementations<IDXGISwapchainProvider>(Type);
	for (IDXGISwapchainProvider* Provider : Existing)
	{
		OnFeatureRegistered(Type, Provider);
	}
	GRegisteredHandle = Features.OnModularFeatureRegistered().AddStatic(&OnFeatureRegistered);
#endif
}

void FMattekarSwapchainProviderArbiter::Shutdown()
{
	if (GRegisteredHandle.IsValid())
	{
		IModularFeatures::Get().OnModularFeatureRegistered().Remove(GRegisteredHandle);
		GRegisteredHandle.Reset();
	}
}
