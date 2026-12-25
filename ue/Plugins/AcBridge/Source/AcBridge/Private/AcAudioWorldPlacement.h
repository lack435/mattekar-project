#pragma once

#include "AcPresentationFrame.h"
#include "Util/AcFrameMath.h"

enum class EAcWorldSoundPlacement : uint8
{
	Center,
	ClientResolved,
	Mirrored,
	Published,
	Missing,
};

struct FAcWorldSoundPlacement
{
	EAcWorldSoundPlacement Kind = EAcWorldSoundPlacement::Missing;
	FVector Location = FVector::ZeroVector;
};

// Audio needs a position, not a resident actor. Mirror spawns are budgeted, so a
// placed object can already be published while its actor waits for a later tick.
// Prefer the actor's rendered pose (interpolation and attachment overrides included),
// then the current coherent publication. Never cache a position across world changes.
inline FAcWorldSoundPlacement ResolveAcWorldSoundPlacement(uint32 ObjectId, uint32 Flags,
	const FVector* MirroredLocation, const FAcCoherentPresentationFrameV1& Frame,
	const FIntVector& WorldOrigin)
{
	if ((Flags & AC_SOUND_FROM_CENTER) != 0u)
	{
		return { EAcWorldSoundPlacement::Center, FVector::ZeroVector };
	}
	if (ObjectId == 0u)
	{
		return { EAcWorldSoundPlacement::ClientResolved, FVector::ZeroVector };
	}
	if (MirroredLocation)
	{
		return { EAcWorldSoundPlacement::Mirrored, *MirroredLocation };
	}
	if (Frame.bCoherent && Frame.bInWorld && Frame.bObjectTableComplete)
	{
		if (const FAcAnimatedObjectPresentationFrameV1* Published = Frame.FindObject(ObjectId))
		{
			const AcObject& Object = Published->Object;
			if (Object.cell_id != 0u && FMath::IsFinite(Object.origin.x) &&
				FMath::IsFinite(Object.origin.y) && FMath::IsFinite(Object.origin.z))
			{
				const FVector AcWorld(
					static_cast<float>((Object.cell_id >> 24) & 0xFFu) * AcUtil::AcLandblockMeters + Object.origin.x,
					static_cast<float>((Object.cell_id >> 16) & 0xFFu) * AcUtil::AcLandblockMeters + Object.origin.y,
					Object.origin.z);
				return { EAcWorldSoundPlacement::Published, AcUtil::AcWorldToUe(AcWorld, WorldOrigin) };
			}
		}
	}
	return {};
}

/** Whether a sound with no placement should wait for the next frame. The native worker keeps receiving after this
 *  tick's copy of its state, so the ring can hold the sound of an object that copy does not (#9457). A sound the
 *  frame already covers has lost its emitter. */
inline bool IsAcSoundNewerThanFrame(uint64 SoundFrameIndex, const FAcCoherentPresentationFrameV1& Frame)
{
	return Frame.bNativeSource && SoundFrameIndex > Frame.SourceFrameIndex;
}
