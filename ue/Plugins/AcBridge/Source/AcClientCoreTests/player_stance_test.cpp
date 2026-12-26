#include "DatTestFile.h"

#include "AcCore/AcLoginMessages.h"
#include "AcCore/AcMotionInterpreter.h"
#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcShadowState.h"

#include <cassert>
#include <filesystem>
#include <map>
#include <random>
#include <string>
#include <vector>

// The player's held stances (#5771), as retail's posture keys drive CMotionInterp: Sit, Crouch and Sleep hold their
// stance until the player moves or asks for Ready; the Sit key toggles; none is taken while airborne.

using AcCoreTest::AppendWords;
using AcCoreTest::MakeUnposedAnimation;
using AcCoreTest::WriteMovementDat;

static constexpr uint32_t SetupId = 0x02000001u;
static constexpr uint32_t AnimationId = 0x03000001u;
static constexpr uint32_t WaveAnimationId = 0x03000002u;
static constexpr uint32_t BowDeepAnimationId = 0x03000003u;
static constexpr uint32_t WaveHighAnimationId = 0x03000004u;
static constexpr uint32_t LogoutAnimationId = 0x03000005u;
static constexpr uint32_t LogoutCommand = 0x1000011Eu;
static constexpr uint32_t CastWindupCommand = 0x10000070u;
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
		{WaveAnimationId, MakeUnposedAnimation(WaveAnimationId, 12)},
		{BowDeepAnimationId, MakeUnposedAnimation(BowDeepAnimationId, 6)},
		{WaveHighAnimationId, MakeUnposedAnimation(WaveHighAnimationId, 12)},
		{LogoutAnimationId, MakeUnposedAnimation(LogoutAnimationId, 12)},
		{0x0E000003u, {}}, {0x0E000004u, {}}, {0x0E000018u, {}}, {0x13000000u, {}},
	};
	AppendWords(Portal[SetupId], {SetupId, 0, 0, 0, 0, 0, 0, 1, 0, 0, Quarter, Quarter, One, Quarter, Half, Half});
	Portal[SetupId].resize(Portal[SetupId].size() + 32); // Sorting and selection spheres.
	AppendWords(Portal[SetupId], {0, AnimationId, 0, MotionTableId, 0, 0});
	// The peace style's neutral, locomotion and held pose cycles.
	AppendWords(Portal[MotionTableId], {MotionTableId, PeaceStyle, 1, PeaceStyle, AcCore::MotionCommand::Ready, 7,
		0x003D0003u, 1, AnimationId, 0, 0, Rate,
		0x003D0005u, 1, AnimationId, 0, 0, Rate,
		0x003D0012u, 1, AnimationId, 0, 0, Rate,
		0x003D0013u, 1, AnimationId, 0, 0, Rate,
		0x003D0014u, 1, AnimationId, 0, 0, Rate,
		0x003D00ECu, 1, BowDeepAnimationId, 0, 5, Rate,
		0x003D00F0u, 1, AnimationId, 0, 0, Rate,
		0, 1, 0x003D0003u, 4,
		AcCore::MotionCommand::Wave, 1, WaveAnimationId, 0, 11, Rate,
		AcCore::MotionCommand::WaveHigh, 1, WaveHighAnimationId, 0, 11, Rate,
		CastWindupCommand, 1, LogoutAnimationId, 0, 11, Rate,
		LogoutCommand, 1, LogoutAnimationId, 0, 11, Rate});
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
		("mattekar-player-stance-" + std::to_string(std::random_device{}()));
	assert(std::filesystem::create_directory(Folder));
	WriteDats(Folder);
	{
		constexpr uint32_t PlayerId = 0x50000001u;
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
		Consume({CreatePlayerMessageType, PlayerId});
		Consume({CreateObjectMessageType, PlayerId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
			0x400, StartCell, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		double Now = 1.0;
		const auto Step = [&]()
		{
			Now += 0.1;
			Player.Advance(World, Now);
		};
		const auto Forward = [&]() { return Player.GetSnapshot().Movement.Forward.Command; };
		Step();
		Step();
		assert(Player.GetSnapshot().ObjectId == PlayerId && Player.GetSnapshot().bGrounded);
		assert(Forward() == MotionCommand::Ready);

		// Sit holds through idle frames and is reported to the server.
		assert(Player.SetStance(MotionCommand::Sitting, Now, true));
		Step();
		assert(Forward() == MotionCommand::Sitting);
		assert(!Player.TakeAction(1).empty());
		Step();
		assert(Forward() == MotionCommand::Sitting);

		// The Sit key again stands the player up.
		assert(Player.SetStance(MotionCommand::Sitting, Now, true));
		Step();
		assert(Forward() == MotionCommand::Ready);

		// Crouch, then moving forward stands up, and stopping returns to Ready rather than to the crouch.
		assert(Player.SetStance(MotionCommand::Crouch, Now));
		Step();
		assert(Forward() == MotionCommand::Crouch);
		FPlayerMovementInput Walk;
		Walk.bEnabled = true;
		Walk.Forward = 1;
		Player.ApplyInput(Walk, Now);
		Step();
		assert(Forward() == MotionCommand::WalkForward);
		FPlayerMovementInput Idle;
		Idle.bEnabled = true;
		Player.ApplyInput(Idle, Now);
		Step();
		assert(Forward() == MotionCommand::Ready);

		// Sleep, then the Ready posture key.
		assert(Player.SetStance(MotionCommand::Sleeping, Now));
		Step();
		assert(Forward() == MotionCommand::Sleeping);
		assert(Player.SetStance(MotionCommand::Ready, Now));
		Step();
		assert(Forward() == MotionCommand::Ready);

		// Wave replaces Sleep with Ready, publishes the neutral report then one stamped action,
		// and leaves the forward lane available to new movement while the one-shot plays.
		assert(Player.SetStance(MotionCommand::Sleeping, Now));
		while (!Player.TakeAction(2).empty()) {}
		assert(Player.PlayAnimationEmote(MotionCommand::Wave, Now));
		const auto TakeMotion = [&]()
		{
			FMoveToState Message;
			for (std::vector<uint8_t> Bytes = Player.TakeAction(3); !Bytes.empty(); Bytes = Player.TakeAction(3))
			{
				if (DecodeMoveToState(Bytes.data(), Bytes.size(), Message))
				{
					return Message.State;
				}
			}
			assert(false);
			return Message.State;
		};
		const FRawMotionState Neutral = TakeMotion();
		assert(Neutral.ForwardCommand == MotionCommand::Ready && Neutral.Actions.empty());
		const FRawMotionState Emote = TakeMotion();
		assert(Emote.ForwardCommand == MotionCommand::Ready && Emote.Actions.size() == 1);
		const FMotionAction& Wave = Emote.Actions.front();
		assert(ExpandMotionCommand(Wave.CommandIndex) == MotionCommand::Wave && Wave.Stamp == 1 &&
			Wave.bAutonomous && Wave.Speed == 1.0f);
		Step();
		assert(Player.GetSnapshot().Cursor && Player.GetSnapshot().Cursor->Clip.AnimationId == WaveAnimationId);
		Player.ApplyInput(Walk, Now);
		const FRawMotionState DuringWave = TakeMotion();
		assert(DuringWave.ForwardCommand == MotionCommand::WalkForward && DuringWave.Actions.size() == 1 &&
			DuringWave.Actions.front().Stamp == Wave.Stamp);
		for (int Index = 0; Index < 8; ++Index)
		{
			Step();
		}
		Player.ApplyInput(Idle, Now);
		assert(TakeMotion().Actions.empty());

		// Point uses the forward lane with no motion action and repeated presses keep it held.
		assert(Player.PlayAnimationEmote(MotionCommand::PointState, Now));
		assert(TakeMotion().Actions.empty());
		assert(Player.PlayAnimationEmote(MotionCommand::PointState, Now));
		Step();
		assert(Forward() == MotionCommand::PointState);
		Player.ApplyInput(Walk, Now);
		Player.ApplyInput(Idle, Now);
		assert(Forward() == MotionCommand::Ready);

		const uint32_t BowDeep = MotionCommand::FindAnimationEmote("bOWDeePSTAtE");
		assert(BowDeep == MotionCommand::BowDeepState);
		assert(MotionCommand::FindAnimationEmote("BowDeep") == 0x1300007Du);
		assert(MotionCommand::FindAnimationEmote("WalkForward") == 0);
		assert(!MotionCommand::IsAnimationEmote(0x13000004u));
		assert(MotionCommand::IsAnimationEmote(MotionCommand::FindAnimationEmote("ATOYOT")));
		assert(MotionCommand::IsAnimationEmote(MotionCommand::FindAnimationEmote("YMCA")));
		while (!Player.TakeAction(3).empty()) {}
		assert(Player.PlayAnimationEmote(BowDeep, Now));
		const FRawMotionState HeldBow = TakeMotion();
		assert(HeldBow.ForwardCommand == BowDeep && HeldBow.Actions.empty());
		for (int Index = 0; Index < 8; ++Index)
		{
			Step();
		}
		assert(Forward() == BowDeep);
		assert(Player.GetSnapshot().Cursor && Player.GetSnapshot().Cursor->Clip.AnimationId == BowDeepAnimationId);
		Player.ApplyInput(Walk, Now);
		assert(TakeMotion().ForwardCommand == MotionCommand::WalkForward);
		Player.ApplyInput(Idle, Now);
		assert(TakeMotion().ForwardCommand == MotionCommand::Ready);

		const uint32_t WaveHigh = MotionCommand::FindAnimationEmote("WaveHigh");
		assert(WaveHigh == MotionCommand::WaveHigh);
		assert(Player.PlayAnimationEmote(WaveHigh, Now));
		assert(TakeMotion().Actions.empty());
		const FRawMotionState HighWave = TakeMotion();
		assert(HighWave.ForwardCommand == MotionCommand::Ready && HighWave.Actions.size() == 1);
		const FMotionAction& HighWaveAction = HighWave.Actions.front();
		assert(ExpandMotionCommand(HighWaveAction.CommandIndex) == WaveHigh &&
			HighWaveAction.Stamp == Wave.Stamp + 1 && HighWaveAction.bAutonomous);
		Step();
		assert(Player.GetSnapshot().Cursor && Player.GetSnapshot().Cursor->Clip.AnimationId == WaveHighAnimationId);
		for (int Index = 0; Index < 8; ++Index)
		{
			Step();
		}

		// The server's logoff update plays a one-shot on the local player.
		const auto ReceiveLogoutMotion = [&](uint32_t UpdateStamp)
		{
			Consume({UpdateMotionMessageType, PlayerId, (UpdateStamp << 16) | 1u, 1,
				0x003D0000u, 0x83u, 0x0003003Du, 0x0002011Eu, One});
		};
		ReceiveLogoutMotion(1);
		assert(Player.GetSnapshot().Cursor && Player.GetSnapshot().Cursor->Clip.AnimationId == LogoutAnimationId);
		for (int Index = 0; Index < 8; ++Index)
		{
			Step();
		}
		ReceiveLogoutMotion(2);
		assert(Player.GetSnapshot().Cursor && Player.GetSnapshot().Cursor->Clip.AnimationId == AnimationId);

		// #9712: a cast's windup forbids a jump until it is done; another one-shot the server plays does not.
		Consume({0xF7B0u, PlayerId, 1, 0x0013u, 0, 1, 0, PlayerId, 0, 0, 0, 0, 0}); // Its attributes, light enough to jump.
		FPlayerMovementInput Jump = Idle;
		Jump.bJump = true;
		const auto PlayServerAction = [&](uint32_t UpdateStamp, uint32_t Command)
		{
			Consume({UpdateMotionMessageType, PlayerId, (UpdateStamp << 16) | 1u, 1,
				0x003D0000u, 0x83u, 0x0003003Du, ((UpdateStamp + 1) << 16) | (Command & 0xFFFFu), One});
			assert(Player.GetSnapshot().Cursor && Player.GetSnapshot().Cursor->Clip.AnimationId == LogoutAnimationId);
		};
		const auto TapJump = [&]()
		{
			Player.ApplyInput(Jump, Now);
			const EPlayerMovementInputResult Result = Player.ApplyInput(Idle, Now);
			Now += 0.02;
			Player.Advance(World, Now);
			return Result;
		};
		PlayServerAction(3, CastWindupCommand);
		assert(TapJump() == EPlayerMovementInputResult::JumpBlockedByPosition && Player.GetSnapshot().bGrounded);
		for (int Index = 0; Index < 8; ++Index)
		{
			Step();
		}
		assert(!Player.GetSnapshot().bInMidAir);
		PlayServerAction(4, LogoutCommand);
		assert(TapJump() == EPlayerMovementInputResult::None && !Player.GetSnapshot().bGrounded);

		// No stance while the player is in the air.
		assert(Player.GetSnapshot().bInMidAir);
		assert(!Player.SetStance(MotionCommand::Sitting, Now));
		assert(!Player.PlayAnimationEmote(MotionCommand::Wave, Now));
	}
	std::filesystem::remove_all(Folder);
	return 0;
}
