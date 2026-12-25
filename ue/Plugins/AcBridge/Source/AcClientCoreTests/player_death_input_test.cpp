#include "DatTestFile.h"

#include "AcCore/AcLoginMessages.h"
#include "AcCore/AcMotionInterpreter.h"
#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcShadowState.h"

#include <cassert>
#include <cmath>
#include <filesystem>
#include <map>
#include <random>
#include <string>
#include <vector>

// #7155: a player the server holds in the Dead motion keeps it whatever movement keys are held or pressed, as
// retail's command interpreter refuses to take control from the server while the player is dead. A held key applies
// again only once the server moves the player out of Dead (the lifestone arrival).

using AcCoreTest::AppendWords;
using AcCoreTest::MakeUnposedAnimation;
using AcCoreTest::WriteMovementDat;

static constexpr uint32_t SetupId = 0x02000001u;
static constexpr uint32_t AnimationId = 0x03000001u;
static constexpr uint32_t MotionTableId = 0x09000001u;
static constexpr uint32_t BlockId = 0x1234FFFFu;
static constexpr uint32_t BlockInfoId = 0x1234FFFEu;
static constexpr uint32_t StartCell = 0x12340001u;
static constexpr uint32_t Quarter = 0x3E800000u;
static constexpr uint32_t Half = 0x3F000000u;
static constexpr uint32_t One = 0x3F800000u;
static constexpr uint32_t Ten = 0x41200000u;

static void WriteDats(const std::filesystem::path& Folder)
{
	constexpr uint32_t PeaceStyle = 0x8000003Du;
	constexpr uint32_t Rate = 0x41F00000u;
	std::map<uint32_t, std::vector<uint8_t>> Portal{
		{SetupId, {}}, {AnimationId, MakeUnposedAnimation(AnimationId)}, {MotionTableId, {}},
		{0x0E000003u, {}}, {0x0E000004u, {}}, {0x0E000018u, {}}, {0x13000000u, {}},
	};
	AppendWords(Portal[SetupId], {SetupId, 0, 0, 0, 0, 0, 0, 1, 0, 0, Quarter, Quarter, One, Quarter, Half, Half});
	Portal[SetupId].resize(Portal[SetupId].size() + 32); // Sorting and selection spheres.
	AppendWords(Portal[SetupId], {0, AnimationId, 0, MotionTableId, 0, 0});
	// The peace style's neutral, locomotion and Dead cycles.
	AppendWords(Portal[MotionTableId], {MotionTableId, PeaceStyle, 1, PeaceStyle, AcCore::MotionCommand::Ready, 5,
		0x003D0003u, 1, AnimationId, 0, 0, Rate,
		0x003D0005u, 1, AnimationId, 0, 0, Rate,
		0x003D0006u, 1, AnimationId, 0, 0, Rate,
		0x003D0007u, 1, AnimationId, 0, 0, Rate,
		0x003D0011u, 1, AnimationId, 0, 0, Rate,
		0, 0});
	AppendWords(Portal[0x0E000003u], {0x0E000003u});
	Portal[0x0E000003u].resize(4 + 18 * 4);
	AppendWords(Portal[0x0E000004u], {0x0E000004u, 0});
	AppendWords(Portal[0x0E000018u], {0x0E000018u});
	Portal[0x0E000018u].resize(4 + 12 * 4);
	AppendWords(Portal[0x13000000u], {0x13000000u, 1, 3, 0});
	Portal[0x13000000u].resize(16 + 32 + 256 * 4);
	std::map<uint32_t, std::vector<uint8_t>> Cells{{BlockId, {}}, {BlockInfoId, {}}};
	AppendWords(Cells[BlockId], {BlockId, 1});
	Cells[BlockId].resize(252);
	AppendWords(Cells[BlockInfoId], {BlockInfoId, 0, 0, 0});
	assert(WriteMovementDat(Folder / "client_portal.dat", Portal));
	assert(WriteMovementDat(Folder / "client_cell_1.dat", Cells));
}

int main()
{
	using namespace AcCore;
	const std::filesystem::path Folder = std::filesystem::temp_directory_path() /
		("mattekar-player-death-input-" + std::to_string(std::random_device{}()));
	assert(std::filesystem::create_directory(Folder));
	WriteDats(Folder);
	{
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
			0x400, StartCell, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		const auto Step = [&]()
		{
			Now += 0.1;
			Player.Advance(World, Now);
		};
		const auto Forward = [&]() { return Player.GetSnapshot().Movement.Forward.Command; };
		// Every MoveToState the player sent since the last call; an empty list means nothing went to the server.
		const auto TakeMotions = [&]()
		{
			std::vector<FRawMotionState> Sent;
			for (std::vector<uint8_t> Bytes = Player.TakeAction(1); !Bytes.empty(); Bytes = Player.TakeAction(1))
			{
				FMoveToState Message;
				if (DecodeMoveToState(Bytes.data(), Bytes.size(), Message))
				{
					Sent.push_back(Message.State);
				}
			}
			return Sent;
		};
		// A server (non-autonomous) UpdateMotion setting the peace style's forward command.
		const auto ReceiveForward = [&](uint32_t Stamp, uint32_t ForwardIndex)
		{
			Consume({UpdateMotionMessageType, PlayerId, (Stamp << 16) | 1u, 1, 0x003D0000u, 0x3u,
				(ForwardIndex << 16) | 0x003Du});
		};
		Step();
		Step();
		assert(Player.GetSnapshot().bGrounded && Forward() == MotionCommand::Ready);

		// The player is backing up when the server kills them.
		FPlayerMovementInput Back;
		Back.bEnabled = true;
		Back.Forward = -1;
		Player.ApplyInput(Back, Now);
		Step();
		assert(Forward() != MotionCommand::Ready && Forward() != MotionCommand::Dead);
		ReceiveForward(1, 0x0011u);
		assert(Forward() == MotionCommand::Dead);
		TakeMotions();
		const FVector3 Corpse = Player.GetSnapshot().Position.Origin;

		// The held key, a repeat of it and a new key all leave the corpse where it lies and tell the server nothing.
		for (int Index = 0; Index < 30; ++Index)
		{
			Step();
			Player.ApplyInput(Back, Now);
			assert(Forward() == MotionCommand::Dead);
		}
		FPlayerMovementInput Ahead = Back;
		Ahead.Forward = 1;
		Player.ApplyInput(Ahead, Now);
		Player.ApplyInput(Back, Now);
		assert(!Player.SetStance(MotionCommand::Sitting, Now));
		assert(!Player.TurnToHeading(90.0f, false, Now));
		for (int Index = 0; Index < 10; ++Index)
		{
			Step();
		}
		assert(Forward() == MotionCommand::Dead);
		const FVector3 After = Player.GetSnapshot().Position.Origin;
		assert(std::abs(After.X - Corpse.X) < 0.001f && std::abs(After.Y - Corpse.Y) < 0.001f);
		assert(TakeMotions().empty());

		// Out of Dead (the server's lifestone arrival), the still-held key moves the player again.
		ReceiveForward(2, 0x0003u);
		for (int Index = 0; Index < 5; ++Index)
		{
			Step();
		}
		assert(Forward() != MotionCommand::Dead && Forward() != MotionCommand::Ready);
		assert(!TakeMotions().empty());

		// #9506: circling a locked target, the heading follows it every frame. A swing of the server's keeps the player
		// through that, and gives way to a heading the player turned to.
		FPlayerMovementInput Circle;
		Circle.bEnabled = true;
		Circle.Sidestep = 1;
		Circle.Heading = 90.0f;
		Circle.bHeadingYields = true;
		Player.ApplyInput(Circle, Now);
		assert(!Player.GetSnapshot().bServerControlled);
		ReceiveForward(3, 0x0003u);
		assert(Player.GetSnapshot().bServerControlled);
		Circle.Heading = 95.0f;
		Player.ApplyInput(Circle, Now);
		assert(Player.GetSnapshot().bServerControlled);
		Circle.Heading = 100.0f;
		Circle.bHeadingYields = false;
		Player.ApplyInput(Circle, Now);
		assert(!Player.GetSnapshot().bServerControlled);
	}
	std::filesystem::remove_all(Folder);
	return 0;
}
