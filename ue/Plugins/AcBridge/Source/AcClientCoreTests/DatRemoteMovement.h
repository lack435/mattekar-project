#pragma once

#include "DatTestFile.h"

#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcDerivedQualities.h"
#include "AcCore/AcLoginMessages.h"
#include "AcCore/AcObjectUpdate.h"
#include "AcCore/AcPhysicsShadow.h"
#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcRemoteMovement.h"
#include "AcCore/AcShadowState.h"
#include "AcCore/AcSmartBoxFrame.h"
#include "../AcClientCore/Private/AcCore/AcDatReader.h"
#include "../AcClientCore/Private/AcCore/AcPlayerMovementDat.h"
#include "../AcClientCore/Private/AcCore/AcResidentObjectCollision.h"
#include "../../../../../shared/include/ac_physics_shadow_samples.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <random>
#include <string>

// The remote-movement scenarios CheckMovementAfterTeleport drives over the synthetic DATs: resident patrol startup,
// SmartBox movement, MoveTo dispatch and publication, server stall hold, ground motion and startup style.
namespace AcCoreTest
{
	inline void ObserveShadow(AcCore::FPhysicsShadow& Shadow, std::initializer_list<uint32_t> Words, double Time = 1.0)
	{
		std::vector<uint8_t> Bytes;
		AppendWords(Bytes, Words);
		Shadow.Observe(Bytes.data(), Bytes.size(), Time);
	}

	inline std::vector<uint8_t> MakeCylinderSetup(uint32_t Id)
	{
		std::vector<uint8_t> Bytes;
		AppendWords(Bytes, {Id, 0, 0, 0, 0, 0});
		AppendWords(Bytes, {1, 0, 0, 0, 0x3F000000, 0x40400000}); // Half-metre radius, 3 m tall.
		AppendWords(Bytes, {0, 0, 0, 0, 0}); // No spheres, body dimensions.
		AppendWords(Bytes, {0, 0, 0, 0x3F000000, 0, 0, 0, 0}); // Sorting and selection bounds.
		AppendWords(Bytes, {0, 0, 0, 0, 0, 0}); // Lights and defaults.
		return Bytes;
	}

	inline void CheckResidentPatrolStartup(const std::filesystem::path& Folder, uint32_t SetupId, uint32_t CellId,
		uint32_t WalkAnimation)
	{
		using namespace AcCore;
		constexpr uint32_t PlayerId = 0x50000001u;
		constexpr uint32_t PatrollerId = 0x80000001u;
		constexpr uint32_t One = 0x3F800000u;
		constexpr uint32_t Ten = 0x41200000u;
		constexpr uint32_t Twelve = 0x41400000u;
		constexpr uint32_t Eighteen = 0x41900000u;
		constexpr uint32_t MoveToPosition = 0x003D0007u;
		constexpr uint32_t MayWalkTowards = 0x201u;
		constexpr uint32_t PositionFlags = PositionPackFlags::HasContact |
			PositionPackFlags::NoRotationX | PositionPackFlags::NoRotationY | PositionPackFlags::NoRotationZ;
		constexpr uint32_t Walking = 0x003D0005u;
		constexpr uint32_t Ready = 0x003D0003u;

		struct FStartupCase
		{
			bool bDescriptionMove;
			uint32_t TeleportStamp;
			bool bNewerMovement = false;
		};
		const FStartupCase Cases[] = {{false, 0}, {true, 0}, {false, 1}, {false, 0, true}};
		for (const FStartupCase& Case : Cases)
		{
			FPhysicsShadow Shadow;
			assert(Shadow.Open(Folder));
			ObserveShadow(Shadow, {CreatePlayerMessageType, PlayerId});
			ObserveShadow(Shadow, {CreateObjectMessageType, PlayerId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
				0x400, CellId, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
			const std::initializer_list<uint32_t> MoveWords = {MoveToPosition, CellId, Twelve, Eighteen,
				0, MayWalkTowards, One, 0, Ten, One, Ten, 0, One};
			const uint32_t PositionAndSetup = PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup;
			std::vector<uint8_t> Create;
			AppendWords(Create, {CreateObjectMessageType, PatrollerId, 0x11,
				PositionAndSetup | (Case.bDescriptionMove ? PhysicsDescFlags::HasMovement : 0u), 0x400});
			if (Case.bDescriptionMove)
			{
				AppendWords(Create, {static_cast<uint32_t>(MoveWords.size() * sizeof(uint32_t))});
				AppendWords(Create, MoveWords);
				AppendWords(Create, {0}); // Autonomous movement.
			}
			AppendWords(Create, {CellId, Twelve, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
			Shadow.Observe(Create.data(), Create.size(), 1.0);
			if (Case.bDescriptionMove)
			{
				// A same-instance refresh without movement retains the deferred command.
				ObserveShadow(Shadow, {CreateObjectMessageType, PatrollerId, 0x11, PositionAndSetup,
					0x400, CellId, Twelve, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
			}
			else
			{
				std::vector<uint8_t> Motion;
				AppendWords(Motion, {UpdateMotionMessageType, PatrollerId, 0x00010001u, 0});
				AppendWords(Motion, MoveWords);
				Shadow.Observe(Motion.data(), Motion.size(), 1.0);
			}
			ObserveShadow(Shadow, {UpdatePositionMessageType, PatrollerId, PositionFlags, CellId, Twelve, Ten, 0, One,
				0x00010001u, Case.TeleportStamp});
			assert(!Shadow.FindPose(PatrollerId));

			Shadow.SeedStartupAnimation(PlayerId, 1.0, {});
			AcPhysicsShadowStartupObject Startup{};
			Startup.update_time = 1.0;
			Startup.playback_framerate = 30.0f;
			Startup.object.object_id = PatrollerId;
			Startup.object.cell_id = CellId;
			Startup.object.x = 12.0f;
			Startup.object.y = 11.0f;
			Startup.object.z = 0.005f;
			Startup.object.state_flags = AC_PHYSICS_SHADOW_RESOLVED_CELL | AC_PHYSICS_SHADOW_CONTACT |
				AC_PHYSICS_SHADOW_WALKABLE;
			Startup.object.contact_cell_id = CellId;
			Startup.object.contact_z = 1.0f;
			Startup.object.motion_state = Walking;
			Startup.object.playback_animation_id = WalkAnimation;
			Startup.object.playback_flags = AC_PLAYBACK_VALID | AC_PLAYBACK_CYCLIC;
			Startup.object.playback_frame = 0.5;
			assert(AcPhysicsShadowSamples::ApplyStartup(Shadow, Startup));
			if (Case.bNewerMovement)
			{
				// Player startup made this cell resident. The new Ready command places the patroller.
				constexpr uint32_t InterpretedMotion = 0x003D0000u;
				constexpr uint32_t HasForwardCommand = 2u;
				constexpr uint32_t ReadyIndex = 3u;
				ObserveShadow(Shadow, {UpdateMotionMessageType, PatrollerId, 0x00020001u, 0,
					InterpretedMotion, HasForwardCommand, ReadyIndex});
				assert(Shadow.FindPose(PatrollerId));
			}
			Shadow.BeginRecordedTick(1.04);
			const std::optional<FPhysicsShadowPose> Initial = Shadow.FindPose(PatrollerId);
			assert(Initial);
			if (Case.TeleportStamp || Case.bNewerMovement)
			{
				assert(Initial->MotionState == Ready && Initial->Origin.Y == 10.0f);
			}
			else
			{
				assert(Initial->MotionState == Walking && Initial->Origin.Y == 11.0f &&
					Initial->AnimationId == WalkAnimation && Initial->AnimationFrame == 0.5 && Initial->bCyclic);
				Shadow.AdvanceRecordedObject(PatrollerId, 1.04, 1.0, false);
				const std::optional<FPhysicsShadowPose> Advanced = Shadow.FindPose(PatrollerId);
				assert(Advanced && Advanced->Origin.Y > 11.03f && Advanced->Origin.Y < 11.05f);
			}
		}
	}

	inline void CheckNativeSmartBoxMovement(const std::filesystem::path& Folder, uint32_t SetupId, uint32_t CellId,
		uint32_t RunAnimation)
	{
		using namespace AcCore;
		constexpr uint32_t PlayerId = 0x50000001u;
		constexpr uint32_t Ten = 0x41200000u;
		constexpr uint32_t Fifteen = 0x41700000u;
		constexpr uint32_t Half = 0x3F000000u;
		constexpr uint32_t One = 0x3F800000u;
		constexpr uint32_t MoveToPosition = 0x003D0007u;
		constexpr uint32_t ChargeTowards = 0x210u;

		struct FCase
		{
			double ArrivalOffset = 0.0;
			bool bLateWake = false;
			bool bTurn = false;
		};
		for (const FCase Boundary : {FCase{-0.001}, FCase{0.0}, FCase{0.001}, FCase{-0.001, true}, FCase{0.0, false, true}})
		{
			FShadowState World;
			FPlayerMovement Player;
			assert(Player.Open(Folder));
			const auto Consume = [&World](const std::vector<uint8_t>& Bytes)
			{
				FInboundMessage Message;
				assert(World.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
				return Message;
			};
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, {CreatePlayerMessageType, PlayerId});
			Consume(Bytes);
			Bytes.clear();
			AppendWords(Bytes, {CreateObjectMessageType, PlayerId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
				0x400, CellId, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
			Consume(Bytes);

			TNativeSmartBoxFrames<std::vector<uint8_t>> Frames;
			std::vector<uint16_t> Dispatched;
			const auto Pump = [&](double Now)
			{
				return Frames.Pump(Now, [&](bool bPending) { Player.Advance(World, Now, bPending); },
					[&](const std::vector<uint8_t>& Packet)
					{
						const FInboundMessage Message = Consume(Packet);
						Dispatched.push_back(std::get<FUpdateMotion>(Message.Payload).Update.MovementTimestamp);
						Player.Observe(World, Message, Now);
					});
			};
			assert(Pump(1.0));
			assert(Player.GetSnapshot().bGrounded);
			const double FirstDue = Frames.GetDeadline();
			if (Boundary.ArrivalOffset > 0.0)
			{
				assert(Pump(FirstDue));
			}
			for (const uint32_t Stamp : {1u, 2u})
			{
				std::vector<uint8_t> Packet;
				AppendWords(Packet, {UpdateMotionMessageType, PlayerId, (Stamp << 16) | 1u,
					0, MoveToPosition, CellId, Boundary.bTurn ? Fifteen : Ten, Boundary.bTurn ? Ten : Fifteen,
					0, ChargeTowards, Half, 0, Ten, Half, One, 0, 0x40000000u});
				Frames.Admit(std::move(Packet));
			}
			if (Boundary.ArrivalOffset != 0.0)
			{
				assert(!Pump(FirstDue + Boundary.ArrivalOffset));
			}
			assert(Dispatched.empty());
			assert(Player.GetSnapshot().Movement.Forward.Command == MotionCommand::Ready);
			const double DispatchTime = Boundary.bLateWake ? 1.22 : Frames.GetDeadline();
			assert(Pump(DispatchTime));
			assert((Dispatched == std::vector<uint16_t>{1, 2}));
			FPlayerMovementSnapshot First = Player.GetSnapshot();
			if (Boundary.bTurn)
			{
				assert(First.Movement.Turn.Command == MotionCommand::TurnRight && First.Position.Rotation.Z == 0.0f);
				for (int Step = 0; Step < 40 && First.Movement.Forward.Command != MotionCommand::RunForward; ++Step)
				{
					assert(First.Position.Origin.X == 10.0f && First.Position.Origin.Y == 10.0f);
					assert(Pump(Frames.GetDeadline()));
					First = Player.GetSnapshot();
				}
			}
			assert(First.Movement.Forward.Command == MotionCommand::RunForward);
			assert(First.Cursor && First.Cursor->Clip.AnimationId == RunAnimation && First.Cursor->Frame == 0.0);
			assert(First.Position.Origin.X == 10.0f && First.Position.Origin.Y == 10.0f);
			assert(!Pump(Frames.GetDeadline() - 0.001));
			assert(Pump(Frames.GetDeadline()));
			const FPlayerMovementSnapshot Next = Player.GetSnapshot();
			assert(Next.Cursor && std::abs(Next.Cursor->Frame - 1.0) < 0.001);
			const float Position = Boundary.bTurn ? Next.Position.Origin.X : Next.Position.Origin.Y;
			assert(std::abs(Position - (10.0f + 1.0f / 30.0f)) < 0.001f);
		}
	}

	inline void CheckRemoteMoveToDispatch(const std::filesystem::path& Folder, uint32_t SetupId, uint32_t CellId,
		uint32_t TurnAnimation, uint32_t StyleLinkAnimation, uint32_t ActionAnimation)
	{
		using namespace AcCore;
		constexpr uint32_t PlayerId = 0x50000001u;
		constexpr uint32_t PatrollerId = 0x80000001u;
		constexpr uint32_t LinkedActorId = 0x80000002u;
		constexpr uint32_t ActionActorId = 0x80000003u;
		constexpr uint32_t One = 0x3F800000u;
		constexpr uint32_t Eight = 0x41000000u;
		constexpr uint32_t Ten = 0x41200000u;
		constexpr uint32_t Twelve = 0x41400000u;
		constexpr uint32_t Sixteen = 0x41800000u;
		constexpr uint32_t Eighteen = 0x41900000u;
		constexpr uint32_t PositionAndSetup = PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup;
		constexpr uint32_t IdleMoveTo = 0x003D0007u;
		constexpr uint32_t CombatMoveTo = 0x003E0007u;
		constexpr uint32_t IdleTurnToObject = 0x003D0008u;
		constexpr uint32_t CombatTurnToObject = 0x003E0008u;
		constexpr uint32_t StopBeforeTurn = 0x10000u;
		constexpr uint32_t MayWalkTowards = 0x201u;
		constexpr uint32_t TurnRightIndex = 0x0Du;
		FPhysicsShadow Shadow;
		assert(Shadow.Open(Folder));
		ObserveShadow(Shadow, {CreatePlayerMessageType, PlayerId});
		ObserveShadow(Shadow, {CreateObjectMessageType, PlayerId, 0x11, PositionAndSetup,
			0x400, CellId, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		ObserveShadow(Shadow, {CreateObjectMessageType, PatrollerId, 0x11, PositionAndSetup,
			0x400, CellId, Twelve, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		ObserveShadow(Shadow, {CreateObjectMessageType, LinkedActorId, 0x11, PositionAndSetup,
			0x400, CellId, Sixteen, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		ObserveShadow(Shadow, {CreateObjectMessageType, ActionActorId, 0x11, PositionAndSetup,
			0x400, CellId, Sixteen, Sixteen, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		Shadow.SeedStartupAnimation(PlayerId, 1.0, {});
		Shadow.BeginRecordedTick(1.0);
		const auto MoveTo = [&](uint32_t Actor, uint32_t Stamp, uint32_t Command, uint32_t TargetX, double Time)
		{
			ObserveShadow(Shadow, {UpdateMotionMessageType, Actor, (Stamp << 16) | 1u, Stamp, Command, CellId, TargetX, Eighteen,
				0, MayWalkTowards, One, 0, Ten, One, Ten, 0, One}, Time);
		};
		MoveTo(PatrollerId, 1, IdleMoveTo, Eight, 1.0);
		const std::optional<FPhysicsShadowPose> Turn = Shadow.FindPose(PatrollerId);
		assert(Turn && Turn->AuxiliaryMotion == TurnRightIndex && Turn->AnimationId == TurnAnimation &&
			Turn->bCyclic && Turn->AnimationFrame > 18.9);
		Shadow.AdvanceRecordedObject(PatrollerId, 1.04, 1.0, false);
		const std::optional<FPhysicsShadowPose> Advanced = Shadow.FindPose(PatrollerId);
		assert(Advanced && Advanced->AnimationFrame < Turn->AnimationFrame);
		MoveTo(PatrollerId, 2, IdleMoveTo, Sixteen, 1.045);
		MoveTo(PatrollerId, 3, IdleMoveTo, Eight, 1.045);
		const std::optional<FPhysicsShadowPose> Restarted = Shadow.FindPose(PatrollerId);
		assert(Restarted && Restarted->AuxiliaryMotion == TurnRightIndex && Restarted->AnimationId == TurnAnimation &&
			Restarted->AnimationFrame == Turn->AnimationFrame && Restarted->Origin.X == Advanced->Origin.X &&
			Restarted->Origin.Y == Advanced->Origin.Y);

		MoveTo(LinkedActorId, 1, CombatMoveTo, Twelve, 1.045);
		const std::optional<FPhysicsShadowPose> Linked = Shadow.FindPose(LinkedActorId);
		assert(Linked && Linked->AuxiliaryMotion == 0 && Linked->AnimationId == StyleLinkAnimation && !Linked->bCyclic);

		ObserveShadow(Shadow, {UpdateMotionMessageType, PatrollerId, 0x00040001u, 4, IdleTurnToObject,
			LinkedActorId, 0, StopBeforeTurn, One, 0}, 1.045);
		const std::optional<FPhysicsShadowPose> ResolvedTurn = Shadow.FindPose(PatrollerId);
		assert(ResolvedTurn && ResolvedTurn->AuxiliaryMotion == TurnRightIndex &&
			ResolvedTurn->AnimationId == TurnAnimation && ResolvedTurn->AnimationFrame == 0.0);

		ObserveShadow(Shadow, {UpdateMotionMessageType, LinkedActorId, 0x00020001u, 2, CombatTurnToObject,
			PatrollerId, 0, StopBeforeTurn, One, 0}, 1.045);
		const std::optional<FPhysicsShadowPose> BlockedTurn = Shadow.FindPose(LinkedActorId);
		assert(BlockedTurn && !BlockedTurn->AuxiliaryMotion && BlockedTurn->AnimationId == StyleLinkAnimation &&
			!BlockedTurn->bCyclic);

		constexpr uint32_t CombatInterpreted = 0x003E0000u;
		ObserveShadow(Shadow, {UpdateMotionMessageType, ActionActorId, 0x00010001u, 1, CombatInterpreted, 1, 0x003E}, 1.045);
		Shadow.AdvanceRecordedObject(ActionActorId, 1.10, 1.045, false);
		// The duplicate movement stamp must not queue a third link.
		for (uint32_t Stamp : {2u, 3u, 3u})
		{
			ObserveShadow(Shadow, {UpdateMotionMessageType, ActionActorId, (Stamp << 16) | 1u, Stamp, CombatInterpreted,
				0x07, 0x005F003Eu, One}, 1.10);
		}
		Shadow.AdvanceRecordedObject(ActionActorId, 1.15, 1.10, false);
		const std::optional<FPhysicsShadowPose> Repeated = Shadow.FindPose(ActionActorId);
		assert(Repeated && !Repeated->bCyclic && Repeated->AnimationId == ActionAnimation &&
			std::abs(Repeated->AnimationFrame - 0.5) < 0.0001);
		Shadow.AdvanceRecordedObject(ActionActorId, 1.18, 1.15, false);
		const std::optional<FPhysicsShadowPose> Completed = Shadow.FindPose(ActionActorId);
		assert(Completed && Completed->bCyclic);

		// Changing style and carrying the same action must queue just one link.
		ObserveShadow(Shadow, {UpdateMotionMessageType, ActionActorId, 0x00040001u, 4, 0x003D0000u,
			0x07, 0x005F003Du, One}, 1.18);
		const std::optional<FPhysicsShadowPose> Reapplied = Shadow.FindPose(ActionActorId);
		assert(Reapplied && !Reapplied->bCyclic && Reapplied->AnimationId == ActionAnimation);
		Shadow.AdvanceRecordedObject(ActionActorId, 1.23, 1.18, false);
		const std::optional<FPhysicsShadowPose> AfterStyleChange = Shadow.FindPose(ActionActorId);
		assert(AfterStyleChange && AfterStyleChange->bCyclic);
	}

	// #9637: a creature on its way to another one stops when that one's teleport stamp advances, and only then.
	inline void CheckRemoteTargetTeleport(const std::filesystem::path& Folder, uint32_t SetupId, uint32_t CellId)
	{
		using namespace AcCore;
		constexpr uint32_t PlayerId = 0x50000001u;
		constexpr uint32_t FollowerId = 0x80000001u;
		constexpr uint32_t TargetId = 0x80000002u;
		constexpr uint32_t One = 0x3F800000u;
		constexpr uint32_t Eight = 0x41000000u;
		constexpr uint32_t Ten = 0x41200000u;
		constexpr uint32_t Twelve = 0x41400000u;
		constexpr uint32_t Eighteen = 0x41900000u;
		constexpr uint32_t PositionAndSetup = PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup;
		constexpr uint32_t IdleMoveToObject = 0x003D0006u;
		constexpr uint32_t MayWalkTowards = 0x201u;
		FPhysicsShadow Shadow;
		assert(Shadow.Open(Folder));
		ObserveShadow(Shadow, {CreatePlayerMessageType, PlayerId});
		ObserveShadow(Shadow, {CreateObjectMessageType, PlayerId, 0x11, PositionAndSetup,
			0x400, CellId, Eight, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		ObserveShadow(Shadow, {CreateObjectMessageType, FollowerId, 0x11, PositionAndSetup,
			0x400, CellId, Twelve, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		ObserveShadow(Shadow, {CreateObjectMessageType, TargetId, 0x11, PositionAndSetup,
			0x400, CellId, Twelve, Eighteen, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		Shadow.SeedStartupAnimation(PlayerId, 1.0, {});
		Shadow.BeginRecordedTick(1.0);
		const auto Follow = [&](uint32_t Stamp, double Time)
		{
			ObserveShadow(Shadow, {UpdateMotionMessageType, FollowerId, (Stamp << 16) | 1u, Stamp, IdleMoveToObject,
				TargetId, CellId, Twelve, Eighteen, 0, MayWalkTowards, One, 0, Ten, One, Ten, 0, One}, Time);
		};
		const auto MoveTarget = [&](uint32_t Position, uint32_t Teleport, uint32_t X, double Time)
		{
			ObserveShadow(Shadow, {UpdatePositionMessageType, TargetId, 0, CellId, X, Eighteen,
				0, One, 0, 0, 0, (Position << 16) | 1u, Teleport}, Time);
		};
		const auto WalkedFrom = [&](double Time)
		{
			const float Before = Shadow.FindPose(FollowerId)->Origin.Y;
			Shadow.AdvanceRecordedObject(FollowerId, Time + 0.1, Time, false);
			Shadow.AdvanceRecordedObject(FollowerId, Time + 0.2, Time + 0.1, false);
			return Shadow.FindPose(FollowerId)->Origin.Y - Before;
		};
		Follow(1, 1.0);
		assert(WalkedFrom(1.0) > 0.01f);
		MoveTarget(2, 0, Ten, 1.2);
		assert(WalkedFrom(1.2) > 0.01f);
		MoveTarget(3, 1, Twelve, 1.4);
		assert(std::abs(WalkedFrom(1.4)) < 0.01f);
	}

	inline void CheckNativeRemoteMoveToPublication(const std::filesystem::path& Folder, uint32_t SetupId,
		uint32_t CellId, uint32_t TurnAnimation, uint32_t StyleLinkAnimation)
	{
		using namespace AcCore;
		constexpr uint32_t PlayerId = 0x50000001u;
		constexpr uint32_t PatrollerId = 0x80000001u;
		constexpr uint32_t LinkedActorId = 0x80000002u;
		constexpr uint32_t One = 0x3F800000u;
		constexpr uint32_t Eight = 0x41000000u;
		constexpr uint32_t Ten = 0x41200000u;
		constexpr uint32_t Twelve = 0x41400000u;
		constexpr uint32_t Sixteen = 0x41800000u;
		constexpr uint32_t Eighteen = 0x41900000u;
		constexpr uint32_t IdleMoveTo = 0x003D0007u;
		constexpr uint32_t CombatMoveTo = 0x003E0007u;
		constexpr uint32_t MayWalkTowards = 0x201u;

		FShadowState World;
		FPlayerMovement Player;
		FRemoteMovement Remotes;
		assert(Player.Open(Folder));
		const auto Consume = [&](const std::vector<uint8_t>& Bytes, double Time = 1.0)
		{
			FInboundMessage Message;
			assert(World.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
			Player.Observe(World, Message, Time);
			return Message;
		};
		std::vector<uint8_t> Identity;
		AppendWords(Identity, {CreatePlayerMessageType, PlayerId});
		Consume(Identity);
		const auto Create = [&](uint32_t Id, uint32_t X)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, {CreateObjectMessageType, Id, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
				0x400, CellId, X, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
			Consume(Bytes);
		};
		Create(PlayerId, Ten);
		Create(PatrollerId, Twelve);
		Create(LinkedActorId, Sixteen);
		assert(Remotes.Open(Folder, Player, World, 1.0));
		for (const uint32_t Id : {PatrollerId, LinkedActorId})
		{
			std::vector<uint8_t> Ready;
			AppendWords(Ready, {UpdateMotionMessageType, Id, 0x00010001u, 0, 0x003D0000u, 2, 3});
			Remotes.Observe(World, Consume(Ready), 1.0, false);
		}

		TNativeSmartBoxFrames<std::vector<uint8_t>> Frames;
		std::vector<FRemoteMovementSnapshot> Snapshots;
		const auto Sample = [&](uint32_t Id) -> FRemoteMovementSnapshot
		{
			const auto Row = std::find_if(Snapshots.begin(), Snapshots.end(),
				[Id](const FRemoteMovementSnapshot& Entry) { return Entry.ObjectId == Id; });
			assert(Row != Snapshots.end());
			return *Row;
		};
		FRemoteMovementSnapshot BeforeDispatch{};
		const auto Pump = [&](double Time)
		{
			assert(Frames.Pump(Time,
				[&](bool bPending)
				{
					Player.Advance(World, Time, bPending);
					Remotes.Advance(World, Time);
					Remotes.CollectSnapshots(Snapshots);
					BeforeDispatch = Sample(PatrollerId);
				},
				[&](const std::vector<uint8_t>& Bytes)
				{
					const FInboundMessage Message = Consume(Bytes, Time);
					Remotes.Observe(World, Message, Time, true);
				}));
			Remotes.CollectSnapshots(Snapshots);
		};
		const auto AdmitMove = [&](uint32_t Id, uint32_t Stamp, uint32_t Command, uint32_t TargetX)
		{
			std::vector<uint8_t> Packet;
			AppendWords(Packet, {UpdateMotionMessageType, Id, (Stamp << 16) | 1u, Stamp, Command, CellId, TargetX,
				Eighteen, 0, MayWalkTowards, One, 0, Ten, One, Ten, 0, One});
			Frames.Admit(std::move(Packet));
		};
		Pump(1.0);
		AdmitMove(PatrollerId, 2, IdleMoveTo, Eight);
		Pump(Frames.GetDeadline());
		const FRemoteMovementSnapshot Turn = Sample(PatrollerId);
		assert(Turn.Movement && Turn.Movement->Turn.Command == MotionCommand::TurnRight);
		assert(Turn.Cursor && Turn.Cursor->Clip.AnimationId == TurnAnimation &&
			Turn.Cursor->Clip.FrameRate < 0.0f && Turn.Cursor->bCyclic && Turn.Cursor->Frame > 18.9);
		Pump(Frames.GetDeadline());
		const FRemoteMovementSnapshot Advanced = Sample(PatrollerId);
		assert(Advanced.Cursor && Advanced.Cursor->Frame < Turn.Cursor->Frame);
		assert(Advanced.PlaybackGeneration == Turn.PlaybackGeneration);

		AdmitMove(PatrollerId, 3, IdleMoveTo, Sixteen);
		AdmitMove(PatrollerId, 4, IdleMoveTo, Eight);
		AdmitMove(PatrollerId, 5, IdleMoveTo, Sixteen);
		AdmitMove(PatrollerId, 6, IdleMoveTo, Eight);
		AdmitMove(LinkedActorId, 2, CombatMoveTo, Twelve);
		Pump(Frames.GetDeadline());
		const FRemoteMovementSnapshot Restarted = Sample(PatrollerId);
		assert(Restarted.Instance == 1 && Restarted.Movement && Restarted.Movement->Turn.Command == MotionCommand::TurnRight);
		assert(Restarted.Cursor && Restarted.Cursor->Clip.AnimationId == TurnAnimation &&
			Restarted.Cursor->Frame == Turn.Cursor->Frame && Restarted.PlaybackGeneration != Advanced.PlaybackGeneration);
		assert(Restarted.Position.Origin.X == BeforeDispatch.Position.Origin.X &&
			Restarted.Position.Origin.Y == BeforeDispatch.Position.Origin.Y &&
			Restarted.Position.Origin.Z == BeforeDispatch.Position.Origin.Z);
		const FRemoteMovementSnapshot Linked = Sample(LinkedActorId);
		assert(Linked.Movement && !Linked.Movement->Turn.Command && Linked.Cursor &&
			Linked.Cursor->Clip.AnimationId == StyleLinkAnimation && !Linked.Cursor->bCyclic);
		Pump(Frames.GetDeadline());
		const FRemoteMovementSnapshot Next = Sample(PatrollerId);
		assert(Next.Cursor && Next.Cursor->Frame < Restarted.Cursor->Frame &&
			Next.PlaybackGeneration == Restarted.PlaybackGeneration);
		// The one-frame 30 fps style link completes on the next physics pass.
		const FRemoteMovementSnapshot CompletedLink = Sample(LinkedActorId);
		assert(CompletedLink.Cursor && CompletedLink.Cursor->Clip.AnimationId != StyleLinkAnimation &&
			CompletedLink.PlaybackGeneration != Linked.PlaybackGeneration);

		Remotes.Reset();
		Remotes.CollectSnapshots(Snapshots);
		assert(Snapshots.empty());
	}

	// #7309: ACE re-sends a run MoveTo to a monster the pack blocks while its server position never moves. With the
	// stall hold (the Modern server-path switch) the client stands it in Ready instead of running it in place, and
	// resumes the MoveTo once the server position moves; without it the client keeps running, as retail does.
	inline void CheckServerStallHold(const std::filesystem::path& Folder, uint32_t SetupId, uint32_t CellId, bool bHold)
	{
		using namespace AcCore;
		constexpr uint32_t PlayerId = 0x50000001u;
		constexpr uint32_t BlockedId = 0x80000001u;
		constexpr uint32_t One = 0x3F800000u;
		constexpr uint32_t Ten = 0x41200000u;
		constexpr uint32_t Twelve = 0x41400000u;
		constexpr uint32_t Twenty = 0x41A00000u;
		constexpr uint32_t Thirty = 0x41F00000u;
		constexpr uint32_t IdleMoveTo = 0x003D0007u;
		constexpr uint32_t MayWalkTowards = 0x201u;

		FShadowState World;
		FPlayerMovement Player;
		FRemoteMovement Remotes;
		assert(Player.Open(Folder));
		const auto Deliver = [&](std::initializer_list<uint32_t> Words, double Time)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			FInboundMessage Message{};
			assert(World.Consume(Bytes.data(), Bytes.size(), Message, Time) == EInboundDecode::Decoded);
			Player.Observe(World, Message, Time);
			Remotes.Observe(World, Message, Time, true);
		};
		const auto Create = [&](uint32_t Id, uint32_t X)
		{
			Deliver({CreateObjectMessageType, Id, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
				0x400, CellId, X, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0}, 1.0);
		};
		Deliver({CreatePlayerMessageType, PlayerId}, 1.0);
		Create(PlayerId, Ten);
		Create(BlockedId, Twelve);
		assert(Remotes.Open(Folder, Player, World, 1.0));
		Remotes.SetServerStallHold(bHold);
		std::vector<FRemoteMovementSnapshot> Snapshots;
		const auto Movement = [&]() -> FMotionMovement
		{
			Remotes.CollectSnapshots(Snapshots);
			const auto Row = std::find_if(Snapshots.begin(), Snapshots.end(),
				[BlockedId](const FRemoteMovementSnapshot& Entry) { return Entry.ObjectId == BlockedId; });
			assert(Row != Snapshots.end() && Row->Movement);
			return *Row->Movement;
		};
		const auto IsMoving = [](const FMotionMovement& Moving)
		{
			return Moving.Forward.Command != MotionCommand::Ready || Moving.Turn.Command != 0;
		};
		Deliver({UpdateMotionMessageType, BlockedId, 0x00010001u, 0, 0x003D0000u, 2, 3}, 1.0);
		Player.Advance(World, 1.0);
		Remotes.Advance(World, 1.0);
		// A run MoveTo toward a point 20 m off, which the server never lets it reach.
		Deliver({UpdateMotionMessageType, BlockedId, 0x00020001u, 2, IdleMoveTo, CellId, Thirty, Thirty, 0, MayWalkTowards,
			One, 0, Ten, One, Ten, 0, One}, 1.0);
		Player.Advance(World, 1.0);
		Remotes.Advance(World, 1.0);
		assert(IsMoving(Movement()));
		// The server's position stays at the creature's spot, a position every 0.2 s.
		double Time = 1.0;
		for (uint32_t Stamp = 1; Stamp <= 4; ++Stamp)
		{
			Time += 0.2;
			Deliver({UpdatePositionMessageType, BlockedId, 0x70, CellId, Twelve, Ten, 0, One, (Stamp << 16) | 1u, 0}, Time);
			Player.Advance(World, Time);
			Remotes.Advance(World, Time);
		}
		assert(IsMoving(Movement()) == !bHold);
		if (!bHold)
		{
			return;
		}
		// The server moves it again: the held MoveTo resumes.
		Time += 0.2;
		Deliver({UpdatePositionMessageType, BlockedId, 0x70, CellId, Twenty, Ten, 0, One, (5u << 16) | 1u, 0}, Time);
		Player.Advance(World, Time);
		Remotes.Advance(World, Time);
		assert(IsMoving(Movement()));
	}

	inline void CheckRemoteGroundMotion(const std::filesystem::path& Folder, uint32_t SetupId, uint32_t CellId,
		uint32_t RunAnimation, uint32_t FallAnimation)
	{
		using namespace AcCore;
		constexpr uint32_t PlayerId = 0x50000001u;
		constexpr uint32_t RunnerId = 0x80000001u;
		constexpr uint32_t One = 0x3F800000u;
		constexpr uint32_t Ten = 0x41200000u;
		constexpr uint32_t Twelve = 0x41400000u;
		constexpr uint32_t PositionAndSetup = PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup;
		constexpr uint32_t RunState = 0x003D0007u;
		FPhysicsShadow Shadow;
		assert(Shadow.Open(Folder));
		ObserveShadow(Shadow, {CreatePlayerMessageType, PlayerId}, 1.0);
		ObserveShadow(Shadow, {CreateObjectMessageType, PlayerId, 0x11, PositionAndSetup,
			0x400, CellId, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0}, 1.0);
		ObserveShadow(Shadow, {CreateObjectMessageType, RunnerId, 0x11, PositionAndSetup,
			0x400, CellId, Twelve, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0}, 1.0);
		Shadow.SeedStartupAnimation(PlayerId, 1.0, {});
		Shadow.BeginRecordedTick(1.0);
		ObserveShadow(Shadow, {UpdateMotionMessageType, RunnerId, 0x00010001u, 1, 0x003D0000u,
			0x07, 0x0007003Du, One}, 1.0);
		const std::optional<FPhysicsShadowPose> Ground = Shadow.FindPose(RunnerId);
		assert(Ground && Ground->bWalkable && Ground->MotionState == RunState && Ground->AnimationId == RunAnimation);

		// An upward impulse creates a genuine support loss on a flat synthetic block.
		ObserveShadow(Shadow, {VectorUpdateMessageType, RunnerId, 0, 0, 0x40A00000u, 0, 0, 0, 0x00010001u}, 1.0);
		Shadow.AdvanceRecordedObject(RunnerId, 1.06, 1.0, false);
		const std::optional<FPhysicsShadowPose> Edge = Shadow.FindPose(RunnerId);
		assert(Edge && !Edge->bWalkable && !Edge->Contact && Edge->MotionState == RunState &&
			Edge->AnimationId == FallAnimation && Edge->AnimationFrame == 0.0);
		Shadow.AdvanceRecordedObject(RunnerId, 1.12, 1.06, false);
		const std::optional<FPhysicsShadowPose> Flight = Shadow.FindPose(RunnerId);
		assert(Flight && !Flight->bWalkable && Flight->MotionState == RunState && Flight->AnimationId == FallAnimation);
		assert(std::abs(Flight->Origin.Y - (Edge->Origin.Y + 0.24f)) < 0.0001f && Flight->Origin.Z < Edge->Origin.Z);

		std::optional<FPhysicsShadowPose> Landed;
		for (int Step = 3; Step <= 10; ++Step)
		{
			Shadow.AdvanceRecordedObject(RunnerId, 1.0 + 0.06 * Step, 1.0 + 0.06 * (Step - 1), false);
			Landed = Shadow.FindPose(RunnerId);
			if (Landed && Landed->bWalkable)
			{
				break;
			}
		}
		assert(Landed && Landed->bWalkable && Landed->Contact && Landed->MotionState == RunState &&
			Landed->AnimationId == RunAnimation && Landed->AnimationFrame == 0.0);

		// A teleport to a point above the floor must not synthesize a running launch.
		ObserveShadow(Shadow, {UpdatePositionMessageType, RunnerId, 0x70u, CellId, Twelve, Ten, 0x40000000u,
			One, 0x00010001u, 1}, 1.65);
		const std::optional<FPhysicsShadowPose> Teleported = Shadow.FindPose(RunnerId);
		assert(Teleported && !Teleported->Contact && !Teleported->bWalkable && Teleported->Origin.Z == 2.0f &&
			Teleported->AnimationId == RunAnimation);
	}

	inline void CheckRemoteStartupStyle(const std::filesystem::path& Folder, uint32_t SetupId, uint32_t CellId,
		uint32_t WakeLinkAnimation, uint32_t StyleLinkAnimation, uint32_t ReadyAnimation)
	{
		using namespace AcCore;
		constexpr uint32_t PlayerId = 0x50000001u;
		constexpr uint32_t ActorId = 0x80000001u;
		constexpr uint32_t One = 0x3F800000u;
		constexpr uint32_t Ten = 0x41200000u;
		constexpr uint32_t Twelve = 0x41400000u;
		constexpr uint32_t PositionAndSetup = PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup;
		constexpr uint32_t CombatReady = 0x003E0003u;
		std::optional<FPhysicsShadowPose> ResidentTransition;
		for (bool bResumeStartup : {false, true})
		{
			FPhysicsShadow Shadow;
			assert(Shadow.Open(Folder));
			ObserveShadow(Shadow, {CreatePlayerMessageType, PlayerId});
			ObserveShadow(Shadow, {CreateObjectMessageType, PlayerId, 0x11, PositionAndSetup,
				0x400, CellId, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
			ObserveShadow(Shadow, {CreateObjectMessageType, ActorId, 0x11, PositionAndSetup,
				0x400, CellId, Twelve, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
			if (!bResumeStartup)
			{
				Shadow.SeedStartupAnimation(PlayerId, 1.0, {});
				Shadow.BeginRecordedTick(1.0);
			}
			ObserveShadow(Shadow, {UpdateMotionMessageType, ActorId, 0x00010001u, 1, 0x003D0000u, 3, 0x0014003Du});
			ObserveShadow(Shadow, {UpdateMotionMessageType, ActorId, 0x00020001u, 2, 0x003E0000u, 3, 0x0003003Eu});
			if (bResumeStartup)
			{
				assert(!Shadow.FindPose(ActorId));
				const FMotionCursor Cursor{{WakeLinkAnimation, 0, 0, -30.0f}, 0.75, false};
				Shadow.SeedStartupAnimation(ActorId, 1.0, Cursor, CombatReady, 0, ResidentTransition);
				Shadow.SeedStartupAnimation(PlayerId, 1.0, {});
				Shadow.BeginRecordedTick(1.0);
			}
			const std::optional<FPhysicsShadowPose> Wake = Shadow.FindPose(ActorId);
			assert(Wake && Wake->MotionState == CombatReady && Wake->AnimationId == WakeLinkAnimation && !Wake->bCyclic);
			if (bResumeStartup)
			{
				assert(Wake->AnimationFrame == 0.75);
			}
			else
			{
				ResidentTransition = Wake;
			}
			Shadow.AdvanceRecordedObject(ActorId, 1.04, 1.0, false);
			const std::optional<FPhysicsShadowPose> ChangeStyle = Shadow.FindPose(ActorId);
			assert(ChangeStyle && ChangeStyle->AnimationId == StyleLinkAnimation && !ChangeStyle->bCyclic);
			Shadow.AdvanceRecordedObject(ActorId, 1.08, 1.04, false);
			const std::optional<FPhysicsShadowPose> Ready = Shadow.FindPose(ActorId);
			assert(Ready && Ready->AnimationId == ReadyAnimation && Ready->bCyclic);
		}
	}
}
