#pragma once

#include "DatTestFile.h"

#include "AcCore/AcPhysicsMessages.h"
#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcShadowState.h"

#include <cmath>

namespace AcCoreTest
{
	inline void CheckPlayerMovementEnchantments(const std::filesystem::path& Folder, uint32_t SetupId,
		uint32_t CellId, uint32_t RunAnimation)
	{
		using namespace AcCore;
		constexpr uint32_t PlayerId = 0x50000001u;
		constexpr uint32_t Ten = 0x41200000u;
		constexpr uint32_t One = 0x3F800000u;
		FShadowState World;
		FPlayerMovement Movement;
		assert(!Movement.GetJumpCharge(0));
		assert(Movement.Open(Folder));
		const auto Deliver = [&](std::initializer_list<uint32_t> Words, double Time)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			FInboundMessage Message{};
			assert(World.Consume(Bytes.data(), Bytes.size(), Message, Time) == EInboundDecode::Decoded);
			Movement.Observe(World, Message, Time);
		};
		const auto ApplyVitae = [&](uint32_t Sequence, uint32_t MultiplierBits, double Time)
		{
			constexpr uint32_t VitaeSkillMultiplier = 0x00806010u;
			Deliver({0xF7B0u, PlayerId, Sequence, 0x02C2u, 666, 0, 1, 0, 0, 0, 0x403E0000u,
				PlayerId, 0, 0, 0, 0, VitaeSkillMultiplier, 0, MultiplierBits}, Time);
		};
		Deliver({CreatePlayerMessageType, PlayerId}, 0.8);
		Deliver({CreateObjectMessageType, PlayerId, 0x11, PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
			0x400, CellId, Ten, Ten, 0, One, 0, 0, 0, SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0}, 0.8);
		Movement.Advance(World, 0.8);
		assert(!World.GetQualities() && Movement.GetSnapshot().ObjectId == PlayerId);
		FPlayerMovementInput Jump{};
		Jump.bEnabled = true;
		Jump.bJump = true;
		assert(Movement.ApplyInput(Jump, 0.8) == EPlayerMovementInputResult::None);
		assert(!Movement.GetJumpCharge(0.8));
		Jump.bJump = false;
		Movement.ApplyInput(Jump, 0.8);
		assert(Movement.GetSnapshot().bGrounded);

		Deliver({0xF7B0u, PlayerId, 1, 0x0013u, 0, 1, 0, PlayerId, 0, 0, 0, 0, 0}, 0.8);
		ApplyVitae(2, 0x3F000000u, 0.9); // Half of the synthetic Run skill of 100.

		Movement.Advance(World, 1.0);
		assert(Movement.GetSnapshot().bGrounded);
		Movement.ApplyInput({1, 0, 0, true, false, true, {}}, 1.0);
		Movement.Advance(World, 1.04);
		const FPlayerMovementSnapshot First = Movement.GetSnapshot();
		assert(First.Cursor && First.Cursor->Clip.AnimationId == RunAnimation);
		assert(std::abs(First.Cursor->Clip.FrameRate - 30.0f * CalculateRunRate(50, 0)) < 0.001f);
		assert(First.Position.Origin.Y > 10.0f);

		ApplyVitae(3, 0x3E800000u, 1.04); // A later update leaves a quarter of the base skill.
		Movement.Advance(World, 1.08);
		const FPlayerMovementSnapshot Updated = Movement.GetSnapshot();
		assert(Updated.Cursor && Updated.Cursor->Clip.AnimationId == RunAnimation);
		assert(std::abs(Updated.Cursor->Clip.FrameRate - 30.0f * CalculateRunRate(25, 0)) < 0.001f);

		const auto SetBurden = [&](uint32_t Sequence, uint8_t Stamp, uint32_t Weight, double Time)
		{
			std::vector<uint8_t> Bytes;
			if (Sequence)
			{
				AppendWords(Bytes, {0xF7B0u, PlayerId, Sequence});
			}
			AppendWords(Bytes, {0x02CDu});
			Bytes.push_back(Stamp);
			AppendWords(Bytes, {5u, Weight});
			FInboundMessage Message{};
			assert(World.Consume(Bytes.data(), Bytes.size(), Message, Time) == EInboundDecode::Decoded);
			Movement.Observe(World, Message, Time);
		};
		Jump.bJump = true;
		// The default Strength of 10 gives a capacity of 1,500 in this fixture.
		// An inventory change can send the load update without a player id in the envelope.
		SetBurden(0, 1, 3250, 1.08);
		Movement.Advance(World, 1.10);
		const FPlayerMovementSnapshot Overloaded = Movement.GetSnapshot();
		assert(Overloaded.Cursor && Overloaded.Cursor->Clip.AnimationId == RunAnimation);
		assert(std::abs(Overloaded.Cursor->Clip.FrameRate - 30.0f * CalculateRunRate(25, 3250.0f / 1500.0f)) < 0.001f);
		assert(Movement.ApplyInput(Jump, 1.10) == EPlayerMovementInputResult::JumpBlockedByBurden);
		assert(!Movement.GetJumpCharge(1.60));
		assert(Movement.ApplyInput(Jump, 1.10) == EPlayerMovementInputResult::None);
		Jump.bJump = false;
		assert(Movement.ApplyInput(Jump, 1.10) == EPlayerMovementInputResult::None);
		assert(Movement.GetSnapshot().bGrounded);

		// The server can echo the launch vector after the autonomous player has already begun its jump.
		SetBurden(5, 2, 2250, 1.10);
		Jump.bJump = true;
		assert(Movement.ApplyInput(Jump, 1.10) == EPlayerMovementInputResult::None);
		assert(Movement.GetJumpCharge(1.10) == 0.001f);
		assert(std::abs(*Movement.GetJumpCharge(1.60) - 0.5f) < 0.0001f);
		assert(Movement.GetJumpCharge(2.10) == 1.0f);
		assert(Movement.GetJumpCharge(3.10) == 1.0f);
		Movement.Advance(World, 1.18);
		Jump.bJump = false;
		Movement.ApplyInput(Jump, 1.18);
		assert(!Movement.GetJumpCharge(1.18));
		Movement.Advance(World, 1.23);
		const FPlayerMovementSnapshot Rising = Movement.GetSnapshot();
		assert(!Rising.bGrounded && Rising.Velocity.Z > 1.0f);
		constexpr uint32_t LaunchVerticalSpeed = 0x4027A052u; // sqrt(0.35 * 19.6), in m/s.
		Deliver({VectorUpdateMessageType, PlayerId, 0, 0, LaunchVerticalSpeed, 0, 0, 0, 0x00010001u}, 1.23);
		Movement.Advance(World, 1.28);
		const FPlayerMovementSnapshot AfterEcho = Movement.GetSnapshot();
		assert(!AfterEcho.bGrounded && AfterEcho.Velocity.Z < Rising.Velocity.Z - 0.4f);

		// Retail takes a jump press in the air and refuses it on release, saying so.
		Jump.bJump = true;
		assert(Movement.ApplyInput(Jump, 1.28) == EPlayerMovementInputResult::None);
		Jump.bJump = false;
		assert(Movement.ApplyInput(Jump, 1.28) == EPlayerMovementInputResult::JumpBlockedInAir);

		// Losing input ends the charge without publishing a lingering held bar.
		Jump.bJump = true;
		Movement.ApplyInput(Jump, 1.28);
		assert(Movement.GetJumpCharge(1.28));
		Jump.bEnabled = false;
		Movement.ApplyInput(Jump, 1.29);
		assert(!Movement.GetJumpCharge(1.29));
		Movement.Reset();
		assert(!Movement.GetJumpCharge(1.29));
	}
}
