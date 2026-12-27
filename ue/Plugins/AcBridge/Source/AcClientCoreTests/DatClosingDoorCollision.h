#pragma once

#include "DatTestFile.h"

#include "AcCore/AcPhysicsMessages.h"
#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcShadowState.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <tuple>

namespace AcCoreTest
{
	enum class EDoorClose
	{
		ServerState, // ACE: a SetState message makes the door solid.
		AnimationHook, // GDLE: the close animation's Ethereal hook does, through the remote scene's collision update.
	};

	// #9103: a door that turns solid with the player standing in it stays passable until the player has left it,
	// as retail's set_ethereal keeps it ethereal while anything overlaps it, and blocks once the way is clear. A door
	// that closes with nobody in it blocks at once.
	inline void CheckClosingDoorCollision(const std::filesystem::path& Folder, uint32_t SetupId, uint32_t Cell,
		uint32_t PropSetupId)
	{
		using namespace AcCore;
		constexpr uint32_t PlayerId = 0x50000001u;
		constexpr uint32_t DoorId = 0x7A9B4017u;
		constexpr uint32_t OpenState = 0x404u; // Ethereal | Gravity
		constexpr uint32_t ClosedState = 0x400u;
		constexpr uint32_t Ten = 0x41200000u;
		constexpr uint32_t Twenty = 0x41A00000u;
		constexpr uint32_t TwentyAndQuarter = 0x41A20000u;
		constexpr uint32_t TwentyFour = 0x41C00000u;
		constexpr uint32_t Quarter = 0x3E800000u;
		constexpr uint32_t One = 0x3F800000u;
		// The door is a half-metre cylinder and the player a quarter-metre sphere: they touch 0.75 m apart.
		constexpr float Contact = 0.75f;

		const auto Run = [&](EDoorClose Close, uint32_t DoorY, float DoorOrigin, int8_t Escape, bool bBeforeFirstAdvance)
		{
			FShadowState World;
			FPlayerMovement Movement;
			double Time = 1.0;
			const auto Deliver = [&](std::initializer_list<uint32_t> Words)
			{
				std::vector<uint8_t> Bytes;
				AppendWords(Bytes, Words);
				FInboundMessage Message{};
				assert(World.Consume(Bytes.data(), Bytes.size(), Message, Time) == EInboundDecode::Decoded);
				Movement.Observe(World, Message, Time);
			};
			const auto Create = [&](uint32_t Id, uint32_t State, uint32_t Y, uint32_t Setup)
			{
				Deliver({CreateObjectMessageType, Id, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
					State, Cell, Ten, Y, Quarter, One, 0, 0, 0, Setup, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
			};
			const auto Walk = [&](int8_t Forward, double Seconds)
			{
				Movement.ApplyInput({Forward, 0, 0, false, false, true, {}}, Time);
				for (const double End = Time + Seconds; Time < End;)
				{
					Time += 0.1;
					Movement.Advance(World, Time);
				}
				Movement.ApplyInput({}, Time);
				Movement.Advance(World, Time);
				return Movement.GetSnapshot().Position.Origin.Y;
			};
			{
				std::vector<uint8_t> Bytes;
				AppendWords(Bytes, {CreatePlayerMessageType, PlayerId});
				FInboundMessage Message{};
				assert(World.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
			}
			Create(PlayerId, ClosedState, Twenty, SetupId);
			assert(Movement.Open(Folder));
			Create(DoorId, OpenState, DoorY, PropSetupId);
			if (!bBeforeFirstAdvance)
			{
				Movement.Advance(World, Time);
				assert(Movement.GetSnapshot().bGrounded);
			}

			const FCreateObject& Door = World.GetObjects().at(DoorId).Description;
			if (Close == EDoorClose::ServerState)
			{
				const uint32_t Stamps = Door.Physics.Timestamps[8] |
					(static_cast<uint32_t>(static_cast<uint16_t>(Door.Physics.Timestamps[2] + 1)) << 16);
				Deliver({SetStateMessageType, DoorId, ClosedState, Stamps});
				assert(World.GetObjects().at(DoorId).Description.Physics.State == ClosedState);
			}
			else
			{
				// The remote scene's collision update with the hook's state over the server's (still open) one.
				FCreateObject Hooked = Door;
				Hooked.Physics.State = ClosedState;
				Movement.UpdateCollisionObject(DoorId, &Hooked);
			}
			if (bBeforeFirstAdvance)
			{
				// The first placement populates and flushes the collision rows before the player has moved once.
				Movement.Advance(World, Time);
				assert(Movement.GetSnapshot().bGrounded);
			}
			const float Out = Walk(Escape, 3.0);
			const float Back = Walk(static_cast<int8_t>(-Escape), 3.0);
			return std::make_tuple(Out, Back, DoorOrigin);
		};

		const auto Check = [&](EDoorClose Close, int8_t Escape, bool bBeforeFirstAdvance = false)
		{
			const auto [Out, Back, DoorOrigin] = Run(Close, TwentyAndQuarter, 20.25f, Escape, bBeforeFirstAdvance);
			const float Clear = DoorOrigin + Escape * Contact;
			const bool bEscaped = Escape > 0 ? Out > Clear : Out < Clear;
			const bool bBlocked = Escape > 0 ? Back > Clear - 0.05f : Back < Clear + 0.05f;
			if (!bEscaped || !bBlocked)
			{
				std::fprintf(stderr, "Door closed on the player (%s, escape %d): left to Y=%f, came back to Y=%f; the door "
					"is at Y=%f%s\n", Close == EDoorClose::ServerState ? "SetState" : "hook", Escape, Out, Back, DoorOrigin,
					bBeforeFirstAdvance ? " (closed before the first update)" : "");
			}
			assert(bEscaped && bBlocked);
		};
		Check(EDoorClose::ServerState, 1);
		Check(EDoorClose::ServerState, -1);
		Check(EDoorClose::AnimationHook, 1);
		Check(EDoorClose::AnimationHook, -1);
		Check(EDoorClose::ServerState, 1, true);
		Check(EDoorClose::AnimationHook, -1, true);

		// Nobody stands in a door that closes 4 m ahead: it blocks at once.
		for (const EDoorClose Close : {EDoorClose::ServerState, EDoorClose::AnimationHook})
		{
			const auto [Ahead, Back, DoorOrigin] = Run(Close, TwentyFour, 24.0f, 1, false);
			(void)Back;
			if (!(Ahead > DoorOrigin - Contact - 0.25f && Ahead < DoorOrigin - Contact + 0.05f))
			{
				std::fprintf(stderr, "An empty door that closed did not stop the player, who reached Y=%f\n", Ahead);
			}
			assert(Ahead > DoorOrigin - Contact - 0.25f && Ahead < DoorOrigin - Contact + 0.05f);
		}
	}

	// #9861: an ethereal player (e.g. @cloak on) passes closed doors and creatures, stays blocked by Static objects,
	// keeps Ethereal across a portal and relog, and clearing Ethereal while inside a door or creature holds Ethereal
	// until the player walks clear (matching retail's set_ethereal / #9103).
	inline void CheckEtherealPlayerCollision(const std::filesystem::path& Folder, uint32_t SetupId, uint32_t Cell,
		uint32_t PropSetupId)
	{
		using namespace AcCore;
		constexpr uint32_t PlayerId = 0x50000001u;
		constexpr uint32_t ObstacleId = 0x7A9B4021u;
		constexpr uint32_t NormalState = 0x00400408u; // EdgeSlide | Gravity | ReportCollisions
		constexpr uint32_t CloakState = 0x00500424u;  // EdgeSlide | Cloaked | Gravity | NoDraw | Ethereal
		constexpr uint32_t StaticState = 0x00000401u; // Gravity | Static
		constexpr uint32_t SolidState = 0x00000400u;  // Gravity
		constexpr uint32_t Ten = 0x41200000u;         // 10.0f
		constexpr uint32_t Twenty = 0x41A00000u;      // 20.0f
		constexpr uint32_t TwentyFour = 0x41C00000u;  // 24.0f
		constexpr uint32_t Quarter = 0x3E800000u;     // 0.25f
		constexpr uint32_t One = 0x3F800000u;         // 1.0f
		constexpr float DoorY = 24.0f;
		constexpr float Contact = 0.75f;

		const auto SetupWorld = [&](FShadowState& World, FPlayerMovement& Movement, double& Time,
			uint32_t PlayerInitialState, uint32_t ObstacleState, uint32_t ObstacleItemType, uint32_t ObstacleY)
		{
			const auto Deliver = [&](std::initializer_list<uint32_t> Words)
			{
				std::vector<uint8_t> Bytes;
				AppendWords(Bytes, Words);
				FInboundMessage Message{};
				assert(World.Consume(Bytes.data(), Bytes.size(), Message, Time) == EInboundDecode::Decoded);
				Movement.Observe(World, Message, Time);
			};
			{
				std::vector<uint8_t> Bytes;
				AppendWords(Bytes, {CreatePlayerMessageType, PlayerId});
				FInboundMessage Message{};
				assert(World.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
			}
			Deliver({CreateObjectMessageType, PlayerId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
				PlayerInitialState, Cell, Ten, Twenty, Quarter, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
			assert(Movement.Open(Folder));
			Deliver({CreateObjectMessageType, ObstacleId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
				ObstacleState, Cell, Ten, ObstacleY, Quarter, One, 0, 0, 0, PropSetupId, 0, 0, 0, 0, 1, 0, 0, 1, ObstacleItemType, 0});
			Movement.Advance(World, Time);
			assert(Movement.GetSnapshot().bGrounded);
		};
		const auto SendPlayerState = [&](FShadowState& World, FPlayerMovement& Movement, double Time, uint32_t State)
		{
			const FCreateObject& Player = World.GetObjects().at(PlayerId).Description;
			const uint32_t Stamps = Player.Physics.Timestamps[8] |
				(static_cast<uint32_t>(static_cast<uint16_t>(Player.Physics.Timestamps[2] + 1)) << 16);
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, {SetStateMessageType, PlayerId, State, Stamps});
			FInboundMessage Message{};
			assert(World.Consume(Bytes.data(), Bytes.size(), Message, Time) == EInboundDecode::Decoded);
			Movement.Observe(World, Message, Time);
		};
		const auto Walk = [](FShadowState& World, FPlayerMovement& Movement, double& Time, int8_t Forward, double Seconds)
		{
			Movement.ApplyInput({Forward, 0, 0, false, false, true, {}}, Time);
			for (const double End = Time + Seconds; Time < End;)
			{
				Time += 0.1;
				Movement.Advance(World, Time);
			}
			Movement.ApplyInput({}, Time);
			Movement.Advance(World, Time);
			return Movement.GetSnapshot().Position.Origin.Y;
		};

		// 1. Closed door (non-Static) and creature: normal player blocked, cloaked player passes, @cloak off inside
		//    holds Ethereal until clear and then blocks again on return.
		for (const uint32_t ItemType : {0x0u, 0x10u})
		{
			FShadowState World;
			FPlayerMovement Movement;
			double Time = 1.0;
			SetupWorld(World, Movement, Time, NormalState, SolidState, ItemType, TwentyFour);

			const float Stopped = Walk(World, Movement, Time, 1, 3.0);
			assert(Stopped > DoorY - Contact - 0.25f && Stopped < DoorY - Contact + 0.05f);

			// @cloak on: pass straight through the closed door / creature.
			SendPlayerState(World, Movement, Time, CloakState);
			assert((Movement.GetSnapshot().PhysicsState & ObjectPhysics::Ethereal) != 0);
			const float Passed = Walk(World, Movement, Time, 1, 3.0);
			assert(Passed > DoorY + Contact + 1.0f);

			// @cloak off while clear: Ethereal clears immediately and the obstacle blocks walking back.
			SendPlayerState(World, Movement, Time, NormalState);
			assert((Movement.GetSnapshot().PhysicsState & ObjectPhysics::Ethereal) == 0);
			const float BlockedBack = Walk(World, Movement, Time, -1, 3.0);
			assert(BlockedBack > DoorY + Contact - 0.05f);

			// Cloak back on, step into the middle of the obstacle, then @cloak off inside it.
			SendPlayerState(World, Movement, Time, CloakState);
			for (int Step = 0; Step < 40 && Movement.GetSnapshot().Position.Origin.Y > DoorY + 0.15f; ++Step)
			{
				Walk(World, Movement, Time, -1, 0.1);
			}
			assert(std::abs(Movement.GetSnapshot().Position.Origin.Y - DoorY) < 0.4f);

			SendPlayerState(World, Movement, Time, NormalState);
			assert((Movement.GetSnapshot().PhysicsState & ObjectPhysics::Ethereal) != 0);
			std::vector<uint32_t> Held;
			Movement.CopyHeldEthereal(Held);
			assert(std::find(Held.begin(), Held.end(), PlayerId) != Held.end());

			// Walking out is not trapped; once clear, Ethereal clears and walking back is blocked again.
			const float Escaped = Walk(World, Movement, Time, -1, 3.0);
			assert(Escaped < DoorY - Contact - 0.5f);
			assert((Movement.GetSnapshot().PhysicsState & ObjectPhysics::Ethereal) == 0);
			Movement.CopyHeldEthereal(Held);
			assert(std::find(Held.begin(), Held.end(), PlayerId) == Held.end());
			const float Reblocked = Walk(World, Movement, Time, 1, 3.0);
			assert(Reblocked < DoorY - Contact + 0.05f);
		}

		// 2. Static object still blocks a cloaked player.
		{
			FShadowState World;
			FPlayerMovement Movement;
			double Time = 1.0;
			SetupWorld(World, Movement, Time, CloakState, StaticState, 0x0u, TwentyFour);
			assert((Movement.GetSnapshot().PhysicsState & ObjectPhysics::Ethereal) != 0);
			const float Stopped = Walk(World, Movement, Time, 1, 3.0);
			assert(Stopped > DoorY - Contact - 0.25f && Stopped < DoorY - Contact + 0.05f);
		}

		// 3. Relogging while cloaked (CreateObject with Ethereal) and portaling while cloaked both keep passing doors.
		{
			FShadowState World;
			FPlayerMovement Movement;
			double Time = 1.0;
			SetupWorld(World, Movement, Time, CloakState, SolidState, 0x0u, TwentyFour);

			// Simulate ACE's portal sequence: Hidden+IgnoreCollisions while keeping Ethereal, teleport+arrival,
			// then clear Hidden back to CloakState.
			constexpr uint32_t PortalCloakState = CloakState | PhysicsStateFlags::Hidden | 0x10u;
			SendPlayerState(World, Movement, Time, PortalCloakState);
			const FCreateObject& Player = World.GetObjects().at(PlayerId).Description;
			const uint16_t NextTeleport = static_cast<uint16_t>(Player.Physics.Timestamps[4] + 1);
			const uint16_t NextPosition = static_cast<uint16_t>(Player.Physics.Timestamps[0] + 1);
			const uint16_t Instance = Player.Physics.Timestamps[8];
			{
				std::vector<uint8_t> Bytes;
				AppendWords(Bytes, {PlayerTeleportMessageType, NextTeleport});
				FInboundMessage Message{};
				assert(World.Consume(Bytes.data(), Bytes.size(), Message, Time) == EInboundDecode::Decoded);
				Movement.Observe(World, Message, Time);
			}
			{
				std::vector<uint8_t> Bytes;
				const uint32_t Stamps0 = Instance | (static_cast<uint32_t>(NextPosition) << 16);
				const uint32_t Stamps1 = static_cast<uint32_t>(NextTeleport);
				AppendWords(Bytes, {UpdatePositionMessageType, PlayerId, 0, Cell, Ten, Twenty, Quarter,
					One, 0, 0, 0, Stamps0, Stamps1});
				FInboundMessage Message{};
				assert(World.Consume(Bytes.data(), Bytes.size(), Message, Time) == EInboundDecode::Decoded);
				Movement.Observe(World, Message, Time);
			}
			SendPlayerState(World, Movement, Time, CloakState);
			Movement.Advance(World, Time);
			assert((Movement.GetSnapshot().PhysicsState & ObjectPhysics::Ethereal) != 0);
			const float PassedAfterPortal = Walk(World, Movement, Time, 1, 6.0);
			if (!(PassedAfterPortal > DoorY + Contact + 1.0f))
			{
				std::fprintf(stderr, "Cloaked player did not pass closed door after portal: Y=%f (door=%f)\n",
					PassedAfterPortal, DoorY);
			}
			assert(PassedAfterPortal > DoorY + Contact + 1.0f);
		}
	}
}
