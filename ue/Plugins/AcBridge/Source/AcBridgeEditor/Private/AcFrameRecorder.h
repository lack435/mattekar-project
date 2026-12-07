#pragma once

// ac.FrameRecord (AcFrameRecorder.cpp): consecutive real-time frames of the PIE viewport.
namespace AcFrameRecorder
{
	/**
	 * End a running recording (its ticker, grabber and t.MaxFPS override) and wait for PNG writers still
	 * running, so nothing calls into the module after it unloads. FAcBridgeEditorModule::ShutdownModule.
	 */
	void Shutdown();
}
