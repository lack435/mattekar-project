#include "DatTestFile.h"

#include "AcCore/AcLoginMessages.h"
#include "AcCore/AcMotionMessages.h"
#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcShadowState.h"

#include <cmath>
#include <random>

int main()
{
	using namespace AcCore;
	using namespace AcCoreTest;
	constexpr uint32_t SetupId = 0x02000001;
	constexpr uint32_t IdleAnimation = 0x03000001;
	constexpr uint32_t WalkAnimation = 0x03000002;
	constexpr uint32_t StartAnimation = 0x03000003;
	constexpr uint32_t MotionTableId = 0x09000001;
	constexpr uint32_t VitalTableId = 0x0E000003;
	constexpr uint32_t SkillTableId = 0x0E000004;
	constexpr uint32_t ExperienceTableId = 0x0E000018;
	constexpr uint32_t RegionId = 0x13000000;
	constexpr uint32_t BlockId = 0x1234FFFF;
	constexpr uint32_t CellId = 0x12340001;
	constexpr uint32_t PlayerId = 0x50000001;
	constexpr uint32_t PeaceStyle = 0x8000003D;
	constexpr uint32_t ReadyKey = 0x003D0003;
	constexpr uint32_t WalkKey = 0x003D0005;
	constexpr uint32_t TurnKey = 0x003D000D;
	constexpr uint32_t TurnOmega = 0xBFC00000; // -1.5 radians/s about AC's Z axis.
	constexpr uint32_t Quarter = 0x3E800000;
	constexpr uint32_t Half = 0x3F000000;
	constexpr uint32_t One = 0x3F800000;
	constexpr uint32_t Ten = 0x41200000;
	constexpr uint32_t FramesPerSecond = 0x41F00000; // 30.0f
	const std::filesystem::path Folder = std::filesystem::temp_directory_path() /
		("mattekar-recorded-playback-" + std::to_string(std::random_device{}()));
	assert(std::filesystem::create_directory(Folder));
	const std::filesystem::path PortalPath = Folder / "client_portal.dat";
	const std::filesystem::path CellPath = Folder / "client_cell_1.dat";
	std::map<uint32_t, std::vector<uint8_t>> Portal{
		{SetupId, {}}, {MotionTableId, {}}, {IdleAnimation, MakeUnposedAnimation(IdleAnimation, 8)},
		{WalkAnimation, MakeUnposedAnimation(WalkAnimation, 8)}, {StartAnimation, MakeUnposedAnimation(StartAnimation, 8)}
	};
	AppendWords(Portal[SetupId], {SetupId, 0, 0, 0, 0, 0, 0, 1, 0, 0, Quarter, Quarter, One, Quarter, Half, Half});
	Portal[SetupId].resize(Portal[SetupId].size() + 32); // Sorting and selection spheres.
	AppendWords(Portal[SetupId], {0, IdleAnimation, 0, MotionTableId, 0, 0});
	AppendWords(Portal[MotionTableId], {MotionTableId, PeaceStyle, 1, PeaceStyle, MotionCommand::Ready, 2,
		ReadyKey, 1, IdleAnimation, 0, 7, FramesPerSecond,
		WalkKey, 0x00010001, WalkAnimation, 0, 7, FramesPerSecond, 0, One, 0,
		1, TurnKey, 0x00020000, 0, 0, TurnOmega,
		1, ReadyKey, 1, MotionCommand::WalkForward, 1, StartAnimation, 0, 7, FramesPerSecond});
	AppendWords(Portal[VitalTableId], {VitalTableId});
	Portal[VitalTableId].resize(4 + 18 * 4);
	AppendWords(Portal[SkillTableId], {SkillTableId, 0});
	AppendWords(Portal[ExperienceTableId], {ExperienceTableId});
	Portal[ExperienceTableId].resize(4 + 12 * 4);
	AppendWords(Portal[RegionId], {RegionId, 1, 3, 0});
	Portal[RegionId].resize(16 + 32 + 256 * 4);
	std::vector<uint8_t> Landblock;
	AppendWords(Landblock, {BlockId, 0});
	Landblock.resize(252);
	assert(WriteMovementDat(PortalPath, Portal));
	assert(WriteMovementDat(CellPath, {{BlockId, Landblock}}));
	{
		FShadowState World;
		const auto Consume = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			FInboundMessage Message;
			assert(World.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};
		Consume({CreatePlayerMessageType, PlayerId});
		Consume({CreateObjectMessageType, PlayerId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
			0x400, CellId, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		FPlayerMovement Movement;
		assert(Movement.Open(Folder, true));
		Movement.Advance(World, 1.0);
		const FPlayerMovementSnapshot Idle = Movement.GetSnapshot();
		assert(Idle.bGrounded && Idle.Contact && Idle.Cursor && Idle.Cursor->bCyclic);
		assert(Idle.Cursor->Clip.AnimationId == IdleAnimation);

		FPlayerMovementInput Input{};
		Input.bEnabled = true;
		Input.Forward = 1;
		Movement.ApplyRecordedInput(Input, 1.0, false, false);
		const FPlayerMovementSnapshot Start = Movement.GetSnapshot();
		assert(Start.Movement.Forward.Command == MotionCommand::WalkForward);
		assert(Start.Cursor && Start.Cursor->Clip.AnimationId == StartAnimation && !Start.Cursor->bCyclic);
		assert(Start.Cursor->Frame == 0.0 && Start.PlaybackGeneration == Idle.PlaybackGeneration + 1);
		assert(Start.Position.CellId == Idle.Position.CellId && Start.bGrounded && Start.Contact);
		assert(Start.Contact->CellId == Idle.Contact->CellId && Start.Contact->Plane.Distance == Idle.Contact->Plane.Distance);
		assert(Start.Position.Origin.X == Idle.Position.Origin.X && Start.Position.Origin.Y == Idle.Position.Origin.Y &&
			Start.Position.Origin.Z == Idle.Position.Origin.Z);

		Movement.ApplyRecordedInput(Input, 1.02, false, false);
		const FPlayerMovementSnapshot Repeated = Movement.GetSnapshot();
		assert(Repeated.Cursor && Repeated.Cursor->Frame == 0.0);
		assert(Repeated.PlaybackGeneration == Start.PlaybackGeneration);
		Movement.AdvanceRecorded(World, 1.05, 1.0, {});
		const FPlayerMovementSnapshot Advanced = Movement.GetSnapshot();
		assert(Advanced.Cursor && Advanced.Cursor->Clip.AnimationId == StartAnimation);
		assert(std::abs(Advanced.Cursor->Frame - 1.5) < 0.001 && Advanced.PlaybackGeneration == Start.PlaybackGeneration);
		assert(Advanced.Position.Origin.Y > Start.Position.Origin.Y);

		while (!Movement.TakeAction(1).empty())
		{
		}
		Input.Forward = 0;
		Input.Turn = 1;
		Input.TurnSpeed = 0.5f;
		Movement.ApplyRecordedInput(Input, 1.05, false, false);
		assert(Movement.GetSnapshot().Movement.Turn.Command == MotionCommand::TurnRight);
		assert(Movement.GetSnapshot().Movement.Turn.Rate == 0.5f);
		FMoveToState Report;
		std::vector<uint8_t> Bytes = Movement.TakeAction(2);
		assert(DecodeMoveToState(Bytes.data(), Bytes.size(), Report));
		assert(Report.State.TurnCommand == MotionCommand::TurnRight && Report.State.TurnSpeed == 0.5f);
		Input.TurnSpeed = 1.5f;
		Movement.ApplyRecordedInput(Input, 1.06, false, false);
		assert(Movement.GetSnapshot().Movement.Turn.Rate == 1.5f);
		Bytes = Movement.TakeAction(3);
		assert(DecodeMoveToState(Bytes.data(), Bytes.size(), Report));
		assert(Report.State.TurnCommand == MotionCommand::TurnRight && Report.State.TurnSpeed == 1.5f);
		Movement.ApplyRecordedInput(Input, 1.065, false, false);
		assert(Movement.TakeAction(4).empty());
		Input.Turn = 0;
		Movement.ApplyRecordedInput(Input, 1.07, false, false);
		assert(Movement.GetSnapshot().Movement.Turn.Command == 0);

		const auto Heading = [&Movement]
		{
			const FQuaternion Rotation = Movement.GetSnapshot().Position.Rotation;
			return -std::atan2(Rotation.Z, Rotation.W) * 360.0f / std::acos(-1.0f);
		};
		const float BeforeTurn = Heading();
		Movement.TurnToRelativeHeading(8.0f, 1.07);
		assert(Heading() == BeforeTurn);
		assert(Movement.GetSnapshot().Movement.Turn.Command == MotionCommand::TurnRight);
		Movement.AdvanceRecorded(World, 1.11, 1.07, {});
		const float MidTurn = Heading();
		assert(MidTurn > BeforeTurn && MidTurn < BeforeTurn + 8.0f);
		Movement.TurnToRelativeHeading(-8.0f, 1.11);
		Movement.ApplyRecordedInput(Input, 1.12, false, false);
		Movement.AdvanceRecorded(World, 1.32, 1.11, {});
		assert(std::abs(Heading() - (MidTurn - 8.0f)) < 0.01f);
		assert(Movement.GetSnapshot().Movement.Turn.Command == 0);
		const float BeforeCancel = Heading();
		Movement.TurnToRelativeHeading(8.0f, 1.32);
		Movement.CancelRelativeTurn(1.33);
		Movement.AdvanceRecorded(World, 1.44, 1.32, {});
		assert(Heading() == BeforeCancel && Movement.GetSnapshot().Movement.Turn.Command == 0);
		while (!Movement.TakeAction(5).empty())
		{
		}

		// An absolute compass heading follows the same animated local turn lane and wraps at 360 degrees.
		// Decal's false flag turns at the walk rate.
		assert(Movement.TurnToHeading(450.0f, false, 1.44));
		assert(Heading() == BeforeCancel && Movement.GetSnapshot().Movement.Turn.Command == MotionCommand::TurnRight);
		assert(Movement.GetSnapshot().Movement.Turn.Rate == 1.0f);
		for (int Step = 0; Step < 50; ++Step)
		{
			const double Previous = 1.44 + Step * 0.04;
			Movement.ApplyInput({}, Previous);
			Movement.AdvanceRecorded(World, Previous + 0.04, Previous, {});
		}
		assert(std::abs(Heading() - 90.0f) < 0.01f);
		assert(Movement.GetSnapshot().Movement.Turn.Command == 0);
		assert(Movement.TurnToHeading(-270.0f, false, 3.44));
		assert(Movement.GetSnapshot().Movement.Turn.Command == 0);

		// #6901: the true flag turns at the run rate, 1.5x, though the player walks. Stock settled 90 degrees in about
		// 0.7 s for true and 1.07 s for false.
		assert(Movement.TurnToHeading(180.0f, true, 3.44));
		assert(Movement.GetSnapshot().Movement.Turn.Command == MotionCommand::TurnRight);
		assert(Movement.GetSnapshot().Movement.Turn.Rate == 1.5f);
		int TurnSteps = 0;
		for (int Step = 0; Step < 50; ++Step)
		{
			const double Previous = 3.44 + Step * 0.04;
			Movement.ApplyInput({}, Previous);
			Movement.AdvanceRecorded(World, Previous + 0.04, Previous, {});
			if (Movement.GetSnapshot().Movement.Turn.Command)
			{
				TurnSteps = Step + 1;
			}
		}
		assert(TurnSteps >= 14 && TurnSteps <= 18);
		assert(std::abs(std::abs(Heading()) - 180.0f) < 0.01f && Movement.GetSnapshot().Movement.Turn.Command == 0);

		FAutonomousPosition PositionReport;
		for (Bytes = Movement.TakeAction(6); !Bytes.empty(); Bytes = Movement.TakeAction(6))
		{
			assert(DecodeAutonomousPosition(Bytes.data(), Bytes.size(), PositionReport));
		}
		assert(PositionReport.Position.CellId == CellId);
		assert(std::abs(PositionReport.Position.Rotation.Z - Movement.GetSnapshot().Position.Rotation.Z) < 0.001f);

		// #7254: Run held standing still leaves the hold key at None, as stock's does; the first run takes Run,
		// stopping keeps it, and releasing the run modifier standing still returns it to None.
		FPlayerMovementInput Stand{};
		Stand.bEnabled = true;
		Stand.bRun = true;
		Movement.ApplyInput(Stand, 5.30);
		assert(Movement.GetCurrentHoldKey() == 1);
		FPlayerMovementInput Run = Stand;
		Run.Forward = 1;
		Movement.ApplyInput(Run, 5.32);
		assert(Movement.GetCurrentHoldKey() == 2);
		Movement.ApplyInput(Stand, 5.34);
		assert(Movement.GetCurrentHoldKey() == 2);
		Stand.bRun = false;
		Movement.ApplyInput(Stand, 5.36);
		assert(Movement.GetCurrentHoldKey() == 1);

		// #6901: a Run toggle under held forward publishes the motion while a compass turn runs. The turn still
		// plays locally but stays out of the published motion, which only position updates report.
		FPlayerMovementInput Walk{};
		Walk.bEnabled = true;
		Walk.Forward = 1;
		Movement.ApplyRecordedInput(Walk, 5.44, false, false);
		assert(Movement.TurnToHeading(90.0f, true, 5.45));
		assert(Movement.GetSnapshot().Movement.Turn.Command != 0);
		while (!Movement.TakeAction(7).empty())
		{
		}
		Walk.bRun = true;
		Movement.ApplyRecordedInput(Walk, 5.46, false, true);
		assert(Movement.GetSnapshot().Movement.Turn.Command != 0);
		bool bPublished = false;
		for (Bytes = Movement.TakeAction(8); !Bytes.empty(); Bytes = Movement.TakeAction(8))
		{
			if (DecodeMoveToState(Bytes.data(), Bytes.size(), Report))
			{
				bPublished = true;
				assert(Report.State.ForwardCommand == MotionCommand::WalkForward);
				assert(Report.State.TurnCommand == 0 && Report.State.TurnHoldKey == 0);
			}
		}
		assert(bPublished);
	}
	assert(std::filesystem::remove(CellPath));
	assert(std::filesystem::remove(PortalPath));
	assert(std::filesystem::remove(Folder));
}
