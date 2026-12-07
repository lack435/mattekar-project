#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

namespace AcCore
{
	class FPlayerMovement;
	class FRemoteMovement;
	struct FInboundMessage;
}

/** One object in one native physics frame, as the motion capture and the motion debug view read it. */
struct FAcNativeMotionRow
{
	uint32 ObjectId = 0;
	bool bPlayer = false;
	/** AC world metres: landblock x/y * 192 + cell origin. */
	FVector Simulated{FVector::ZeroVector};
	/** Unit facing, AC world axes. */
	FVector Facing{FVector::ZeroVector};
	/** m/s over the last substep. */
	FVector Velocity{FVector::ZeroVector};
	bool bHasServer = false;
	FVector Server{FVector::ZeroVector};
	double ServerAgeSeconds = 0.0;
	uint32 ServerCount = 0;
	uint32 Queued = 0;
	bool bHasMovement = false;
	uint32 Style = 0;
	uint32 Forward = 0;
	uint32 Turn = 0;
	uint32 Sidestep = 0;
	/** #7283 option A: the drawn clip's forward, sidestep and turn while it differs from the simulation's; else 0. */
	uint32 PresentedForward = 0;
	uint32 PresentedSidestep = 0;
	uint32 PresentedTurn = 0;
	/** The drawn motion it chose from: m/s forward and to the right. */
	FVector2D PresentedDrawn{FVector2D::ZeroVector};
	/** The ground speed the presented forward clip's cadence covers (m/s). */
	float PresentedClipSpeed = 0.0f;
	/** #7283: whether the legs split off an action (AcCore::GetPresentationSplitName), blank when none plays. */
	const char* Split = "";
	bool bMoveToActive = false;
	uint32 MoveTargetId = 0;
	bool bHasMoveToPoint = false;
	FVector MoveToPoint{FVector::ZeroVector};
	uint32 StickyTargetId = 0;
	/** How far collision moved it off its path in the last advance (horizontal, m), and against what (0: none or world). */
	FVector CollisionPush{FVector::ZeroVector};
	uint32 CollisionObjectId = 0;
};

/**
 * #7283 motion capture and debug view, the native half: each native physics frame, one row for the player and one per
 * creature or other player within the radius (see FAcNativeMotionRow). ac.Mirror.CaptureMotion (AcBridge) records the
 * rows to CSV; ac.Mirror.DebugMotion reads the newest frame to draw it.
 */
namespace AcNativeMotionCapture
{
	ACCLIENTNATIVE_API void Start(double RadiusMeters);
	/** Stops recording and hands back the rows since Start, oldest first. bOutTruncated: the row cap was hit. */
	ACCLIENTNATIVE_API TArray<FString> Stop(bool& bOutTruncated);
	ACCLIENTNATIVE_API const TCHAR* GetHeader();
	/** Keep the newest frame's rows for the debug view (radius in metres), or stop keeping them. */
	ACCLIENTNATIVE_API void SetLiveView(bool bEnabled, double RadiusMeters);
	ACCLIENTNATIVE_API TArray<FAcNativeMotionRow> CopyLiveView();

	/** The native worker's frame hook: a no-op unless recording or the live view is on. */
	void CaptureFrame(const AcCore::FPlayerMovement& Player, const AcCore::FRemoteMovement& Remote, double Now);
	void CaptureLocalPosition(const AcCore::FPlayerMovement& Player, const AcCore::FInboundMessage& Message,
		uint32 PlayerId, bool bBefore);
	/**
	 * A creature's own UpdateMotion / UpdatePosition / UpdatePositionAndMovement, recorded before and after the remote
	 * simulation applies it, with what the message asked for (move type, target, distances, flags, sticky target).
	 * The before call sets InOutGeneration to the active capture; pass it unchanged to the after call so a Stop/Start
	 * between the two never splits the pair across captures.
	 */
	void CaptureRemoteMessage(const AcCore::FPlayerMovement& Player, const AcCore::FRemoteMovement& Remote,
		const AcCore::FInboundMessage& Message, uint32 PlayerId, bool bBefore, double Now, uint64& InOutGeneration);
}
