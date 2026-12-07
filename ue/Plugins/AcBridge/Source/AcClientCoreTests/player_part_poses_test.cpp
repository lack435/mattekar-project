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

// The local player's retained part poses (#5728): its prediction carries the Setup's parts, and a re-sent
// description with another Setup rebuilds them, as retail's CPhysicsObj does on set_description.

using AcCoreTest::AppendWords;
using AcCoreTest::MakeUnposedAnimation;
using AcCoreTest::PutWord;
using AcCoreTest::WriteMovementDat;

static constexpr uint32_t OneSetupId = 0x02000001u;
static constexpr uint32_t TwoPartSetupId = 0x02000003u;
static constexpr uint32_t AnimationId = 0x03000001u;
static constexpr uint32_t MotionTableId = 0x09000001u;
static constexpr uint32_t BlockId = 0x1234FFFFu;
static constexpr uint32_t BlockInfoId = 0x1234FFFEu;
static constexpr uint32_t StartCell = 0x12340001u;
static constexpr uint32_t Quarter = 0x3E800000u;
static constexpr uint32_t Half = 0x3F000000u;
static constexpr uint32_t One = 0x3F800000u;
static constexpr uint32_t Ten = 0x41200000u;

// A body (one sphere, a height and step heights) whose Setup has the given parts and a Resting placement frame.
static std::vector<uint8_t> MakeBodySetup(uint32_t Id, std::initializer_list<uint32_t> Parts)
{
	std::vector<uint8_t> Bytes;
	AppendWords(Bytes, {Id, 0, static_cast<uint32_t>(Parts.size())});
	AppendWords(Bytes, Parts);
	AppendWords(Bytes, {0, 0}); // Holding locations and connection points.
	if (Parts.size())
	{
		AppendWords(Bytes, {1, 0x65});
		for (size_t Part = 0; Part < Parts.size(); ++Part)
		{
			AppendWords(Bytes, {0, 0, static_cast<uint32_t>(Part) * One, One, 0, 0, 0});
		}
		AppendWords(Bytes, {0}); // No placement hooks.
	}
	else
	{
		AppendWords(Bytes, {0});
	}
	AppendWords(Bytes, {0, 1, 0, 0, Quarter, Quarter, One, Quarter, Half, Half});
	Bytes.resize(Bytes.size() + 32); // Sorting and selection spheres.
	AppendWords(Bytes, {0, AnimationId, 0, MotionTableId, 0, 0});
	return Bytes;
}

static void WriteDats(const std::filesystem::path& Folder)
{
	constexpr uint32_t IdleStyle = 0x8000003Du;
	std::map<uint32_t, std::vector<uint8_t>> Portal{
		{OneSetupId, MakeBodySetup(OneSetupId, {})},
		{TwoPartSetupId, MakeBodySetup(TwoPartSetupId, {0x01000001u, 0x01000002u})},
		{AnimationId, MakeUnposedAnimation(AnimationId)},
		{MotionTableId, {}}, {0x0E000003u, {}}, {0x0E000004u, {}}, {0x0E000018u, {}}, {0x13000000u, {}},
	};
	AppendWords(Portal[MotionTableId], {MotionTableId, IdleStyle, 1, IdleStyle, AcCore::MotionCommand::Ready, 1,
		0x003D0003u, 1, AnimationId, 0, 0, 0x41F00000u, 0, 0});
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
		("mattekar-player-parts-" + std::to_string(std::random_device{}()));
	assert(std::filesystem::create_directory(Folder));
	WriteDats(Folder);
	{
		constexpr uint32_t PlayerId = 0x50000001u;
		FShadowState World;
		FPlayerMovement Player;
		assert(Player.Open(Folder));
		const auto Consume = [&](const std::vector<uint8_t>& Bytes)
		{
			FInboundMessage Message;
			assert(World.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
			Player.Observe(World, Message, 1.0);
		};
		std::vector<uint8_t> Identity;
		AppendWords(Identity, {CreatePlayerMessageType, PlayerId});
		Consume(Identity);
		const auto Describe = [&](uint32_t Setup)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, {CreateObjectMessageType, PlayerId, 0x11,
				PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup, 0x400, StartCell, Ten, Ten, 0, One, 0, 0, 0,
				Setup, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
			Consume(Bytes);
		};

		Describe(OneSetupId);
		Player.Advance(World, 1.1);
		const FPlayerMovementSnapshot Before = Player.GetSnapshot();
		assert(Before.ObjectId == PlayerId && Before.Parts.PartCount == 0);

		// The same player re-described with a two-part Setup: the poses follow it.
		Describe(TwoPartSetupId);
		Player.Advance(World, 1.2);
		const FPlayerMovementSnapshot After = Player.GetSnapshot();
		assert(After.Parts.PartCount == 2);
		assert(After.Parts.Poses.size() == 2 - After.Parts.FirstRetainedPart);
		for (const FPartPose& Pose : After.Parts.Poses)
		{
			assert(Pose.CellId == After.Position.CellId);
		}
	}
	std::filesystem::remove_all(Folder);
	return 0;
}
