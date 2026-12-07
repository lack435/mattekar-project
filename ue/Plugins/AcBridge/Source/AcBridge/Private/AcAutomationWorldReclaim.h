#pragma once

// Automation tests create preview worlds with render scenes and destroy them on exit, but a
// destroyed world keeps its FScene (and the GPUScene and other reserved RHI buffers it owns)
// until garbage collection reaches it. The editor collects about once a minute, so a block of
// rendering tests can stack up dozens of scenes and exhaust the RHI's reserved virtual budget
// (#4466). Between tests this requests a full purge once enough destroyed worlds still hold a
// scene, and warns about any that survive a purge (a real leak, not just slow collection).
namespace AcAutomationWorldReclaim
{
	void Startup();
	void Shutdown();
}
