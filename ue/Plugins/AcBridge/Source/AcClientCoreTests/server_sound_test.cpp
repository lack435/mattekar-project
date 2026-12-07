#include "AcCore/AcServerSound.h"

#include <cassert>
#include <cmath>
#include <cstring>
#include <vector>

// The server's sounds (#5819): a SoundTable's set for a type and the roll's entry, the probability gate, and retail's
// level and pan for a sound at a distance and bearing from the player.

using AcCore::FDatSound;
using AcCore::FObjectPosition;
using AcCore::FSoundPlacement;

static void PutU32(std::vector<uint8_t>& Bytes, uint32_t Value)
{
	for (int Shift = 0; Shift < 32; Shift += 8)
	{
		Bytes.push_back(static_cast<uint8_t>(Value >> Shift));
	}
}

static void PutF32(std::vector<uint8_t>& Bytes, float Value)
{
	uint32_t Bits = 0;
	std::memcpy(&Bits, &Value, sizeof(Bits));
	PutU32(Bytes, Bits);
}

static void PutSound(std::vector<uint8_t>& Bytes, uint32_t Wave, float Priority, float Probability)
{
	PutU32(Bytes, Wave);
	PutF32(Bytes, Priority);
	PutF32(Bytes, Probability);
	PutF32(Bytes, 1.0f);
}

// A table with a type-2 set that has a child of its own (skipped over), then a type-5 set of three sounds.
static std::vector<uint8_t> MakeTable(uint32_t Id = 0x20000012u)
{
	std::vector<uint8_t> Bytes;
	PutU32(Bytes, Id);
	PutU32(Bytes, 0);
	PutU32(Bytes, 0);
	PutU32(Bytes, 2);
	PutU32(Bytes, 2);
	PutU32(Bytes, 1);
	PutSound(Bytes, 0x0A000001u, 0.5f, 1.0f);
	PutU32(Bytes, 1);
	PutU32(Bytes, 7);
	PutU32(Bytes, 1);
	PutSound(Bytes, 0x0A000007u, 0.5f, 1.0f);
	PutU32(Bytes, 0);
	PutU32(Bytes, 5);
	PutU32(Bytes, 3);
	PutSound(Bytes, 0x0A000051u, 0.2f, 1.0f);
	PutSound(Bytes, 0x0A000052u, 0.3f, 0.5f);
	PutSound(Bytes, 0x0A000053u, 0.4f, 1.0f);
	PutU32(Bytes, 0);
	return Bytes;
}

static void TestSelection()
{
	const std::vector<uint8_t> Table = MakeTable();
	FDatSound Sound;
	assert(AcCore::SelectDatSound(Table.data(), Table.size(), 5, 0.0f, Sound));
	assert(Sound.WaveId == 0x0A000051u && Sound.Priority == 0.2f);
	// trunc((3 - 1) * 0.99) is the second sound; only a roll of 1 reaches the last.
	assert(AcCore::SelectDatSound(Table.data(), Table.size(), 5, 0.99f, Sound));
	assert(Sound.WaveId == 0x0A000052u && Sound.Probability == 0.5f);
	assert(AcCore::SelectDatSound(Table.data(), Table.size(), 5, 1.0f, Sound));
	assert(Sound.WaveId == 0x0A000053u);
	assert(AcCore::SelectDatSound(Table.data(), Table.size(), 2, 0.5f, Sound));
	assert(Sound.WaveId == 0x0A000001u);
	// A nested set is not a type of the table; an absent type, another DAT type and a cut table play nothing.
	assert(!AcCore::SelectDatSound(Table.data(), Table.size(), 7, 0.0f, Sound));
	assert(!AcCore::SelectDatSound(Table.data(), Table.size(), 9, 0.0f, Sound));
	const std::vector<uint8_t> Script = MakeTable(0x34000012u);
	assert(!AcCore::SelectDatSound(Script.data(), Script.size(), 5, 0.0f, Sound));
	assert(!AcCore::SelectDatSound(Table.data(), Table.size() - 8, 5, 1.0f, Sound));

	assert(AcCore::PassesSoundProbability(0.5f, 16383));
	assert(!AcCore::PassesSoundProbability(0.5f, 16384));
	assert(AcCore::PassesSoundProbability(1.0f, 32767));
	assert(!AcCore::PassesSoundProbability(0.0f, 0));
}

static FObjectPosition At(uint32_t Cell, float X, float Y, float Z = 0.0f)
{
	FObjectPosition Position;
	Position.CellId = Cell;
	Position.Origin = {X, Y, Z};
	return Position;
}

static void TestPlacement()
{
	constexpr uint32_t Cell = 0xA9B40031u;
	const FObjectPosition Player = At(Cell, 100.0f, 100.0f);

	// Within 5 m the sound plays at its own volume, unpanned: half volume is -6 dB.
	FSoundPlacement Near = AcCore::PlaceSound(Player, At(Cell, 102.0f, 100.0f), 0.5f);
	assert(Near.bAudible && Near.Decibels == -6 && Near.Pan == 0);
	assert(AcCore::PlaceSound(Player, At(Cell, 101.0f, 100.0f), 1.0f).Decibels == 0);

	// Beyond it, 25 / d^2: a quarter at 10 m is -12 dB. Facing north, east is right and west left; retail's
	// slightly short degree scale makes a right angle 14, not 15.
	FSoundPlacement East = AcCore::PlaceSound(Player, At(Cell, 110.0f, 100.0f), 1.0f);
	assert(East.bAudible && East.Decibels == -12 && East.Pan == 14);
	assert(AcCore::PlaceSound(Player, At(Cell, 90.0f, 100.0f), 1.0f).Pan == -14);
	assert(AcCore::PlaceSound(Player, At(Cell, 100.0f, 110.0f), 1.0f).Pan == 0);

	// Quiet with distance until under the -50 dB floor, where it does not play.
	assert(AcCore::PlaceSound(Player, At(Cell, 140.0f, 100.0f), 1.0f).Decibels == -36);
	const FSoundPlacement Far = AcCore::PlaceSound(Player, At(Cell, 100.0f, 200.0f), 1.0f);
	assert(!Far.bAudible && Far.Decibels == -50);
	assert(!AcCore::PlaceSound(Player, At(Cell, 101.0f, 100.0f), 0.0f).bAudible);

	// Across a landblock edge the offset is measured globally: 4 m away, full volume.
	assert(AcCore::PlaceSound(At(Cell, 190.0f, 100.0f), At(0xAAB40001u, 2.0f, 100.0f), 1.0f).Decibels == 0);
	assert(AcCore::PositionDistance(At(Cell, 190.0f, 100.0f), At(0xAAB40001u, 2.0f, 103.0f)) == 5.0f);

	// Facing east, a sound ahead is centred and one to the south is on the right.
	FObjectPosition FacingEast = Player;
	FacingEast.Rotation = {std::sqrt(0.5f), 0.0f, 0.0f, -std::sqrt(0.5f)};
	assert(AcCore::PlaceSound(FacingEast, At(Cell, 110.0f, 100.0f), 1.0f).Pan == 0);
	assert(AcCore::PlaceSound(FacingEast, At(Cell, 100.0f, 90.0f), 1.0f).Pan == 14);
}

// #5848: an animation frame's sound hooks. SoundTweaked carries four words (wave, probability, priority, volume), so
// the hooks after it in the frame read from the right place.
static void TestHookSounds()
{
	constexpr uint32_t Animation = 0x03000007u;
	std::vector<uint8_t> Bytes;
	for (const uint32_t Word : {Animation, 3u, 1u, 1u})
	{
		PutU32(Bytes, Word);
	}
	for (int Transform = 0; Transform < 2; ++Transform) // Root position chunk, then the frame's one part.
	{
		for (const float Value : {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f})
		{
			PutF32(Bytes, Value);
		}
	}
	PutU32(Bytes, 4);
	PutU32(Bytes, 21); // SoundTweaked
	PutU32(Bytes, 0);
	PutU32(Bytes, 0x0A000101u);
	PutF32(Bytes, 0.5f);
	PutF32(Bytes, 0.75f);
	PutF32(Bytes, 0.25f);
	PutU32(Bytes, 1); // Sound, forward only
	PutU32(Bytes, 1);
	PutU32(Bytes, 0x0A000102u);
	PutU32(Bytes, 2); // SoundTable
	PutU32(Bytes, 0);
	PutU32(Bytes, 0x14u);
	PutU32(Bytes, 4); // AnimDone
	PutU32(Bytes, 0);

	AcCore::FDatAnimation Decoded;
	assert(AcCore::DecodeDatAnimation(Bytes.data(), Bytes.size(), Decoded));
	const std::vector<AcCore::FDatAnimationHook>& Hooks = Decoded.Frames[0].Hooks;
	assert(Hooks.size() == 4 && Hooks[0].PayloadSize == 16);
	assert(Hooks[1].Type == AcCore::EAnimationHookType::Sound && Hooks[1].Direction == 1);
	assert(Hooks[2].Type == AcCore::EAnimationHookType::SoundTable);

	std::vector<AcCore::FMotionAdvanceEvent> Events;
	for (const AcCore::FDatAnimationHook& Hook : Hooks)
	{
		Events.emplace_back(AcCore::FAnimationHookEvent{Animation, 0, 1, Hook, false});
	}
	Events.emplace_back(AcCore::FMotionDone{});
	std::vector<AcCore::FHookSound> Sounds;
	constexpr uint32_t Object = 0x80001235u;
	AcCore::CollectHookSounds(Object, Events, Sounds);
	assert(Sounds.size() == 3);
	assert(Sounds[0].ObjectId == Object && Sounds[0].WaveId == 0x0A000101u && Sounds[0].SoundType == 0);
	assert(Sounds[0].Probability == 0.5f && Sounds[0].Priority == 0.75f && Sounds[0].Volume == 0.25f);
	assert(Sounds[0].bRollsProbability);
	assert(Sounds[1].WaveId == 0x0A000102u && Sounds[1].Volume == 1.0f && !Sounds[1].bRollsProbability);
	assert(Sounds[2].WaveId == 0 && Sounds[2].SoundType == 0x14u);

	// A caller that never takes them keeps a bounded backlog.
	for (int Advance = 0; Advance < 200; ++Advance)
	{
		AcCore::CollectHookSounds(Object, Events, Sounds);
	}
	assert(Sounds.size() == 256);
}

int main()
{
	TestSelection();
	TestPlacement();
	TestHookSounds();
	return 0;
}
