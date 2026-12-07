#pragma once

#include "CoreMinimal.h"

/** Which vendor's D3D12 swapchain provider this session runs on (ADR 0042 stage 4). */
enum class EMattekarSwapchainProviderOwner : uint8
{
	/** Fewer than two providers have registered, so nothing had to be chosen yet. */
	Undecided,
	/** No vendor provider registered; the engine's plain DXGI swapchain. */
	None,
	/** Streamline's proxy: DLSS-FG can present generated frames; FSR frame interpolation cannot. */
	Streamline,
	/** FSR's DXGI factory wrapper: FSR frame interpolation can present; DLSS-FG cannot. */
	Fsr
};

/**
 * Leaves the D3D12 RHI exactly one vendor swapchain provider, chosen for the player (ADR 0042 stage 4).
 *
 * Both vendor plugins register an IDXGISwapchainProvider when their RHI modules load (PostSplashScreen):
 * the FSR plugin's DXGI factory wrapper unconditionally, Streamline's when a loaded feature (DLSS-FG)
 * needs the swapchain proxy. FD3D12Viewport::Init takes the FIRST D3D12-capable provider it finds, so
 * which one presents is plugin load order -- and the editor binary creates the game window, and with
 * it that swapchain, during engine pre-init, before any Default-phase module could intervene. Each
 * vendor's frame generator needs ITS provider in that slot: DLSS-FG presents through Streamline's
 * proxy, and FSR frame interpolation only exists as the FRHICustomPresent the FSR wrapper creates
 * while it creates the swapchain (even with the FSR swapchain override off). So exactly one
 * generator can be armed per session, and the choice belongs to the player, not to load order.
 *
 * This module -- EarliestPossible, loaded before either plugin -- listens for provider registrations.
 * Once both vendors have registered it chooses: the FSR provider when the player's saved Upscaler is
 * FSR or a developer asked for FSR's proxy (r.FidelityFX.FI.OverrideSwapChainDX12 / -fsrswapchain),
 * Streamline's otherwise (Auto resolves to DLSS on a machine where both registered), and unregisters
 * the loser before the window's swapchain is created. The loser's generator is then reported by
 * AcUpscalerPolicy as needing a restart rather than as unsupported. With only one vendor present
 * nothing is retired.
 */
class MATTEKARSETTINGSBOOTSTRAP_API FMattekarSwapchainProviderArbiter final
{
public:
	/** Subscribe to modular-feature registration and arbitrate anything already registered. */
	static void Install();
	static void Shutdown();

	/**
	 * The rule, kept pure for tests: which vendor keeps the slot when BOTH have registered, from
	 * the player's saved Upscaler setting ("Auto" / "DLSS" / "FSR" / "TSR") and the developer's FSR
	 * swapchain override request.
	 */
	static EMattekarSwapchainProviderOwner ChooseOwner(
		const FString& SavedUpscaler, bool bFsrSwapchainOverrideRequested);

	/** Who owns the swapchain this session (Undecided until the vendor RHI modules have loaded). */
	static EMattekarSwapchainProviderOwner GetSessionOwner();

	/** True when a registered vendor provider was unregistered by the arbiter this session. */
	static bool IsFsrProviderRetired();
	static bool IsStreamlineProviderRetired();
	/**
	 * True when Streamline's provider was retired because a developer requested FSR's proxy swapchain
	 * (the cvar or -fsrswapchain), not because of the saved Upscaler: a restart with the override
	 * still on repeats the choice, so DLSS-FG is blocked rather than one restart away.
	 */
	static bool IsStreamlineRetiredByFsrOverride();

	/** The names the plugins register their providers under. */
	static const TCHAR* FsrProviderName();
	static const TCHAR* StreamlineProviderName();
};
