// The renderer's voices: starting one (AddVoice) and synthesising or sampling it each frame (RenderVoice),
// with its pitch wobble. AcMusicRenderer.cpp keeps the scores' dispatch and the clock.

#include "AcMusicRenderer.h"
#include "AcBridgeLog.h"
#include "AcMusicSampleBank.h"
#include "AcMusicScoreRouting.h"
#include "AcMusicStream.h"

#include "Math/UnrealMathUtility.h"

double GetAcMusicPitchWobble(const FAcMusicPitchWobble& Wobble, double Seconds)
{
	const double Settling = Wobble.DecaySeconds > 0.0f ? FMath::Exp(-Seconds / Wobble.DecaySeconds) : 0.0;
	const double Scoop = Wobble.ScoopSeconds > 0.0f && Seconds < Wobble.ScoopSeconds
		? Wobble.ScoopCents * (1.0 - Seconds / Wobble.ScoopSeconds) : 0.0;
	const double Cents = Wobble.BendCents + Scoop + Wobble.DepthCents * Settling * FMath::Sin(MusicTwoPi * Wobble.RateHz * Seconds);
	return FMath::Pow(2.0, Cents / 1200.0);
}

FAcMusicRenderer::FVoice* FAcMusicRenderer::AddVoice(ETimbre RequestedTimbre, int32 Semitones, float Gain, float Seconds, float Pan, bool bModal,
	ELayer Layer, float DelaySeconds, float SwellSeconds, const FAcMusicPitchWobble& Wobble, float SendScale)
{
	if (Gain < 0.0001f)
	{
		return nullptr;
	}
	FVoice* Available = nullptr;
	for (FVoice& Voice : Voices)
	{
		if (!Voice.bPlaying)
		{
			Available = &Voice;
			break;
		}
	}
	// Dropping a decorative note is preferable to stealing a voice mid-wave.
	if (!Available)
	{
		return nullptr;
	}
	FVoice& Voice = *Available;
	const ETimbre Timbre = SynthesisTimbre(RequestedTimbre);
	Voice = FVoice{};
	Voice.bPlaying = true;
	Voice.bModal = bModal;
	Voice.bResident = bAddingResidentVoices;
	Voice.Wobble = Wobble;
	Voice.Timbre = Timbre;
	Voice.Layer = Layer;
	const double Frequency = 440.0 * FMath::Pow(2.0, (ScoreParameters.RootMidi + Semitones - 69) / 12.0);
	Voice.PhaseStep = MusicTwoPi * Frequency / SampleRate;
	Voice.Envelope = Gain;
	const bool bSustained = Timbre == ETimbre::Pad || Timbre == ETimbre::Flute || Timbre == ETimbre::Bowed || Timbre == ETimbre::Reed || Timbre == ETimbre::Violin;
	const float DecaySeconds = Timbre == ETimbre::Wood ? 0.035f : bSustained ? Seconds * 1.5f : Seconds * 0.4f;
	Voice.Decay = FMath::Exp(-1.0f / (SampleRate * DecaySeconds));
	const float AttackSeconds = Timbre == ETimbre::Pad ? 0.7f : Timbre == ETimbre::Bowed ? 0.26f : Timbre == ETimbre::Violin ? 0.09f
		: Timbre == ETimbre::Flute || Timbre == ETimbre::Reed ? 0.07f : 0.003f;
	Voice.AttackStep = 1.0f / (SampleRate * AttackSeconds);
	Voice.Remaining = FMath::Max(1, FMath::RoundToInt(Seconds * SampleRate));
	const float ReleaseSeconds = Timbre == ETimbre::Pad ? 0.6f : Timbre == ETimbre::Bowed ? 0.35f : Timbre == ETimbre::Violin ? 0.16f
		: Timbre == ETimbre::Flute || Timbre == ETimbre::Reed ? 0.12f : 0.04f;
	Voice.ReleaseFrames = FMath::Max(1, FMath::RoundToInt(SampleRate * ReleaseSeconds));
	Voice.Left = FMath::Sqrt((1.0f - Pan) * 0.5f);
	Voice.Right = FMath::Sqrt((1.0f + Pan) * 0.5f);
	Voice.Noise = Variation(Frames) | 1u;
	Voice.DelayFrames = FMath::Max(0, FMath::RoundToInt(DelaySeconds * SampleRate));
	const bool bPercussive = Timbre == ETimbre::Drum || Timbre == ETimbre::Shaker || Timbre == ETimbre::Wood;
	Voice.Send = (Layer == ELayer::Danger ? 0.45f : Layer == ELayer::Ambient || Layer == ELayer::Transition ? 1.0f : 0.8f)
		* (bPercussive ? 0.5f : 1.0f) * SendScale;
	const float SwellStep = SwellSeconds > 0.0f ? 1.0f / (SampleRate * SwellSeconds) : 0.0f;
	Voice.TransientDecay = FMath::Exp(-1.0f / (SampleRate * (Timbre == ETimbre::Drum ? 0.018f : Timbre == ETimbre::Bell ? 0.35f : 0.04f)));
	Voice.PitchMultiplier = Timbre == ETimbre::Drum ? 1.9f : 1.0f;
	if (SampleBank && ScoreParameters.bAcoustic && RequestedTimbre != ETimbre::Pad && RequestedTimbre != ETimbre::Bell)
	{
		const EAcMusicSampleInstrument Instrument = SampleInstrument(RequestedTimbre);
		const int32 MidiNote = ScoreParameters.RootMidi + Semitones;
		Voice.Recording = SampleBank->Find(Instrument, MidiNote, Variation(Frames));
		if (Voice.Recording)
		{
			Voice.SampleIncrement = GetAcMusicPlaybackRatio(*Voice.Recording, MidiNote) * Voice.Recording->SampleRate / SampleRate;
			// Preserve recorded attacks; soften the recorder's tonguing so adjacent
			// sustained notes can blend through their short overlap.
			Voice.AttackStep = 1.0f / (SampleRate * (Timbre == ETimbre::Flute ? 0.035f : Timbre == ETimbre::Violin ? 0.025f : 0.003f));
			if (Timbre == ETimbre::Flute)
			{
				Voice.ReleaseFrames = FMath::Max(1, FMath::RoundToInt(SampleRate * 0.18f));
			}
			// Glass, struck and bowed metal, tremolo, the water and cymbal washes, the string
			// sections, the brass and the mallets fade rather than stop; staccato and the newer
			// hand percussion get a short tail so a cut note never clicks.
			// The vibraphone's melody is damped sooner so its steps do not smear.
			const float RingRelease = RequestedTimbre == ETimbre::WineGlass || RequestedTimbre == ETimbre::BowedVibraphone
					|| RequestedTimbre == ETimbre::HandChimes ? 0.9f
				: RequestedTimbre == ETimbre::OceanDrum || RequestedTimbre == ETimbre::SuspendedCymbal ? 1.2f
				: RequestedTimbre == ETimbre::CelloTremolo || RequestedTimbre == ETimbre::Contrabass ? 0.5f
				: RequestedTimbre == ETimbre::Vibraphone ? 0.4f
				: RequestedTimbre == ETimbre::ViolinSection || RequestedTimbre == ETimbre::ViolaSection
					|| RequestedTimbre == ETimbre::ViolinTremolo ? 0.6f
				: RequestedTimbre == ETimbre::Clarinet || RequestedTimbre == ETimbre::Oboe || RequestedTimbre == ETimbre::MutedHorn ? 0.2f
				: RequestedTimbre == ETimbre::Trombone || RequestedTimbre == ETimbre::Organ ? 0.3f
				: RequestedTimbre == ETimbre::Marimba ? 0.25f
				: RequestedTimbre == ETimbre::Piano ? 0.3f : RequestedTimbre == ETimbre::ConcertHarp ? 0.2f
				: RequestedTimbre == ETimbre::ContrabassTremolo || RequestedTimbre == ETimbre::ViolaTremolo ? 0.6f
				: RequestedTimbre == ETimbre::ContrabassPizzicato ? 0.2f
				: RequestedTimbre == ETimbre::Xylophone || RequestedTimbre == ETimbre::ViolinPizzicato ? 0.15f
				: RequestedTimbre == ETimbre::CelloSpiccato || RequestedTimbre == ETimbre::CelloSpiccatoSoft ? 0.15f
				: RequestedTimbre == ETimbre::TubularBells || RequestedTimbre == ETimbre::MusicalSawHeld ? 1.2f
				: RequestedTimbre == ETimbre::BigCatCello || RequestedTimbre == ETimbre::CelloCluster
					|| RequestedTimbre == ETimbre::CelloSwarm || RequestedTimbre == ETimbre::ViolaHarmony ? 0.6f
				: RequestedTimbre == ETimbre::ClassicalGuitar ? 0.3f
				: RequestedTimbre == ETimbre::SleighBells ? 0.4f
				: RequestedTimbre == ETimbre::Hang ? 0.8f
				: RequestedTimbre == ETimbre::SneakyBass ? 0.3f
				: RequestedTimbre == ETimbre::ButtonAccordion ? 0.2f
				: RequestedTimbre == ETimbre::Clavisynth || RequestedTimbre == ETimbre::ToyWhistle ? 0.3f
				: RequestedTimbre == ETimbre::TubaSustain || RequestedTimbre == ETimbre::TimpaniRoll
					|| RequestedTimbre == ETimbre::SoloViolinTremolo ? 0.6f
				: RequestedTimbre == ETimbre::CymbalBowedSmall ? 0.4f
				: RequestedTimbre == ETimbre::TrumpetStraightMute || RequestedTimbre == ETimbre::GiantMalletDrum
					|| RequestedTimbre == ETimbre::BallWhistle ? 0.3f
				: RequestedTimbre == ETimbre::BalafonTraditional || RequestedTimbre == ETimbre::LogDrum
					|| RequestedTimbre == ETimbre::TimpaniSnare || RequestedTimbre == ETimbre::Zap ? 0.2f
				: RequestedTimbre == ETimbre::ViolaSpiccato || RequestedTimbre == ETimbre::SaxelloStaccato
					|| RequestedTimbre == ETimbre::TenorRecorderStaccato ? 0.15f
				: RequestedTimbre == ETimbre::GongScrape || RequestedTimbre == ETimbre::CymbalBowed
					|| RequestedTimbre == ETimbre::SirenWhistle ? 0.6f
				: RequestedTimbre == ETimbre::DanTranhTremolo ? 0.4f
				// The venues' plucked strings ring past the note: the oud a little, the zither long.
				: RequestedTimbre == ETimbre::Oud ? 0.3f
				: RequestedTimbre == ETimbre::DanTranh ? 0.6f
				: RequestedTimbre == ETimbre::TromboneFall || RequestedTimbre == ETimbre::BassDrumLarge ? 0.3f
				: RequestedTimbre == ETimbre::HarpsichordLute || RequestedTimbre == ETimbre::BalafonHard
					|| RequestedTimbre == ETimbre::GiantStickDrum
					|| RequestedTimbre == ETimbre::TambourineRoll || RequestedTimbre == ETimbre::GuiroScrape ? 0.2f
				: RequestedTimbre == ETimbre::OcarinaStaccato || RequestedTimbre == ETimbre::OboeStaccato
					|| RequestedTimbre == ETimbre::TenorSaxStaccato
					|| RequestedTimbre == ETimbre::BassRecorderStaccato ? 0.15f
				: RequestedTimbre == ETimbre::HiHat || RequestedTimbre == ETimbre::CamoShaker ? 0.1f
				: RequestedTimbre == ETimbre::TubularGlockenspiel ? 0.9f
				: RequestedTimbre == ETimbre::Triangle ? 0.6f
				: RequestedTimbre == ETimbre::ClashCymbal ? 0.4f
				: RequestedTimbre == ETimbre::TromboneBuzz || RequestedTimbre == ETimbre::GrandPiano
					|| RequestedTimbre == ETimbre::Flexatone ? 0.3f
				: RequestedTimbre == ETimbre::Harmonica || RequestedTimbre == ETimbre::GiantHandDrum ? 0.2f
				: RequestedTimbre == ETimbre::TubaStaccato || RequestedTimbre == ETimbre::PiccoloStaccato
					|| RequestedTimbre == ETimbre::HornStaccato
					|| RequestedTimbre == ETimbre::ClarinetStaccato
					|| RequestedTimbre == ETimbre::ViolaPizzicato ? 0.15f
				: RequestedTimbre == ETimbre::Cabasa || RequestedTimbre == ETimbre::Slapstick
					|| RequestedTimbre == ETimbre::RopeSnareOff || RequestedTimbre == ETimbre::RopeSnareOn
					|| RequestedTimbre == ETimbre::Agogo ? 0.1f
				: RequestedTimbre == ETimbre::Glockenspiel ? 0.9f
				: RequestedTimbre == ETimbre::DrumRub || RequestedTimbre == ETimbre::Bubbles || RequestedTimbre == ETimbre::BellTree
					|| RequestedTimbre == ETimbre::BrakeDrumBowed || RequestedTimbre == ETimbre::VibraRing ? 1.2f
				: RequestedTimbre == ETimbre::Didgeridoo || RequestedTimbre == ETimbre::BaritoneSaxSubtone
					|| RequestedTimbre == ETimbre::BagpipeDrone ? 0.5f
				: RequestedTimbre == ETimbre::ConcertGong ? 1.2f
				: RequestedTimbre == ETimbre::ClarinetChalumeau ? 0.4f
				// A pianist's staccato: the dampers fall on the string soon after the key lifts.
				: RequestedTimbre == ETimbre::GrandPianoStaccato || RequestedTimbre == ETimbre::GrandPianoAccent ? 0.15f
				// The Obsidian Plains: the theme's notes stop cleanly, the pedalled strikes and the glass ring on.
				: RequestedTimbre == ETimbre::OsirisPiano ? 0.2f
				: RequestedTimbre == ETimbre::OsirisPianoPedal ? 0.5f
				: RequestedTimbre == ETimbre::StruckGlass ? 0.4f
				// The Halaetan Isles: the trombone's notes fade like the brass, the harpsichord's
				// quills damp quickly, the snare's head gets a short tail.
				: RequestedTimbre == ETimbre::OldTrombone ? 0.3f
				// The low-brass drive's staccato war tuba stops short.
				: RequestedTimbre == ETimbre::WarTubaStaccato ? 0.15f
				: RequestedTimbre == ETimbre::HarpsichordEnglish ? 0.2f
				: RequestedTimbre == ETimbre::SnareDrum ? 0.1f
				// Aerlinthe: the war tuba's notes fade like the clip's, the high cello like the section.
				: RequestedTimbre == ETimbre::WarTuba ? 0.4f
				: RequestedTimbre == ETimbre::CelloSectionHigh ? 0.5f
				// Vissidal: the kalimba's tines ring, the small frame drum gets a short tail.
				: RequestedTimbre == ETimbre::KalimbaTanzania ? 0.6f
				: RequestedTimbre == ETimbre::FrameDrumSmall ? 0.1f
				// Aphus Lassel: the bear sax breathes off, the kalimba's tines ring, the open conga and the tuned tom get a short tail.
				: RequestedTimbre == ETimbre::BaritoneSax ? 0.3f
				: RequestedTimbre == ETimbre::KalimbaKenya ? 0.5f
				: RequestedTimbre == ETimbre::CongaOpen ? 0.1f
				: RequestedTimbre == ETimbre::TomMalletTuned ? 0.1f
				// Asheron's Isle: the harpsichord's quills damp, the trumpet fades, the distant bells ring on.
				: RequestedTimbre == ETimbre::HarpsichordFrench ? 0.2f
				: RequestedTimbre == ETimbre::TrumpetSustain ? 0.4f
				: RequestedTimbre == ETimbre::TubularBells2 ? 1.0f
				// Marae Lassel: the ocarina breathes off, the low harp and cello ring like their sets.
				: RequestedTimbre == ETimbre::OcarinaSmall ? 0.3f
				: RequestedTimbre == ETimbre::FolkHarpLow ? 0.2f
				: RequestedTimbre == ETimbre::CelloSectionLow ? 0.6f
				// The Vesayen Isles: the forte fiddle stops crisply, the mallet tom gets a short tail.
				: RequestedTimbre == ETimbre::ViolinForte ? 0.2f
				: RequestedTimbre == ETimbre::TomMallet ? 0.1f
				// The Singularity Caul: the vibrato sax breathes off, the pedalled piano and the low bass ring.
				: RequestedTimbre == ETimbre::TenorSaxVibrato ? 0.4f
				: RequestedTimbre == ETimbre::GrandPianoPedalHigh ? 0.3f
				: RequestedTimbre == ETimbre::ContrabassLow ? 0.5f
				: RequestedTimbre == ETimbre::BassDrumCrescendo || RequestedTimbre == ETimbre::TimpaniCascade ? 0.3f
				: RequestedTimbre == ETimbre::RenaissanceOrgan || RequestedTimbre == ETimbre::BrakeDrum
					|| RequestedTimbre == ETimbre::Cowbell || RequestedTimbre == ETimbre::Vibraslap ? 0.3f
				: RequestedTimbre == ETimbre::Mbira || RequestedTimbre == ETimbre::MbiraNyunga ? 0.25f
				: RequestedTimbre == ETimbre::Harpsichord || RequestedTimbre == ETimbre::HarpsichordItalian
					|| RequestedTimbre == ETimbre::Balafon || RequestedTimbre == ETimbre::TenorSax
					|| RequestedTimbre == ETimbre::Saxello ? 0.2f
				: RequestedTimbre == ETimbre::WoodClick || RequestedTimbre == ETimbre::Bongo || RequestedTimbre == ETimbre::SnareTap
					|| RequestedTimbre == ETimbre::Cajon || RequestedTimbre == ETimbre::Maraca ? 0.1f
				: RequestedTimbre == ETimbre::ContrabassVibrato ? 0.5f
				: RequestedTimbre == ETimbre::TrumpetHarmon ? 0.3f
				: RequestedTimbre == ETimbre::ViolinSpiccato || RequestedTimbre == ETimbre::SoloViolinSpiccato
					|| RequestedTimbre == ETimbre::ContrabassSpiccato
					|| RequestedTimbre == ETimbre::TrumpetStaccato || RequestedTimbre == ETimbre::BassoonStaccato ? 0.15f
				: RequestedTimbre == ETimbre::Tom || RequestedTimbre == ETimbre::Conga || RequestedTimbre == ETimbre::SlitDrum
					|| RequestedTimbre == ETimbre::Ratchet || RequestedTimbre == ETimbre::Claves
					|| RequestedTimbre == ETimbre::Claps ? 0.1f : 0.0f;
			if (RingRelease > 0.0f)
			{
				Voice.ReleaseFrames = FMath::Max(1, FMath::RoundToInt(SampleRate * RingRelease));
			}
			Voice.Decay = 1.0f;
			Voice.Remaining = FMath::Min(Voice.Remaining,
				FMath::FloorToInt((Voice.Recording->Frames.Num() - 1) / Voice.SampleIncrement));
			if (SwellStep > 0.0f)
			{
				Voice.AttackStep = SwellStep;
			}
			return &Voice;
		}
		CountMissingSample(Instrument, MidiNote);
	}
	if (ScoreParameters.bSamplesOnly)
	{
		Voice.bPlaying = false;
		return nullptr;
	}
	if (SwellStep > 0.0f)
	{
		Voice.AttackStep = SwellStep;
	}
	// A plucked string's upper modes lose energy faster than its fundamental.
	// Omit modes above the device's useful bandwidth, including at test rates.
	for (int32 Partial = 0; Partial < 8; ++Partial)
	{
		const int32 Harmonic = Partial + 1;
		if (Frequency * Harmonic < SampleRate * 0.45)
		{
			const float Position = FMath::Sin(Harmonic * 0.73f);
			Voice.Partials[Partial] = Partial == 0 ? 0.72f : 0.55f * Position * Position / Harmonic;
			if (Timbre == ETimbre::Bowed || Timbre == ETimbre::Violin || Timbre == ETimbre::Reed)
			{
				// Softened saw-like string modes; the reed favors odd harmonics.
				const float Color = Timbre == ETimbre::Reed && Harmonic % 2 == 0 ? 0.55f : 1.0f;
				Voice.Partials[Partial] = 0.7f * Color * FMath::Exp(-0.12f * Partial) / Harmonic;
			}
		}
		Voice.PartialDecays[Partial] = FMath::Exp(-static_cast<float>(Partial * Partial) / (SampleRate * 0.65f));
	}
	return &Voice;
}

void FAcMusicRenderer::CountMissingSample(EAcMusicSampleInstrument Instrument, int32 MidiNote)
{
	++MissingSamples;
	for (int32 Index = 0; Index < MissingNoteCount; ++Index)
	{
		if (MissingNotes[Index].Instrument == Instrument && MissingNotes[Index].MidiNote == MidiNote)
		{
			return;
		}
	}
	if (MissingNoteCount < FAcMusicDiagnostics::MaxMissingNotes)
	{
		MissingNotes[MissingNoteCount++] = {Instrument, MidiNote, ScorePart, static_cast<double>(Frames) / SampleRate,
			ScoreBar, ActiveDrive, ScoreParameters};
	}
}

void LogAcMusicMissingNotes(const FAcMusicDiagnostics& Diagnostics, TSet<uint32>& InOutLogged)
{
	for (int32 Index = 0; Index < Diagnostics.MissingNoteCount; ++Index)
	{
		const FAcMusicMissingNote& Note = Diagnostics.MissingNotes[Index];
		bool bAlreadyLogged = false;
		InOutLogged.Add((static_cast<uint32>(Note.Instrument) << 16) | static_cast<uint16>(Note.MidiNote), &bAlreadyLogged);
		if (bAlreadyLogged)
		{
			continue;
		}
		UE_LOG(LogAcAudio, Warning, TEXT("AC_MUSIC_MISSING_SAMPLE instrument=%s midi=%d part=\"%s\" seconds=%.2f bar=%llu root=%d region=%d biome=%d interior=%d named_region=%d creature=%d servant=%d resident=%d drive=%d (each instrument and pitch is logged once, the first %d)"),
			GetAcMusicSampleInstrumentName(Note.Instrument), Note.MidiNote, Note.ScorePart, Note.Seconds, Note.ScoreBar,
			Note.Score.RootMidi, static_cast<int32>(Note.Score.Region), static_cast<int32>(Note.Score.Biome),
			static_cast<int32>(Note.Score.Interior), static_cast<int32>(GetAcMusicRegionScore(Note.Score)),
			static_cast<int32>(Note.Score.Creature), static_cast<int32>(Note.Score.Servant),
			static_cast<int32>(Note.Score.ResidentCreature), static_cast<int32>(Note.Drive),
			FAcMusicDiagnostics::MaxMissingNotes);
	}
}

double FAcMusicRenderer::PitchWobble(FVoice& Voice) const
{
	if (Voice.Wobble.DepthCents == 0.0f && Voice.Wobble.BendCents == 0.0f && Voice.Wobble.ScoopCents == 0.0f)
	{
		return 1.0;
	}
	const double Seconds = static_cast<double>(Voice.WobbleFrame++) / SampleRate;
	// Long settled and past its scoop, a wobble without a bend stops costing anything.
	if (Voice.Wobble.BendCents == 0.0f && Seconds > 8.0 * Voice.Wobble.DecaySeconds && Seconds > Voice.Wobble.ScoopSeconds)
	{
		Voice.Wobble.DepthCents = 0.0f;
		Voice.Wobble.ScoopCents = 0.0f;
		return 1.0;
	}
	return GetAcMusicPitchWobble(Voice.Wobble, Seconds);
}

// How long a note whose next block is late takes to fade out: short, but no click.
static constexpr double LateFadeSeconds = 0.15;

void FAcMusicRenderer::BeginStream(FVoice& Voice)
{
	const double BendCents = FMath::Abs(Voice.Wobble.BendCents) + FMath::Abs(Voice.Wobble.DepthCents) + FMath::Abs(Voice.Wobble.ScoopCents);
	const double FastestStep = Voice.SampleIncrement * FMath::Pow(2.0, BendCents / 1200.0);
	Voice.StreamEndFrame = static_cast<int32>(FMath::Min<double>(Voice.Recording->Frames.Num(),
		FMath::CeilToDouble(Voice.Remaining * FastestStep) + 2.0));
	Voice.bStreamed = Voice.StreamEndFrame > Voice.Recording->ResidentFrames
		&& Stream->Begin(UE_PTRDIFF_TO_INT32(&Voice - Voices), SampleBank, *Voice.Recording, Voice.StreamEndFrame, FastestStep * SampleRate);
}

float FAcMusicRenderer::FadeLateStream(FVoice& Voice, double Step)
{
	const int32 FadeFrames = FMath::Max(1, FMath::RoundToInt32(LateFadeSeconds * SampleRate));
	if (Voice.LateFramesLeft == 0)
	{
		const int32 Index = static_cast<int32>(Voice.SamplePosition);
		const int32 NextBlock = FAcMusicStream::GetNextBlockStart(*Voice.Recording, Index + 1);
		// The fade must end on frames the note has, so the next block has to be here a little before
		// the note could finish one (a tenth more, as a pitch curve may still speed the note up).
		if (NextBlock >= Voice.StreamEndFrame || Index + FadeFrames * Step * 1.1 + 2.0 < NextBlock
			|| Index + Voice.Remaining * Step + 2.0 < NextBlock
			|| Stream->IsReady(UE_PTRDIFF_TO_INT32(&Voice - Voices), *Voice.Recording, NextBlock))
		{
			return 1.0f;
		}
		++LateStreams;
		++MissingSamples;
		Voice.LateFramesLeft = FadeFrames;
	}
	if (--Voice.LateFramesLeft == 0)
	{
		Voice.bPlaying = false;
	}
	return FMath::SmoothStep(0.0f, 1.0f, static_cast<float>(Voice.LateFramesLeft) / FadeFrames);
}

void FAcMusicRenderer::UpdateStream()
{
	static_assert(MaxVoices == FAcMusicStream::MaxVoices);
	for (int32 Index = 0; Index < MaxVoices; ++Index)
	{
		const FVoice& Voice = Voices[Index];
		if (Voice.bPlaying && Voice.bStreamed)
		{
			Stream->Advance(Index, static_cast<int32>(Voice.SamplePosition));
		}
		else if (Stream->IsActive(Index))
		{
			Stream->End(Index);
		}
	}
}

float FAcMusicRenderer::RenderVoice(FVoice& Voice)
{
	// As soon as the note is written, though it may sound later. The reader may still be taking the
	// voice's last note, so a refusal is asked again.
	const bool bPastOpening = Stream && Voice.Recording && Voice.Recording->ResidentFrames < Voice.Recording->Frames.Num();
	if (bPastOpening && !Voice.bStreamed && (Voice.StreamEndFrame == 0 || Voice.StreamEndFrame > Voice.Recording->ResidentFrames))
	{
		BeginStream(Voice);
	}
	if (Voice.DelayFrames > 0)
	{
		--Voice.DelayFrames;
		return 0.0f;
	}
	if (Voice.Recording)
	{
		const FAcMusicSample& Recording = *Voice.Recording;
		const int32 Index = static_cast<int32>(Voice.SamplePosition);
		if (Index + 1 >= Recording.Frames.Num() || Voice.Remaining <= 0)
		{
			Voice.bPlaying = false;
			return 0.0f;
		}
		const float Fraction = static_cast<float>(Voice.SamplePosition - Index);
		const double Step = Voice.SampleIncrement * PitchWobble(Voice);
		float StreamGain = 1.0f;
		float First = 0.0f;
		float Second = 0.0f;
		if (bPastOpening)
		{
			const int32 VoiceIndex = UE_PTRDIFF_TO_INT32(&Voice - Voices);
			StreamGain = FadeLateStream(Voice, Step);
			// The late fade ends the note first; this only keeps a stale block from ever sounding.
			if (!Stream->IsReady(VoiceIndex, Recording, Index) || !Stream->IsReady(VoiceIndex, Recording, Index + 1))
			{
				Voice.bPlaying = false;
				return 0.0f;
			}
			First = Stream->FrameAt(VoiceIndex, Recording, Index);
			Second = Stream->FrameAt(VoiceIndex, Recording, Index + 1);
		}
		else
		{
			First = Recording.FrameAt(Index);
			Second = Recording.FrameAt(Index + 1);
		}
		const float Sample = FMath::Lerp(First, Second, Fraction) * StreamGain;
		Voice.SamplePosition += Step;
		Voice.Attack = FMath::Min(1.0f, Voice.Attack + Voice.AttackStep);
		const float Release = FMath::Min(1.0f, static_cast<float>(Voice.Remaining) / Voice.ReleaseFrames);
		if (--Voice.Remaining <= 0)
		{
			Voice.bPlaying = false;
		}
		return Sample * Voice.Envelope * Voice.Attack * (Voice.bQuadraticRelease ? Release * Release : Release);
	}
	const double Phase = Voice.Phase;
	const float Fundamental = static_cast<float>(FMath::Sin(Phase));
	Voice.Noise ^= Voice.Noise << 13;
	Voice.Noise ^= Voice.Noise >> 17;
	Voice.Noise ^= Voice.Noise << 5;
	const float White = static_cast<float>(Voice.Noise & 65535u) / 32768.0f - 1.0f;
	Voice.NoiseLow += (White - Voice.NoiseLow) * NoiseLowSlew;
	Voice.NoiseHigh += (White - Voice.NoiseHigh) * NoiseHighSlew;
	// Compensate white-noise energy per Hz when the device sample rate changes.
	const float Breath = (Voice.NoiseHigh - Voice.NoiseLow) * NoiseGain;
	float Sample = Fundamental;
	switch (Voice.Timbre)
	{
	case ETimbre::Pad:
		Sample = Fundamental * 0.60f + static_cast<float>(FMath::Sin(Voice.SecondaryPhase)) * 0.3f
			+ static_cast<float>(FMath::Sin(Phase * 2.0)) * 0.07f;
		break;
	case ETimbre::Pluck:
	case ETimbre::Harp:
	case ETimbre::PizzicatoCello:
	case ETimbre::Bowed:
	case ETimbre::Violin:
	case ETimbre::Reed:
		{
			// Harmonic recurrence avoids eight separate oscillator evaluations.
			const float TwiceCosine = 2.0f * static_cast<float>(FMath::Cos(Phase));
			float Previous = 0.0f;
			float Current = Fundamental;
			Sample = 0.0f;
			for (int32 Partial = 0; Partial < 8; ++Partial)
			{
				Sample += Current * Voice.Partials[Partial];
				if (Voice.Timbre == ETimbre::Pluck || Voice.Timbre == ETimbre::Harp || Voice.Timbre == ETimbre::PizzicatoCello)
				{
					Voice.Partials[Partial] *= Voice.PartialDecays[Partial];
				}
				if (Voice.Partials[Partial] < 0.000001f)
				{
					Voice.Partials[Partial] = 0.0f;
				}
				const float Next = TwiceCosine * Current - Previous;
				Previous = Current;
				Current = Next;
			}
			if (Voice.Timbre == ETimbre::Bowed || Voice.Timbre == ETimbre::Violin)
			{
				Sample = Sample * 0.83f + static_cast<float>(FMath::Sin(Voice.SecondaryPhase)) * 0.12f
					+ Breath * 0.085f;
				Sample *= 0.93f + 0.07f * static_cast<float>(FMath::Sin(Voice.ModulationPhase * 2.0));
			}
			else if (Voice.Timbre == ETimbre::Reed)
			{
				Sample += Breath * (0.16f + Voice.Transient * 0.10f);
			}
			else
			{
				Sample += Breath * Voice.Transient * 0.12f;
			}
		}
		break;
	case ETimbre::Bell:
		Sample = Fundamental * 0.8f;
		if (Voice.Partials[3] > 0.0f)
		{
			Sample += static_cast<float>(FMath::Sin(Phase * 4.0)) * 0.20f * Voice.Transient;
		}
		break;
	case ETimbre::Flute:
		Sample = Fundamental * 0.82f + Breath * 0.18f;
		if (Voice.Partials[1] > 0.0f)
		{
			Sample += static_cast<float>(FMath::Sin(Phase * 2.0)) * 0.10f;
		}
		Sample *= 0.97f + 0.03f * static_cast<float>(FMath::Sin(Voice.ModulationPhase));
		break;
	case ETimbre::Drum:
		Sample = Fundamental * 0.78f + static_cast<float>(FMath::Sin(Voice.SecondaryPhase)) * 0.15f
			+ Breath * Voice.Transient * 0.6f;
		Voice.PitchMultiplier += (1.0f - Voice.PitchMultiplier) * PitchSlew;
		break;
	case ETimbre::Shaker:
		Sample = Breath * 1.6f;
		break;
	case ETimbre::Wood:
		Sample = Fundamental * 0.45f + static_cast<float>(FMath::Sin(Voice.SecondaryPhase)) * 0.30f
			+ Breath * Voice.Transient * 0.65f;
		break;
	}
	const double VibratoDepth = Voice.Timbre == ETimbre::Flute ? 0.0025 : Voice.Timbre == ETimbre::Bowed ? 0.0018
		: Voice.Timbre == ETimbre::Reed ? 0.0012 : 0.0;
	const double Vibrato = VibratoDepth > 0.0
		? 1.0 + VibratoDepth * Voice.Attack * FMath::Sin(Voice.ModulationPhase) : Voice.PitchMultiplier;
	Voice.Phase += Voice.PhaseStep * Vibrato * PitchWobble(Voice);
	if (Voice.Phase >= MusicTwoPi)
	{
		Voice.Phase -= MusicTwoPi;
	}
	Voice.SecondaryPhase += Voice.PhaseStep * (Voice.Timbre == ETimbre::Drum ? 1.59 * Voice.PitchMultiplier
		: Voice.Timbre == ETimbre::Wood ? 2.73 : 1.0025);
	if (Voice.SecondaryPhase >= MusicTwoPi)
	{
		Voice.SecondaryPhase -= MusicTwoPi;
	}
	Voice.ModulationPhase += ModulationStep;
	if (Voice.ModulationPhase >= MusicTwoPi)
	{
		Voice.ModulationPhase -= MusicTwoPi;
	}
	Voice.Transient *= Voice.TransientDecay;
	Voice.Attack = FMath::Min(1.0f, Voice.Attack + Voice.AttackStep);
	const float Release = FMath::Min(1.0f, static_cast<float>(Voice.Remaining) / Voice.ReleaseFrames);
	Sample *= Voice.Envelope * Voice.Attack * Release;
	Voice.Envelope *= Voice.Decay;
	if (--Voice.Remaining <= 0)
	{
		Voice.bPlaying = false;
	}
	return Sample;
}
