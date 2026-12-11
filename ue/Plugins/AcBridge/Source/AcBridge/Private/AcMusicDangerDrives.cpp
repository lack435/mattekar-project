// The danger layer: the drive's twenty-bar arc, the pool of drives that can play it and the
// once-per-engagement stinger. Every drive keeps the arc's bass line, figures, weights and
// intensity; only the instruments, the climax and the stinger differ. Split from
// AcMusicRenderer.cpp.

#include "AcMusicDangerDrives.h"
#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"
#include "AcMusicScoreRouting.h"

#include "Math/UnrealMathUtility.h"

namespace
{
	// One bar of the danger drive's arc: its bass note, rhythmic figure and weight.
	enum class EAcDriveFigure : uint8 { Rest, Pulse, Gallop, Drive, Hammer };
	struct FAcDriveBar
	{
		int32 Bass = -12;
		EAcDriveFigure Figure = EAcDriveFigure::Rest;
		float Weight = 0.0f;
		bool bClimax = false;
	};
}

// The drive is phrased, not looped: two eight-bar climbs through the dark palette to a
// climax, a turnaround, then a four-bar breath in which it drops out even while danger
// holds, before the next arc. Bass is relative to the tonic: D, E-flat, F, A, C, D.
static constexpr int32 AcDriveArcBars = 20;
static FAcDriveBar GetAcDriveBar(int32 ArcBar)
{
	using EF = EAcDriveFigure;
	static constexpr FAcDriveBar Arc[AcDriveArcBars] =
	{
		{-12, EF::Gallop, 0.70f}, {-12, EF::Gallop, 0.75f}, {-11, EF::Gallop, 0.80f}, {-11, EF::Drive, 0.85f},
		{-9, EF::Drive, 0.90f}, {-5, EF::Drive, 1.00f}, {0, EF::Hammer, 1.10f, true}, {-2, EF::Gallop, 0.80f},
		{-12, EF::Hammer, 0.80f}, {-11, EF::Gallop, 0.85f}, {-9, EF::Gallop, 0.90f}, {-5, EF::Drive, 0.95f},
		{-2, EF::Drive, 1.00f}, {0, EF::Drive, 1.05f}, {0, EF::Hammer, 1.15f, true}, {-5, EF::Gallop, 0.80f},
		{-12, EF::Pulse, 0.50f}, {-12, EF::Rest, 0.0f}, {-12, EF::Pulse, 0.40f}, {-12, EF::Rest, 0.0f}
	};
	return Arc[((ArcBar % AcDriveArcBars) + AcDriveArcBars) % AcDriveArcBars];
}

EAcMusicDangerDrive GetAcMusicRegionalDrive(EAcMusicNamedRegion Region)
{
	switch (Region)
	{
	case EAcMusicNamedRegion::MaraeLassel:
	case EAcMusicNamedRegion::AphusLassel:
	case EAcMusicNamedRegion::HalaetanIsles: return EAcMusicDangerDrive::WarDrums;
	case EAcMusicNamedRegion::SingularityCaul:
	case EAcMusicNamedRegion::DarkIsle: return EAcMusicDangerDrive::TremoloDread;
	case EAcMusicNamedRegion::NorthernDirelands: return EAcMusicDangerDrive::SpanishCompas;
	default: return EAcMusicDangerDrive::None;
	}
}

bool IsAcMusicRegionalDriveExclusive(EAcMusicNamedRegion Region)
{
	return Region == EAcMusicNamedRegion::NorthernDirelands;
}

void GetAcNorthernDirelandsHarmony(int32 Track, uint64 Bar, int32 EighthOfBar, bool bDark,
	int32 (&OutTones)[3], int32& OutBass)
{
	struct FAcSpanishChord
	{
		int32 Tones[3];
		int32 Bass;
	};
	static constexpr FAcSpanishChord AndalusianChords[6] =
	{
		{{0, 7, 15}, -12},   // Dm
		{{-2, 5, 14}, -14},  // C
		{{-4, 3, 12}, -16},  // Bb
		{{-5, 11, 17}, -17}, // A7
		{{-7, 0, 8}, -19},   // Gm
		{{1, 5, 13}, -11}    // Eb
	};
	static constexpr FAcSpanishChord WashChords[4] =
	{
		{{0, 7, 16}, -12}, // D major (darkens F# -> F)
		{{1, 5, 13}, -11}, // Eb
		{{0, 5, 8}, -19},  // Gm
		{{1, 5, 10}, -14}  // Cm
	};
	auto ApplyDark = [&](const FAcSpanishChord& Chord, bool bWashMode)
	{
		auto Shift = [&](int32 Semitones)
		{
			if (!bDark)
			{
				return Semitones;
			}
			const int32 PitchClass = (Semitones % 12 + 12) % 12;
			return Semitones - (bWashMode ? (PitchClass == 4 ? 1 : 0) : (PitchClass == 2 || PitchClass == 9 ? 1 : 0));
		};
		for (int32 Index = 0; Index < 3; ++Index)
		{
			OutTones[Index] = Shift(Chord.Tones[Index]);
		}
		OutBass = Shift(Chord.Bass);
	};
	if (Track == 2)
	{
		const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcNorthernDirelandsWashTrack);
		if (Position.bResting)
		{
			ApplyDark(WashChords[0], true);
			return;
		}
		static constexpr int32 WashA[8] = {0, 1, 0, 1, 2, 3, 1, 0};
		static constexpr int32 WashB[8] = {2, 1, 0, 3, 1, 1, 0, 0};
		const bool bPartB = Position.StatementBar >= 8;
		const int32 PartBar = Position.StatementBar % 8;
		ApplyDark(WashChords[bPartB ? WashB[PartBar] : WashA[PartBar]], true);
		return;
	}
	if (Track == 1)
	{
		const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcNorthernDirelandsTrailTrack);
		if (Position.bResting)
		{
			ApplyDark(AndalusianChords[0], false);
			return;
		}
		static constexpr int32 TrailA[12] = {0, 0, 1, 1, 2, 2, 3, 3, 0, 1, 2, 3};
		static constexpr int32 TrailB[12] = {4, 4, 0, 0, 5, 5, 3, 3, 4, 0, 2, 3};
		const bool bPartB = Position.StatementBar >= 12;
		const int32 PartBar = Position.StatementBar % 12;
		ApplyDark(AndalusianChords[bPartB ? TrailB[PartBar] : TrailA[PartBar]], false);
		return;
	}
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcNorthernDirelandsArroyoTrack);
	if (Position.bResting)
	{
		ApplyDark(AndalusianChords[0], false);
		return;
	}
	static constexpr int32 ArroyoA[8] = {0, 1, 2, 3, 0, 1, 2, 3};
	static constexpr int32 ArroyoB[8] = {4, 0, 5, 3, 4, 0, 2, 0};
	const bool bPartB = Position.StatementBar >= 8;
	const int32 PartBar = Position.StatementBar % 8;
	const int32 ChordIndex = !bPartB ? ArroyoA[PartBar]
		: (PartBar == 6 && EighthOfBar >= 4) ? 3 : ArroyoB[PartBar];
	ApplyDark(AndalusianChords[ChordIndex], false);
}

// Extracts a crisp Spanish trumpet call pair (lower -> upper) from the active triad, folded into
// TrumpetStaccato's sweet spot (MIDI 60..71, 0-1 semitone from recorded roots) for any root.
void GetAcSpanishCallTones(int32 RootMidi, const int32 (&Tones)[3], int32& OutLow, int32& OutHigh)
{
	int32 Folded[3]{};
	const int32 MinTone = 60 - RootMidi;
	const int32 MaxTone = 71 - RootMidi;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		int32 Tone = Tones[Index];
		while (Tone < MinTone)
		{
			Tone += 12;
		}
		while (Tone > MaxTone)
		{
			Tone -= 12;
		}
		Folded[Index] = Tone;
	}
	OutLow = FMath::Min3(Folded[0], Folded[1], Folded[2]);
	OutHigh = FMath::Max3(Folded[0], Folded[1], Folded[2]);
	if (OutHigh == OutLow)
	{
		OutHigh = OutLow + 7 <= MaxTone ? OutLow + 7 : OutLow;
	}
}

int32 FoldAcSpanishGuitarTone(int32 RootMidi, int32 Tone)
{
	const int32 MinTone = 40 - RootMidi;
	const int32 MaxTone = 77 - RootMidi;
	while (Tone < MinTone)
	{
		Tone += 12;
	}
	while (Tone > MaxTone)
	{
		Tone -= 12;
	}
	return Tone;
}

// A small integer hash of the seed and the bag's round, for the shuffle.
static uint32 HashAcMusicDriveBag(uint32 Seed, uint32 Round)
{
	uint32 Value = Seed * 0x9e3779b9u ^ (Round + 0x7f4a7c15u);
	Value ^= Value >> 16;
	Value *= 0x7feb352du;
	Value ^= Value >> 15;
	Value *= 0x846ca68bu;
	return Value ^ (Value >> 16);
}

EAcMusicDangerDrive FAcMusicDangerDriveSelector::NextGlobal(uint32 Seed)
{
	static constexpr EAcMusicDangerDrive Pool[3] =
	{
		EAcMusicDangerDrive::CelloSpiccato, EAcMusicDangerDrive::LowBrass, EAcMusicDangerDrive::ContrabassDrums
	};
	if (BagIndex >= 3)
	{
		BagIndex = 0;
		const uint32 Shuffle = HashAcMusicDriveBag(Seed, Round++);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			Bag[Index] = Pool[Index];
		}
		for (int32 Index = 2; Index > 0; --Index)
		{
			Swap(Bag[Index], Bag[(Shuffle >> (8 * Index)) % static_cast<uint32>(Index + 1)]);
		}
		// Never the same drive twice in a row across the seam between two bags.
		if (Bag[0] == LastGlobal)
		{
			Swap(Bag[0], Bag[1]);
		}
	}
	LastGlobal = Bag[BagIndex++];
	return LastGlobal;
}

EAcMusicDangerDrive FAcMusicDangerDriveSelector::Pick(EAcMusicDangerDrive Regional, uint32 Seed)
{
	if (Regional == EAcMusicDangerDrive::None)
	{
		LastRegional = EAcMusicDangerDrive::None;
		return NextGlobal(Seed);
	}
	// Entering a region with its own drive starts on it; then the turns alternate.
	if (Regional != LastRegional)
	{
		LastRegional = Regional;
		bGlobalTurn = false;
	}
	const bool bRegionalTurn = !bGlobalTurn;
	bGlobalTurn = !bGlobalTurn;
	return bRegionalTurn ? Regional : NextGlobal(Seed);
}

float FAcMusicRenderer::GetDriveWeight() const
{
	return DriveBar >= 0 ? GetAcDriveBar(DriveBar).Weight : 0.0f;
}

float FAcMusicRenderer::GetDriveIntensity() const
{
	return FMath::Clamp((SmoothedDanger - 0.45f) / 0.3f, 0.0f, 1.0f);
}

EAcMusicDangerDrive FAcMusicRenderer::PickDangerDrive()
{
	// An audition can name the drive outright.
	if (ScoreParameters.ForcedDrive != EAcMusicDangerDrive::None)
	{
		return ScoreParameters.ForcedDrive;
	}
	const EAcMusicNamedRegion Region = GetAcMusicRegionScore(ScoreParameters);
	const EAcMusicDangerDrive Regional = GetAcMusicRegionalDrive(Region);
	if (IsAcMusicRegionalDriveExclusive(Region) && Regional != EAcMusicDangerDrive::None)
	{
		return Regional;
	}
	return DriveSelector.Pick(Regional, ScoreParameters.Seed);
}

void FAcMusicRenderer::AdvanceDriveArc()
{
	// Counts bars from the moment the threat engages; a fresh threat starts a fresh arc, and
	// picks its drive once. Landscapes only: town themes and the Aluvian tavern keep their own
	// character under threat.
	const bool bAllowed = ScoreParameters.Region == EAcMusicRegion::Biome && !IsAcMusicVenue(ScoreParameters);
	// A stinger's pick belongs to its threat: if the threat ends (no longer threatened -- not
	// merely not dark, since a dungeon stays dark), or the score it was chosen for changes, before
	// the arc engages, the pick is dropped and a later engagement chooses afresh.
	if (bDrivePrepicked && DriveBar < 0 && (!bThreatened || GetAcMusicRegionScore(ScoreParameters) != PrepickedRegion))
	{
		bDrivePrepicked = false;
	}
	const int32 Previous = DriveBar;
	DriveBar = bAllowed && GetDriveIntensity() >= 0.01f ? DriveBar + 1 : -1;
	if (Previous < 0 && DriveBar == 0)
	{
		// A stinger that sounded before the arc engaged already chose this engagement's drive.
		ActiveDrive = bDrivePrepicked ? ActiveDrive : PickDangerDrive();
		bDrivePrepicked = false;
	}
}

void FAcMusicRenderer::AddDangerDrive(int32 Eighth)
{
	if (DriveBar < 0)
	{
		return;
	}
	const FAcDriveBar Step = GetAcDriveBar(DriveBar);
	if (Step.Figure == EAcDriveFigure::Rest)
	{
		return;
	}
	const float Intensity = GetDriveIntensity();
	const int32 BarEighths = EighthsPerBar / UnitsPerEighth;
	const float EighthSec = EighthSeconds() * UnitsPerEighth;
	const bool bFourFour = BarEighths == 8;
	const int32 BeatEighths = bFourFour ? 2 : 3;
	const int32 Slots = BeatEighths * 2;
	const float Sixteenth = EighthSec * 0.5f;
	const float Beat = BeatEighths * EighthSec;
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bSho = ScoreParameters.Region == EAcMusicRegion::Sho;
	// The lowered second is only used once the score is dark.
	const int32 Bass = Step.Bass == -11 && (!bDarkMode || bSho) ? -12 : Step.Bass;
	// Each drive's answer stays inside its instrument's recordings, wherever the score's key
	// puts the root: the cello section up to MIDI 57, the war tuba and the contrabass to 52.
	const auto AnswerFor = [&](int32 TopMidi)
	{
		const int32 Ceiling = TopMidi - ScoreParameters.RootMidi;
		return Bass + 12 <= Ceiling ? Bass + 12 : Bass + 7 <= Ceiling ? Bass + 7 : Bass;
	};

	if (ActiveDrive == EAcMusicDangerDrive::SpanishCompas)
	{
		AddSpanishCompasDrive(Eighth);
		return;
	}

	if (ActiveDrive == EAcMusicDangerDrive::TremoloDread)
	{
		// D: the bass swells on a cello tremolo each bar instead of galloping, a viola tremolo
		// joining on an upper tone in the drive and hammer bars.
		if (Eighth == 0)
		{
			const float Level = Step.Weight * Intensity * (Step.Figure == EAcDriveFigure::Pulse ? 0.5f : 1.0f);
			AddVoice(ETimbre::CelloTremolo, Bass, 0.122f * Level, BarSeconds + 0.05f, -0.2f, false, ELayer::Danger, 0.0f, 0.25f);
			if (Step.Figure == EAcDriveFigure::Drive || Step.Figure == EAcDriveFigure::Hammer)
			{
				const int32 Upper = Bass + 12 <= 57 - ScoreParameters.RootMidi ? Bass + 12 : Bass + 7;
				AddVoice(ETimbre::ViolaTremolo, Upper, 0.087f * Level, BarSeconds + 0.05f, 0.2f, false, ELayer::Danger, 0.0f, 0.3f);
			}
		}
		if (Step.bClimax && Eighth == 0)
		{
			AddVoice(ETimbre::TimpaniRoll, -5, 0.06f * Intensity, 2.0f * BarSeconds, -0.1f, false, ELayer::Danger, 0.0f, 0.6f);
			AddVoice(ETimbre::Timpani, -5, 0.07f * Intensity, 1.2f, -0.1f, false, ELayer::Danger, 2.0f * BarSeconds - 0.1f);
		}
		return;
	}

	static constexpr bool Gallop[6] = {true, false, true, true, false, false};
	static constexpr bool Hammer[6] = {true, true, true, false, true, false};
	static constexpr bool SimpleGallop[4] = {true, false, true, true};
	static constexpr bool SimpleHammer[4] = {true, true, false, true};
	const bool bLastBeat = Eighth >= BarEighths - BeatEighths;
	const bool bWarDrums = ActiveDrive == EAcMusicDangerDrive::WarDrums;
	for (int32 Half = 0; Half < 2; ++Half)
	{
		const int32 Slot = (Eighth % BeatEighths) * 2 + Half;
		bool bSound = false;
		switch (Step.Figure)
		{
		case EAcDriveFigure::Pulse: bSound = Eighth == 0 && Half == 0; break;
		case EAcDriveFigure::Gallop: bSound = bFourFour ? SimpleGallop[Slot] : Gallop[Slot]; break;
		case EAcDriveFigure::Drive: bSound = true; break;
		case EAcDriveFigure::Hammer: bSound = bFourFour ? SimpleHammer[Slot] : Hammer[Slot]; break;
		default: break;
		}
		const bool bAnswer = Slot == Slots - 1 || (Step.Figure == EAcDriveFigure::Hammer && Slot == Slots - 2);
		const bool bAccent = Slot == 0 || bAnswer;
		const FHumanTouch Touch = GetHumanTouch(Half, 0.009f, 0.12f);
		const float Delay = Half * Sixteenth + Touch.LateSeconds;
		if (bWarDrums)
		{
			// C: the same figure on drums -- a giant stick drum on the downbeat, a hand drum on
			// the answers, tom and rope snare between.
			if (bSound)
			{
				const ETimbre Kit = Slot == 0 ? ETimbre::GiantStickDrum : bAnswer ? ETimbre::GiantHandDrum
					: Slot % 2 == 0 ? ETimbre::Tom : ETimbre::RopeSnareOn;
				AddVoice(Kit, 0, (Slot == 0 ? 0.11f : bAnswer ? 0.08f : 0.06f) * Touch.Lift * Step.Weight * Intensity, 0.6f,
					Half == 0 ? -0.15f : 0.15f, false, ELayer::Danger, Delay);
			}
			continue;
		}
		// The turnaround bar leaves its last beat open, a breath before the next statement.
		if (!bSound || (Step.Weight < 0.85f && Step.Figure == EAcDriveFigure::Gallop && DriveBar % 8 == 7 && bLastBeat))
		{
			continue;
		}
		const float Gain = (Slot == 0 ? 0.062f : bAccent ? 0.050f : 0.058f) * Touch.Lift * Step.Weight * Intensity;
		const float Pan = Half == 0 ? -0.15f : 0.15f;
		switch (ActiveDrive)
		{
		case EAcMusicDangerDrive::LowBrass:
			// B: staccato war tuba on the figure, louder than the cello so the layer matches it (its
			// notes are less than half as long).
			AddVoice(ETimbre::WarTubaStaccato, bAnswer ? AnswerFor(52) : Bass, 2.1f * Gain, 0.22f, Pan, false, ELayer::Danger, Delay);
			break;
		case EAcMusicDangerDrive::ContrabassDrums:
			// F: contrabass spiccato on the figure.
			AddVoice(ETimbre::ContrabassSpiccato, bAnswer ? AnswerFor(52) : Bass, Gain, 0.35f, Pan, false, ELayer::Danger, Delay);
			break;
		default:
			// A: a low cello-section spiccato, accents on the harder takes.
			AddVoice(bAccent ? ETimbre::CelloSpiccato : ETimbre::CelloSpiccatoSoft, bAnswer ? AnswerFor(57) : Bass, Gain, 0.5f,
				Pan, false, ELayer::Danger, Delay);
			break;
		}
	}
	// F's giant mallet drum on each beat of the gallop, drive and hammer bars.
	if (ActiveDrive == EAcMusicDangerDrive::ContrabassDrums && Eighth % BeatEighths == 0
		&& Step.Figure != EAcDriveFigure::Pulse)
	{
		AddVoice(ETimbre::GiantMalletDrum, 0, 0.09f * Step.Weight * Intensity, 0.8f, -0.1f, false, ELayer::Danger);
	}
	if (!Step.bClimax)
	{
		return;
	}
	switch (ActiveDrive)
	{
	case EAcMusicDangerDrive::LowBrass:
		// A trombone root, fifth and octave an octave down, with a timpani stroke.
		if (Eighth == 0)
		{
			static constexpr int32 Blast[3] = {-12, -5, 0};
			static constexpr float BlastGain[3] = {0.07f, 0.055f, 0.05f};
			for (int32 Voice = 0; Voice < 3; ++Voice)
			{
				AddVoice(ETimbre::Trombone, Blast[Voice], BlastGain[Voice] * Intensity, 2.0f * Beat, 0.0f, false, ELayer::Danger,
					0.0f, 0.03f);
			}
			AddVoice(ETimbre::Timpani, -5, 0.06f * Intensity, 0.9f, -0.1f, false, ELayer::Danger);
		}
		break;
	case EAcMusicDangerDrive::WarDrums:
		// A concert gong and the large bass drum.
		if (Eighth == 0)
		{
			AddVoice(ETimbre::ConcertGong, 0, 0.08f * Intensity, 4.0f, 0.0f, false, ELayer::Danger);
			AddVoice(ETimbre::BassDrumLarge, 0, 0.12f * Intensity, 1.5f, 0.0f, false, ELayer::Danger);
		}
		break;
	default:
		// A and F: timpani on each beat and a horn call.
		if (Eighth % BeatEighths == 0)
		{
			AddVoice(ETimbre::Timpani, Eighth == 0 ? -5 : 0, 0.060f * Intensity, 0.9f, -0.1f, false, ELayer::Danger);
		}
		if (Eighth == 0)
		{
			AddVoice(ETimbre::Horn, 0, 0.050f * Intensity, Beat * 1.4f, 0.2f, false, ELayer::Danger);
			AddVoice(ETimbre::Horn, 7, 0.046f * Intensity, Beat * 2.2f, 0.2f, false, ELayer::Danger, Beat);
		}
		break;
	}
}

void FAcMusicRenderer::AddEscalationStinger()
{
	// The turn into danger is marked once, in the voice of this engagement's drive. A stinger
	// that sounds before the arc engages chooses the drive the arc will then play.
	if (DriveBar < 0)
	{
		ActiveDrive = PickDangerDrive();
		bDrivePrepicked = true;
		PrepickedRegion = GetAcMusicRegionScore(ScoreParameters);
	}
	const float Bar = EighthsPerBar * EighthSeconds();
	switch (ActiveDrive)
	{
	case EAcMusicDangerDrive::LowBrass:
		// A war tuba and trombone swell.
		AddVoice(ETimbre::WarTuba, -12, 0.09f, 2.0f * Bar, -0.1f, false, ELayer::Danger, 0.0f, 0.9f * Bar);
		AddVoice(ETimbre::Trombone, -5, 0.06f, 2.0f * Bar, 0.15f, false, ELayer::Danger, 0.0f, 0.9f * Bar);
		return;
	case EAcMusicDangerDrive::ContrabassDrums:
	case EAcMusicDangerDrive::WarDrums:
		// A bass-drum crescendo. It cannot start a bar early (the threat is not yet known), so it
		// starts on the bar and lasts one bar.
		AddVoice(ETimbre::BassDrumCrescendo, 0, 0.10f, Bar, 0.0f, false, ELayer::Danger);
		return;
	case EAcMusicDangerDrive::TremoloDread:
		// A timpani roll and a low cello tremolo swell.
		AddVoice(ETimbre::TimpaniRoll, -5, 0.06f, 2.0f * Bar, -0.1f, false, ELayer::Danger, 0.0f, Bar);
		AddVoice(ETimbre::CelloTremolo, -12, 0.06f, 2.0f * Bar, -0.2f, false, ELayer::Danger, 0.0f, Bar);
		return;
	case EAcMusicDangerDrive::SpanishCompas:
		AddSpanishEscalationStinger();
		return;
	default:
		break;
	}
	// A: a timpani roll on the fifth below the tonic swells across the first beat into a
	// stroke, while a horn and low cello swell on the tonic.
	const int32 BarEighths = EighthsPerBar / UnitsPerEighth;
	const int32 BeatEighths = BarEighths == 8 ? 2 : 3;
	const int32 Strokes = BeatEighths * 2;
	const float Sixteenth = EighthSeconds() * UnitsPerEighth * 0.5f;
	for (int32 Stroke = 0; Stroke < Strokes; ++Stroke)
	{
		const float Gain = 0.018f + 0.040f * Stroke / (Strokes - 1);
		AddVoice(ETimbre::Timpani, -5, Gain, 0.5f, -0.1f, false, ELayer::Danger, Stroke * Sixteenth);
	}
	AddVoice(ETimbre::Timpani, -5, 0.085f, 1.8f, -0.1f, false, ELayer::Danger, Strokes * Sixteenth);
	AddVoice(ETimbre::Horn, 0, 0.048f, 2.0f * Bar, 0.15f, false, ELayer::Danger, 0.0f, Bar);
	AddVoice(ETimbre::Bowed, -12, 0.038f, 2.0f * Bar, -0.2f, false, ELayer::Danger, 0.0f, Bar);
}

void FAcMusicRenderer::AddSpanishEscalationStinger()
{
	// A 1-bar Spanish flamenco remate (break) in the canyon's own palette and current chord:
	// crisp rasgueado guitar slash, giant hand drum + cajon + flamenco palmas (Claps) snap,
	// and a bold chord-locked staccato Spanish trumpet call that finishes inside the bar
	// so it never bleeds across the next chord change. Kept to 9 voices to avoid stealing.
	const int32 BarEighths = EighthsPerBar / UnitsPerEighth;
	const int32 BeatEighths = BarEighths == 8 ? 2 : 3;
	const float EighthSec = EighthSeconds() * UnitsPerEighth;
	const float Sixteenth = EighthSec * 0.5f;
	const float Beat = BeatEighths * EighthSec;
	const float Bar = EighthsPerBar * EighthSeconds();

	int32 Tones[3] = {0, 7, 15};
	int32 Bass = -12;
	if (GetAcMusicRegionScore(ScoreParameters) == EAcMusicNamedRegion::NorthernDirelands)
	{
		GetAcNorthernDirelandsHarmony(LandscapeTrack, GetPlayingScoreBar(), 0, bDarkMode, Tones, Bass);
	}
	int32 CallLow = 12;
	int32 CallHigh = 19;
	GetAcSpanishCallTones(ScoreParameters.RootMidi, Tones, CallLow, CallHigh);

	// 1. Crisp two-note rasgueado guitar slash on the downbeat (root + upper chord tone).
	const float SlashSec = FMath::Min(0.36f, Beat * 0.85f);
	AddVoice(ETimbre::ClassicalGuitar, FoldAcSpanishGuitarTone(ScoreParameters.RootMidi, Tones[0]), 0.072f, SlashSec, -0.30f, true,
		ELayer::Danger, 0.0f);
	AddVoice(ETimbre::ClassicalGuitar, FoldAcSpanishGuitarTone(ScoreParameters.RootMidi, Tones[2]), 0.066f, SlashSec, -0.24f, true,
		ELayer::Danger, 0.008f);

	// 2. Dry flamenco percussion break: giant hand drum on 1, palmas pickup into beat 2 cajon + palmas slam.
	AddVoice(ETimbre::GiantHandDrum, 0, 0.095f, 0.45f, -0.06f, false, ELayer::Danger, 0.0f);
	AddVoice(ETimbre::Cajon, 0, 0.088f, 0.38f, 0.04f, false, ELayer::Danger, Beat);
	AddVoice(ETimbre::Claps, 0, 0.048f, 0.22f, -0.26f, false, ELayer::Danger, 2.0f * Sixteenth);
	AddVoice(ETimbre::Claps, 0, 0.060f, 0.24f, 0.30f, false, ELayer::Danger, Beat);

	// 3. Proud, short Spanish staccato trumpet snap (16th-16th-accent) locked to the active chord.
	const float CallStart = FMath::Max(0.0f, Beat - 2.0f * Sixteenth);
	const float CallRing = FMath::Min(0.42f, FMath::Max(0.18f, Bar - Beat - 0.12f));
	AddVoice(ETimbre::TrumpetStaccato, CallLow, 0.068f, Sixteenth * 0.85f, 0.16f, true, ELayer::Danger, CallStart);
	AddVoice(ETimbre::TrumpetStaccato, CallLow, 0.074f, Sixteenth * 0.85f, 0.16f, true, ELayer::Danger, CallStart + Sixteenth);
	AddVoice(ETimbre::TrumpetStaccato, CallHigh, 0.092f, CallRing, 0.16f, true, ELayer::Danger, Beat);
}

void FAcMusicRenderer::AddSpanishCompasDrive(int32 Eighth)
{
	// Spanish flamenco combat drive: follows the 20-bar phrased arc in the canyon's own dry
	// acoustic voice -- one crisp percussion voice per active slot (giant hand drum, cajon,
	// double-time flamenco palmas, frame drum and claves) plus a chord-locked low guitar accent
	// on the bar's downbeat, keeping voice count lean so no ambient voice is ever stolen.
	const FAcDriveBar Step = GetAcDriveBar(DriveBar);
	const float Intensity = GetDriveIntensity();
	const int32 BarEighths = EighthsPerBar / UnitsPerEighth;
	const float EighthSec = EighthSeconds() * UnitsPerEighth;
	const bool bFourFour = BarEighths == 8;
	const int32 BeatEighths = bFourFour ? 2 : 3;
	const int32 Slots = BeatEighths * 2;
	const float Sixteenth = EighthSec * 0.5f;
	const float Beat = BeatEighths * EighthSec;
	const bool bLastBeat = Eighth >= BarEighths - BeatEighths;
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);

	int32 Tones[3] = {0, 7, 15};
	int32 Bass = -12;
	if (GetAcMusicRegionScore(ScoreParameters) == EAcMusicNamedRegion::NorthernDirelands)
	{
		GetAcNorthernDirelandsHarmony(LandscapeTrack, GetPlayingScoreBar(), Eighth, bDarkMode, Tones, Bass);
	}

	static constexpr bool Gallop[6] = {true, false, true, true, false, false};
	static constexpr bool Hammer[6] = {true, true, true, false, true, false};
	static constexpr bool SimpleGallop[4] = {true, false, true, true};
	static constexpr bool SimpleHammer[4] = {true, true, false, true};
	for (int32 Half = 0; Half < 2; ++Half)
	{
		const int32 Slot = (Eighth % BeatEighths) * 2 + Half;
		bool bSound = false;
		switch (Step.Figure)
		{
		case EAcDriveFigure::Pulse: bSound = Eighth == 0 && Half == 0; break;
		case EAcDriveFigure::Gallop: bSound = bFourFour ? SimpleGallop[Slot] : Gallop[Slot]; break;
		case EAcDriveFigure::Drive: bSound = true; break;
		case EAcDriveFigure::Hammer: bSound = bFourFour ? SimpleHammer[Slot] : Hammer[Slot]; break;
		default: break;
		}
		if (!bSound || (Step.Weight < 0.85f && Step.Figure == EAcDriveFigure::Gallop && DriveBar % 8 == 7 && bLastBeat))
		{
			continue;
		}
		const bool bAnswer = Slot == Slots - 1 || (Step.Figure == EAcDriveFigure::Hammer && Slot == Slots - 2);
		const FHumanTouch Touch = GetHumanTouch(Half, 0.008f, 0.12f);
		const float Delay = Half * Sixteenth + Touch.LateSeconds;
		const float Level = Touch.Lift * Step.Weight * Intensity;
		if (Slot == 0)
		{
			AddVoice(ETimbre::GiantHandDrum, 0, (bHeavy ? 0.056f : 0.092f) * Level, 0.36f, -0.08f, false, ELayer::Danger, Delay);
		}
		else if (bAnswer)
		{
			AddVoice(ETimbre::Claps, 0, 0.056f * Level, 0.22f, 0.30f, false, ELayer::Danger, Delay);
		}
		else if (Slot % 2 == 0)
		{
			AddVoice(ETimbre::Cajon, 0, 0.064f * Level, 0.28f, -0.10f, false, ELayer::Danger, Delay);
		}
		else
		{
			const bool bClaves = Step.Figure == EAcDriveFigure::Drive || Step.Figure == EAcDriveFigure::Hammer;
			AddVoice(bClaves ? ETimbre::Claves : ETimbre::FrameDrumSmall, 0,
				(bClaves ? 0.028f : 0.046f) * Level, bClaves ? 0.15f : 0.26f,
				bClaves ? -0.30f : 0.20f, false, ELayer::Danger, Delay);
		}
	}
	// Chord-locked fiery flamenco guitar golpe accent on the bar's downbeat (and beat 3 in 4/4).
	if (Step.Figure != EAcDriveFigure::Pulse && (Eighth == 0 || (bFourFour && Eighth == 4)))
	{
		const FHumanTouch Touch = GetHumanTouch(3, 0.006f, 0.10f);
		AddVoice(ETimbre::ClassicalGuitar, FoldAcSpanishGuitarTone(ScoreParameters.RootMidi, Tones[0]),
			0.054f * Touch.Lift * Step.Weight * Intensity, 0.24f, -0.24f, true, ELayer::Danger, Touch.LateSeconds);
	}
	if (Step.bClimax && Eighth == 0)
	{
		int32 CallLow = 12;
		int32 CallHigh = 19;
		GetAcSpanishCallTones(ScoreParameters.RootMidi, Tones, CallLow, CallHigh);
		AddVoice(ETimbre::TrumpetStaccato, CallLow, 0.065f * Intensity, Sixteenth * 0.85f, 0.16f, true, ELayer::Danger, 0.0f);
		AddVoice(ETimbre::TrumpetStaccato, CallLow, 0.070f * Intensity, Sixteenth * 0.85f, 0.16f, true, ELayer::Danger, Sixteenth);
		AddVoice(ETimbre::TrumpetStaccato, CallHigh, 0.088f * Intensity, FMath::Min(0.45f, Beat * 0.90f), 0.16f, true, ELayer::Danger,
			2.0f * Sixteenth);
		AddVoice(ETimbre::TambourineRoll, 0, 0.032f * Intensity, Beat * 0.85f, -0.32f, false, ELayer::Danger, 0.0f, 0.04f);
		AddVoice(ETimbre::Claps, 0, 0.056f * Intensity, 0.24f, 0.30f, false, ELayer::Danger, 2.0f * Sixteenth);
	}
}
