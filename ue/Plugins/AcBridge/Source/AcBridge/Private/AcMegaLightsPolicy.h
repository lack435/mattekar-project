#pragma once

#include "HAL/Platform.h"

/**
 * Whether dungeons light their torches and candles with MegaLights (issue #3816).
 *
 * A dungeon room spawns about 30 shadowed local lights whose radius covers the whole room, so
 * every pixel projects every light's virtual shadow map: 11.6 ms of a 18.6 ms GPU frame at 4K on
 * an RTX 4090 and about 40 ms on an RTX 5050 Laptop. MegaLights samples a fixed number of lights
 * per pixel and traces their shadows with hardware ray tracing, which costs about half as much
 * and looks the same. Outdoors there are few lights and its fixed cost loses, so only dungeon
 * views ask for it (UAcLightingController sets it on the interior post-process volume).
 *
 * It runs at High and Ultra shadows on a GPU with hardware ray tracing and enough video memory.
 * Everyone else keeps the virtual-shadow-map path: Low has no shadows, Medium and High keep soft
 * 4/2 local shadows in towns, buildings and outdoors (DefaultScalability.ini, #9847) and fall back
 * to hard local shadows (RayCountLocal=0) inside dungeons that do not run MegaLights (#3816), and
 * Ultra keeps soft local shadows everywhere.
 *
 * Ray tracing is available in the project but starts off (r.RayTracing.Enable=0); Apply turns it
 * on only for a player who qualifies. Each switch recreates all render state, so Apply runs when
 * settings are applied, never per frame, and ray tracing stays on outdoors rather than switching
 * at every dungeon entrance: at Holtburg on an RTX 4090 it cost no measurable GPU or game-thread
 * time (biome dressing stays out of the ray-tracing scene), about 200 MB of video memory, and
 * no teleport time.
 */
namespace AcMegaLightsPolicy
{
	/** What the GPU can do. Fixed for the life of the process. */
	struct FAvailability
	{
		/** The GPU, driver and project support hardware ray tracing (IsRayTracingAllowed). */
		bool bHardwareRayTracing = false;
		/** Dedicated video memory in bytes; 0 when the RHI does not report it. */
		uint64 DedicatedVideoMemoryBytes = 0;
	};

	/** sg.ShadowQuality of High; Ultra is 3. */
	constexpr int32 MinShadowQuality = 2;

	/**
	 * Every 8 GB GPU qualifies: they report a little less than 8 GB (an RTX 5050 Laptop 7910 MB). Measured there at High
	 * (#10347): dungeon frames at 1080p went from a median of 25-29 ms to 14 ms, with slightly less video memory in use
	 * than the shadow maps they replace. Outdoors at 4K the acceleration structures added up to about 310 MB at the peak:
	 * 6792 MB of the 7142 MB Windows allowed the game, with no change in frame time. Smaller cards are not measured.
	 */
	constexpr uint64 MinDedicatedVideoMemoryBytes = 7ull * 1024 * 1024 * 1024;

	/** Reads the GPU's capabilities. Requires the RHI to be initialised. */
	FAvailability Query();

	/** Whether a player with this shadow quality on this GPU lights dungeons with MegaLights. */
	bool ShouldUse(int32 ShadowQuality, const FAvailability& Availability);

	/** Turns runtime ray tracing on or off to match, and records the decision for IsActive. */
	void Apply(bool bUse);

	/** Whether a dungeon view should render its local lights with MegaLights: the decision is on and ray tracing is running. */
	bool IsActive();

	/**
	 * Whether it is time to compile MegaLights' pipelines before the rest of the engine's start-up queue (#10390). Not while
	 * the player waits for a place that draws without them (the character screens' or the world's): there they would take the
	 * processor from the pipelines it waits for. In a dungeon at once, as its first frames need them.
	 */
	bool ShouldPreparePipelines(bool bInDungeon, bool bPlaceOnTheWay);

	/** Asks for them the first time ShouldPreparePipelines says so with MegaLights active. Cheap to call every tick. */
	void PreparePipelines(bool bInDungeon, bool bPlaceOnTheWay);

	/**
	 * Whether local lights in this view should fall back to hard virtual-shadow-map shadows
	 * (r.Shadow.Virtual.SMRT.RayCountLocal=0) to keep dense dungeons within budget (#3816, #9847).
	 * True only in dungeons on Medium (1) and High (2) when MegaLights is not active. Towns,
	 * buildings, outdoors, Low (0) and Ultra (3+) are untouched.
	 */
	bool ShouldUseHardDungeonLocalShadows(int32 ShadowQuality, bool bInDungeon, bool bMegaLightsActive);

	/**
	 * Applies or clears the ECVF_SetByGameOverride hard-local-shadow override (RayCountLocal=0).
	 * Beats ECVF_SetByScalability so Medium/High dungeons stay hard without modifying the tier,
	 * while yielding to ECVF_SetByConsole (character select's 7/8/0 override and any user/tester
	 * console value). SamplesPerRayLocal stays untouched so both paths share the same shader/PSO.
	 */
	void ApplyDungeonLocalShadows(bool bUseHardLocalShadows);

	/** Evaluates ShouldUseHardDungeonLocalShadows from the live shadow tier and IsActive(), then applies it. */
	void SyncDungeonLocalShadows(bool bInDungeon);
}
