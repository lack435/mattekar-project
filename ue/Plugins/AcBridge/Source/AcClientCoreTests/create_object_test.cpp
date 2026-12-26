// CreateObject fixtures built from re/wire/create-object.md.
#include "AcCore/AcCreateObject.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <limits>
#include <string>
#include <vector>

using AcCore::DecodeCreateObject;
using AcCore::FCreateObject;

static void PutU16(std::vector<uint8_t>& Bytes, uint16_t Value)
{
	Bytes.push_back(static_cast<uint8_t>(Value));
	Bytes.push_back(static_cast<uint8_t>(Value >> 8));
}

static void PutU32(std::vector<uint8_t>& Bytes, uint32_t Value)
{
	for (unsigned Shift = 0; Shift < 32; Shift += 8)
	{
		Bytes.push_back(static_cast<uint8_t>(Value >> Shift));
	}
}

static void PutF32(std::vector<uint8_t>& Bytes, float Value)
{
	uint32_t Raw = 0;
	memcpy(&Raw, &Value, sizeof(Raw));
	PutU32(Bytes, Raw);
}

static void PutF64(std::vector<uint8_t>& Bytes, double Value)
{
	uint64_t Raw = 0;
	memcpy(&Raw, &Value, sizeof(Raw));
	PutU32(Bytes, static_cast<uint32_t>(Raw));
	PutU32(Bytes, static_cast<uint32_t>(Raw >> 32));
}

static void PadToFour(std::vector<uint8_t>& Bytes)
{
	while (Bytes.size() % 4u != 0)
	{
		Bytes.push_back(0xA5);
	}
}

static void PutName(std::vector<uint8_t>& Bytes, const std::string& Name, bool bExtended = false)
{
	if (bExtended)
	{
		PutU16(Bytes, 0xFFFFu);
		PutU32(Bytes, static_cast<uint32_t>(Name.size()));
	}
	else
	{
		PutU16(Bytes, static_cast<uint16_t>(Name.size()));
	}
	Bytes.insert(Bytes.end(), Name.begin(), Name.end());
	PadToFour(Bytes);
}

static std::vector<uint8_t> MakeHeader(uint8_t Palettes = 0, uint8_t Textures = 0, uint8_t Parts = 0)
{
	std::vector<uint8_t> Bytes;
	PutU32(Bytes, 0xF745);
	PutU32(Bytes, 0x80001234u);
	Bytes.insert(Bytes.end(), {0x11, Palettes, Textures, Parts});
	return Bytes;
}

static void PutPhysicsTail(std::vector<uint8_t>& Bytes)
{
	for (uint16_t Index = 0; Index < 9; ++Index)
	{
		PutU16(Bytes, static_cast<uint16_t>(301 + Index));
	}
	PadToFour(Bytes);
}

static void PutEmptyPhysics(std::vector<uint8_t>& Bytes, uint32_t Flags = 0)
{
	PutU32(Bytes, Flags);
	PutU32(Bytes, 0x123456u);
	PutPhysicsTail(Bytes);
}

static void PutWeenieHeader(std::vector<uint8_t>& Bytes, uint32_t Mask = 0, const std::string& Name = {},
	bool bExtended = false)
{
	PutU32(Bytes, Mask);
	PutName(Bytes, Name, bExtended);
	PutU16(Bytes, 0x321);
	PutU16(Bytes, 0x345);
	PutU32(Bytes, 0x89u);
	PutU32(Bytes, 0u);
}

static std::vector<uint8_t> MakeMinimal()
{
	std::vector<uint8_t> Bytes = MakeHeader();
	PutEmptyPhysics(Bytes);
	PutWeenieHeader(Bytes);
	return Bytes;
}

static std::vector<uint8_t> MakeMovement()
{
	return {
		0x00, 0x03, 0x3E, 0x00, // interpreted, sticky, standing long jump, style
		0x00, 0x00, 0x00, 0x00, // no optional interpreted fields
		0x73, 0x01, 0x00, 0x80, // sticky target id
	};
}

static std::vector<uint8_t> MakeFull()
{
	std::vector<uint8_t> Bytes = MakeHeader(1, 1, 1);
	PutU16(Bytes, 0x7FFF);
	PutU16(Bytes, 0xC001); // long known-type ID, bit 14 ignored
	PutU16(Bytes, 0x2345);
	Bytes.insert(Bytes.end(), {3, 5});
	Bytes.push_back(201);
	PutU16(Bytes, 0x123);
	PutU16(Bytes, 0x8002);
	PutU16(Bytes, 0x3456);
	Bytes.push_back(202);
	PutU16(Bytes, 0x4321);
	assert(Bytes.size() % 4u == 2);
	PadToFour(Bytes);

	PutU32(Bytes, 0x0007FBFFu); // every defined bit, including both movement and frame
	PutU32(Bytes, 0xABCDEF01u);
	std::vector<uint8_t> Movement = MakeMovement();
	Movement.push_back(0xD3); // trailing movement byte before the unaligned autonomous word
	PutU32(Bytes, static_cast<uint32_t>(Movement.size()));
	Bytes.insert(Bytes.end(), Movement.begin(), Movement.end());
	PutU32(Bytes, 0x87654321u); // autonomous movement is an unaligned full word
	PutU32(Bytes, 0xA9B40021u);
	for (const float Value : {12.25f, -24.5f, 30.5f, 0.5f, -0.5f, 0.5f, -0.5f})
	{
		PutF32(Bytes, Value);
	}
	PutU32(Bytes, 0x09000002u);
	PutU32(Bytes, 0x20000003u);
	PutU32(Bytes, 0x34000004u);
	PutU32(Bytes, 0x02000005u);
	PutU32(Bytes, 0x80000101u);
	PutU32(Bytes, 23);
	PutU32(Bytes, 2);
	PutU32(Bytes, 0x80000200u);
	PutU32(Bytes, 13);
	PutU32(Bytes, 0x80000300u);
	PutU32(Bytes, 22);
	for (const float Value : {1.25f, 0.75f, 0.125f, 0.25f, 1.f, 2.f, 3.f, 4.f, 5.f, 6.f, 7.f, 8.f, 9.f})
	{
		PutF32(Bytes, Value);
	}
	PutU32(Bytes, 18);
	PutF32(Bytes, 2.5f);
	PutPhysicsTail(Bytes);

	PutU32(Bytes, 0xFFFFFFFFu);
	PutName(Bytes, std::string("Lantern\0", 8));
	PutU16(Bytes, 0xC012); // class IDs keep bit 14
	PutU16(Bytes, 0x3456);
	PutU16(Bytes, 0x789A);
	PutU32(Bytes, 0x88u);
	PutU32(Bytes, 0x04000001u);
	assert(Bytes.size() % 4u == 2);
	PadToFour(Bytes);
	PutU32(Bytes, 0x8000000Fu); // unknown secondary bit carries nothing
	PutName(Bytes, std::string("Lan\0terns", 9), true);
	Bytes.insert(Bytes.end(), {0xFF, 0x80});
	PutU16(Bytes, 0xB001);
	PutU32(Bytes, 201); // value
	PutU32(Bytes, 202); // useability
	PutF32(Bytes, 3.5f);
	PutU32(Bytes, 203); // target type
	PutU32(Bytes, 204); // effects
	Bytes.push_back(220); // combat use
	for (const uint16_t Value : std::array<uint16_t, 4>{61001, 61002, 61003, 61004})
	{
		PutU16(Bytes, Value);
	}
	for (const uint32_t Value : {205, 206, 207, 208, 209})
	{
		PutU32(Bytes, Value);
	}
	Bytes.insert(Bytes.end(), {225, 226});
	PutU16(Bytes, 61005);
	PutF32(Bytes, 3.25f);
	PutU16(Bytes, 61006);
	PutU16(Bytes, 61007);
	PutU32(Bytes, 210); // house owner
	PutU32(Bytes, 0x10000002u);
	PutU32(Bytes, 3);
	PutU32(Bytes, 0x80001200u);
	PutU32(Bytes, 0x01000002u);
	PutU32(Bytes, 24); // same bucket (1) as 1 at selector 1
	PutU32(Bytes, 11);
	PutU32(Bytes, 1);
	PutU32(Bytes, 12);
	PutU32(Bytes, 211); // hook item types
	PutU32(Bytes, 212); // monarch id
	PutU16(Bytes, 61008); // hook type
	PutU16(Bytes, 0x8003);
	PutU16(Bytes, 0x0987);
	PutU16(Bytes, 0x6001);
	PutU32(Bytes, 213); // material type
	PutU32(Bytes, 214); // cooldown id
	assert(Bytes.size() % 4u != 0);
	PutF64(Bytes, 9.125);
	PutU32(Bytes, 215); // pet owner
	PadToFour(Bytes);
	return Bytes;
}

static void TestMinimal()
{
	const std::vector<uint8_t> Bytes = MakeMinimal();
	assert(Bytes.size() == 60);
	FCreateObject Message;
	assert(DecodeCreateObject(Bytes.data(), Bytes.size(), Message));
	assert(Message.ObjectId == 0x80001234u);
	assert(Message.Appearance.PaletteId == 0 && Message.Appearance.Subpalettes.empty() &&
		Message.Appearance.TextureChanges.empty() && Message.Appearance.AnimationPartChanges.empty());
	const AcCore::FPhysicsDesc& Physics = Message.Physics;
	assert(Physics.Flags == 0 && Physics.State == 0x123456u);
	assert(Physics.AnimationFrameId == 0 && Physics.Movement.empty() && !Physics.DecodedMovement &&
		Physics.Children.empty());
	assert(Physics.Position.CellId == 0 && Physics.Position.Origin.X == 0 && Physics.Position.Rotation.W == 1);
	assert(Physics.Scale == 1.0f && Physics.Friction == 0.95f && Physics.Elasticity == 0.05f &&
		Physics.Translucency == 0.0f && Physics.Timestamps[8] == 309);
	const AcCore::FPublicWeenieDesc& Weenie = Message.Weenie;
	assert(Weenie.WirePrimaryMask == 0 && Weenie.WireSecondaryMask == 0 && Weenie.DescriptionFlags == 0);
	assert(Weenie.Name.Text.empty() && !Weenie.Name.bWireHadTrailingNull);
	assert(Weenie.WeenieClassId == 0x321 && Weenie.IconId == 0x06000345u && Weenie.ItemType == 0x89);
}

static void TestFull()
{
	const std::vector<uint8_t> Bytes = MakeFull();
	FCreateObject Message;
	assert(DecodeCreateObject(Bytes.data(), Bytes.size(), Message));
	assert(Message.ObjectId == 0x80001234u);
	const AcCore::FObjDesc& Appearance = Message.Appearance;
	assert(Appearance.PaletteId == 0x04007FFFu);
	assert(Appearance.Subpalettes.size() == 1 && Appearance.Subpalettes[0].PaletteId == 0x04012345u &&
		Appearance.Subpalettes[0].Offset == 24 && Appearance.Subpalettes[0].ColorCount == 40);
	assert(Appearance.TextureChanges.size() == 1 && Appearance.TextureChanges[0].PartIndex == 201 &&
		Appearance.TextureChanges[0].OldTextureId == 0x05000123u &&
		Appearance.TextureChanges[0].NewTextureId == 0x05023456u);
	assert(Appearance.AnimationPartChanges.size() == 1 && Appearance.AnimationPartChanges[0].PartIndex == 202 &&
		Appearance.AnimationPartChanges[0].PartId == 0x01004321u);
	const AcCore::FPhysicsDesc& Physics = Message.Physics;
	assert(Physics.Flags == 0x0007FBFFu && Physics.State == 0xABCDEF01u);
	std::vector<uint8_t> Movement = MakeMovement();
	Movement.push_back(0xD3);
	assert(Physics.Movement == Movement);
	assert(Physics.DecodedMovement && Physics.DecodedMovement->StyleIndex == 0x3E);
	const auto& Motion = std::get<AcCore::FInterpretedMotionState>(Physics.DecodedMovement->Motion);
	assert(Motion.StickyTargetId == 0x80000173u && Motion.bStandingLongJump);
	assert(Physics.AutonomousMovement == 0x87654321u && Physics.AnimationFrameId == 0);
	assert(Physics.Position.CellId == 0xA9B40021u);
	assert(Physics.Position.Origin.X == 12.25f && Physics.Position.Origin.Y == -24.5f &&
		Physics.Position.Origin.Z == 30.5f);
	assert(Physics.Position.Rotation.W == 0.5f && Physics.Position.Rotation.X == -0.5f &&
		Physics.Position.Rotation.Y == 0.5f && Physics.Position.Rotation.Z == -0.5f);
	assert(Physics.MotionTableId == 0x09000002u && Physics.SoundTableId == 0x20000003u &&
		Physics.PhysicsScriptTableId == 0x34000004u && Physics.SetupId == 0x02000005u);
	assert(Physics.Parent.ObjectId == 0x80000101u && Physics.Parent.LocationId == 23);
	assert(Physics.Children.size() == 2 && Physics.Children[0].ObjectId == 0x80000200u &&
		Physics.Children[0].LocationId == 13 && Physics.Children[1].ObjectId == 0x80000300u &&
		Physics.Children[1].LocationId == 22);
	assert(Physics.Scale == 1.25f && Physics.Friction == 0.75f && Physics.Elasticity == 0.125f &&
		Physics.Translucency == 0.25f);
	assert(Physics.Velocity.X == 1 && Physics.Velocity.Y == 2 && Physics.Velocity.Z == 3);
	assert(Physics.Acceleration.X == 4 && Physics.Acceleration.Y == 5 && Physics.Acceleration.Z == 6);
	assert(Physics.Omega.X == 7 && Physics.Omega.Y == 8 && Physics.Omega.Z == 9);
	assert(Physics.DefaultScript == 18 && Physics.DefaultScriptIntensity == 2.5f);
	assert((Physics.Timestamps == std::array<uint16_t, 9>{301, 302, 303, 304, 305, 306, 307, 308, 309}));

	const AcCore::FPublicWeenieDesc& Weenie = Message.Weenie;
	assert(Weenie.WirePrimaryMask == 0xFFFFFFFFu && Weenie.WireSecondaryMask == 0x8000000Fu &&
		Weenie.DescriptionFlags == 0x04000001u);
	assert(Weenie.Name.Text == "Lantern" && Weenie.Name.bWireHadTrailingNull);
	assert(Weenie.WeenieClassId == 0x40123456u && Weenie.IconId == 0x0600789Au && Weenie.ItemType == 0x88);
	assert(Weenie.PluralName.Text == std::string("Lan\0terns", 9) && !Weenie.PluralName.bWireHadTrailingNull);
	assert(Weenie.ItemCapacity == -1 && Weenie.ContainerCapacity == -128 && Weenie.AmmoType == 0xB001);
	assert(Weenie.Value == 201 && Weenie.Useability == 202 && Weenie.UseRadius == 3.5f &&
		Weenie.TargetType == 203 && Weenie.Effects == 204 && Weenie.CombatUse == 220);
	assert(Weenie.Structure == 61001 && Weenie.MaxStructure == 61002 &&
		Weenie.StackSize == 61003 && Weenie.MaxStackSize == 61004);
	assert(Weenie.ContainerId == 205 && Weenie.WielderId == 206 && Weenie.ValidLocations == 207 &&
		Weenie.Location == 208 && Weenie.Priority == 209);
	assert(Weenie.RadarBlipColor == 225 && Weenie.RadarBehavior == 226 && Weenie.PhysicsScript == 61005 &&
		Weenie.Workmanship == 3.25f && Weenie.Burden == 61006 && Weenie.SpellId == 61007);
	assert(Weenie.HouseOwnerId == 210 && Weenie.HookItemTypes == 211 && Weenie.MonarchId == 212 &&
		Weenie.HookType == 61008);
	assert(Weenie.IconOverlayId == 0x06030987u && Weenie.IconUnderlayId == 0x06006001u &&
		Weenie.MaterialType == 213 && Weenie.CooldownId == 214 && Weenie.CooldownDuration == 9.125 &&
		Weenie.PetOwnerId == 215);
	assert(Weenie.Restrictions);
	const AcCore::FRestrictionDatabase& Restrictions = *Weenie.Restrictions;
	assert(Restrictions.WireHeader == 0x10000002u && Restrictions.WireBucketSelector == 1 &&
		Restrictions.Bitmask == 3 && Restrictions.MonarchId == 0x80001200u);
	assert(Restrictions.WireEntries.size() == 2 && Restrictions.Entries.size() == 2);
	assert(Restrictions.Entries[0].ObjectId == 24 && Restrictions.Entries[0].Value == 11 &&
		Restrictions.Entries[1].ObjectId == 1 && Restrictions.Entries[1].Value == 12);
}

static void AssertReset(const FCreateObject& Message)
{
	assert(Message.ObjectId == 0 && Message.Appearance.PaletteId == 0 &&
		Message.Appearance.Subpalettes.empty() && Message.Appearance.WireTextureChanges.empty());
	assert(Message.Physics.State == 0 && Message.Physics.Flags == 0 && Message.Physics.Movement.empty() &&
		!Message.Physics.DecodedMovement &&
		Message.Physics.Children.empty() && Message.Physics.Timestamps[8] == 0);
	assert(Message.Weenie.Name.Text.empty() && Message.Weenie.WirePrimaryMask == 0 &&
		!Message.Weenie.Restrictions && Message.Weenie.PetOwnerId == 0);
}

static void TestTruncationAndTrailingBytes()
{
	for (const std::vector<uint8_t>& Bytes : {MakeMinimal(), MakeFull()})
	{
		FCreateObject Message;
		for (size_t Length = 0; Length < Bytes.size(); ++Length)
		{
			assert(DecodeCreateObject(Bytes.data(), Bytes.size(), Message));
			assert(!DecodeCreateObject(Bytes.data(), Length, Message));
			AssertReset(Message);
		}
		// Decoding works from an unaligned caller address and leaves padding and trailing bytes intact.
		std::vector<uint8_t> WithTrailing{0xCF};
		WithTrailing.insert(WithTrailing.end(), Bytes.begin(), Bytes.end());
		WithTrailing.insert(WithTrailing.end(), {0x10, 0x20, 0x30});
		const std::vector<uint8_t> Original = WithTrailing;
		assert(DecodeCreateObject(WithTrailing.data() + 1, WithTrailing.size() - 1, Message));
		assert(Message.ObjectId == 0x80001234u && Message.Physics.Timestamps[8] == 309);
		assert(WithTrailing == Original);
		WithTrailing[1] = 0x48; // wrong opcode
		assert(!DecodeCreateObject(WithTrailing.data() + 1, WithTrailing.size() - 1, Message));
		AssertReset(Message);
		WithTrailing[1] = 0x45;
		WithTrailing[9] = 0x12; // bad ObjDesc marker
		assert(!DecodeCreateObject(WithTrailing.data() + 1, WithTrailing.size() - 1, Message));
		AssertReset(Message);
		assert(!DecodeCreateObject(nullptr, Bytes.size(), Message));
	}
}

static void TestMovementAndFrameVariants()
{
	FCreateObject Message;
	const std::vector<uint8_t> Movement = MakeMovement();
	for (uint32_t Count = 0; Count <= Movement.size(); ++Count)
	{
		std::vector<uint8_t> Bytes = MakeHeader();
		PutU32(Bytes, 0x80038400u); // both movement bits, position and two unknown bits
		PutU32(Bytes, 0x11);
		PutU32(Bytes, Count);
		if (Count > 0)
		{
			Bytes.insert(Bytes.end(), Movement.begin(), Movement.begin() + Count);
			PutU32(Bytes, 0x01020304u);
		}
		PutU32(Bytes, 0xA9B40021u);
		for (int Index = 0; Index < 7; ++Index)
		{
			PutF32(Bytes, 0.0f); // invalid zero quaternion is retained
		}
		PutPhysicsTail(Bytes);
		PutWeenieHeader(Bytes, 0, std::string(1, '\0'));
		if (Count != 0 && Count < Movement.size())
		{
			// The autonomous word and the complete description follow the truncated block.
			assert(!DecodeCreateObject(Bytes.data(), Bytes.size(), Message));
			AssertReset(Message);
			continue;
		}
		assert(DecodeCreateObject(Bytes.data(), Bytes.size(), Message));
		assert(Message.Physics.Flags == 0x80038400u && Message.Physics.Movement.size() == Count &&
			Message.Physics.AnimationFrameId == 0 && Message.Physics.Position.Rotation.W == 0);
		assert(Message.Physics.DecodedMovement.has_value() == (Count > 0));
		assert(Message.Physics.AutonomousMovement == (Count > 0 ? 0x01020304u : 0u) &&
			Message.Physics.Position.CellId == 0xA9B40021u && Message.Physics.Timestamps[8] == 309);
		assert(Message.Weenie.Name.Text.empty() && Message.Weenie.Name.bWireHadTrailingNull);
	}

	std::vector<uint8_t> Bytes = MakeHeader();
	PutU32(Bytes, 0x20000);
	PutU32(Bytes, 0x11);
	PutU32(Bytes, 0x0000065u);
	PutPhysicsTail(Bytes);
	PutWeenieHeader(Bytes, 0, std::string(0xFFFFu, static_cast<char>(0xE9)), true);
	assert(DecodeCreateObject(Bytes.data(), Bytes.size(), Message));
	assert(Message.Physics.AnimationFrameId == 0x65 && Message.Physics.Movement.empty() &&
		!Message.Physics.DecodedMovement);
	assert(Message.Weenie.Name.Text == std::string(0xFFFFu, static_cast<char>(0xE9)) &&
		!Message.Weenie.Name.bWireHadTrailingNull);

	Bytes = MakeHeader();
	PutU32(Bytes, 0x10000); // impossible movement length
	PutU32(Bytes, 0);
	PutU32(Bytes, 0xFFFFFFFFu);
	assert(!DecodeCreateObject(Bytes.data(), Bytes.size(), Message));
	AssertReset(Message);
	Bytes = MakeHeader();
	PutU32(Bytes, 0x40); // impossible child count
	PutU32(Bytes, 0);
	PutU32(Bytes, 0xFFFFFFFFu);
	assert(!DecodeCreateObject(Bytes.data(), Bytes.size(), Message));
	AssertReset(Message);
}

static void TestAppearanceReplacement()
{
	FCreateObject Message;
	for (const bool bFullPalette : {false, true})
	{
		std::vector<uint8_t> Bytes = MakeHeader(bFullPalette ? 5 : 3, 3, 3);
		PutU16(Bytes, 1); // base palette
		PutU16(Bytes, 2);
		Bytes.insert(Bytes.end(), {1, 2});
		PutU16(Bytes, 3);
		Bytes.insert(Bytes.end(), {2, 2}); // overlaps but does not replace
		PutU16(Bytes, 4);
		Bytes.insert(Bytes.end(), {1, 2}); // replaces first range and appends
		if (bFullPalette)
		{
			PutU16(Bytes, 5);
			Bytes.insert(Bytes.end(), {0, 0}); // replaces every previous entry
			PutU16(Bytes, 6);
			Bytes.insert(Bytes.end(), {0, 2}); // discarded by existing full entry
		}
		for (uint16_t Index = 0; Index < 3; ++Index)
		{
			Bytes.push_back(7);
			PutU16(Bytes, Index == 1 ? 2 : 1);
			PutU16(Bytes, static_cast<uint16_t>(100 + Index));
		}
		for (uint16_t Index = 0; Index < 3; ++Index)
		{
			Bytes.push_back(Index == 1 ? 3 : 1);
			PutU16(Bytes, static_cast<uint16_t>(200 + Index));
		}
		PadToFour(Bytes);
		PutEmptyPhysics(Bytes);
		PutWeenieHeader(Bytes);
		assert(DecodeCreateObject(Bytes.data(), Bytes.size(), Message));
		const AcCore::FObjDesc& Appearance = Message.Appearance;
		assert(Appearance.WireSubpalettes.size() == (bFullPalette ? 5u : 3u));
		if (bFullPalette)
		{
			assert(Appearance.Subpalettes.size() == 1 && Appearance.Subpalettes[0].PaletteId == 0x04000005u &&
				Appearance.Subpalettes[0].ColorCount == 2048 && Appearance.Subpalettes[0].Offset == 0);
			assert(Appearance.WireSubpalettes[4].PaletteId == 0x04000006u);
		}
		else
		{
			assert(Appearance.Subpalettes.size() == 2 && Appearance.Subpalettes[0].PaletteId == 0x04000003u &&
				Appearance.Subpalettes[1].PaletteId == 0x04000004u);
		}
		assert(Appearance.TextureChanges.size() == 2 && Appearance.WireTextureChanges.size() == 3 &&
			Appearance.TextureChanges[0].NewTextureId == 0x05000065u &&
			Appearance.TextureChanges[1].NewTextureId == 0x05000066u &&
			Appearance.WireTextureChanges[0].NewTextureId == 0x05000064u);
		assert(Appearance.AnimationPartChanges.size() == 2 && Appearance.WireAnimationPartChanges.size() == 3 &&
			Appearance.AnimationPartChanges[0].PartIndex == 3 && Appearance.AnimationPartChanges[1].PartIndex == 1 &&
			Appearance.AnimationPartChanges[1].PartId == 0x010000CAu &&
			Appearance.WireAnimationPartChanges[0].PartId == 0x010000C8u);
	}
}

static std::vector<uint8_t> MakeRestrictions(uint32_t Header, uint8_t Selector,
	const std::vector<uint32_t>& Keys)
{
	std::vector<uint8_t> Bytes = MakeHeader();
	PutEmptyPhysics(Bytes);
	PutWeenieHeader(Bytes, 0x84000000u); // restrictions followed by material
	PutU32(Bytes, Header);
	if ((Header >> 16) != 0u)
	{
		PutU32(Bytes, 2);
		PutU32(Bytes, 44);
	}
	PutU32(Bytes, (static_cast<uint32_t>(Selector) << 24) | static_cast<uint32_t>(Keys.size()));
	for (size_t Index = 0; Index < Keys.size(); ++Index)
	{
		PutU32(Bytes, Keys[Index]);
		PutU32(Bytes, static_cast<uint32_t>(100 + Index));
	}
	PutU32(Bytes, 55);
	PadToFour(Bytes);
	return Bytes;
}

static void TestRestrictionFormats()
{
	FCreateObject Message;
	for (const uint32_t Header : {0u, 3u, 0x10000001u})
	{
		const std::vector<uint8_t> Bytes = MakeRestrictions(Header, 2, {15, 14});
		assert(DecodeCreateObject(Bytes.data(), Bytes.size(), Message));
		assert(Message.Weenie.Restrictions);
		const AcCore::FRestrictionDatabase& Restrictions = *Message.Weenie.Restrictions;
		assert(Restrictions.WireHeader == Header && Restrictions.WireBucketSelector == 2);
		assert(Restrictions.Bitmask == (Header == 0 ? 0u : Header == 3 ? 1u : 2u));
		assert(Restrictions.MonarchId == (Header == 0x10000001u ? 44u : 0u));
		assert(Restrictions.Entries.size() == 2 && Restrictions.Entries[0].ObjectId == 15 &&
			Restrictions.Entries[1].ObjectId == 14 && Restrictions.Entries[1].Value == 101 &&
			Message.Weenie.MaterialType == 55);
	}
	std::vector<uint8_t> Bytes = MakeRestrictions(1, 0, {});
	assert(DecodeCreateObject(Bytes.data(), Bytes.size(), Message));
	assert(Message.Weenie.Restrictions && Message.Weenie.Restrictions->Entries.empty());
	for (const std::vector<uint8_t>& Malformed : {MakeRestrictions(1, 0, {15}),
		MakeRestrictions(1, 33, {}), MakeRestrictions(1, 2, {15, 15})})
	{
		assert(!DecodeCreateObject(Malformed.data(), Malformed.size(), Message));
		AssertReset(Message);
	}

	// Clamped selector uses 50331599 buckets. A falling bucket (4) and its subsequent
	// same-bucket node are unreachable. Rising to 5 replaces that bucket's previous head.
	Bytes = MakeRestrictions(0x10000003u, 255, {5, 50331603, 4, 50331604, 50331604, 6});
	assert(DecodeCreateObject(Bytes.data(), Bytes.size(), Message));
	assert(Message.Weenie.Restrictions);
	const AcCore::FRestrictionDatabase& Restrictions = *Message.Weenie.Restrictions;
	assert(Restrictions.WireBucketSelector == 255 && Restrictions.WireEntries.size() == 6);
	assert(Restrictions.WireEntries[0].ObjectId == 5 && Restrictions.WireEntries[1].ObjectId == 50331603);
	assert(Restrictions.Entries.size() == 3 && Restrictions.Entries[0].Value == 103 &&
		Restrictions.Entries[1].Value == 104 && Restrictions.Entries[2].ObjectId == 6);
	assert(Message.Weenie.MaterialType == 55);
}

static void TestRotationThatIsNotFinite()
{
	std::vector<uint8_t> Bytes = MakeFull();
	std::vector<uint8_t> Rotation;
	for (const float Value : {0.5f, -0.5f, 0.5f, -0.5f})
	{
		PutF32(Rotation, Value);
	}
	const auto Found = std::search(Bytes.begin(), Bytes.end(), Rotation.begin(), Rotation.end());
	assert(Found != Bytes.end());
	std::vector<uint8_t> NotANumber;
	PutF32(NotANumber, std::numeric_limits<float>::quiet_NaN());
	std::copy(NotANumber.begin(), NotANumber.end(), Found);
	FCreateObject Message;
	assert(DecodeCreateObject(Bytes.data(), Bytes.size(), Message));
	const AcCore::FPhysicsDesc& Physics = Message.Physics;
	assert(Physics.Position.Origin.X == 12.25f && Physics.Position.Rotation.W == 1.0f &&
		Physics.Position.Rotation.X == 0.0f && Physics.Position.Rotation.Y == 0.0f && Physics.Position.Rotation.Z == 0.0f);
	assert(Physics.BadRotation && Physics.BadRotation->X == -0.5f);
}

int main()
{
	TestMinimal();
	TestFull();
	TestTruncationAndTrailingBytes();
	TestMovementAndFrameVariants();
	TestAppearanceReplacement();
	TestRestrictionFormats();
	TestRotationThatIsNotFinite();
	printf("create_object_test: OK\n");
	return 0;
}
