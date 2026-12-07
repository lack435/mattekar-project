#pragma once

#include "AcDiagnosticHistory.h"
#include "ac_bridge_protocol.h"

struct FAcNativeParticleHistoryEvent
{
	uint64 Sequence = 0;
	AcParticleOperation Operation = AC_PARTICLE_OWNER_RETIRE;
	uint32 EmitterId = 0;
	uint32 InfoId = 0;
	uint32 ScriptId = 0;
	uint32 InstanceSerial = 0;
	AcParticlePose Pose{};
};

/**
 * Game-thread diagnostic history. Recording never samples individual particles. Sized to hold a scripted
 * scene's operations (a portal arrival in a town creates hundreds) for the stock/native scene diff (#7225).
 */
using FAcNativeParticleHistory = TAcDiagnosticHistory<FAcNativeParticleHistoryEvent, 1024>;
