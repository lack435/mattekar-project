#pragma once

#include "CoreMinimal.h"
#include "ac_bridge_protocol.h"

class FAcBridgeReader;

/** Epoch shared by every coherent presentation observation (ADR 0032 P1). */
struct FPresentationSourceEpochV1
{
	uint32 BridgeEpoch = 0;
	uint64 WorldEpoch = 0;
	uint32 LastAcceptedTeleportSequence = 0;

	bool IsValid() const { return BridgeEpoch != 0 && WorldEpoch != 0; }
	bool operator==(const FPresentationSourceEpochV1& Other) const
	{
		return BridgeEpoch == Other.BridgeEpoch && WorldEpoch == Other.WorldEpoch &&
			LastAcceptedTeleportSequence == Other.LastAcceptedTeleportSequence;
	}
};

/** A missile that has stopped (#4884): AC_OBJ_IS_MISSILE with AC_OBJ_STATIC_PLACEMENT, its transform bit-stable for
 *  the bridge's settling window, so no longer flying. One that struck gets AC_OBJ_NODRAW from the client; one that
 *  expired without striking (a bolt past its range, an arrow that missed) stays in the client's table where it
 *  stopped, still drawn, until the client prunes it (27 s seen). */
inline bool AcIsStoppedMissile(uint32 ObjectFlags)
{
	constexpr uint32 Stopped = AC_OBJ_IS_MISSILE | AC_OBJ_STATIC_PLACEMENT;
	return (ObjectFlags & Stopped) == Stopped;
}

/** The flags an object is presented with: the bridge's, with a stopped missile not drawn (AC_OBJ_NODRAW), so every
 *  reader hides it as it hides an object the client stopped drawing. Should it move again, the bridge drops
 *  STATIC_PLACEMENT and it is drawn again. The mirror's effects darken its lights (AcIsStoppedMissile). */
inline uint32 AcPresentedObjectFlags(uint32 BridgeFlags)
{
	return AcIsStoppedMissile(BridgeFlags) ? (BridgeFlags | AC_OBJ_NODRAW) : BridgeFlags;
}

/** Lifetime-qualified copy of one complete object-table row. Its flags are the presented ones
 *  (AcPresentedObjectFlags), not always the bridge's. */
struct FAcAnimatedObjectPresentationFrameV1
{
	AcObject Object{};
	uint64 ObjectEpoch = 0;
};

/**
 * One client-owned parent/child attachment (protocol v95, issue #1504): the child rides
 * ParentPart of ParentId at PartRelative, already converted to UE axes and centimeters. The
 * client stays authoritative for what is equipped where; this only lets a presentation
 * replacement re-seat the child on its own hand. Only pairs whose child and parent are both
 * in this frame's object table are published.
 */
struct FAcObjectAttachmentV1
{
	uint32 ObjectId = 0;
	uint32 ParentId = 0;
	uint32 ParentPart = 0;
	uint32 LocationId = 0;
	FTransform PartRelative = FTransform::Identity;
};

/**
 * Immutable publication created before every world-dependent domain. A truncated
 * object table republishes the last complete observations with bCoherent=false;
 * the partial prefix is never copied into Objects or the player/landblock fields.
 */
struct FAcCoherentPresentationFrameV1
{
	FPresentationSourceEpochV1 SourceEpoch;
	uint64 SourceFrameIndex = 0;
	/** Local time this complete source snapshot was first accepted; duplicate reads retain it. */
	double SourceObservationTimeSeconds = 0.0;
	/**
	 * Native only: the local time (same clock as SourceObservationTimeSeconds) at which the native sim last
	 * advanced the local player to the pose in this snapshot. 0 when unknown.
	 */
	double LocalPlayerSimTimeSeconds = 0.0;
	/** Native only: the object the local player is stuck to at LocalPlayerSimTimeSeconds (sticky melee), or 0. */
	uint32 LocalPlayerStickyTargetId = 0;
	bool bNativeSource = false;
	bool bCoherent = false;
	bool bInWorld = false;
	bool bObjectTableComplete = false;
	uint32 PlayerGuid = 0;
	TArray<FAcAnimatedObjectPresentationFrameV1> Objects;
	TMap<uint32, int32> ObjectIndexById;
	// Draw-only native death poses. They never enter the live identity index.
	TMap<uint32, FAcAnimatedObjectPresentationFrameV1> DyingCreatures;
	TMap<uint32, uint32> HiddenCorpses;
	/** v95 child attachments whose parent and child are both published this frame. */
	TArray<FAcObjectAttachmentV1> Attachments;
	/**
	 * Every live attachment reached Attachments: the frame paired with this table and the bridge
	 * dropped none past its cap. When false, an object missing from Attachments may still be
	 * carried (issue #4184).
	 */
	bool bAttachmentsComplete = false;
	TSet<uint32> SeenLandblocks;
	bool bHavePlayerLandblock = false;
	uint32 PlayerLandblock = 0;
	uint32 PlayerCellId = 0;
	FVector PlayerAcLocalOrigin = FVector::ZeroVector;
	bool bHavePlayerPose = false;
	FVector PlayerUeLocation = FVector::ZeroVector;
	float PlayerUeYaw = 0.0f;
	float PlayerScale = 1.0f;
	float PlayerCharacterHeadingDeg = 0.0f;

	const FAcAnimatedObjectPresentationFrameV1* FindObject(uint32 ObjectId) const
	{
		const int32* Index = ObjectIndexById.Find(ObjectId);
		return Index != nullptr && Objects.IsValidIndex(*Index) ? &Objects[*Index] : nullptr;
	}
};

/** Derived environment/streaming classification published by WorldStreamer. */
struct FWorldPresentationContextV1
{
	FPresentationSourceEpochV1 SourceEpoch;
	uint64 SourceFrameIndex = 0;
	bool bCoherent = false;
	bool bInWorld = false;
	bool bSuppressOverworld = false;
	bool bEnclosedInteriorKnown = false;
	/** No sky can show from the player's cell or the follow camera's (AcEnvCellEnclosure::IsSkyOutOfSight). */
	bool bSkyOutOfSight = false;
	bool bInEnvCell = false;
	bool bHavePlayerLandblock = false;
	uint32 PlayerLandblock = 0;
	uint32 PlayerCellId = 0;
	FVector PlayerAcLocalOrigin = FVector::ZeroVector;
	bool bHavePlayerPose = false;
	FVector PlayerUeLocation = FVector::ZeroVector;
	float PlayerUeYaw = 0.0f;
	float PlayerScale = 1.0f;
	TSet<uint32> SeenLandblocks;
};

/** Read-only handle placed in FAcFrameContextV2. */
class IAcPresentationFrameProvider
{
public:
	virtual ~IAcPresentationFrameProvider() = default;
	virtual TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe>
		GetPresentationFrame() const = 0;
	virtual TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe>
		GetWorldPresentationContext() const = 0;
};

struct FAcPresentationFrameProviderHandleV1
{
	const IAcPresentationFrameProvider* Provider = nullptr;

	TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> GetPresentationFrame() const
	{
		return Provider != nullptr ? Provider->GetPresentationFrame() : nullptr;
	}
	TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe> GetWorldPresentationContext() const
	{
		return Provider != nullptr ? Provider->GetWorldPresentationContext() : nullptr;
	}
};

/** Minimal dispatch context after the ADR 0032 coherent-frame migration. */
struct FAcFrameContextV2
{
	const AcBridgeFrame* Frame = nullptr;
	const AcAnimationPartFrame* AnimationParts = nullptr;
	/** v92 per-object part translucency paired with Frame (same frame_index), or null. */
	const AcTranslucencyFrame* Translucency = nullptr;
	/** v95 child attachments paired with Frame (same frame_index), or null. */
	const AcAttachmentFrame* Attachments = nullptr;
	FAcBridgeReader* Reader = nullptr;
	uint32 BridgeEpoch = 0;
	uint32 PlayerGuid = 0;
	class UWorld* World = nullptr;
	float DeltaTime = 0.0f;
	/** Shared monotonic observation/display clock for root motion and skeletal pose. */
	double PresentationNowSeconds = 0.0;
	double CharacterInterpolationDelaySeconds = 0.0;
	/**
	 * Modern local-player smoothing (ADR 0060, #7283): when positive, the native local player is drawn this far
	 * behind its own sim clock, so every frame interpolates between two ~30 Hz sim steps. 0 keeps the faithful
	 * presentation, which holds the newest step as retail does.
	 */
	double LocalPlayerSmoothingDelaySeconds = 0.0;
	bool bInWorld = false;
	/** The stand-in frame of the scene behind character select (#9476), not a session's. */
	bool bCharacterScene = false;
	/** Of a character scene: it only streams what may be shown later, so it takes the small budget of play. */
	bool bStreamsAhead = false;
	/** Of a character scene that streams ahead: the player is at the controls, which come first, so nothing is built. */
	bool bStreamRests = false;
	/** The rest is for the place left to be destroyed, so that must not wait for the rest to end. */
	bool bStreamClears = false;
	/** It builds under a loading screen: in larger slices, as nothing moves that they could disturb. */
	bool bStreamsCovered = false;
	FAcPresentationFrameProviderHandleV1 PresentationProvider;

	const FAcCoherentPresentationFrameV1& PresentationFrame() const
	{
		const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Value =
			PresentationProvider.GetPresentationFrame();
		check(Value.IsValid());
		return *Value;
	}

	const FWorldPresentationContextV1& WorldPresentation() const
	{
		const TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe> Value =
			PresentationProvider.GetWorldPresentationContext();
		check(Value.IsValid());
		return *Value;
	}

	/** True when ObjectId is the native local player and its modern smoothing has a sim clock to run on. */
	bool IsSmoothingLocalPlayer(uint32 ObjectId) const
	{
		const FAcCoherentPresentationFrameV1& Presentation = PresentationFrame();
		return LocalPlayerSmoothingDelaySeconds > 0.0 && Presentation.bNativeSource && ObjectId != 0 &&
			ObjectId == Presentation.PlayerGuid && Presentation.LocalPlayerSimTimeSeconds > 0.0;
	}

	/** The time an actor's root motion and skeletal pose observed this frame are stamped with. */
	double CharacterSourceTimeSeconds(uint32 ObjectId = 0) const
	{
		const FAcCoherentPresentationFrameV1& Presentation = PresentationFrame();
		return IsSmoothingLocalPlayer(ObjectId)
			? Presentation.LocalPlayerSimTimeSeconds : Presentation.SourceObservationTimeSeconds;
	}

	/** An actor's root motion and skeletal pose share the same delay and stop at the newest source observation. */
	double CharacterDisplayTimeSeconds(uint32 ObjectId = 0) const
	{
		const FAcCoherentPresentationFrameV1& Presentation = PresentationFrame();
		if (IsSmoothingLocalPlayer(ObjectId))
		{
			return FMath::Min(PresentationNowSeconds - LocalPlayerSmoothingDelaySeconds,
				Presentation.LocalPlayerSimTimeSeconds);
		}
		constexpr double NativeLocalPlayerDelaySeconds = 1.0 / 60.0;
		const bool bNativeLocalPlayer = Presentation.bNativeSource && ObjectId != 0 && ObjectId == Presentation.PlayerGuid;
		const double Delay = bNativeLocalPlayer
			? FMath::Min(CharacterInterpolationDelaySeconds, NativeLocalPlayerDelaySeconds)
			: CharacterInterpolationDelaySeconds;
		return FMath::Min(PresentationNowSeconds - Delay, Presentation.SourceObservationTimeSeconds);
	}
};
