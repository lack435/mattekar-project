#include "AcCore/AcPhysicsShadow.h"

#include "AcCore/AcPlayerMovement.h"
#include "AcPhysicsShadowClock.h"
#include "AcRemoteMovementScene.h"

namespace AcCore
{
	static FDatVector ToDat(const FVector3& Value)
	{
		return {Value.X, Value.Y, Value.Z};
	}

	class FPhysicsShadow::FState final
	{
	public:
		bool Open(const std::filesystem::path& Directory)
		{
			DatDirectory = Directory;
			return Player.Open(Directory, true) && Remote.Open(Directory);
		}

		void Observe(const uint8_t* Data, size_t Size, double Time)
		{
			FInboundMessage Message{};
			const uint32_t PreviousPlayer = World.GetPlayerId();
			World.Consume(Data, Size, Message, Time, [&](const FInboundMessage& Applied)
			{
				if (PreviousPlayer && World.GetPlayerId() != PreviousPlayer)
				{
					Player.Open(DatDirectory, true);
					Remote.Reset();
					LocalInput = {};
					bDefaultRun = false;
					RecordedPlayerCursor.reset();
					bObservedPlayerActivation = false;
				}
				if (const FPlayerDescription* Description = std::get_if<FPlayerDescription>(&Applied.Payload);
					Description && Description->ObjectId == World.GetPlayerId())
				{
					constexpr uint32_t ToggleRun = 0x400;
					bDefaultRun = (Description->Options.PrimaryOptions & ToggleRun) != 0;
				}
				Player.Observe(World, Applied, Time);
				Remote.Observe(World, Applied, Time);
			});
		}

		bool ApplyDrive(const FPhysicsShadowDrive& Drive, double Time)
		{
			if (Drive.PlayerId != World.GetPlayerId())
			{
				return false;
			}
			switch (Drive.Kind)
			{
			case FPhysicsShadowDrive::EKind::Motion:
				if (!ApplyMotion(Drive.Command, Drive.bDown))
				{
					return false;
				}
				break;
			case FPhysicsShadowDrive::EKind::Heading:
				LocalInput.Heading = Drive.Heading;
				break;
			case FPhysicsShadowDrive::EKind::HoldRun:
				LocalInput.bRun = Drive.bDown;
				break;
			case FPhysicsShadowDrive::EKind::Jump:
				LocalInput.bJump = Drive.bDown;
				break;
			}
			LocalInput.bEnabled = true;
			Player.ApplyRecordedInput(LocalInput, Time, bDefaultRun, Drive.Kind == FPhysicsShadowDrive::EKind::HoldRun);
			LocalInput.Heading.reset();
			return true;
		}

		void Advance(double Time)
		{
			const bool bAdvancePhysics = WorldClock.ShouldAdvance(Time);
			if (bAdvancePhysics)
			{
				Player.Advance(World, Time);
			}
			if (!PrepareScene())
			{
				return;
			}
			Remote.AdvanceActors(World, Time, bAdvancePhysics, true);
		}

		void BeginRecordedTick(double Time)
		{
			if (PrepareScene())
			{
				Remote.AdvanceActors(World, Time, false, false);
			}
		}

		void AdvanceRecordedObject(uint32_t Id, double Time, double PreviousUpdateTime, bool bStaticAnimation)
		{
			if (Id == World.GetPlayerId())
			{
				if (!bStaticAnimation)
				{
					Player.AdvanceRecorded(World, Time, PreviousUpdateTime, RecordedPlayerCursor);
					if (PrepareScene())
					{
						RecordedPlayerCursor.reset();
					}
				}
			}
			else
			{
				Remote.AdvanceRecordedActor(World, Id, Time, PreviousUpdateTime, bStaticAnimation);
			}
		}

		void ObserveActivation(uint32_t Id, double Time, const std::optional<FMotionCursor>& Cursor)
		{
			if (Id == World.GetPlayerId())
			{
				if (!bObservedPlayerActivation)
				{
					RecordedPlayerCursor = Cursor;
					bObservedPlayerActivation = true;
				}
			}
			else
			{
				Remote.ObserveActivation(World, Id, Time, Cursor);
			}
		}

		void SeedStartupAnimation(uint32_t Id, double UpdateTime, const std::optional<FMotionCursor>& Cursor,
			uint32_t MotionState, uint32_t AuxiliaryMotion, const std::optional<FPhysicsShadowPose>& Pose)
		{
			if (Id == World.GetPlayerId())
			{
				Player.SeedStartupAnimation(World, UpdateTime, Cursor, MotionState, AuxiliaryMotion);
				RecordedPlayerCursor.reset();
				PrepareScene();
			}
			else
			{
				Remote.SeedStartupAnimation(Id, UpdateTime, Cursor, Pose);
			}
		}

		bool PrepareScene()
		{
			// Shadow consumes the same local movement inputs and discards any core egress.
			while (!Player.TakeAction(0).empty())
			{
			}
			return Remote.Prepare(World);
		}

		void SeedTargetNotificationClock(uint32_t ObjectId, double LastCheck)
		{
			Remote.SeedTargetNotificationClock(ObjectId, LastCheck);
		}

		std::optional<FPhysicsShadowPose> FindPose(uint32_t Id) const
		{
			if (Id != World.GetPlayerId())
			{
				return Remote.FindPose(Id);
			}
			const FPlayerMovementSnapshot Snapshot = Player.GetSnapshot();
			if (!Snapshot.ObjectId || Snapshot.ObjectId != Id)
			{
				return {};
			}
			FPhysicsShadowPose Pose{};
			Pose.CellId = Snapshot.Position.CellId;
			Pose.Origin = ToDat(Snapshot.Position.Origin);
			Pose.bWalkable = Snapshot.bWalkable;
			if (Snapshot.Contact)
			{
				Pose.ContactCellId = Snapshot.Contact->CellId;
				Pose.Contact = Snapshot.Contact->Plane;
				Pose.bWaterContact = Snapshot.Contact->bIsWater;
			}
			const FMotionMovement& Motion = Snapshot.Movement;
			Pose.MotionState = (Motion.Style << 16) | (Motion.Forward.Command & 0xFFFFFu);
			Pose.AuxiliaryMotion = ((Motion.Sidestep.Command & 0xFFFFu) << 16) | (Motion.Turn.Command & 0xFFFFu);
			if (Snapshot.Cursor)
			{
				Pose.AnimationId = Snapshot.Cursor->Clip.AnimationId;
				Pose.AnimationFrame = Snapshot.Cursor->Frame;
				Pose.bCyclic = Snapshot.Cursor->bCyclic;
			}
			return Pose;
		}

		const std::filesystem::path& GetDirectory() const { return DatDirectory; }

	private:
		bool ApplyMotion(uint32_t Command, bool bDown)
		{
			int8_t* Lane = nullptr;
			int8_t Direction = 1;
			switch (Command)
			{
			case MotionCommand::RunForward:
			case MotionCommand::WalkForward:
				Lane = &LocalInput.Forward;
				break;
			case MotionCommand::WalkBackwards:
				Lane = &LocalInput.Forward;
				Direction = -1;
				break;
			case MotionCommand::TurnRight:
			case MotionCommand::TurnLeft:
				Lane = &LocalInput.Turn;
				Direction = Command == MotionCommand::TurnLeft ? -1 : 1;
				break;
			case MotionCommand::SidestepRight:
			case MotionCommand::SidestepLeft:
				Lane = &LocalInput.Sidestep;
				Direction = Command == MotionCommand::SidestepLeft ? -1 : 1;
				break;
			default:
				return false;
			}
			if (bDown || *Lane == Direction)
			{
				*Lane = bDown ? Direction : 0;
			}
			return true;
		}

		std::filesystem::path DatDirectory;
		FShadowState World;
		FPlayerMovement Player;
		FRemoteMovementScene Remote{Player};
		FPlayerMovementInput LocalInput{};
		FPhysicsShadowClock WorldClock;
		bool bDefaultRun = false;
		std::optional<FMotionCursor> RecordedPlayerCursor;
		bool bObservedPlayerActivation = false;
	};

	FPhysicsShadow::FPhysicsShadow() = default;
	FPhysicsShadow::~FPhysicsShadow() = default;

	bool FPhysicsShadow::Open(const std::filesystem::path& DatDirectory)
	{
		State = std::make_unique<FState>();
		if (!State->Open(DatDirectory))
		{
			State.reset();
		}
		return State != nullptr;
	}

	void FPhysicsShadow::Reset()
	{
		if (State)
		{
			const std::filesystem::path Directory = State->GetDirectory();
			Open(Directory);
		}
	}

	void FPhysicsShadow::Observe(const uint8_t* Data, size_t Size, double Time)
	{
		if (State)
		{
			State->Observe(Data, Size, Time);
		}
	}

	bool FPhysicsShadow::ApplyDrive(const FPhysicsShadowDrive& Drive, double Time)
	{
		return State && State->ApplyDrive(Drive, Time);
	}

	void FPhysicsShadow::Advance(double Time)
	{
		if (State)
		{
			State->Advance(Time);
		}
	}

	void FPhysicsShadow::BeginRecordedTick(double Time)
	{
		if (State)
		{
			State->BeginRecordedTick(Time);
		}
	}

	void FPhysicsShadow::AdvanceRecordedObject(uint32_t Id, double Time, double PreviousUpdateTime, bool bStaticAnimation)
	{
		if (State)
		{
			State->AdvanceRecordedObject(Id, Time, PreviousUpdateTime, bStaticAnimation);
		}
	}

	void FPhysicsShadow::ObserveActivation(uint32_t Id, double Time, const std::optional<FMotionCursor>& Cursor)
	{
		if (State)
		{
			State->ObserveActivation(Id, Time, Cursor);
		}
	}

	void FPhysicsShadow::SeedStartupAnimation(uint32_t Id, double UpdateTime, const std::optional<FMotionCursor>& Cursor,
		uint32_t MotionState, uint32_t AuxiliaryMotion, const std::optional<FPhysicsShadowPose>& Pose)
	{
		if (State)
		{
			State->SeedStartupAnimation(Id, UpdateTime, Cursor, MotionState, AuxiliaryMotion, Pose);
		}
	}

	void FPhysicsShadow::SeedTargetNotificationClock(uint32_t ObjectId, double LastCheck)
	{
		if (State)
		{
			State->SeedTargetNotificationClock(ObjectId, LastCheck);
		}
	}

	std::optional<FPhysicsShadowPose> FPhysicsShadow::FindPose(uint32_t Id) const
	{
		return State ? State->FindPose(Id) : std::nullopt;
	}
}
