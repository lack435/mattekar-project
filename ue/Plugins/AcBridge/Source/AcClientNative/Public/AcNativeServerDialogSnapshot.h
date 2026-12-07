#pragma once

#include "ac_bridge_protocol.h"

struct FAcNativeServerDialogSnapshot
{
	uint32_t seq = 0;
	uint32_t latest_serial = 0;
	// Four independently pending server types, a client question, and a popup.
	AcServerDialogEntry entries[6]{};
};
