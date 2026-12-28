// The creature-cue dispatch, the servant accents and the original families' cues (Lugian,
// Virindi, Banderling, Golem, Tusker, and the short Drudge, Insect, Beast, Undead and Other
// figures). Later families live by kind: AcMusicCreatureCuesBeasts.cpp, ...Folk.cpp and
// ...Uncanny.cpp.

#include "AcMusicRenderer.h"

// A cue's high tone, an octave lower where a score's key lifts it past its instrument's reach:
// the eight semitones over its highest recording that FAcMusicSampleBank::Find allows.
static int32 GetToneInReach(int32 RootMidi, int32 Tone, int32 HighestRecordingMidi)
{
	return RootMidi + Tone <= HighestRecordingMidi + 8 ? Tone : Tone - 12;
}

// The insect's high harp glint: a D two octaves and a fifth up (the harp's highest recording is
// D5, MIDI 74).
static int32 GetInsectHarpTone(int32 RootMidi)
{
	return GetToneInReach(RootMidi, 31, 74);
}

void FAcMusicRenderer::AddCreatureCue(EAcMusicCreature Family, uint64 Bar, int32 Eighth, float GainScale)
{
	switch (Family)
	{
	case EAcMusicCreature::Lugian: AddLugianCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Virindi: AddVirindiCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Banderling: AddBanderlingCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Golem: AddGolemCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Tusker: AddTuskerCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Shadow: AddShadowCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Grievver: AddGrievverCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Tumerok: AddTumerokCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Monouga: AddMonougaCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Burun: AddBurunCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Mosswart: AddMosswartCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Idol: AddIdolCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Olthoi: AddOlthoiCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Shreth: AddShrethCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Armoredillo: AddArmoredilloCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Wisp: AddWispCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Sclavus: AddSclavusCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Rat: AddRatCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Moarsman: AddMoarsmanCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Elemental: AddElementalCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::HollowMinion: AddHollowMinionCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Simulacrum: AddSimulacrumCue(Bar, Eighth, GainScale); return;
	// The touched play as hollow minions; the value stays so console choices keep their numbers.
	case EAcMusicCreature::Touched: AddHollowMinionCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Niffis: AddNiffisCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Reedshark: AddReedsharkCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Crystal: AddCrystalCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Ursuin: AddUrsuinCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Gromnie: AddGromnieCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::ShallowsShark: AddShallowsSharkCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::ViamontianKnight: AddViamontianKnightCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Slithis: AddSlithisCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Eater: AddEaterCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Zefir: AddZefirCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Mattekar: AddMattekarCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Carenzi: AddCarenziCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Remoran: AddRemoranCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Ruschk: AddRuschkCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Mite: AddMiteCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Chittick: AddChittickCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Thrungus: AddThrungusCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Mukkir: AddMukkirCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Knath: AddKnathCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Fiun: AddFiunCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::GearKnight: AddGearKnightCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Margul: AddMargulCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Siraluun: AddSiraluunCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Harvest: AddHarvestCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Toys: AddToysCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Snowman: AddSnowmanCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::FireElemental: AddFireElementalCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::FrostElemental: AddFrostElementalCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::LightningElemental: AddLightningElementalCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::AcidElemental: AddAcidElementalCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Outlaw: AddOutlawCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Anekshay: AddAnekshayCue(Bar, Eighth, GainScale); return;
	case EAcMusicCreature::Gurog: AddGurogCue(Bar, Eighth, GainScale); return;
	default: break;
	}
	if (Eighth != 0 || Bar % 2 != 0)
	{
		return;
	}
	switch (Family)
	{
	case EAcMusicCreature::Drudge:
		AddVoice(ETimbre::PizzicatoCello, -12, 0.065f * GainScale, 0.8f, 0.0f, false, ELayer::Creature);
		break;
	case EAcMusicCreature::Insect:
		AddVoice(ETimbre::Harp, GetInsectHarpTone(ScoreParameters.RootMidi), 0.023f * GainScale, 0.6f, 0.65f, false, ELayer::Creature);
		break;
	case EAcMusicCreature::Beast:
		AddVoice(ETimbre::Drum, -12, 0.065f * GainScale, 0.8f, -0.2f, false, ELayer::Creature);
		break;
	case EAcMusicCreature::Undead:
		AddVoice(ETimbre::Flute, 7, 0.040f * GainScale, 2.0f, 0.5f, false, ELayer::Creature);
		break;
	default:
		AddVoice(ETimbre::PizzicatoCello, 7, 0.04f * GainScale, 1.0f, 0.2f, false, ELayer::Creature);
		break;
	}
}

void FAcMusicRenderer::AddLugianCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Weight rather than a tune: three low strokes on the tonic and fifth carry no third,
	// so they sit under every regional mode. Danger adds a bowed half-step grind, which
	// matches the lowered second of the danger palettes, and an occasional soft gong.
	if (Bar % 2 == 0 && Eighth < 3)
	{
		AddVoice(ETimbre::Timpani, Eighth == 1 ? -5 : 0, (Eighth == 0 ? 0.072f : 0.046f) * GainScale, 1.6f, -0.15f, false, ELayer::Creature);
	}
	if (Bar % 2 == 1 && Eighth == 0)
	{
		AddVoice(ETimbre::BassDrum, 0, 0.052f * GainScale, 1.4f, 0.1f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 4 == 1 && Eighth == 0)
	{
		// Sho's danger palette keeps its second, so it hears an open fifth instead.
		const int32 Grind = ScoreParameters.Region == EAcMusicRegion::Sho ? -5 : -11;
		AddVoice(ETimbre::Bowed, -12, 0.030f * GainScale, 2.4f, -0.3f, false, ELayer::Creature);
		AddVoice(ETimbre::Bowed, Grind, 0.024f * GainScale, 2.4f, 0.3f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 8 == 0 && Eighth == 0)
	{
		AddVoice(ETimbre::Gong, 0, 0.032f * GainScale, 4.0f, 0.0f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddVirindiCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// Calm and watchful: a few floating glass and bowed-vibraphone tones on open intervals
	// (tonic, second, fourth, fifth; no third), one choice per eight-bar span so it never
	// loops exactly. These sit near the in-tune D glass. Danger is where the alien colour
	// arrives: the water-tuned G# glass a flat tritone away, and a low bowed semitone rub
	// on the tonic and the danger palettes' lowered second (an open fifth in Sho).
	static constexpr int32 GlassTones[4] = {36, 43, 38, 41};
	static constexpr int32 BarTones[2] = {19, 24};
	const uint32 Span = Variation(Bar / 8);
	const float Side = (Span & 4u) != 0 ? -0.4f : 0.4f;
	if (Eighth == 0 && Bar % 8 == 0)
	{
		const int32 Glass = GlassTones[Span & 3u];
		const int32 Tone = bDarkMode && Glass % 12 == 2 ? Glass - 1 : Glass;
		// The glass's highest recording is D6 (MIDI 86).
		AddVoice(ETimbre::WineGlass, GetToneInReach(ScoreParameters.RootMidi, Tone, 86), 0.026f * GainScale, 6.0f, Side, false, ELayer::Creature);
	}
	if (Eighth == 0 && Bar % 8 == 4)
	{
		AddVoice(ETimbre::BowedVibraphone, BarTones[(Span >> 3) & 1u], 0.018f * GainScale, 5.0f, -Side,
			false, ELayer::Creature);
	}
	if (bThreatened && Eighth == 0 && Bar % 4 == 2)
	{
		AddVoice(ETimbre::WineGlass, 30, 0.020f * GainScale, 4.5f, -Side, false, ELayer::Creature);
	}
	if (bThreatened && Eighth == 0 && Bar % 4 == 1)
	{
		const int32 Rub = ScoreParameters.Region == EAcMusicRegion::Sho ? 19 : 13;
		AddVoice(ETimbre::BowedVibraphone, 12, 0.020f * GainScale, 3.5f, -0.25f, false, ELayer::Creature);
		AddVoice(ETimbre::BowedVibraphone, Rub, 0.016f * GainScale, 3.5f, 0.25f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddBanderlingCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A restless troop: hollow log knocks in an uneven figure, a new one every two bars,
	// unlike the Beast drum's steady stride. Unpitched, so it sits under every mode.
	// Danger adds a guiro scrape.
	static constexpr int32 Figures[4][3] = {{0, 2, 3}, {0, 1, 4}, {0, 3, 4}, {0, 2, 5}};
	if (Bar % 2 == 0)
	{
		const int32 (&Figure)[3] = Figures[Variation(Bar / 2) & 3u];
		for (int32 Index = 0; Index < 3; ++Index)
		{
			if (Eighth == Figure[Index])
			{
				AddVoice(ETimbre::Wood, 0, (Index == 0 ? 0.100f : 0.070f) * GainScale, 0.2f,
					Index == 1 ? 0.45f : -0.35f, false, ELayer::Creature);
			}
		}
	}
	if (bThreatened && Bar % 4 == 3 && Eighth == 0)
	{
		AddVoice(ETimbre::Guiro, 0, 0.026f * GainScale, 0.7f, 0.3f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddGolemCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A construct's tread: a low tuba stamp on the tonic and a heavier one on the fifth
	// below every other bar, with a quiet anvil ring between, never a tune. No third.
	// Danger grinds the tonic against the lowered second (an open fifth in Sho) and
	// answers the anvil.
	if (Bar % 2 == 0 && Eighth == 0)
	{
		AddVoice(ETimbre::Tuba, -12, 0.070f * GainScale, 0.6f, -0.1f, false, ELayer::Creature);
	}
	if (Bar % 2 == 0 && Eighth == 3)
	{
		AddVoice(ETimbre::Tuba, -17, 0.060f * GainScale, 0.7f, -0.2f, false, ELayer::Creature);
	}
	if (Bar % 4 == 1 && Eighth == 0)
	{
		AddVoice(ETimbre::Anvil, 0, 0.018f * GainScale, 1.2f, 0.35f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 4 == 3 && Eighth == 0)
	{
		const int32 Grind = ScoreParameters.Region == EAcMusicRegion::Sho ? -5 : -11;
		AddVoice(ETimbre::Tuba, Grind, 0.050f * GainScale, 0.6f, 0.2f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 4 == 1 && Eighth == 2)
	{
		AddVoice(ETimbre::Anvil, 0, 0.012f * GainScale, 1.0f, -0.35f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddTuskerCue(uint64 Bar, int32 Eighth, float GainScale)
{
	// A low growl rather than a stride: a cello-tremolo rumble on the tonic every other
	// bar, answered on the fourth above it. No third. Danger adds a snorting horn on the fifth.
	if (Bar % 2 == 0 && Eighth == 0)
	{
		AddVoice(ETimbre::CelloTremolo, -12, 0.042f * GainScale, 1.3f, 0.2f, false, ELayer::Creature);
	}
	if (Bar % 4 == 1 && Eighth == 3)
	{
		AddVoice(ETimbre::CelloTremolo, -7, 0.027f * GainScale, 0.9f, -0.2f, false, ELayer::Creature);
	}
	if (bThreatened && Bar % 4 == 2 && Eighth == 0)
	{
		AddVoice(ETimbre::Horn, -5, 0.036f * GainScale, 0.7f, -0.25f, false, ELayer::Creature);
	}
}

void FAcMusicRenderer::AddServantAccent(uint64 Bar, int32 Eighth)
{
	// A servant is heard, not featured: one thin gesture every four bars on a weak beat,
	// clear of the leader's downbeats and at about half the servant's own cue level.
	// Like every cue it has no third, so it sits under any leader.
	const int32 WeakBeat = NormalizedEighthsPerBar() == 8 ? 4 : 3;
	if (Bar % 4 != 3 || Eighth != WeakBeat)
	{
		return;
	}
	switch (ScoreParameters.Servant)
	{
	case EAcMusicCreature::Drudge:
		AddVoice(ETimbre::PizzicatoCello, -12, 0.032f, 0.8f, -0.3f, false, ELayer::Creature);
		break;
	case EAcMusicCreature::Tusker:
		AddVoice(ETimbre::CelloTremolo, -12, 0.030f, 1.0f, 0.3f, false, ELayer::Creature);
		break;
	case EAcMusicCreature::Insect:
		AddVoice(ETimbre::Harp, GetInsectHarpTone(ScoreParameters.RootMidi), 0.026f, 0.6f, 0.6f, false, ELayer::Creature);
		break;
	case EAcMusicCreature::Grievver:
		AddVoice(ETimbre::ViolinSpiccato, 19, 0.030f, 0.3f, 0.45f, false, ELayer::Creature);
		AddVoice(ETimbre::ViolinSpiccato, 24, 0.024f, 0.3f, 0.45f, false, ELayer::Creature, NormalizedEighthSeconds());
		break;
	case EAcMusicCreature::Mosswart:
		AddVoice(ETimbre::BassoonStaccato, -12, 0.028f, 0.4f, -0.3f, false, ELayer::Creature);
		break;
	case EAcMusicCreature::Eater:
		// One or two quiet stabs snapping at the Fiun's heels.
	{
		const uint32 Figure = Variation(Bar * 13 + 5);
		AddEaterBurst(Figure, 1 + static_cast<int32>(Figure & 1u), 0.018f, false);
		break;
	}
	case EAcMusicCreature::HollowMinion:
	case EAcMusicCreature::Touched:
		AddVoice(ETimbre::Saxello, 12, 0.020f, 0.9f, 0.3f, false, ELayer::Creature);
		break;
	case EAcMusicCreature::Simulacrum:
		AddVoice(ETimbre::MbiraNyunga, 7, 0.060f, 1.0f, -0.3f, false, ELayer::Creature);
		break;
	default:
		break;
	}
}
