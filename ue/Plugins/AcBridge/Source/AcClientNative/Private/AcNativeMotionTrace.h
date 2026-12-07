#pragma once

#if WITH_EDITOR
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
#endif
