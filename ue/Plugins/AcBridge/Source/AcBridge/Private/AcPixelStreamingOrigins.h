#pragma once

/**
 * Pixel Streaming 2's signalling server refuses WebSocket connections whose Origin is not listed, and the origin a
 * viewer's browser sends is the address of the page the host served: the host's own address, however it was reached.
 * That differs per machine, so a shared config cannot name it. This appends the host's computer name and adapter
 * addresses to the configured list before the editor launches the server.
 */
namespace AcPixelStreamingOrigins
{
	/** Call at module startup, before the main frame exists (the editor streamer starts the server after it). */
	void AllowHostAddresses();
}
