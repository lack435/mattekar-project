#pragma once

#include "AcMusicParameters.h"

// Where the playing score comes from, in the documented order: an interior's own score, then
// a town's, then a named region's, then the coast's or the terrain biome's (the music domain
// resolves the coast into the biome).
enum class EAcMusicScoreSource : uint8
{
	Interior, Town, NamedRegion, Biome
};

// Whether a named region has a score of its own: every named region does. None, outside the
// named regions, is the one that resolves to the coast or the terrain biome.
inline bool HasAcMusicNamedRegionScore(EAcMusicNamedRegion Region)
{
	return Region == EAcMusicNamedRegion::ObsidianPlains || Region == EAcMusicNamedRegion::HalaetanIsles
		|| Region == EAcMusicNamedRegion::Aerlinthe
		|| Region == EAcMusicNamedRegion::SingularityCaul
		|| Region == EAcMusicNamedRegion::VesayenIsles
		|| Region == EAcMusicNamedRegion::MaraeLassel
		|| Region == EAcMusicNamedRegion::AsheronsIsle
		|| Region == EAcMusicNamedRegion::DarkIsle
		|| Region == EAcMusicNamedRegion::AphusLassel
		|| Region == EAcMusicNamedRegion::Vissidal
		|| Region == EAcMusicNamedRegion::NorthernDirelands;
}

inline EAcMusicScoreSource ResolveAcMusicScoreSource(const FAcMusicParameters& Score)
{
	if (Score.Biome == EAcMusicBiome::Interior)
	{
		return EAcMusicScoreSource::Interior;
	}
	if (Score.Region != EAcMusicRegion::Biome)
	{
		return EAcMusicScoreSource::Town;
	}
	return HasAcMusicNamedRegionScore(Score.NamedRegion) ? EAcMusicScoreSource::NamedRegion : EAcMusicScoreSource::Biome;
}

// The character venues with scores of their own (Music cards 84 and 86): a tavern by its town's
// culture (the Aluvian tavern also plays where a tavern has no town culture, the typical fantasy
// tavern), the casinos, whatever town they stand in, and the meeting halls by their town's
// culture (an Aluvian hall likewise where a hall's town has none). A venue answers no danger:
// no dark mode, no drive, no stinger, no danger layer and no creature cue.
// The main theme at character select (Music card 92) plays as a venue too, no danger: two pieces,
// The Long Road and Drums of the Games, taking turns by visit (The Long Road first).
// The Marketplace of Dereth (Music card 88) is a venue of every culture, whatever its region.
// The Wedding Hall (Music card 90) celebrates, whatever its region.
// The arenas (Music card 87) are the one venue that answers danger, and they answer it themselves:
// their score's wait gives way to its own bout on the bar line danger turns dark, so the arena
// still plays no drive, no stinger, no danger layer and no creature cue.
// The great libraries (Music card 91), Cragstone's, Zaikhal's and Hebian-to's, play a quiet study
// piece by their town's culture (an Aluvian one where the culture is unknown).
enum class EAcMusicVenue : uint8
{
	None, AluvianTavern, GharundimTavern, ShoTavern, Casino, AluvianHall, GharundimHall, ShoHall, MainTheme, Marketplace,
	WeddingHall, Arena, AluvianLibrary, GharundimLibrary, ShoLibrary
};

inline EAcMusicVenue GetAcMusicVenue(const FAcMusicParameters& Score)
{
	if (ResolveAcMusicScoreSource(Score) != EAcMusicScoreSource::Interior)
	{
		return EAcMusicVenue::None;
	}
	if (Score.bMainTheme)
	{
		return EAcMusicVenue::MainTheme;
	}
	if (Score.Interior == EAcMusicInterior::Casino)
	{
		return EAcMusicVenue::Casino;
	}
	if (Score.Interior == EAcMusicInterior::Marketplace)
	{
		return EAcMusicVenue::Marketplace;
	}
	if (Score.Interior == EAcMusicInterior::WeddingHall)
	{
		return EAcMusicVenue::WeddingHall;
	}
	if (Score.Interior == EAcMusicInterior::Arena)
	{
		return EAcMusicVenue::Arena;
	}
	if (Score.Interior == EAcMusicInterior::Library)
	{
		return Score.Region == EAcMusicRegion::Gharundim ? EAcMusicVenue::GharundimLibrary
			: Score.Region == EAcMusicRegion::Sho ? EAcMusicVenue::ShoLibrary : EAcMusicVenue::AluvianLibrary;
	}
	if (Score.Interior == EAcMusicInterior::MeetingHall)
	{
		return Score.Region == EAcMusicRegion::Gharundim ? EAcMusicVenue::GharundimHall
			: Score.Region == EAcMusicRegion::Sho ? EAcMusicVenue::ShoHall : EAcMusicVenue::AluvianHall;
	}
	if (Score.Interior != EAcMusicInterior::Tavern)
	{
		return EAcMusicVenue::None;
	}
	return Score.Region == EAcMusicRegion::Gharundim ? EAcMusicVenue::GharundimTavern
		: Score.Region == EAcMusicRegion::Sho ? EAcMusicVenue::ShoTavern : EAcMusicVenue::AluvianTavern;
}

inline bool IsAcMusicVenue(const FAcMusicParameters& Score)
{
	return GetAcMusicVenue(Score) != EAcMusicVenue::None;
}

// Whether a venue's own score darkens under threat (the arenas' bout); every other venue's band
// plays on.
inline bool DoesAcMusicVenueAnswerDanger(EAcMusicVenue Venue)
{
	return Venue == EAcMusicVenue::Arena;
}

inline bool IsAcMusicAluvianTavern(const FAcMusicParameters& Score)
{
	return GetAcMusicVenue(Score) == EAcMusicVenue::AluvianTavern;
}

// The named region whose score plays, or None when another source wins or it has no score.
inline EAcMusicNamedRegion GetAcMusicRegionScore(const FAcMusicParameters& Score)
{
	return ResolveAcMusicScoreSource(Score) == EAcMusicScoreSource::NamedRegion ? Score.NamedRegion : EAcMusicNamedRegion::None;
}

// The playing score's key, in semitones above the requested root: every score is written
// against D; the Halaetan Isles and Aerlinthe keep their approved clips' E (+2) and the
// Singularity Caul its B-flat (-4). The renderer applies it to
// the whole mix (the score, the creature cues, the danger layers and the residents) on the bar
// line, so everything changes key together.
inline int32 GetAcMusicScoreRootOffset(const FAcMusicParameters& Score)
{
	const EAcMusicNamedRegion Region = GetAcMusicRegionScore(Score);
	return Region == EAcMusicNamedRegion::HalaetanIsles || Region == EAcMusicNamedRegion::Aerlinthe ? 2
		: Region == EAcMusicNamedRegion::SingularityCaul ? -4
		: Region == EAcMusicNamedRegion::MaraeLassel ? -3
		: Region == EAcMusicNamedRegion::AsheronsIsle ? 5
		: Region == EAcMusicNamedRegion::DarkIsle ? -2
		: Region == EAcMusicNamedRegion::AphusLassel ? -5
		: Region == EAcMusicNamedRegion::Vissidal ? -2 : 0;
}
