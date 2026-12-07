#pragma once

#include "HAL/Platform.h"

/**
 * A liveness-gated, per-process-instance token for the client hosting the bridge: its OS process
 * creation time (FILETIME) packed into a uint64, returned ONLY while the process is still running;
 * 0 means gone or unreadable. With the pid it is a unique writer identity: the OS reuses pids, so
 * two client processes can share a pid over time, but never a creation time. (#1442)
 */
uint64 AcQueryWriterStartToken(uint32 Pid);
