#include "AcMusicRenderer.h"

// Listener-approved palette: art-lab previews/audio/dungeon-variety/round5/cavern-ocarina-flute-duet.wav.
// Onsets and gates are in eighths; recorded articulation and relative voice levels
// retain the selected short form. AddDungeonNotes develops the full piece.
void FAcMusicRenderer::AddCavernScore(uint64 Bar, int32 Eighth)
{
	static constexpr FDungeonNote Notes[] =
	{
		{0.0f, ETimbre::Contrabass, -12, 10.4f, 0.0229157f, 0.0f, 2.0f, 2.0f, EDungeonPart::Bed, 38, 0},
		{3.0f, ETimbre::Hang, 12, 5.2f, 0.0509286f, 0.4f, 0.06f, 2.4f, EDungeonPart::Color, 62, 0},
		{12.0f, ETimbre::Contrabass, -12, 10.4f, 0.0215987f, 0.0f, 2.0f, 2.0f, EDungeonPart::Bed, 38, 0},
		{12.5f, ETimbre::OcarinaSmall, 43, 2.325f, 0.0441073f, 0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 93, 0},
		{17.0f, ETimbre::OcarinaSmall, 39, 1.86f, 0.0436937f, 0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 89, 0},
		{21.0f, ETimbre::OcarinaSmall, 38, 1.395f, 0.0467885f, 0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 88, 0},
		{23.5f, ETimbre::OcarinaSmall, 36, 1.86f, 0.0480565f, 0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 86, 0},
		{24.0f, ETimbre::ConcertFlute, 12, 3.0f, 0.0196334f, -0.2f, 0.096f, 0.864f, EDungeonPart::Lead, 64, 0},
		{24.0f, ETimbre::Contrabass, -12, 10.4f, 0.0252077f, 0.0f, 2.0f, 2.0f, EDungeonPart::Bed, 38, 0},
		{27.0f, ETimbre::OcarinaSmall, 41, 2.325f, 0.0522759f, 0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 91, 0},
		{31.5f, ETimbre::OcarinaSmall, 39, 1.395f, 0.0545422f, 0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 89, 0},
		{34.0f, ETimbre::OcarinaSmall, 36, 1.395f, 0.0577291f, 0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 86, 0},
		{34.0f, ETimbre::Hang, 19, 5.2f, 0.0515128f, 0.4f, 0.06f, 2.4f, EDungeonPart::Color, 69, 0},
		{36.0f, ETimbre::Contrabass, -9, 10.4f, 0.0237383f, 0.0f, 2.0f, 2.0f, EDungeonPart::Bed, 42, 0},
		{36.5f, ETimbre::ConcertFlute, 19, 2.325f, 0.0700166f, -0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 69, 0},
		{40.0f, ETimbre::LogDrum, 10, 1.056f, 0.0082948f, -0.25f, 0.0192f, 0.336f, EDungeonPart::Color, 60, 0},
		{41.0f, ETimbre::ConcertFlute, 15, 1.86f, 0.0693513f, -0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 64, 0},
		{45.0f, ETimbre::ConcertFlute, 14, 1.395f, 0.0719888f, -0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 64, 0},
		{47.5f, ETimbre::ConcertFlute, 12, 1.86f, 0.0658146f, -0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 64, 0},
		{48.0f, ETimbre::Contrabass, -12, 10.4f, 0.0229999f, 0.0f, 2.0f, 2.0f, EDungeonPart::Bed, 38, 0},
		{51.0f, ETimbre::ConcertFlute, 17, 2.325f, 0.0691821f, -0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 69, 0},
		{55.0f, ETimbre::Hang, 15, 5.2f, 0.0488247f, 0.4f, 0.06f, 2.4f, EDungeonPart::Color, 65, 0},
		{55.5f, ETimbre::ConcertFlute, 15, 1.395f, 0.0689979f, -0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 64, 0},
		{58.0f, ETimbre::ConcertFlute, 12, 1.395f, 0.070251f, -0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 64, 0},
		{60.0f, ETimbre::Contrabass, -12, 10.4f, 0.0219493f, 0.0f, 2.0f, 2.0f, EDungeonPart::Bed, 38, 0},
		{60.5f, ETimbre::ConcertFlute, 19, 2.325f, 0.0658797f, -0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 69, 0},
		{65.0f, ETimbre::ConcertFlute, 15, 1.86f, 0.0607463f, -0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 64, 0},
		{69.0f, ETimbre::ConcertFlute, 14, 1.395f, 0.0599148f, -0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 64, 0},
		{71.5f, ETimbre::ConcertFlute, 12, 1.86f, 0.0673803f, -0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 64, 0},
		{72.0f, ETimbre::Contrabass, -12, 10.4f, 0.0260269f, 0.0f, 2.0f, 2.0f, EDungeonPart::Bed, 38, 0},
		{75.0f, ETimbre::ConcertFlute, 20, 2.325f, 0.076357f, -0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 69, 0},
		{79.5f, ETimbre::ConcertFlute, 14, 1.395f, 0.0783908f, -0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 64, 0},
		{82.0f, ETimbre::ConcertFlute, 12, 1.395f, 0.080094f, -0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 60, 0},
		{82.0f, ETimbre::Hang, 12, 5.2f, 0.053415f, 0.4f, 0.06f, 2.4f, EDungeonPart::Color, 62, 0},
		{84.0f, ETimbre::Contrabass, -9, 10.4f, 0.0255901f, 0.0f, 2.0f, 2.0f, EDungeonPart::Bed, 42, 0},
		{84.5f, ETimbre::OcarinaSmall, 43, 2.325f, 0.0518682f, 0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 93, 0},
		{88.0f, ETimbre::LogDrum, 10, 1.056f, 0.0093117f, -0.25f, 0.0192f, 0.336f, EDungeonPart::Color, 60, 0},
		{89.0f, ETimbre::OcarinaSmall, 39, 1.86f, 0.0541429f, 0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 89, 0},
		{93.0f, ETimbre::OcarinaSmall, 38, 1.395f, 0.0506379f, 0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 88, 0},
		{95.5f, ETimbre::OcarinaSmall, 36, 1.86f, 0.0484558f, 0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 86, 0},
		{96.0f, ETimbre::ConcertFlute, 12, 3.0f, 0.0178041f, -0.2f, 0.096f, 0.864f, EDungeonPart::Lead, 64, 0},
		{96.0f, ETimbre::Contrabass, -12, 10.4f, 0.0247505f, 0.0f, 2.0f, 2.0f, EDungeonPart::Bed, 38, 0},
		{99.0f, ETimbre::OcarinaSmall, 44, 2.325f, 0.0485951f, 0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 94, 0},
		{103.5f, ETimbre::OcarinaSmall, 38, 1.395f, 0.0486555f, 0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 88, 0},
		{105.0f, ETimbre::Hang, 19, 5.2f, 0.0459297f, 0.4f, 0.06f, 2.4f, EDungeonPart::Color, 69, 0},
		{106.0f, ETimbre::OcarinaSmall, 36, 1.395f, 0.0478275f, 0.2f, 0.0384f, 0.84f, EDungeonPart::Lead, 86, 0},
		{108.0f, ETimbre::Contrabass, -12, 10.4f, 0.0136591f, 0.0f, 2.0f, 2.0f, EDungeonPart::Bed, 38, 0},
		{114.0f, ETimbre::Hang, 12, 5.2f, 0.0281039f, 0.4f, 0.06f, 2.4f, EDungeonPart::Color, 62, 0},
	};
	AddDungeonNotes(Bar, Eighth, Notes, 0.866f);
}
