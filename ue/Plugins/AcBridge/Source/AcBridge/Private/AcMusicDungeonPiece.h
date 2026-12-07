#pragma once

#include "AcMusicParameters.h"

// The approved class sketches contain an entrance, two eight-bar phrases and a
// closing pair of bars. Seven statements at 96 BPM make 175 seconds of music;
// sewer's six at 84 BPM make 171 seconds. Both leave ten seconds of rest.
inline constexpr int32 AcDungeonStatementBars = 20;

inline bool HasAcMusicDungeonClassScore(EAcMusicInterior Interior)
{
	return Interior == EAcMusicInterior::Citadel || Interior == EAcMusicInterior::Cavern
		|| Interior == EAcMusicInterior::Delve || Interior == EAcMusicInterior::Ancient
		|| Interior == EAcMusicInterior::Sewer || Interior == EAcMusicInterior::Forge;
}

inline int32 GetAcDungeonStatements(EAcMusicInterior Interior)
{
	return Interior == EAcMusicInterior::Sewer ? 6 : 7;
}

inline int32 GetAcDungeonRestBars(EAcMusicInterior Interior)
{
	return Interior == EAcMusicInterior::Sewer ? 7 : 8;
}
