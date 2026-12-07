#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Color.h"

/** What a native emitter is to the casting windup (#4742 S4; docs/spell-effects.md). */
struct FAcSpellCastingClaim
{
	enum class EKind : uint8
	{
		None,
		/** One of the windup's own emitters, which the windup look draws in place of: the stage that adds it. */
		Stage,
		/** Rides a caster's hand (the hand trail every cast gesture draws): read for where the hands are, and drawn by
		 *  the windup look in its place. */
		Hand,
	};
	EKind Kind = EKind::None;
	/** The windup stage that first creates it, 0 for the first of ten to 1 for the tenth. */
	float Stage = 0.0f;
	/** One of the purple set (levels VII and VIII), not the white (I to VI). */
	bool bPurple = false;

	bool IsStage() const { return Kind == EKind::Stage; }
	bool IsHand() const { return Kind == EKind::Hand; }
};

/**
 * Resources/Effects/spell_casting_v1.json (written by `py -m tools.spell_effect_survey --casting --row windup`): the
 * windup look's system and edge tints, the windup animations and their length, the emitters each windup stage
 * (MagicPowerUp01..10 and the Purple set) adds, and the hand emitters. The windup's emitters are animation hooks no
 * script creates, so they are claimed by emitter.
 */
class FAcSpellCastingTable
{
public:
	/** False, with OutError and an empty table, when Json is not a spell casting table. */
	bool LoadFromString(const FString& Json, FString& OutError);

	FAcSpellCastingClaim Classify(uint32 InfoId) const;
	/** The windup look's system; empty when the table did not load. */
	const FString& GetSystemPath() const { return SystemPath; }
	/** The orb's edge colour (linear) for the white or the purple set. */
	const FLinearColor& GetEdgeTint(bool bPurple) const { return bPurple ? PurpleTint : WhiteTint; }
	/** The last frame of a windup animation (its tenth stage's reach), or 0 when AnimId is none: a caster's frame in
	 *  it, over this, is how far its windup has gone. */
	float GetWindupFrames(uint32 AnimId) const
	{
		const float* Frames = AnimId ? Animations.Find(AnimId) : nullptr;
		return Frames ? *Frames : 0.0f;
	}

	/** Resources/Effects/spell_casting_v1.json in the AcBridge plugin; empty if the plugin is not found. */
	static FString ShippedPath();
	/** The shipped table, read on first use; empty (every windup stays retail) when it is missing or malformed. */
	static const FAcSpellCastingTable& Shipped();
	/** Read the shipped table again (ac.SpellEffectsTableReload). False, with OutError, when it is missing or
	 *  malformed; the one in use is then kept. */
	static bool ReloadShipped(FString& OutError);

private:
	FString SystemPath;
	FLinearColor WhiteTint{FLinearColor::White};
	FLinearColor PurpleTint{FLinearColor::White};
	TMap<uint32, FAcSpellCastingClaim> Emitters;
	TMap<uint32, float> Animations;
};
