#include "AcMusicRenderer.h"
#include "AcMusicDungeonPiece.h"
#include "AcMusicLandscapePiece.h"
#include "AcMusicSampleBank.h"

void FAcMusicRenderer::AddDungeonNotes(uint64 Bar, int32 Eighth, TConstArrayView<FDungeonNote> Notes, float Makeup)
{
	const EAcMusicInterior Interior = ScoreParameters.Interior;
	const FAcLandscapePosition Position = GetAcLandscapePosition(Bar, AcDungeonStatementBars,
		GetAcDungeonRestBars(Interior), GetAcDungeonStatements(Interior));
	if (Position.bResting)
	{
		return;
	}
	FAcLandscapePosition PlanPosition = Position;
	if (Position.bClosing)
	{
		PlanPosition.Statement = AcLandscapeStatements - 1;
	}
	const FAcLandscapeStatement& Plan = GetAcLandscapeStatement(PlanPosition, Variation(Position.Piece));
	const int32 Step = Position.StatementBar * 6 + Eighth;
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	for (int32 Index = 0; Index < Notes.Num(); ++Index)
	{
		const FDungeonNote& Note = Notes[Index];
		float Onset = Note.Step;
		// Preserve the first statement exactly; later answers reverse its two
		// eight-bar passages, while keeping their recorded duet voices.
		if (Position.Statement > 0 && Plan.bAnswer && Note.Part == EDungeonPart::Lead && Onset >= 12.0f && Onset < 108.0f)
		{
			Onset += Onset < 60.0f ? 48.0f : -48.0f;
		}
		if (FMath::FloorToInt(Onset) != Step)
		{
			continue;
		}
		float Level = 1.0f;
		if (Position.Statement > 0)
		{
			Level = Plan.Energy / 0.85f;
			if (Plan.bInterlude && (Note.Part == EDungeonPart::Motion || Note.Part == EDungeonPart::Color))
			{
				Level *= 0.45f;
			}
			if (Plan.bDescant && Note.Part == EDungeonPart::Answer)
			{
				Level *= 1.15f;
			}
		}
		if (Position.bClosing && Position.StatementBar >= 16)
		{
			Level *= 1.0f - (Position.StatementBar - 15) * 0.15f;
		}
		// Heavy encounters own the bottom. Ancient retains the approved softer
		// organ rather than dropping it, and yields drum/lead space to danger.
		if (bHeavy && Note.Part == EDungeonPart::Bed)
		{
			Level *= Interior == EAcMusicInterior::Ancient ? 0.501187f : 0.35f;
		}
		if (Interior == EAcMusicInterior::Ancient && bThreatened)
		{
			Level *= Note.Part == EDungeonPart::Motion ? 0.630957f : Note.Part == EDungeonPart::Lead ? 0.707946f : 1.0f;
		}
		int32 Tone = Note.Semitones;
		// These classes retain their approved calm modes inside a dungeon.
		// Actual threat darkens second/sixth and Mixolydian's major third.
		if (bThreatened)
		{
			Tone = AcLandscapeDarkPitch(Tone, true);
			if (Interior == EAcMusicInterior::Delve && (Tone % 12 + 12) % 12 == 4)
			{
				--Tone;
			}
		}
		const FHumanTouch Touch = GetHumanTouch(Index + 100, 0.015f, 0.05f);
		const float Unit = EighthSeconds();
		const float Release = Note.ReleaseEighths * Unit;
		FVoice* Voice = AddVoice(Note.Timbre, Tone, Note.Gain * Level * Makeup * Touch.Lift,
			Note.Eighths * Unit + Release, Note.Pan, true, ELayer::Ambient,
			(Onset - Step) * Unit + Touch.LateSeconds, Note.AttackEighths * Unit);
		if (!Voice)
		{
			continue;
		}
		// Keep the performed take selected in the approved clip. This also keeps
		// citadel away from scooped trumpet roots and preserves percussion balance.
		if (Voice->Recording)
		{
			const int32 Midi = ScoreParameters.RootMidi + Tone;
			const EAcMusicSampleInstrument Instrument = SampleInstrument(Note.Timbre);
			Voice->Recording = SampleBank->Find(Instrument, Note.RecordingRootMidi, Note.RecordingVariation);
			if (!Voice->Recording || (!IsAcMusicPercussion(Instrument) && FMath::Abs(Voice->Recording->RootMidi - Midi) > 8))
			{
				Voice->bPlaying = false;
				CountMissingSample(Instrument, Midi);
				continue;
			}
			Voice->SampleIncrement = GetAcMusicPlaybackRatio(*Voice->Recording, Midi) * Voice->Recording->SampleRate / SampleRate;
		}
		Voice->AttackStep = 1.0f / FMath::Max(1.0f, SampleRate * Note.AttackEighths * Unit);
		Voice->ReleaseFrames = FMath::Max(1, FMath::RoundToInt(SampleRate * Release));
		Voice->bQuadraticRelease = true;
		if (Voice->Recording)
		{
			Voice->Remaining = FMath::Min(FMath::RoundToInt((Note.Eighths * Unit + Release) * SampleRate),
				FMath::FloorToInt((Voice->Recording->Frames.Num() - 1) / Voice->SampleIncrement));
		}
	}
}
