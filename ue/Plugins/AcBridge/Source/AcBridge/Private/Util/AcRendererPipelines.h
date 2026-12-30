#pragma once

class UMaterialInterface;

namespace AcRendererPipelines
{
	// Compile in the background, at start-up, the renderer's own pipelines that a player would otherwise wait for with a
	// cold driver cache (#9390). Call once the engine is initialised. Game thread only.
	void RequestAtStartup();

	// Draw, once per run and off screen, what else the renderer first compiles in the middle of play: the engine has no way
	// to ask for these ahead (#9564). It has a scene and captures of its own, and leaves nothing behind. Call before the
	// first map. Game thread only.
	void DrawOffscreenOnce();

	// Compile MegaLights' own pipelines before the rest of what the engine asks for at start-up (#10390): with a cold driver
	// cache that queue takes minutes, and the first dungeon froze for 2-3 s on the ones still in it. Adds no pipelines to
	// the queue. When to call it: AcMegaLightsPolicy::ShouldPreparePipelines. Game thread only.
	void PutMegaLightsFirst();

	// The same for the pass that draws the sky's clouds with their material (#9471). Game thread only.
	void RequestClouds(const UMaterialInterface& Material);
}
