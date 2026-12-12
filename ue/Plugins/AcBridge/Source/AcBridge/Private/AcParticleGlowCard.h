#pragma once

#include "AcParticleFacing.h"
#include "AcParticlePrograms.h"
#include "AcParticles.h"
#include "Containers/ArrayView.h"
#include "Math/Color.h"
#include "Templates/Function.h"

/**
 * Retail glow cards: lightless, otherwise empty setups whose program draws nothing but big, still
 * sprites facing the camera, faking a pool of light. Turning with the camera, they cut into the
 * geometry round them. Restored and Remastered draw them no more (ac.GlowCards 1, or Pause, shows them again);
 * their programs keep simulating, so Classic has them back at once. The same goes for every glow
 * sprite a fixture draws beside its other emitters (a torch's or lantern's halo): a fixture with its
 * own light lets the light stand in for it; a lightless one gets the glow card stand-in or its
 * remastered fixture's own light (#3727). The fixture's flame still draws. Haze cards, flat quads
 * that grow and fade, are a family of their own (AcParticleHazeCard.h).
 */
namespace AcGlowCard
{
	/** A still sprite at least a metre across, one or two at a time, facing the camera. */
	inline bool IsGlowEmitter(const FAcEmitterSpec& Spec, EAcParticleFacingMode Facing)
	{
		constexpr double StillM = .05;
		return Facing == EAcParticleFacingMode::Full && Spec.MaxParticles > 0 && Spec.MaxParticles <= 2 &&
			Spec.ParticleType == static_cast<int32>(EAcParticleType::Still) && Spec.MaxOffset < StillM &&
			Spec.A.Size() * Spec.MaxA < StillM && Spec.B.Size() * Spec.MaxB < StillM && Spec.C.Size() * Spec.MaxC < StillM &&
			FMath::Max(Spec.StartScale, Spec.FinalScale) >= 1.f;
	}

	/** Whether Script, and every script it calls, creates sprites and only glow sprites. */
	bool DrawsOnlyGlow(const FAcParticleProgramLibrary& Programs, uint32 Script,
		TFunctionRef<EAcParticleFacingMode(uint32 GfxId)> FacingOf);

	/** The first operation in Script, or a script it calls, that creates a glow sprite; null if none. */
	const FAcParticleOperation* FindGlow(const FAcParticleProgramLibrary& Programs, uint32 Script,
		TFunctionRef<EAcParticleFacingMode(uint32 GfxId)> FacingOf);

	/** Whether glow cards draw under this Effects rendition (Classic, or ac.GlowCards 1). */
	bool AreShown(uint8 EffectsRendition);

	/** A card texture's colour: its texels' mean, weighted by brightness and alpha, at full value (its
	 *  brightest channel 1). Black when no texel is lit (retail's darkness card is black). False, leaving
	 *  OutTint alone, when there are no texels. */
	bool MeasureTint(TArrayView<const FColor> Texels, FLinearColor& OutTint);

	/** Whether a server object's native emitter draws a glow sprite that gives way, as its static twin's does
	 *  (#4705): an object settled in place (AC_OBJ_STATIC_PLACEMENT: a fixture, a placed decoration). A creature,
	 *  the player and anything still moving (a projectile) keep their sprites. */
	bool IsServerFixtureGlow(uint32 ObjectFlags, const FAcEmitterSpec& Spec, EAcParticleFacingMode Facing);

	/** Pause flips ac.GlowCards (an A/B review key, AcReviewHotkey) unless the player bound Pause;
	 *  development builds only. Called once per effects tick. */
	void PollHotkey(class UWorld* World);
}
