#pragma once

#include "Containers/Array.h"
#include "Math/Quat.h"
#include "Math/Vector.h"

namespace AcCore
{
	class FRemoteMovement;
	struct FPresentationTuning;
	struct FRemoteMotionProbe;
}

/** One remote creature's newest server position, as the native worker last saw it. */
struct FAcNativeServerSample
{
	uint32 ObjectId = 0;
	/** AC world metres: landblock x/y * 192 + cell origin. */
	FVector Position{FVector::ZeroVector};
	/** The server's orientation, in AC's frame (X, Y, Z, W as sent). */
	FQuat Rotation{FQuat::Identity};
	/** How many server positions it has had; a change is a new one. */
	uint32 Count = 0;
	/** When it arrived, on FPlatformTime::Seconds()'s clock. */
	double ArrivalSeconds = 0.0;
	/** The target it is stuck to (an attack), or 0: ACE moves it with the target but sends few positions meanwhile. */
	uint32 StickyTargetId = 0;
	/**
	 * #7283: while it plays an action and still moves as drawn, the locomotion clip (0x03 DID) and its frame (DAT frame
	 * index) the legs keep playing underneath; 0 otherwise.
	 */
	uint32 LowerBodyAnimationId = 0;
	float LowerBodyFrame = 0.0f;
};

/** How the mirror draws one creature along the server's path, in its drawn facing frame. */
struct FAcNativeDrawnMotion
{
	uint32 ObjectId = 0;
	/** Metres per second, forward and to its right. */
	float Forward = 0.0f;
	float Side = 0.0f;
	/** Degrees per second, positive turning right. */
	float TurnRate = 0.0f;
};

/**
 * #7283 option A (ADR 0060 gameplay.modern.server_path): the native worker publishes each remote creature's newest
 * server position each frame, while the mirror asks for them, so the creature can be drawn along the server's path.
 */
namespace AcNativeServerPath
{
	ACCLIENTNATIVE_API void SetEnabled(bool bEnabled);
	ACCLIENTNATIVE_API TArray<FAcNativeServerSample> CopySamples();
	/** The mirror's frame hook: how it draws each creature it follows, for the presentation locomotion clip. */
	ACCLIENTNATIVE_API void SetDrawnMotions(TArray<FAcNativeDrawnMotion>&& Motions);
	ACCLIENTNATIVE_API bool IsEnabled();
	/** How the legs' locomotion is chosen (ac.Crowd.Locomotion.*): the worker hands it its remotes each frame. */
	ACCLIENTNATIVE_API void SetPresentationTuning(const AcCore::FPresentationTuning& Tuning);
	/** The lower-body locomotion an object's legs play under an action now, if any (see FAcNativeServerSample). */
	ACCLIENTNATIVE_API bool FindLowerBody(uint32 ObjectId, uint32& OutAnimationId, float& OutFrame);
	/** The native worker's hook before it advances the remotes: hands them the newest drawn motions. */
	void ApplyDrawnMotions(AcCore::FRemoteMovement& Remote);

	/** Whether a remote is drawn on the server's path: a creature with a server position, never another player. */
	ACCLIENTNATIVE_API bool FollowsProbe(const AcCore::FRemoteMotionProbe& Probe);
	/** The native worker's frame hook: a no-op unless enabled. */
	void PublishFrame(const AcCore::FRemoteMovement& Remote, double Now);
}
