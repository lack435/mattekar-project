#pragma once

#if WITH_EDITOR
#include <cstdint>
#include <vector>

namespace AcCore
{
	class FPlayerMovement;
	class FRemoteMovement;
	struct FRemoteMovementSnapshot;
}

/** Sample the opted-in fixture after one native player physics publication. */
void TraceNativeMotionFrame(const AcCore::FPlayerMovement& Player, const AcCore::FRemoteMovement& Remote,
	const std::vector<AcCore::FRemoteMovementSnapshot>& RemoteFrames);
/** Record a movement message as it goes to the server, while a player is traced. */
void TraceNativeMotionMessage(const std::vector<uint8_t>& Bytes);
#endif
