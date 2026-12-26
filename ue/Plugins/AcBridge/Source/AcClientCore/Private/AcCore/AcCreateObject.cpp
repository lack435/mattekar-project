// Engine-free (ADR 0059 section 2). Implements re/wire/create-object.md.
#include "AcCore/AcCreateObject.h"

#include "AcCore/AcByteReader.h"
#include "AcObjDescReader.h"
#include "AcPublicWeenieDescReader.h"

#include <algorithm>
#include <utility>

namespace AcCore
{
	bool ReadCompressedObjectId(FByteReader& Reader, uint32_t Base, uint32_t& OutId)
	{
		uint16_t Head = 0;
		if (!Reader.ReadU16(Head))
		{
			return false;
		}
		uint32_t Delta = Head;
		if ((Head & 0x8000u) != 0u)
		{
			uint16_t Tail = 0;
			if (!Reader.ReadU16(Tail))
			{
				return false;
			}
			const uint32_t HighMask = Base == 0u ? 0x7FFFu : 0x3FFFu;
			Delta = ((Head & HighMask) << 16u) | Tail;
		}
		OutId = Base + Delta;
		return true;
	}

	static bool IsFullPalette(const FSubpalette& Entry)
	{
		return Entry.Offset == 0 && Entry.ColorCount == 2048;
	}

	static void AddSubpalette(const FSubpalette& Entry, std::vector<FSubpalette>& OutEntries)
	{
		const bool bIsFull = IsFullPalette(Entry);
		if (!bIsFull && std::any_of(OutEntries.begin(), OutEntries.end(), IsFullPalette))
		{
			return;
		}
		const auto Replaced = [Entry, bIsFull](const FSubpalette& Previous)
		{
			return bIsFull || (Previous.Offset == Entry.Offset && Previous.ColorCount == Entry.ColorCount);
		};
		OutEntries.erase(std::remove_if(OutEntries.begin(), OutEntries.end(), Replaced), OutEntries.end());
		OutEntries.push_back(Entry);
	}

	bool ReadObjDesc(FByteReader& Reader, FObjDesc& OutDesc)
	{
		uint8_t Marker = 0;
		if (!Reader.ReadU8(Marker) || Marker != 0x11u)
		{
			return false;
		}

		uint8_t SubpaletteCount = 0;
		uint8_t TextureCount = 0;
		uint8_t AnimationPartCount = 0;
		Reader.ReadU8(SubpaletteCount);
		Reader.ReadU8(TextureCount);
		Reader.ReadU8(AnimationPartCount);
		if (SubpaletteCount > 0)
		{
			ReadCompressedObjectId(Reader, 0x04000000u, OutDesc.PaletteId);
		}
		for (unsigned Index = 0; Index < SubpaletteCount; ++Index)
		{
			FSubpalette Entry;
			uint8_t Offset = 0;
			uint8_t ColorCount = 0;
			ReadCompressedObjectId(Reader, 0x04000000u, Entry.PaletteId);
			Reader.ReadU8(Offset);
			if (!Reader.ReadU8(ColorCount))
			{
				return false;
			}
			Entry.Offset = static_cast<uint16_t>(Offset * 8u);
			Entry.ColorCount = static_cast<uint16_t>(ColorCount == 0 ? 2048u : ColorCount * 8u);
			OutDesc.WireSubpalettes.push_back(Entry);
			AddSubpalette(Entry, OutDesc.Subpalettes);
		}
		for (unsigned Index = 0; Index < TextureCount; ++Index)
		{
			FTextureMapChange Entry;
			Reader.ReadU8(Entry.PartIndex);
			ReadCompressedObjectId(Reader, 0x05000000u, Entry.OldTextureId);
			if (!ReadCompressedObjectId(Reader, 0x05000000u, Entry.NewTextureId))
			{
				return false;
			}
			OutDesc.WireTextureChanges.push_back(Entry);
			std::vector<FTextureMapChange>& Changes = OutDesc.TextureChanges;
			const auto Replaced = [Entry](const FTextureMapChange& Previous)
			{
				return Previous.PartIndex == Entry.PartIndex && Previous.OldTextureId == Entry.OldTextureId;
			};
			Changes.erase(std::remove_if(Changes.begin(), Changes.end(), Replaced), Changes.end());
			Changes.push_back(Entry);
		}
		for (unsigned Index = 0; Index < AnimationPartCount; ++Index)
		{
			FAnimationPartChange Entry;
			Reader.ReadU8(Entry.PartIndex);
			if (!ReadCompressedObjectId(Reader, 0x01000000u, Entry.PartId))
			{
				return false;
			}
			OutDesc.WireAnimationPartChanges.push_back(Entry);
			std::vector<FAnimationPartChange>& Changes = OutDesc.AnimationPartChanges;
			const auto Replaced = [Entry](const FAnimationPartChange& Previous)
			{
				return Previous.PartIndex == Entry.PartIndex;
			};
			Changes.erase(std::remove_if(Changes.begin(), Changes.end(), Replaced), Changes.end());
			Changes.push_back(Entry);
		}
		return Reader.AlignToFour();
	}

	bool DecodeObjectDescriptionUpdate(const uint8_t* Message, size_t Size, FObjectDescriptionUpdate& OutMessage)
	{
		OutMessage = {};
		FByteReader Reader(Message, Size);
		uint32_t Type = 0;
		FObjectDescriptionUpdate Decoded{};
		if (!Reader.ReadU32(Type) || Type != ObjectDescriptionUpdateMessageType
			|| !Reader.ReadU32(Decoded.ObjectId) || !ReadObjDesc(Reader, Decoded.Appearance)
			|| !Reader.ReadU16(Decoded.InstanceTimestamp) || !Reader.ReadU16(Decoded.DescriptionTimestamp))
		{
			return false;
		}
		OutMessage = std::move(Decoded);
		return true;
	}

	static void ReadVector(FByteReader& Reader, FVector3& OutVector)
	{
		Reader.ReadF32(OutVector.X);
		Reader.ReadF32(OutVector.Y);
		Reader.ReadF32(OutVector.Z);
	}

	static bool ReadChildren(FByteReader& Reader, std::vector<FObjectAttachment>& OutChildren)
	{
		uint32_t Count = 0;
		if (!Reader.ReadU32(Count) || Count > Reader.GetRemaining() / (2 * sizeof(uint32_t)))
		{
			return false;
		}
		OutChildren.resize(Count);
		for (FObjectAttachment& Child : OutChildren)
		{
			Reader.ReadU32(Child.ObjectId);
			Reader.ReadU32(Child.LocationId);
		}
		return true;
	}

	static bool ReadPhysicsDesc(FByteReader& Reader, FPhysicsDesc& OutDesc)
	{
		using namespace PhysicsDescFlags;

		Reader.ReadU32(OutDesc.Flags);
		Reader.ReadU32(OutDesc.State);
		const uint32_t Flags = OutDesc.Flags;
		if ((Flags & HasMovement) != 0u)
		{
			uint32_t Count = 0;
			const uint8_t* Bytes = nullptr;
			if (!Reader.ReadU32(Count) || !Reader.ReadBytes(Count, Bytes))
			{
				return false;
			}
			if (Count > 0)
			{
				FByteReader MovementReader(Bytes, Count);
				if (!ReadMovementData(MovementReader, OutDesc.DecodedMovement.emplace()))
				{
					return false;
				}
				OutDesc.Movement.assign(Bytes, Bytes + Count);
				Reader.ReadU32(OutDesc.AutonomousMovement);
			}
		}
		else if ((Flags & HasAnimationFrame) != 0u)
		{
			Reader.ReadU32(OutDesc.AnimationFrameId);
		}
		if ((Flags & HasPosition) != 0u)
		{
			if (!ReadObjectPosition(Reader, OutDesc.Position))
			{
				return false;
			}
			OutDesc.BadRotation = TakeBadRotation(OutDesc.Position.Rotation);
		}
		if ((Flags & HasMotionTable) != 0u)
		{
			Reader.ReadU32(OutDesc.MotionTableId);
		}
		if ((Flags & HasSoundTable) != 0u)
		{
			Reader.ReadU32(OutDesc.SoundTableId);
		}
		if ((Flags & HasPhysicsScriptTable) != 0u)
		{
			Reader.ReadU32(OutDesc.PhysicsScriptTableId);
		}
		if ((Flags & HasSetup) != 0u)
		{
			Reader.ReadU32(OutDesc.SetupId);
		}
		if ((Flags & HasParent) != 0u)
		{
			Reader.ReadU32(OutDesc.Parent.ObjectId);
			Reader.ReadU32(OutDesc.Parent.LocationId);
		}
		if ((Flags & HasChildren) != 0u)
		{
			if (!ReadChildren(Reader, OutDesc.Children))
			{
				return false;
			}
		}
		if ((Flags & HasScale) != 0u)
		{
			Reader.ReadF32(OutDesc.Scale);
		}
		if ((Flags & HasFriction) != 0u)
		{
			Reader.ReadF32(OutDesc.Friction);
		}
		if ((Flags & HasElasticity) != 0u)
		{
			Reader.ReadF32(OutDesc.Elasticity);
		}
		if ((Flags & HasTranslucency) != 0u)
		{
			Reader.ReadF32(OutDesc.Translucency);
		}
		if ((Flags & HasVelocity) != 0u)
		{
			ReadVector(Reader, OutDesc.Velocity);
		}
		if ((Flags & HasAcceleration) != 0u)
		{
			ReadVector(Reader, OutDesc.Acceleration);
		}
		if ((Flags & HasOmega) != 0u)
		{
			ReadVector(Reader, OutDesc.Omega);
		}
		if ((Flags & HasDefaultScript) != 0u)
		{
			Reader.ReadU32(OutDesc.DefaultScript);
		}
		if ((Flags & HasDefaultScriptIntensity) != 0u)
		{
			Reader.ReadF32(OutDesc.DefaultScriptIntensity);
		}
		for (uint16_t& Timestamp : OutDesc.Timestamps)
		{
			Reader.ReadU16(Timestamp);
		}
		return Reader.AlignToFour();
	}

	static bool DecodeObjectDescription(const uint8_t* Message, size_t Size, uint32_t ExpectedType,
		FCreateObject& OutMessage)
	{
		OutMessage = FCreateObject{};
		FByteReader Reader(Message, Size);
		uint32_t Type = 0;
		if (!Reader.ReadU32(Type) || Type != ExpectedType)
		{
			return false;
		}
		Reader.ReadU32(OutMessage.ObjectId);
		if (!ReadObjDesc(Reader, OutMessage.Appearance) ||
			!ReadPhysicsDesc(Reader, OutMessage.Physics) ||
			!ReadPublicWeenieDesc(Reader, OutMessage.Weenie))
		{
			OutMessage = FCreateObject{};
			return false;
		}
		return true;
	}

	bool DecodeCreateObject(const uint8_t* Message, size_t Size, FCreateObject& OutMessage)
	{
		return DecodeObjectDescription(Message, Size, CreateObjectMessageType, OutMessage);
	}

	bool DecodeUpdateObject(const uint8_t* Message, size_t Size, FCreateObject& OutMessage)
	{
		return DecodeObjectDescription(Message, Size, UpdateObjectMessageType, OutMessage);
	}
}
