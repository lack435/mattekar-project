#pragma once

#include "DatClosingDoorCollision.h"
#include "DatDepartedObjectCollision.h"
#include "DatInterpretedCombat.h"
#include "DatNativeRemoteResidency.h"
#include "DatPlayerMovementEnchantments.h"
#include "DatPlayerTeleport.h"
#include "DatRemoteMovement.h"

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

// The player's movement after a teleport over the synthetic DATs, with the recorded-run handoff it checks.
namespace AcCoreTest
{
	inline void CheckRecordedRunHandoff(const std::filesystem::path& Folder, const AcCore::FShadowState& World,
		uint32_t ExpectedForward)
	{
		using namespace AcCore;
		FPlayerMovement Movement;
		assert(Movement.Open(Folder, true));
		Movement.Advance(World, 1.0);
		assert(Movement.GetSnapshot().bGrounded);

		constexpr bool RunByDefault = true;
		FPlayerMovementInput Input{};
		Input.bEnabled = true;
		Input.bRun = true;
		Movement.ApplyRecordedInput(Input, 1.1, RunByDefault, true);
		Input.bRun = false;
		Movement.ApplyRecordedInput(Input, 1.2, RunByDefault, true);
		assert(Movement.GetSnapshot().Movement.Forward.Command == MotionCommand::Ready);

		// As at the tavern, a press during takeover restores Run as Default.
		// A heading call at the same timestamp leaves that gait in effect.
		Input.Forward = 1;
		Movement.ApplyRecordedInput(Input, 1.2, RunByDefault, false);
		assert(Movement.GetSnapshot().Movement.Forward.Command == ExpectedForward);
		Input.Heading = 97.1233f;
		Movement.ApplyRecordedInput(Input, 1.2, RunByDefault, false);
		assert(Movement.GetSnapshot().Movement.Forward.Command == ExpectedForward);
		assert(Movement.GetSnapshot().Position.Rotation.Z != 0.0f);

		Input.Heading.reset();
		Movement.ApplyRecordedInput(Input, 1.22, RunByDefault, true);
		assert(Movement.GetSnapshot().Movement.Forward.Command == MotionCommand::WalkForward);
	}

	inline void CheckMovementAfterTeleport(const std::filesystem::path& Folder)
	{
		using namespace AcCore;
		constexpr uint32_t SetupId = 0x02000001u;
		constexpr uint32_t PropSetupId = 0x02000002u;
		constexpr uint32_t AnimationId = 0x03000001u;
		constexpr uint32_t CombatReadyAnimation = 0x03000002u;
		constexpr uint32_t StyleLinkAnimation = 0x03000003u;
		constexpr uint32_t TurnAnimation = 0x03000005u;
		constexpr uint32_t FallAnimation = 0x03000006u;
		constexpr uint32_t WakeLinkAnimation = 0x03000007u;
		constexpr uint32_t SleepingAnimation = 0x03000008u;
		constexpr uint32_t CombatRunAnimation = 0x03000009u;
		constexpr uint32_t MotionTableId = 0x09000001u;
		constexpr uint32_t LaunchScript = 0x33000001u;
		constexpr uint32_t DelayedScript = 0x33000002u;
		constexpr uint32_t ScriptTable = 0x34000001u;
		constexpr uint32_t BlockId = 0x1234FFFFu;
		constexpr uint32_t BlockInfoId = 0x1234FFFEu;
		constexpr uint32_t StartCell = 0x12340001u;
		constexpr uint32_t EndCell = 0x12340002u;
		constexpr uint32_t PlayerId = 0x50000001u;
		constexpr uint32_t ObstacleId = 0x50000002u;
		constexpr uint32_t IdleStyle = 0x8000003Du;
		constexpr uint32_t CombatStyle = 0x8000003Eu;
		constexpr uint32_t CompletedAction = 0x1000005Fu;
		constexpr uint32_t Quarter = 0x3E800000u;
		constexpr uint32_t Half = 0x3F000000u;
		constexpr uint32_t One = 0x3F800000u;
		constexpr uint32_t Ten = 0x41200000u;
		std::map<uint32_t, std::vector<uint8_t>> Portal{
			{SetupId, {}}, {PropSetupId, MakeCylinderSetup(PropSetupId)}, {AnimationId, MakeUnposedAnimation(AnimationId)},
			{MotionTableId, {}}, {0x0E000003u, {}},
			{0x0E000004u, {}}, {0x0E000018u, {}}, {0x13000000u, {}},
			{LaunchScript, {}}, {DelayedScript, {}}, {ScriptTable, {}},
			{CombatReadyAnimation, MakeUnposedAnimation(CombatReadyAnimation)},
			{StyleLinkAnimation, MakeUnposedAnimation(StyleLinkAnimation)},
			{TurnAnimation, MakeUnposedAnimation(TurnAnimation, 20)}, {FallAnimation, MakeUnposedAnimation(FallAnimation, 20)},
			{WakeLinkAnimation, MakeUnposedAnimation(WakeLinkAnimation)}, {SleepingAnimation, MakeUnposedAnimation(SleepingAnimation)},
			{CombatRunAnimation, MakeUnposedAnimation(CombatRunAnimation, 20)}
		};
		AppendWords(Portal[SetupId], {SetupId, 0, 0, 0, 0, 0, 0, 1, 0, 0, Quarter, Quarter,
			One, Quarter, Half, Half});
		Portal[SetupId].resize(Portal[SetupId].size() + 32); // Sorting and selection spheres.
		AppendWords(Portal[SetupId], {0, AnimationId, 0, MotionTableId, 0, 0});
		AppendWords(Portal[MotionTableId], {MotionTableId, IdleStyle, 2, IdleStyle, MotionCommand::Ready,
			CombatStyle, MotionCommand::Ready, 10,
			0x003D0003u, 1, AnimationId, 0, 0, 0x41F00000u,
			0x003D0005u, 0x00010001u, AnimationId, 0, 0, 0x41F00000u, 0, One, 0,
			0x003D0007u, 1, AnimationId, 0, 0, 0x41F00000u,
			0x003D000Du, 1, TurnAnimation, 0, 19, 0x41F00000u,
			0x003D0015u, 1, FallAnimation, 0, 19, 0x41F00000u,
			0x003D0014u, 1, SleepingAnimation, 0, 0, 0x41F00000u,
			0x003E0003u, 1, CombatReadyAnimation, 0, 0, 0x41F00000u,
			0x003E0007u, 0x00010001u, CombatRunAnimation, 0, 19, 0x41F00000u, 0, One, 0,
			0x003E000Du, 0x00020001u, TurnAnimation, 0, 19, 0x41F00000u, 0, 0, One,
			0x003E0014u, 1, SleepingAnimation, 0, 0, 0x41F00000u,
			0, 5, 0x003D0003u, 2, CombatStyle, 1, StyleLinkAnimation, 0, 0, 0xC1F00000u,
			CompletedAction, 1, AnimationId, 0, 0, 0x41F00000u,
			0x003E0003u, 2, CompletedAction, 1, AnimationId, 0, 0, 0x41F00000u,
			MotionCommand::RunForward, 1, StyleLinkAnimation, 0, 0, 0x41F00000u,
			0x003E0007u, 1, MotionCommand::Ready, 1, StyleLinkAnimation, 0, 0, 0x41F00000u,
			0x003D0014u, 1, MotionCommand::Ready, 1, WakeLinkAnimation, 0, 0, 0xC1F00000u,
			0x003E0014u, 1, MotionCommand::Ready, 1, WakeLinkAnimation, 0, 0, 0xC1F00000u});
		AppendWords(Portal[0x0E000003u], {0x0E000003u});
		Portal[0x0E000003u].resize(4 + 18 * 4);
		AppendWords(Portal[0x0E000004u], {0x0E000004u, 0});
		AppendWords(Portal[0x0E000018u], {0x0E000018u});
		Portal[0x0E000018u].resize(4 + 12 * 4);
		AppendWords(Portal[0x13000000u], {0x13000000u, 1, 3, 0});
		Portal[0x13000000u].resize(16 + 32 + 256 * 4);
		AppendWords(Portal[ScriptTable], {ScriptTable, 1, 4, 2, 0, LaunchScript, One, 0});
		AppendWords(Portal[LaunchScript], {LaunchScript, 2, 0, 0, static_cast<uint32_t>(EAnimationHookType::Scale), 0,
			0x40000000u, 0, 0, 0x3FD00000u, static_cast<uint32_t>(EAnimationHookType::Sound), 0, 0});
		AppendWords(Portal[DelayedScript], {DelayedScript, 1, 0, 0x3FD80000u,
			static_cast<uint32_t>(EAnimationHookType::Scale), 0, 0x40000000u, 0});
		std::map<uint32_t, std::vector<uint8_t>> Cells{{BlockId, {}}, {BlockInfoId, {}}};
		AppendWords(Cells[BlockId], {BlockId, 1});
		Cells[BlockId].resize(252);
		constexpr uint32_t RestrictedCell = 0x12340003u;
		constexpr uint32_t HouseMarker = 0x79123401u;
		AppendWords(Cells[BlockInfoId], {BlockInfoId, 0, 1, PropSetupId, Ten, 0x42000000u, 0, One, 0, 0, 0,
			0x10000u, 0x01000001u, RestrictedCell, HouseMarker});
		constexpr uint32_t RemoteDestinationBlock = 0x1236FFFFu;
		Cells.emplace(RemoteDestinationBlock, Cells.at(BlockId));
		PutWord(Cells.at(RemoteDestinationBlock), 0, RemoteDestinationBlock);

		const std::filesystem::path PortalPath = Folder / "client_portal.dat";
		const std::filesystem::path CellPath = Folder / "client_cell_1.dat";
		WriteMovementDat(PortalPath, Portal);
		WriteMovementDat(CellPath, Cells);
		AcCoreTest::CheckPlayerHouseEntry(Folder, SetupId, EndCell, RestrictedCell, HouseMarker);
		AcCoreTest::CheckDepartedObjectCollision(Folder, SetupId, EndCell, PropSetupId);
		AcCoreTest::CheckClosingDoorCollision(Folder, SetupId, EndCell, PropSetupId);
		AcCoreTest::CheckEtherealPlayerCollision(Folder, SetupId, EndCell, PropSetupId);
		AcCoreTest::CheckInterpretedCombat(Folder, SetupId, StartCell, AnimationId, true);
		AcCoreTest::CheckInterpretedCombat(Folder, SetupId, StartCell, AnimationId, false);
		AcCoreTest::CheckLethalSwingFromApproach(Folder, SetupId, StartCell, CombatReadyAnimation, CombatRunAnimation, AnimationId);
		CheckResidentPatrolStartup(Folder, SetupId, StartCell, AnimationId);
		CheckRemoteStartupStyle(Folder, SetupId, StartCell, WakeLinkAnimation, StyleLinkAnimation, CombatReadyAnimation);
		CheckRemoteMoveToDispatch(Folder, SetupId, StartCell, TurnAnimation, StyleLinkAnimation, AnimationId);
		CheckRemoteTargetTeleport(Folder, SetupId, StartCell);
		CheckNativeRemoteMoveToPublication(Folder, SetupId, StartCell, TurnAnimation, StyleLinkAnimation);
		CheckServerStallHold(Folder, SetupId, StartCell, false);
		CheckServerStallHold(Folder, SetupId, StartCell, true);
		CheckRemoteGroundMotion(Folder, SetupId, StartCell, AnimationId, FallAnimation);
		{
			constexpr uint32_t MissileId = 0x80000001u;
			FPhysicsShadow Shadow;
			assert(Shadow.Open(Folder));
			ObserveShadow(Shadow, {CreatePlayerMessageType, PlayerId});
			ObserveShadow(Shadow, {CreateObjectMessageType, PlayerId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
				0x400, StartCell, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
			Shadow.SeedStartupAnimation(PlayerId, 1.0, {});
			ObserveShadow(Shadow, {CreateObjectMessageType, MissileId, 0x11,
				PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup |
				PhysicsDescFlags::HasPhysicsScriptTable | PhysicsDescFlags::HasVelocity,
				ObjectPhysics::Missile | 0x20000u, StartCell, 0x41080000u, Ten, 0x3D4CCCCDu, One, 0, 0, 0,
				ScriptTable, SetupId, Ten, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
			ObserveShadow(Shadow, {PlayScriptTypeMessageType, MissileId, 4, 0});
			Shadow.BeginRecordedTick(1.05);
			Shadow.AdvanceRecordedObject(MissileId, 1.05, 1.0, false);
			const std::optional<FPhysicsShadowPose> First = Shadow.FindPose(MissileId);
			assert(First && std::abs(First->Origin.X - 9.0f) < 0.001f);
			Shadow.AdvanceRecordedObject(MissileId, 1.085, 1.05, false);
			const std::optional<FPhysicsShadowPose> Impact = Shadow.FindPose(MissileId);
			assert(Impact && std::abs(Impact->Origin.X - First->Origin.X) < 0.001f);

			// First sweep ends at 2.2, but the script scheduler already sees 2.46.
			constexpr uint32_t DelayedMissileId = MissileId + 1;
			ObserveShadow(Shadow, {CreateObjectMessageType, DelayedMissileId, 0x11,
				PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup | PhysicsDescFlags::HasVelocity,
				ObjectPhysics::Missile | 0x20000u, StartCell, 0x410A0000u, Ten, 0x3D4CCCCDu, One, 0, 0, 0,
				SetupId, 0x40000000u, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0}, 2.0);
			ObserveShadow(Shadow, {PlayScriptIdMessageType, DelayedMissileId, DelayedScript}, 2.0);
			Shadow.BeginRecordedTick(2.46);
			Shadow.AdvanceRecordedObject(DelayedMissileId, 2.46, 2.0, false);
			const std::optional<FPhysicsShadowPose> CatchUpImpact = Shadow.FindPose(DelayedMissileId);
			assert(CatchUpImpact && std::abs(CatchUpImpact->Origin.X - 9.025f) < 0.001f);
		}
		constexpr uint32_t PlayerDescription = 0x8u;
		for (uint32_t OtherDescription : {0u, PlayerDescription})
		{
			FPhysicsShadow Shadow;
			assert(Shadow.Open(Folder));
			constexpr uint32_t Eleven = 0x41300000u;
			constexpr uint32_t OtherId = 0x50000002u;
			constexpr uint32_t GroundPhysics = 0x400u;
			ObserveShadow(Shadow, {CreatePlayerMessageType, PlayerId});
			ObserveShadow(Shadow, {CreateObjectMessageType, PlayerId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
				GroundPhysics, StartCell, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, PlayerDescription});
			Shadow.SeedStartupAnimation(PlayerId, 1.0, {});
			ObserveShadow(Shadow, {CreateObjectMessageType, OtherId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
				GroundPhysics, StartCell, Ten, Eleven, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, OtherDescription});
			const bool bWalking = OtherDescription == 0;
			if (bWalking)
			{
				ObserveShadow(Shadow, {UpdateMotionMessageType, OtherId, 0x00010001u, 0, 0x003D0000u, 2, 5});
			}
			assert(Shadow.ApplyDrive({PlayerId, FPhysicsShadowDrive::EKind::Motion, MotionCommand::WalkForward, true}, 1.0));
			for (int Step = 1; Step <= 15; ++Step)
			{
				const double Now = 1.0 + Step * 0.1;
				Shadow.BeginRecordedTick(Now);
				Shadow.AdvanceRecordedObject(OtherId, Now, Now - 0.1, false);
				Shadow.AdvanceRecordedObject(PlayerId, Now, Now - 0.1, false);
			}
			const std::optional<FPhysicsShadowPose> Other = Shadow.FindPose(OtherId);
			const std::optional<FPhysicsShadowPose> Player = Shadow.FindPose(PlayerId);
			assert(Other && (bWalking ? Other->Origin.Y > 12.0f : Other->Origin.Y == 11.0f));
			// The walker moved off its wire position, and the ordinary player allows overlap.
			assert(Player && Player->Origin.Y > 11.0f);
		}
		for (const bool bActivated : {false, true})
		{
			FPhysicsShadow Shadow;
			assert(Shadow.Open(Folder));
			ObserveShadow(Shadow, {CreatePlayerMessageType, PlayerId});
			ObserveShadow(Shadow, {CreateObjectMessageType, PlayerId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
				0x400, StartCell, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
			ObserveShadow(Shadow, {CreateObjectMessageType, ObstacleId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
				0x400, StartCell, Ten, 0x41300000u, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
			ObserveShadow(Shadow, {UpdateMotionMessageType, ObstacleId, 0x00010001u, 0, 0x003E0000u, 1, 0x3E});
			FPhysicsShadowPose AtStartup{};
			AtStartup.CellId = StartCell;
			AtStartup.Origin = {10.0f, 12.0f, 0.005f};
			AtStartup.Contact = FDatPlane{{0, 0, 1}, 0};
			AtStartup.ContactCellId = StartCell;
			AtStartup.bWalkable = true;
			AtStartup.MotionState = 0x003E0003u;
			const FMotionCursor Link{{StyleLinkAnimation, 0, 0, -30.0f}, 0.75, false};
			if (bActivated)
			{
				Shadow.ObserveActivation(ObstacleId, 1.0, {});
			}
			Shadow.SeedStartupAnimation(ObstacleId, 1.0, Link, AtStartup.MotionState, 0, AtStartup);
			Shadow.SeedStartupAnimation(PlayerId, 1.0, {});
			Shadow.BeginRecordedTick(1.01);
			Shadow.AdvanceRecordedObject(ObstacleId, 1.01, 1.0, false);
			const std::optional<FPhysicsShadowPose> Advanced = Shadow.FindPose(ObstacleId);
			assert(Advanced);
			if (bActivated)
			{
				assert(Advanced->bCyclic && Advanced->AnimationId == CombatReadyAnimation);
				assert(Advanced->Origin.Y == 11.0f);
			}
			else
			{
				assert(!Advanced->bCyclic && Advanced->AnimationId == StyleLinkAnimation);
				assert(Advanced->Origin.Y == 12.0f && std::abs(Advanced->AnimationFrame - 0.45) < 0.001);
			}
		}
		{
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
				0x400, StartCell, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
			{
				FPlayerMovement Playback;
				assert(Playback.Open(Folder, true));
				const FMotionCursor Initial{{AnimationId, 0, 0, 30.0f}, 0.5, true};
				Playback.SeedStartupAnimation(World, 1.0, Initial);
				assert(Playback.GetSnapshot().Cursor && Playback.GetSnapshot().Cursor->Frame == 0.5);
				Playback.AdvanceRecorded(World, 1.04, 1.0, {});
				const std::optional<FMotionCursor> Advanced = Playback.GetSnapshot().Cursor;
				assert(Advanced && Advanced->Frame > 0.699 && Advanced->Frame < 0.701);
			}
			{
				FPlayerMovement Playback;
				assert(Playback.Open(Folder, true));
				Playback.Advance(World, 0.9);
				FPlayerMovementInput Input{1, 0, 0, false, false, true, {}};
				Playback.ApplyRecordedInput(Input, 0.91, false, false);
				Input.Forward = 0;
				Playback.ApplyRecordedInput(Input, 0.92, false, false);
				const FMotionCursor Initial{{CombatReadyAnimation, 0, 0, 30.0f}, 0.5, true};
				Playback.SeedStartupAnimation(World, 1.0, Initial, 0x003E005Fu);
				Input.bRun = true;
				Playback.ApplyRecordedInput(Input, 1.01, false, true);
				Playback.AdvanceRecorded(World, 1.04, 1.0, {});
				const FPlayerMovementSnapshot Startup = Playback.GetSnapshot();
				assert(Startup.Movement.Style == CombatStyle && Startup.Movement.Forward.Command == CompletedAction);
				assert(Startup.Cursor && Startup.Cursor->bCyclic && Startup.Cursor->Clip.AnimationId == CombatReadyAnimation &&
					std::abs(Startup.Cursor->Frame - 0.7) < 0.001);
				Input.Forward = 1;
				Playback.ApplyRecordedInput(Input, 1.05, false, false);
				assert(Playback.GetSnapshot().Movement.Forward.Command == MotionCommand::RunForward);
			}
			CheckRecordedRunHandoff(Folder, World, MotionCommand::RunForward);
			{
				FPlayerMovement TurningPlayer;
				assert(TurningPlayer.Open(Folder, true));
				TurningPlayer.Advance(World, 1.0);
				FPlayerMovementInput Input{};
				Input.bEnabled = true;
				Input.bRun = true;
				TurningPlayer.ApplyRecordedInput(Input, 1.1, false, true);
				constexpr uint32_t TurnToHeading = 0x003D0009u;
				constexpr uint32_t StopBeforeTurn = 0x10000u;
				constexpr uint32_t East = 0x42B40000u;
				TurningPlayer.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x00010001u,
					0, TurnToHeading, StopBeforeTurn, Half, East}), 1.2);
				TurningPlayer.Advance(World, 1.25);
				assert(TurningPlayer.GetSnapshot().Movement.Turn.Command == MotionCommand::TurnRight);
				assert(TurningPlayer.GetSnapshot().Movement.Turn.Rate == 0.75f);

				Input.bRun = false;
				TurningPlayer.ApplyRecordedInput(Input, 1.3, false, true);
				TurningPlayer.Advance(World, 1.35);
				assert(TurningPlayer.GetSnapshot().Movement.Turn.Rate == 0.75f);

				TurningPlayer.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x00020001u,
					0, TurnToHeading, StopBeforeTurn, Half, East}), 1.4);
				TurningPlayer.Advance(World, 1.45);
				assert(TurningPlayer.GetSnapshot().Movement.Turn.Rate == 0.5f);

				constexpr uint32_t MoveToPosition = 0x003D0007u;
				constexpr uint32_t ChargeTowards = 0x210u;
				constexpr uint32_t Fifteen = 0x41700000u;
				constexpr uint32_t TwiceNormalRunRate = 0x40000000u;
				TurningPlayer.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x00030001u,
					0, MoveToPosition, StartCell, Ten, Fifteen, 0, ChargeTowards, Half, 0, Ten, Half, One, 0,
					TwiceNormalRunRate}), 1.5);
				TurningPlayer.Advance(World, 1.55);
				assert(TurningPlayer.GetSnapshot().Movement.Forward.Command == MotionCommand::RunForward);
				assert(TurningPlayer.GetSnapshot().Movement.Forward.Rate == 1.0f);
				TurningPlayer.Advance(World, 1.6);
				assert(TurningPlayer.GetSnapshot().Movement.Forward.Rate == 1.0f);
			}
			{
				FPlayerMovement Approach;
				assert(Approach.Open(Folder, true));
				Approach.Advance(World, 1.0);
				constexpr uint32_t TargetId = 0x80000001u;
				constexpr uint32_t Twelve = 0x41400000u;
				constexpr uint32_t MoveToObject = 0x003D0006u;
				constexpr uint32_t WalkTowardsUsingCylinders = 0x601u;
				Consume({CreateObjectMessageType, TargetId, 0x11,
					PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup, 4, StartCell, Ten, Twelve,
					0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
				Approach.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x00040001u, 0,
					MoveToObject, TargetId, StartCell, Ten, Twelve, 0, WalkTowardsUsingCylinders, One, 0,
					Ten, One, Ten, 0, One}), 1.0);
				assert(Approach.GetSnapshot().Movement.Forward.Command == MotionCommand::WalkForward);
				for (int Step = 1; Step <= 10; ++Step)
				{
					Approach.Advance(World, 1.0 + Step * 0.1);
					if (Approach.GetSnapshot().Position.Origin.Y >= 10.55f)
					{
						break;
					}
				}
				const FPlayerMovementSnapshot Arrived = Approach.GetSnapshot();
				assert(Arrived.Movement.Forward.Command == MotionCommand::Ready);
				assert(Arrived.Position.Origin.Y >= 10.5f && Arrived.Position.Origin.Y < 10.7f);
				Consume({DeleteObjectMessageType, TargetId, 1});

				// Retail stops a mover only when its target's teleport stamp advances; one that just jumps far is
				// still followed (#9637).
				constexpr uint32_t Twenty = 0x41A00000u;
				constexpr uint32_t TwentyEight = 0x41E00000u;
				Consume({CreateObjectMessageType, TargetId, 0x11,
					PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup, 4, StartCell, Ten, Twenty,
					0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
				FPlayerMovement Follower;
				assert(Follower.Open(Folder, true));
				Follower.Advance(World, 1.0);
				Follower.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x00050001u, 0,
					MoveToObject, TargetId, StartCell, Ten, Twenty, 0, WalkTowardsUsingCylinders, One, 0,
					Ten, One, Ten, 0, One}), 1.0);
				Follower.Advance(World, 1.1);
				assert(Follower.GetSnapshot().MoveToTarget == TargetId);
				Follower.Observe(World, Consume({UpdatePositionMessageType, TargetId, 0, StartCell, Ten, TwentyEight,
					0, One, 0, 0, 0, 0x00020001u, 0}), 1.15);
				Follower.Advance(World, 1.2);
				assert(Follower.GetSnapshot().MoveToTarget == TargetId);
				assert(Follower.GetSnapshot().Movement.Forward.Command == MotionCommand::WalkForward);
				Follower.Observe(World, Consume({UpdatePositionMessageType, TargetId, 0, StartCell, Ten, Twenty,
					0, One, 0, 0, 0, 0x00030001u, 1}), 1.25);
				Follower.Advance(World, 1.3);
				assert(!Follower.GetSnapshot().MoveToTarget);
				assert(Follower.GetSnapshot().Movement.Forward.Command == MotionCommand::Ready);
				// Another object under the same id ends the follow too, though its own stamps start over.
				Follower.Observe(World, Consume({UpdateMotionMessageType, PlayerId, 0x00060001u, 0,
					MoveToObject, TargetId, StartCell, Ten, Twenty, 0, WalkTowardsUsingCylinders, One, 0,
					Ten, One, Ten, 0, One}), 1.35);
				Follower.Advance(World, 1.4);
				assert(Follower.GetSnapshot().MoveToTarget == TargetId);
				Follower.Observe(World, Consume({CreateObjectMessageType, TargetId, 0x11,
					PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup, 4, StartCell, Ten, Twenty,
					0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 2, 0, 0, 1, 0x10, 0}), 1.45);
				Follower.Advance(World, 1.5);
				assert(!Follower.GetSnapshot().MoveToTarget);
				Consume({DeleteObjectMessageType, TargetId, 2});
			}
			// An autonomous echo in the input backlog records the previous takeover.
			Consume({UpdateMotionMessageType, PlayerId, 0x00070001u, 0x00010000u, 0x003D0000u, 0});
			CheckRecordedRunHandoff(Folder, World, MotionCommand::WalkForward);
			AcCoreTest::CheckPlayerTeleportWithMissingLandblock(Folder, World);
			AcCoreTest::CheckPlayerTeleportAndObstacleMovement(Folder, World, EndCell, PropSetupId);
		}
		constexpr uint32_t TimingRunAnimation = 0x03000004u;
		AppendWords(Portal[TimingRunAnimation], {TimingRunAnimation, 0, 0, 2, 0, 0});
		Portal[MotionTableId].clear();
		AppendWords(Portal[MotionTableId], {MotionTableId, IdleStyle, 1, IdleStyle, MotionCommand::Ready, 2,
			0x003D0003u, 1, AnimationId, 0, 0, 0x41F00000u,
			0x003D0007u, 0x00010001u, TimingRunAnimation, 0, 1, 0x41F00000u, 0, One, 0,
			1, 0x003D000Du, 0x00020000u, 0, 0, 0xC1000000u, 0});
		constexpr uint32_t SkillTableId = 0x0E000004u;
		Portal[SkillTableId].clear();
		AppendWords(Portal[SkillTableId], {SkillTableId, 0x00010001u, 24, 0, 0,
			0, 0, 0, 0, 0, 1, 100, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0});
		AcCoreTest::AddNativeRemoteLightFixture(Portal, SetupId);
		WriteMovementDat(PortalPath, Portal);
		CheckNativeSmartBoxMovement(Folder, SetupId, StartCell, TimingRunAnimation);
		AcCoreTest::CheckPlayerMovementEnchantments(Folder, SetupId, StartCell, TimingRunAnimation);
		AcCoreTest::CheckNativeRemoteResidency(Folder, SetupId, StartCell, 0x12360001u);
		AcCoreTest::CheckPreparedObjectReadsNothing(Folder, SetupId, StartCell, TimingRunAnimation);
		assert(std::filesystem::remove(PortalPath));
		assert(std::filesystem::remove(CellPath));
	}
}
