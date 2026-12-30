#include "DatTestFile.h"

#include "AcCore/AcLoginMessages.h"
#include "AcCore/AcMotionInterpreter.h"
#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcShadowState.h"

#include <cassert>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <map>
#include <random>
#include <string>
#include <vector>

// #7301: when the local player leaves walkable ground without a jump (running off an edge, or the bounce after a
// landing), retail replaces its velocity with the held motion's ground velocity, with no vertical part; with no motion
// held the physical velocity carries on.
//
// The synthetic landblock, along +y at x 4 m: a 260 m plateau to y 24, a face too steep to stand on down to 60 m at
// y 48, then a walkable triangle of the next cell for about 4 m before the terrain drops away again. The player runs
// north off the plateau, slides down the face, lands on the walkable strip at about 50 m/s and leaves it on the next
// step: the bounce after a walkable landing.

using AcCoreTest::AppendWords;
using AcCoreTest::MakeUnposedAnimation;
using AcCoreTest::WriteMovementDat;

static constexpr uint32_t SetupId = 0x02000001u;
static constexpr uint32_t AnimationId = 0x03000001u;
static constexpr uint32_t MotionTableId = 0x09000001u;
static constexpr uint32_t BlockId = 0x1234FFFFu;
static constexpr uint32_t BlockInfoId = 0x1234FFFEu;
static constexpr uint32_t StartCell = 0x12340001u;
static constexpr float PlateauHeight = 260.0f;
static constexpr float LedgeTop = 60.0f;
static constexpr float LedgeFoot = 40.0f;
static constexpr float Abyss = -60.0f;
static constexpr float RunSpeed = 4.0f;

static uint32_t FloatBits(float Value)
{
	uint32_t Bits = 0;
	std::memcpy(&Bits, &Value, sizeof(Bits));
	return Bits;
}

static void WriteDats(const std::filesystem::path& Folder)
{
	constexpr uint32_t PeaceStyle = 0x8000003Du;
	constexpr uint32_t Rate = 0x41F00000u;
	const uint32_t Quarter = FloatBits(0.25f);
	const uint32_t Half = FloatBits(0.5f);
	const uint32_t One = FloatBits(1.0f);
	std::map<uint32_t, std::vector<uint8_t>> Portal{
		{SetupId, {}}, {AnimationId, MakeUnposedAnimation(AnimationId)}, {MotionTableId, {}},
		{0x0E000003u, {}}, {0x0E000004u, {}}, {0x0E000018u, {}}, {0x13000000u, {}},
	};
	AppendWords(Portal[SetupId], {SetupId, 0, 0, 0, 0, 0, 0, 1, 0, 0, Quarter, Quarter, One, Quarter, Half, Half});
	Portal[SetupId].resize(Portal[SetupId].size() + 32); // Sorting and selection spheres.
	AppendWords(Portal[SetupId], {0, AnimationId, 0, MotionTableId, 0, 0});
	// The peace style's neutral and locomotion cycles; walking and running carry their ground velocity (+y).
	constexpr uint32_t WithVelocity = 0x00010001u;
	AppendWords(Portal[MotionTableId], {MotionTableId, PeaceStyle, 1, PeaceStyle, AcCore::MotionCommand::Ready, 4,
		0x003D0003u, 1, AnimationId, 0, 0, Rate,
		0x003D0005u, WithVelocity, AnimationId, 0, 0, Rate, 0, FloatBits(3.12f), 0,
		0x003D0006u, WithVelocity, AnimationId, 0, 0, Rate, 0, FloatBits(-3.12f), 0,
		0x003D0007u, WithVelocity, AnimationId, 0, 0, Rate, 0, FloatBits(RunSpeed), 0,
		0, 0});
	AppendWords(Portal[0x0E000003u], {0x0E000003u});
	Portal[0x0E000003u].resize(4 + 18 * 4);
	AppendWords(Portal[0x0E000004u], {0x0E000004u, 0});
	AppendWords(Portal[0x0E000018u], {0x0E000018u});
	Portal[0x0E000018u].resize(4 + 12 * 4);
	// The region's land height table, indexed by the landblock's height bytes.
	AppendWords(Portal[0x13000000u], {0x13000000u, 1, 3, 0});
	Portal[0x13000000u].resize(16 + 32);
	AppendWords(Portal[0x13000000u],
		{0, FloatBits(PlateauHeight), FloatBits(LedgeTop), FloatBits(LedgeFoot), FloatBits(Abyss)});
	Portal[0x13000000u].resize(16 + 32 + 256 * 4);
	std::map<uint32_t, std::vector<uint8_t>> Cells{{BlockId, {}}, {BlockInfoId, {}}};
	AppendWords(Cells[BlockId], {BlockId, 1});
	Cells[BlockId].resize(8 + 81 * 2);
	// Vertex (x, y), 24 m apart, at x * 9 + y. Cell (0, 2) splits southwest to northeast, so at x 4 its southeast
	// triangle (walkable: 60 m falling to 40 m) gives way to its northwest one (falling to the abyss) at y 52.
	for (int X = 0; X < 9; ++X)
	{
		for (int Y = 0; Y < 9; ++Y)
		{
			Cells[BlockId].push_back(Y <= 1 ? 1 : Y == 2 ? 2 : X == 0 ? 4 : 3);
		}
	}
	Cells[BlockId].resize(252);
	AppendWords(Cells[BlockInfoId], {BlockInfoId, 0, 0, 0});
	assert(WriteMovementDat(Folder / "client_portal.dat", Portal));
	assert(WriteMovementDat(Folder / "client_cell_1.dat", Cells));
}

// One step on which the player went from walkable to not walkable: its velocity on the step after, the first whole
// step in the air, whether it had been airborne before the walkable ground it left, and that ground's upward normal.
struct FDeparture
{
	AcCore::FVector3 Next;
	bool bAfterLanding = false;
	float GroundNormalZ = 0.0f;
};

// Runs north off the plateau, letting go of forward on the first step in the air when bReleaseInAir, until two
// seconds after the second departure.
static std::vector<FDeparture> RunOffPlateau(const std::filesystem::path& Folder, bool bReleaseInAir)
{
	using namespace AcCore;
	constexpr uint32_t PlayerId = 0x50000001u;
	FShadowState World;
	FPlayerMovement Player;
	assert(Player.Open(Folder));
	double Now = 1.0;
	const auto Consume = [&](std::initializer_list<uint32_t> Words)
	{
		std::vector<uint8_t> Bytes;
		AppendWords(Bytes, Words);
		FInboundMessage Message;
		assert(World.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		Player.Observe(World, Message, Now);
	};
	Consume({CreatePlayerMessageType, PlayerId});
	Consume({CreateObjectMessageType, PlayerId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
		0x400, StartCell, FloatBits(4.0f), FloatBits(12.0f), FloatBits(PlateauHeight), FloatBits(1.0f), 0, 0, 0,
		SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
	const auto Step = [&]()
	{
		Now += 1.0 / 30.0;
		Player.Advance(World, Now);
	};
	for (int Index = 0; Index < 6; ++Index)
	{
		Step();
	}
	assert(Player.GetSnapshot().bWalkable);

	FPlayerMovementInput Run;
	Run.bEnabled = true;
	Run.Forward = 1;
	Run.bRun = true;
	Player.ApplyInput(Run, Now);
	std::vector<FDeparture> Departures;
	bool bWasAirborne = false;
	bool bReleased = false;
	bool bDeparted = false;
	int StepsLeft = 30 * 30;
	while (StepsLeft-- > 0)
	{
		const FPlayerMovementSnapshot Before = Player.GetSnapshot();
		const bool bWasWalkable = Before.bWalkable;
		Step();
		if (bDeparted)
		{
			Departures.back().Next = Player.GetSnapshot().Velocity;
			bDeparted = false;
		}
		const FPlayerMovementSnapshot After = Player.GetSnapshot();
		if (bWasWalkable && !After.bWalkable)
		{
			Departures.push_back({{}, bWasAirborne, Before.Contact ? Before.Contact->Plane.Normal.Z : 0.0f});
			bDeparted = true;
			if (Departures.size() == 2)
			{
				StepsLeft = 60;
			}
		}
		if (!After.bWalkable)
		{
			bWasAirborne = true;
			if (bReleaseInAir && !bReleased)
			{
				Player.ApplyInput(FPlayerMovementInput{0, 0, 0, false, false, true}, Now);
				bReleased = true;
			}
		}
	}
	return Departures;
}

// The rate the player runs at when the server moves it to an object on the plateau with a run rate of 2.
static float ServerMoveRunRate(const std::filesystem::path& Folder, bool bQualitiesKnown)
{
	using namespace AcCore;
	constexpr uint32_t PlayerId = 0x50000001u;
	constexpr uint32_t TargetId = 0x80000001u;
	constexpr uint32_t MoveToObject = 0x003D0006u;
	constexpr uint32_t RunTowards = 0x603u;
	FShadowState World;
	FPlayerMovement Player;
	assert(Player.Open(Folder));
	const auto Consume = [&](std::initializer_list<uint32_t> Words)
	{
		std::vector<uint8_t> Bytes;
		AppendWords(Bytes, Words);
		FInboundMessage Message;
		assert(World.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		Player.Observe(World, Message, 1.0);
	};
	const auto Create = [&](uint32_t Id, float North)
	{
		Consume({CreateObjectMessageType, Id, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
			0x400, StartCell, FloatBits(4.0f), FloatBits(North), FloatBits(PlateauHeight), FloatBits(1.0f), 0, 0, 0,
			SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
	};
	Consume({CreatePlayerMessageType, PlayerId});
	Create(PlayerId, 4.0f);
	Create(TargetId, 20.0f);
	if (bQualitiesKnown)
	{
		// A player description without skills or attributes: a Run skill of 0, so a run rate of 1.
		Consume({0xF7B0, PlayerId, 1, 0x0013, 0, 1, 0, PlayerId, 0, 0, 0, 0, 0});
	}
	double Now = 1.0;
	for (int Index = 0; Index < 6; ++Index)
	{
		Player.Advance(World, Now += 1.0 / 30.0);
	}
	Consume({UpdateMotionMessageType, PlayerId, 0x00010001u, 0, MoveToObject, TargetId, StartCell, FloatBits(4.0f),
		FloatBits(20.0f), FloatBits(PlateauHeight), RunTowards, FloatBits(1.0f), 0, FloatBits(100.0f), FloatBits(1.0f),
		FloatBits(1.0f), 0, FloatBits(2.0f)});
	for (int Index = 0; Index < 15; ++Index)
	{
		Player.Advance(World, Now += 1.0 / 30.0);
	}
	const FMotionCommandRate Forward = Player.GetSnapshot().Movement.Forward;
	assert(Forward.Command == MotionCommand::RunForward);
	return Forward.Rate;
}

int main()
{
	const std::filesystem::path Folder = std::filesystem::temp_directory_path() /
		("mattekar-player-leave-ground-" + std::to_string(std::random_device{}()));
	assert(std::filesystem::create_directory(Folder));
	WriteDats(Folder);
	// A server's move runs at the player's own rate, and at the rate it brings only before that is known.
	assert(ServerMoveRunRate(Folder, true) == 1.0f);
	assert(ServerMoveRunRate(Folder, false) == 2.0f);
	{
		// Forward held: running off the plateau keeps run speed into the air (the physical velocity on the ground is
		// zero), and the bounce after the landing trades the slide's speed for run speed with no vertical part.
		const std::vector<FDeparture> Held = RunOffPlateau(Folder, false);
		assert(Held.size() == 2 && !Held[0].bAfterLanding && Held[1].bAfterLanding);
		// The plateau is flat; the landing is the ledge's walkable slope (20 m over 24 m), not a steep face.
		assert(Held[0].GroundNormalZ > 0.99f);
		assert(Held[1].GroundNormalZ > 0.664f && Held[1].GroundNormalZ < 0.8f);
		for (const FDeparture& Departure : Held)
		{
			assert(std::abs(Departure.Next.X) < 0.01f && std::abs(Departure.Next.Y - RunSpeed) < 0.01f);
			// One step of gravity from zero.
			assert(Departure.Next.Z < 0.0f && Departure.Next.Z > -0.5f);
		}

		// Forward released in the air: the bounce has no motion velocity to take, so the slide's velocity carries on.
		const std::vector<FDeparture> Released = RunOffPlateau(Folder, true);
		assert(Released.size() == 2 && Released[1].bAfterLanding);
		assert(Released[1].Next.Y > 10.0f && Released[1].Next.Z < -10.0f);
	}
	std::filesystem::remove_all(Folder);
	return 0;
}
