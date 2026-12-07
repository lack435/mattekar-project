#pragma once

#include "DatTestFile.h"

#include "AcCore/AcPhysicsMessages.h"
#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcShadowState.h"

#include <cassert>
#include <cmath>
#include <initializer_list>

namespace AcCoreTest
{
	inline void CheckLethalSwingFromApproach(const std::filesystem::path& Folder, uint32_t SetupId, uint32_t CellId,
		uint32_t ReadyAnimation, uint32_t RunAnimation, uint32_t AttackAnimation)
	{
		using namespace AcCore;
		constexpr uint32_t PlayerId = 0x50000001u;
		constexpr uint32_t TargetId = 0x80000001u;
		constexpr uint32_t One = 0x3F800000u;
		constexpr uint32_t Ten = 0x41200000u;
		constexpr uint32_t Eighteen = 0x41900000u;
		constexpr uint32_t CombatStyle = 0x003E0000u;
		FShadowState World;
		FPlayerMovement Player;
		assert(Player.Open(Folder));
		const auto Receive = [&](std::initializer_list<uint32_t> Words, double Now)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			FInboundMessage Message;
			assert(World.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
			return Player.Observe(World, Message, Now);
		};
		Receive({CreatePlayerMessageType, PlayerId}, 1.0);
		Receive({CreateObjectMessageType, PlayerId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
			0x400, CellId, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0}, 1.0);
		Receive({CreateObjectMessageType, TargetId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
			4, CellId, Ten, Eighteen, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0}, 1.0);
		Player.Advance(World, 1.0);
		Receive({UpdateMotionMessageType, PlayerId, 0x00010001u, 0, CombatStyle, 1, 0x003E}, 1.0);
		Player.Advance(World, 1.05);

		// Physical melee input produced a Run-hold MoveToObject, then an interpreted sticky BackhandMed.
		assert(Receive({UpdateMotionMessageType, PlayerId, 0x00020001u, 1, CombatStyle | 6u, TargetId,
			CellId, Ten, Eighteen, 0, 0x0001EFFFu, 0x3F19999Au, 0, 0x41700000u, 0x3FC00000u, One, 0,
			0x40900000u}, 1.05) == TargetId);
		Player.Advance(World, 1.10);
		const FPlayerMovementSnapshot Approach = Player.GetSnapshot();
		assert(Approach.bMoveToActive && Approach.Movement.Forward.Command == MotionCommand::RunForward);
		assert(Approach.Cursor && Approach.Cursor->Clip.AnimationId == RunAnimation && Approach.Cursor->bCyclic);

		Receive({UpdateMotionMessageType, PlayerId, 0x00030001u, 2, CombatStyle | 0x0100u, 0x47,
			0x005F003Eu, 0x40000000u, 0x40100000u, TargetId}, 1.10);
		assert(!Player.GetSnapshot().bMoveToActive);
		bool bSawSwing = false;
		for (int Tick = 1; Tick <= 20; ++Tick)
		{
			Player.Advance(World, 1.10 + Tick * 0.01);
			const std::optional<FMotionCursor> Cursor = Player.GetSnapshot().Cursor;
			bSawSwing |= Cursor && Cursor->Clip.AnimationId == AttackAnimation && !Cursor->bCyclic;
		}
		assert(bSawSwing);
		Receive({GameEventMessageType, PlayerId, 1, 0x01AD, 0}, 1.32); // KillerNotification.
		Player.Advance(World, 1.32);
		Receive({GameEventMessageType, PlayerId, 2, 0x01A7, 0x36}, 1.79); // AttackDone.
		for (int Tick = 0; Tick < 100; ++Tick)
		{
			Player.Advance(World, 1.79 + Tick * 0.05);
		}
		const FPlayerMovementSnapshot Stopped = Player.GetSnapshot();
		assert(!Stopped.bMoveToActive && Stopped.Cursor && Stopped.Cursor->bCyclic &&
			Stopped.Cursor->Clip.AnimationId == ReadyAnimation);
		assert(std::hypot(Stopped.Velocity.X, Stopped.Velocity.Y) < 0.001f);
	}

	inline void CheckInterpretedCombat(const std::filesystem::path& Folder, uint32_t SetupId, uint32_t CellId,
		uint32_t AttackAnimation, bool bRecordedDrive)
	{
		using namespace AcCore;
		constexpr uint32_t PlayerId = 0x50000001u;
		constexpr uint32_t TargetId = 0x80000001u;
		constexpr uint32_t Ten = 0x41200000u;
		constexpr uint32_t Twelve = 0x41400000u;
		constexpr uint32_t One = 0x3F800000u;
		constexpr uint32_t CombatStyle = 0x003E0000u;
		constexpr uint32_t BackhandMed = 0x1000005Fu;

		FShadowState World;
		const auto Consume = [&World](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			FInboundMessage Message;
			assert(World.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
			return Message;
		};
		Consume({CreatePlayerMessageType, PlayerId});
		Consume({CreateObjectMessageType, PlayerId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
			0x400, CellId, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		Consume({CreateObjectMessageType, TargetId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
			4, CellId, Ten, Twelve, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});

		FPlayerMovement Player;
		assert(Player.Open(Folder, bRecordedDrive));
		const auto Advance = [&](double Now, double Previous)
		{
			if (bRecordedDrive)
			{
				Player.AdvanceRecorded(World, Now, Previous, {});
			}
			else
			{
				Player.Advance(World, Now);
			}
		};
		const auto ApplyInput = [&](const FPlayerMovementInput& Input, double Now, bool bHoldRunEvent)
		{
			if (bRecordedDrive)
			{
				Player.ApplyRecordedInput(Input, Now, false, bHoldRunEvent);
			}
			else
			{
				Player.ApplyInput(Input, Now);
			}
		};
		Player.Advance(World, 1.0);
		const uint32_t Takeovers = Player.GetSnapshot().ServerTakeovers;
		Player.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x00010001u,
			0, CombatStyle, 1, 0x003E}), 1.0);
		assert(Player.GetSnapshot().ServerTakeovers == Takeovers + 1); // #5803: a server movement takes control.
		Advance(1.05, 1.0);
		assert(Player.GetSnapshot().Cursor && Player.GetSnapshot().Cursor->bCyclic);

		Player.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x00020001u,
			0, CombatStyle | 0x0100u, 0x47, 0x005F003Eu, 0x3F700000u, 0x40100000u, TargetId}), 1.05);
		const FPlayerMovementSnapshot Attack = Player.GetSnapshot();
		assert(Attack.Movement.Forward.Command == BackhandMed && Attack.Movement.Forward.Rate == 0.9375f);
		assert(Attack.Cursor && Attack.Cursor->Clip.AnimationId == AttackAnimation && !Attack.Cursor->bCyclic &&
			Attack.Cursor->Frame == 0.0 && Attack.Cursor->Clip.FrameRate == 28.125f);
		// Physics can move a target after its last wire position.
		const FObjectPosition ResolvedTarget{CellId, {12, 10, 0}};
		Player.UpdateCollisionObject(TargetId, &World.GetObjects().at(TargetId).Description, &ResolvedTarget);
		Advance(1.10, 1.05);
		const FVector3 Approached = Player.GetSnapshot().Position.Origin;
		assert(Approached.X > 10.1f && Approached.X < 11.2f && std::abs(Approached.Y - 10.0f) < 0.001f);
		assert(Player.GetSnapshot().Cursor && Player.GetSnapshot().Cursor->bCyclic);

		FPlayerMovementInput Input{};
		Input.bEnabled = true;
		ApplyInput(Input, 1.10, true);
		// The new stamp dispatches the same attack again and the omitted sticky field clears the target.
		Player.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x00030001u,
			0, CombatStyle, 0x47, 0x005F003Eu, 0x3F700000u, 0x40100000u}), 1.10);
		const std::optional<FMotionCursor> Repeated = Player.GetSnapshot().Cursor;
		assert(Repeated && Repeated->Clip.AnimationId == AttackAnimation && !Repeated->bCyclic && Repeated->Frame == 0.0);
		Input.bRun = true;
		ApplyInput(Input, 1.10, true);
		assert(Player.GetSnapshot().Movement.Forward.Command == BackhandMed);
		ApplyInput(Input, 1.11, true);
		Advance(1.15, 1.10);
		const std::optional<FMotionCursor> Queued = Player.GetSnapshot().Cursor;
		assert(Queued && Queued->Clip.AnimationId == AttackAnimation && !Queued->bCyclic &&
			Queued->Frame > 0.4 && Queued->Frame < 0.42);
		assert(Player.GetSnapshot().Position.Origin.X == Approached.X);
		Advance(1.20, 1.15);
		assert(Player.GetSnapshot().Cursor && Player.GetSnapshot().Cursor->bCyclic);

		// TurnTo replaces an interpreted sticky update before a physics tick can use its target.
		Player.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x00040001u,
			0, CombatStyle | 0x0100u, 0x47, 0x005F003Eu, 0x3F700000u, 0x40100000u, TargetId}), 1.20);
		constexpr uint32_t TurnToHeading = CombatStyle | 9u;
		constexpr uint32_t StopBeforeTurn = 0x10000u;
		Player.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x00050001u,
			0, TurnToHeading, StopBeforeTurn, One, 0}), 1.20);
		Advance(1.25, 1.20);
		assert(Player.GetSnapshot().Position.Origin.X == Approached.X);

		Player.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x00060001u,
			0, CombatStyle, 0x47, 0x005F003Eu, 0x3F700000u, 0x40100000u}), 1.25);
		Input.bRun = false;
		Input.Forward = 1;
		ApplyInput(Input, 1.25, false);
		assert(Player.GetSnapshot().Movement.Forward.Command == MotionCommand::WalkForward);

		// Finishing the attack releases its target even before the server replaces the movement.
		ApplyInput({}, 1.25, false);
		// Finish the preceding swing before starting this independent sticky-target check.
		Advance(1.29, 1.25);
		Player.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x00070001u,
			0, CombatStyle | 0x0100u, 0x47, 0x005F003Eu, 0x3F700000u, 0x40100000u, TargetId}), 1.29);
		Advance(1.34, 1.29);
		const FPlayerMovementSnapshot Finished = Player.GetSnapshot();
		assert(Finished.Cursor && Finished.Cursor->bCyclic);

		const FObjectPosition MovedTarget{CellId, {10, 12, 0}};
		Player.UpdateCollisionObject(TargetId, &World.GetObjects().at(TargetId).Description, &MovedTarget);
		Advance(1.35, 1.34);
		const FObjectPosition AfterTargetMoved = Player.GetSnapshot().Position;
		assert(std::abs(AfterTargetMoved.Origin.X - Finished.Position.Origin.X) < 0.001f);
		assert(std::abs(AfterTargetMoved.Origin.Y - Finished.Position.Origin.Y) < 0.001f);
		assert(std::abs(AfterTargetMoved.Rotation.Z - Finished.Position.Rotation.Z) < 0.001f);

		const FObjectPosition TurnTarget{CellId, {AfterTargetMoved.Origin.X, AfterTargetMoved.Origin.Y + 2.0f, 0}};
		Player.UpdateCollisionObject(TargetId, &World.GetObjects().at(TargetId).Description, &TurnTarget);
		constexpr uint32_t TurnTestAttackRate = 0x3DCCCCCDu; // 0.1
		Player.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x00080001u,
			0, CombatStyle | 0x0100u, 0x47, 0x005F003Eu, TurnTestAttackRate, 0x40100000u, TargetId}), 1.35);
		Advance(1.40, 1.35);
		const FObjectPosition BeforeTurn = Player.GetSnapshot().Position;
		assert(Player.GetSnapshot().Cursor && !Player.GetSnapshot().Cursor->bCyclic);

		// The local turn lane accepts the press, but the swing still owns the actor's heading.
		FPlayerMovementInput Turn{};
		Turn.bEnabled = true;
		Turn.Turn = 1;
		ApplyInput(Turn, 1.40, false);
		assert(Player.GetSnapshot().Movement.Turn.Command == MotionCommand::TurnRight);
		const FObjectPosition MovedTurnTarget{CellId, {BeforeTurn.Origin.X + 2.0f, BeforeTurn.Origin.Y, 0}};
		Player.UpdateCollisionObject(TargetId, &World.GetObjects().at(TargetId).Description, &MovedTurnTarget);
		Advance(1.45, 1.40);
		const float StickyHeading = Player.GetSnapshot().Position.Rotation.Z;
		assert(std::abs(StickyHeading - BeforeTurn.Rotation.Z) > 0.5f);
		FPlayerMovementInput Released{};
		Released.bEnabled = true;
		ApplyInput(Released, 1.45, false);
		Advance(1.50, 1.45);
		assert(Player.GetSnapshot().Movement.Turn.Command == 0);
		assert(std::abs(Player.GetSnapshot().Position.Rotation.Z - StickyHeading) < 0.001f);

		ApplyInput(Turn, 1.50, false);
		Advance(1.65, 1.50);
		assert(Player.GetSnapshot().Cursor && !Player.GetSnapshot().Cursor->bCyclic);
		assert(std::abs(Player.GetSnapshot().Position.Rotation.Z - StickyHeading) < 0.001f);
		Advance(1.70, 1.65);
		assert(Player.GetSnapshot().Cursor && Player.GetSnapshot().Cursor->bCyclic);
		Advance(1.75, 1.70);
		assert(std::abs(Player.GetSnapshot().Position.Rotation.Z - StickyHeading) > 0.01f);
		ApplyInput({}, 1.75, false);

		// A short forced drop lands while the slow attack still has a pending link.
		constexpr uint32_t SlowAttackRate = 0x3CA3D70Au; // 0.02
		Player.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x00090001u,
			0, CombatStyle | 0x0100u, 0x47, 0x005F003Eu, SlowAttackRate, 0x40100000u, TargetId}), 1.75);
		assert(Player.GetSnapshot().Cursor && !Player.GetSnapshot().Cursor->bCyclic);
		FPositionPack Drop{};
		Drop.CellId = CellId;
		Drop.Origin = {AfterTargetMoved.Origin.X, AfterTargetMoved.Origin.Y, 1.0f};
		Drop.Rotation = AfterTargetMoved.Rotation;
		Drop.InstanceTimestamp = 1;
		Drop.ForcePositionTimestamp = 1;
		FInboundMessage Correction{};
		Correction.ObjectId = PlayerId;
		Correction.Payload = FUpdatePosition{PlayerId, Drop};
		Player.Observe(World, Correction, 1.75);
		assert(!Player.GetSnapshot().bGrounded);
		double LandingTime = 1.75;
		while (!Player.GetSnapshot().bGrounded && LandingTime < 2.60)
		{
			const std::optional<FMotionCursor> Airborne = Player.GetSnapshot().Cursor;
			assert(Airborne && Airborne->Clip.AnimationId == AttackAnimation && !Airborne->bCyclic);
			Advance(LandingTime + 0.05, LandingTime);
			LandingTime += 0.05;
		}
		const FPlayerMovementSnapshot Landed = Player.GetSnapshot();
		assert(Landed.bGrounded && LandingTime < 2.60);
		Player.UpdateCollisionObject(TargetId, &World.GetObjects().at(TargetId).Description, &ResolvedTarget);
		Advance(LandingTime + 0.05, LandingTime);
		const FObjectPosition AfterLanding = Player.GetSnapshot().Position;
		assert(std::abs(AfterLanding.Origin.X - Landed.Position.Origin.X) < 0.001f);
		assert(std::abs(AfterLanding.Origin.Y - Landed.Position.Origin.Y) < 0.001f);

		// The target moves away from its last sample before leaving during a slow swing.
		const double AttackTime = LandingTime + 0.05;
		Player.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x000A0001u,
			0, CombatStyle, 1, 0x003E}), AttackTime);
		const FObjectPosition FirstTarget{CellId, {AfterLanding.Origin.X + 2.0f, AfterLanding.Origin.Y, 0}};
		Player.UpdateCollisionObject(TargetId, &World.GetObjects().at(TargetId).Description, &FirstTarget);
		Player.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x000B0001u,
			0, CombatStyle | 0x0100u, 0x47, 0x005F003Eu, SlowAttackRate, 0x40100000u, TargetId}), AttackTime);
		Advance(AttackTime + 0.05, AttackTime);
		assert(Player.GetSnapshot().Cursor && !Player.GetSnapshot().Cursor->bCyclic);
		const FObjectPosition BeforeStaleDelete = Player.GetSnapshot().Position;

		const FInboundMessage StaleDelete = Consume({DeleteObjectMessageType, TargetId, 2});
		assert(!StaleDelete.DeletedObject && World.GetObjects().count(TargetId) == 1);
		Player.Observe(World, StaleDelete, AttackTime + 0.05);
		const FObjectPosition LastTarget{CellId, {BeforeStaleDelete.Origin.X, BeforeStaleDelete.Origin.Y + 2.0f, 0}};
		Player.UpdateCollisionObject(TargetId, &World.GetObjects().at(TargetId).Description, &LastTarget);
		Advance(AttackTime + 0.10, AttackTime + 0.05);
		const FObjectPosition BeforeExit = Player.GetSnapshot().Position;
		assert(std::abs(BeforeExit.Rotation.Z - BeforeStaleDelete.Rotation.Z) > 0.5f);

		const FInboundMessage TargetExit = Consume({DeleteObjectMessageType, TargetId, 1});
		assert(TargetExit.DeletedObject && World.GetObjects().count(TargetId) == 0);
		Player.Observe(World, TargetExit, AttackTime + 0.10);
		Advance(AttackTime + 0.15, AttackTime + 0.10);
		const FPlayerMovementSnapshot AfterExit = Player.GetSnapshot();
		assert(AfterExit.Cursor && AfterExit.Cursor->Clip.AnimationId == AttackAnimation && !AfterExit.Cursor->bCyclic);
		assert(std::abs(AfterExit.Position.Origin.X - BeforeExit.Origin.X) < 0.001f);
		assert(std::abs(AfterExit.Position.Origin.Y - BeforeExit.Origin.Y) < 0.001f);
		assert(std::abs(AfterExit.Position.Rotation.Z - BeforeExit.Rotation.Z) < 0.001f);

		// Combat only sees newly accepted nonautonomous MoveToObject updates.
		constexpr uint32_t ObjectApproach = CombatStyle | 6u;
		const FInboundMessage MoveTo = Consume({UpdateMotionMessageType, PlayerId, 0x000C0001u,
			0, ObjectApproach, TargetId, CellId, Ten, Twelve, 0, 0, One, 0, Twelve, One, 0, 0, One});
		assert(Player.Observe(World, MoveTo, AttackTime + 0.15) == TargetId);
		assert(Player.Observe(World, MoveTo, AttackTime + 0.15) == 0);
		const FInboundMessage Autonomous = Consume({UpdateMotionMessageType, PlayerId, 0x000D0001u,
			0x00010000u, ObjectApproach, TargetId, CellId, Ten, Twelve, 0, 0, One, 0, Twelve, One, 0, 0, One});
		assert(Player.Observe(World, Autonomous, AttackTime + 0.15) == 0);

		// A replacement attack can arrive while the previous server turn still owns a cyclic motion.
		// The fixture has Ready -> BackhandMed and no link from the turn cycle to Ready or BackhandMed.
		double Now = AttackTime + 0.15;
		for (int Step = 0; Step < 40; ++Step)
		{
			const std::optional<FMotionCursor> Cursor = Player.GetSnapshot().Cursor;
			if (Cursor && Cursor->bCyclic)
			{
				break;
			}
			Advance(Now + 0.05, Now);
			Now += 0.05;
		}
		assert(Player.GetSnapshot().Cursor && Player.GetSnapshot().Cursor->bCyclic);
		// TargetExit above left the player facing roughly north. Turn a quarter turn toward the east.
		constexpr uint32_t EastHeading = 0x42B40000u; // 90 degrees
		Player.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x000E0001u,
			0, TurnToHeading, StopBeforeTurn, One, EastHeading}), Now);
		const FPlayerMovementSnapshot Turning = Player.GetSnapshot();
		assert(Turning.bMoveToActive && Turning.Movement.Turn.Command == MotionCommand::TurnRight);
		assert(Turning.Cursor && Turning.Cursor->bCyclic && Turning.Cursor->Clip.AnimationId != AttackAnimation);

		Player.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x000F0001u,
			0, CombatStyle, 0x47, 0x005F003Eu, 0x3F700000u, 0x40100000u}), Now);
		const FPlayerMovementSnapshot AttackFromTurn = Player.GetSnapshot();
		assert(!AttackFromTurn.bMoveToActive && AttackFromTurn.Movement.Turn.Command == 0);
		assert(AttackFromTurn.Cursor && AttackFromTurn.Cursor->Clip.AnimationId == AttackAnimation &&
			!AttackFromTurn.Cursor->bCyclic && AttackFromTurn.Cursor->Frame == 0.0);
	}
}
