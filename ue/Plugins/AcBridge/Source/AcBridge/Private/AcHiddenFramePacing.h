#pragma once

// Paces a game started with -RenderOffscreen like one with a window, so its frame times are a player's.
//
// The engine lets the CPU run about one frame ahead of the GPU, and waits as the last step of presenting a window's
// frame (FD3D12DynamicRHI::RHIEndDrawingViewport). A hidden game never gets there: where the view asks for no occlusion
// results the CPU ran some 35 frames ahead, then stalled for 100 to 480 ms (#10347). This waits at the end of each
// frame instead. A game with a window never gets it, nor does a Shipping build.
namespace AcHiddenFramePacing
{
	void StartupIfHidden();
	void Shutdown();
}
