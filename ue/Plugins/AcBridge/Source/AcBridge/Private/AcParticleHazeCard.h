#pragma once

#include "AcParticleFacing.h"
#include "AcParticlePrograms.h"
#include "AcParticles.h"
#include "Templates/Function.h"

class UMaterialInstanceDynamic;

/**
 * Retail haze cards come in three kinds. A haze layer is a field of flat, horizontal quads a static
 * scatters metres round itself (the olthoi tunnels' magenta wash, the markers 0x02000692-0x02000696
 * in five tints), each growing from a speck to several metres while it fades out, so the room seems
 * to hold layers of drifting coloured haze; flat, they slice through the walls and floor they cross,
 * and seen edge-on they draw as streaks. A haze column is a ring of camera-facing sprites born
 * round a static that rise slowly, wobbling, swelling from specks to several metres and fading (a
 * glowing mist over a well or a pool, the markers 0x0200067B-0x0200067E, 0x02000690 and 0x02000691
 * in six tints). A haze bank is a column's sprites born already metres wide and faint round one
 * spot, a pale mist filling a crypt round its marker (setup 0x020003FF and four siblings, emitters
 * 0x32000138-0x3200013F). A haze whirl is a cloud churning through a dungeon room: sprites born at
 * one spot circle it metres wide while they rise through the room, swell to eight or ten metres and
 * fade (setup 0x0200147E in 0x00F1's rooms, #5039, and its family of nine setups in six tints).
 * Haze stands indoors and out (the Holtburg standing stones hold a blue layer); a whirl stands in
 * indoors only, since outdoors the same emitters read as rolling smoke banks and plumes.
 * Unlike glow cards (AcParticleGlowCard.h) Classic and Restored keep them as they are.
 * Remastered draws them no more: UAcHazeCardComponent keeps lasting haze where they
 * scatter, lenses of glowing air (M_AcRemasteredHaze over AcGlowLens, built by
 * ue/Tools/remastered_haze.py) that are always there and slowly drift, swell and thin, rather than
 * retail's quads that bloom and vanish in seconds. ac.HazeCards 1, or Shift+F1, shows retail's
 * quads again; their programs keep simulating, so a switch back is immediate.
 */
enum class EAcHazeKind : uint8
{
	None,
	/** Flat horizontal quads lying in layers. */
	Layer,
	/** Camera-facing sprites rising in a column. */
	Column,
	/** Camera-facing sprites born large and faint round one spot, rising slowly: a bank of mist. */
	Bank,
	/** Camera-facing sprites circling one spot metres wide as they rise: a churning cloud. */
	Whirl,
};

/** How a haze that retail's builders made strong stands in a dungeon (#8609), where the usual look of its
 *  kind is too faint: its glow (over its kind's strength), its height and width over the usual, and its
 *  tint, purer than the texture's mean, which reads pale once the light adds up. */
struct FAcHazeLook
{
	float Glow = 1.f;
	float Height = 1.f;
	float Size = 1.f;
	FLinearColor Tint{FLinearColor::White};
	/** Few, strong lenses: large ones overlap over the whole view, and each costs frame time. */
	bool bFewLenses = false;
	/** Lies flat as a level sheet where its marker hangs high over the floor. */
	bool bLiesFlatHigh = false;
};

namespace AcHazeCard
{
	/** Whether an emitter's sprites gather out of clear air rather than swell and fade: born clear,
	 *  they shrink as they thicken. Only a whirl may (HazeKind); its stand-in runs backwards. */
	inline bool IsGatheringWhirl(const FAcEmitterSpec& Spec)
	{
		return Spec.StartScale > Spec.FinalScale && Spec.StartTrans >= .9f;
	}

	/** Which kind of haze an emitter draws, if any. All are many sprites that grow to several metres
	 *  and fade out over seconds while drifting no faster than a slow walk.
	 *  - A layer: world-fixed quads scattered at least a metre round their static, LocalVelocity only
	 *    (its motion is the offset plus A times age, so A alone is its speed; other types accelerate
	 *    or orbit by B and C and are effects).
	 *  - A column: camera-facing sprites born as specks across a ring at least a metre round their
	 *    static, LocalVelocity or Swarm (a Swarm sprite also wobbles by C round that path, bounded
	 *    here), whose drift is mostly and always upward. Retail's smoke plumes rise from one spot; a
	 *    column is born across a ring.
	 *  - A bank: camera-facing sprites that move as a column's do but are born already metres across
	 *    and already faint, so wherever they are born they fill the air round their static at once
	 *    (the pale crypt mist 0x32000138, #4762). A sprite born large and solid is a puff or a blast.
	 *  - A whirl: camera-facing Swarm sprites that rise as a column's do, up to twice as fast, while they
	 *    circle level round their static wider than a column's wobble, born at least half clear (the
	 *    churning clouds 0x32000563/0x32000564, #5039). Or the same cloud run backwards: sprites born
	 *    clear and metres wide that shrink into a tighter or faster circle as they gather out of the air
	 *    (0x3200052C/0x3200052D, beside the churning clouds). Sprites flung round a sphere are an effect.
	 *  Every other kind swells and fades out; only a whirl may instead gather out of clear air. */
	inline EAcHazeKind HazeKind(const FAcEmitterSpec& Spec, EAcParticleFacingMode Facing)
	{
		constexpr float DriftMetresPerSecond = .5f;
		constexpr float WhirlRiseMetresPerSecond = 1.f;
		constexpr float WobbleMetres = 3.5f;
		constexpr float WhirlLevelShare = .25f;
		constexpr float WhirlStartTrans = .5f;
		constexpr float BankStartScale = 3.f;
		constexpr float BankStartTrans = .5f;
		const auto Reach = [](const FVector& Vector, float Min, float Max)
		{
			return Vector.Size() * FMath::Max(FMath::Abs(Min), FMath::Abs(Max));
		};
		const float Drift = Reach(Spec.A, Spec.MinA, Spec.MaxA);
		const bool bSwells = Spec.FinalScale > Spec.StartScale && Spec.FinalTrans >= .9f;
		const bool bGathers = IsGatheringWhirl(Spec);
		const bool bHazy = Spec.MaxParticles >= 4 && Spec.Lifespan >= 3. &&
			FMath::Max(Spec.StartScale, Spec.FinalScale) >= 3.f && (bSwells || bGathers) && Drift <= WhirlRiseMetresPerSecond;
		if (!bHazy) { return EAcHazeKind::None; }
		const bool bSlow = Drift <= DriftMetresPerSecond;
		const int32 Type = Spec.ParticleType;
		const bool bScattered = Spec.MaxOffset >= 1.f;
		if (bSwells && bSlow && bScattered && Facing == EAcParticleFacingMode::Fixed &&
			Type == static_cast<int32>(EAcParticleType::LocalVelocity))
		{
			return EAcHazeKind::Layer;
		}
		const bool bSwarm = Type == static_cast<int32>(EAcParticleType::Swarm);
		const bool bRising = Spec.A.Z > 0. && Spec.MinA > 0.f && Spec.MaxA > 0.f &&
			Spec.A.Z >= FVector2D(Spec.A.X, Spec.A.Y).Size();
		if (Facing != EAcParticleFacingMode::Full || !bRising) { return EAcHazeKind::None; }
		const float Wobble = Reach(Spec.C, Spec.MinC, Spec.MaxC);
		const bool bLevel = FMath::Abs(Spec.C.Z) <= WhirlLevelShare * FVector2D(Spec.C.X, Spec.C.Y).Size();
		if (bSwarm && bLevel && bGathers && Wobble > 0.f && (Wobble > WobbleMetres || !bSlow))
		{
			return EAcHazeKind::Whirl;
		}
		if (bSwarm && Wobble > WobbleMetres)
		{
			return bLevel && bSwells && Spec.StartTrans >= WhirlStartTrans ? EAcHazeKind::Whirl : EAcHazeKind::None;
		}
		const bool bDrifting = Type == static_cast<int32>(EAcParticleType::LocalVelocity) || bSwarm;
		if (!bSwells || !bSlow || !bDrifting) { return EAcHazeKind::None; }
		if (bScattered && Spec.StartScale <= .5f) { return EAcHazeKind::Column; }
		if (Spec.StartScale >= BankStartScale && Spec.StartTrans >= BankStartTrans) { return EAcHazeKind::Bank; }
		return EAcHazeKind::None;
	}

	inline bool IsHazeEmitter(const FAcEmitterSpec& Spec, EAcParticleFacingMode Facing)
	{
		return HazeKind(Spec, Facing) != EAcHazeKind::None;
	}

	/** The first operation in Script, or a script it calls, that creates a haze emitter; null if none. */
	const FAcParticleOperation* FindHaze(const FAcParticleProgramLibrary& Programs, uint32 Script,
		TFunctionRef<EAcParticleFacingMode(uint32 GfxId)> FacingOf);

	/** How far (m) a whirl's sprites circle from their path at most: the wider level axis of C at its
	 *  largest scale. Zero for an emitter that is no whirl. */
	float WhirlRadiusMetres(const FAcEmitterSpec& Spec);

	/** How fast a whirl's sprites circle their path at each end of retail's per-sprite B scale (radians per
	 *  second, signed, as an angle about world up in Unreal's frame); a sprite's scale lies between MinB and
	 *  MaxB, so its spin lies between the two, and a range crossing zero holds both turns and the still.
	 *  Retail's Swarm offset is (cos(s B.X t) C.X, sin(s B.Y t) C.Y), s the sprite's B scale (a negative C
	 *  scale turns both axes, so it only shifts the phase). It turns from +x toward +y in AC's frame when
	 *  C.X, C.Y and s B.Y share a sign; AC's y is Unreal's -y, so there the angle runs negative, the same
	 *  turn on screen. */
	inline void WhirlSpin(const FAcEmitterSpec& Spec, float& OutAtMinB, float& OutAtMaxB)
	{
		const float Rate = static_cast<float>(FMath::Max(FMath::Abs(Spec.B.X), FMath::Abs(Spec.B.Y)));
		const float Handed = -FMath::Sign(static_cast<float>(Spec.C.X * Spec.C.Y * Spec.B.Y)) * Rate;
		OutAtMinB = Handed * Spec.MinB;
		OutAtMaxB = Handed * Spec.MaxB;
	}

	/** The haze emitter in Script, or a script it calls, whose sprites circle widest, if any is a
	 *  whirl: a whirl fixture pairs a narrow emitter with a wide one, and its haze fills the wider. */
	const FAcEmitterSpec* FindWidestWhirl(const FAcParticleProgramLibrary& Programs, uint32 Script,
		TFunctionRef<EAcParticleFacingMode(uint32 GfxId)> FacingOf);

	/** Whether a program's haze card stands in where it stands (ParentCellId): a whirl only indoors. */
	inline bool StandsInAt(EAcHazeKind Kind, uint32 ParentCellId)
	{
		return Kind != EAcHazeKind::None && (Kind != EAcHazeKind::Whirl || (ParentCellId & 0xFFFF) >= 0x100);
	}

	/** The dungeon look of the haze marker SetupId placed in CellId; null for one that keeps its kind's
	 *  usual look: blue and green layers, the grey whirl, and everything outdoors. */
	const FAcHazeLook* FindDungeonLook(uint32 SetupId, uint32 CellId);

	/** Whether retail haze cards draw under this Effects rendition (Classic and Restored, or ac.HazeCards 1). */
	bool AreShown(uint8 EffectsRendition);

	/** Whether a haze quad (GfxId) has a Remastered stand-in: a measured tint. The near-black variant
	 *  and any quad not measured keep retail's quads in every rendition. */
	bool HasStandIn(uint32 GfxId);

	/** Whether an emitter's sprites give way to a program's stand-in drawing StandInKind of haze: only a
	 *  measured haze of that same kind does, so a haze the stand-in does not draw keeps retail's. */
	inline bool GivesWayTo(const FAcEmitterSpec& Spec, EAcParticleFacingMode Facing, EAcHazeKind StandInKind)
	{
		return StandInKind != EAcHazeKind::None && HasStandIn(Spec.GfxId) && HazeKind(Spec, Facing) == StandInKind;
	}

	/** The soft haze a haze quad (GfxId) draws as in Remastered, tinted as its retail texture, owned
	 *  by Outer; null for a quad with no measured tint (it keeps retail's look) or no material. */
	UMaterialInstanceDynamic* CreateStandInMaterial(UObject& Outer, uint32 GfxId);

	/** How much brighter a haze whirl's sprite (GfxId) is than the brightest haze variant, which its
	 *  tint's full value stands for: the whirl's glow keeps that, so its tints stay as bright against
	 *  each other as retail's sprites. 1 for any other quad. */
	float WhirlBrightness(uint32 GfxId);

	/** Apply the lens look and live multipliers. Return the material's height over width
	 *  so the mesh and shader use the same shape. */
	float TuneStandInMaterial(UMaterialInstanceDynamic& Material, EAcHazeKind Kind, bool bOutdoor,
		float Brightness = 1.f, float HeightScale = 1.f, float DriftScale = 1.f);

	/** Shift+F1 flips ac.HazeCards (an A/B review key, AcReviewHotkey) unless the player bound it;
	 *  development builds only. Called once per effects tick. */
	void PollHotkey(class UWorld* World);
}
