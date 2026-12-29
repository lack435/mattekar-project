#include "AcCore/AcPhysicsDat.h"

#include "AcDatReader.h"
#include <utility>

namespace AcCore
{
	// For each of a Setup's lists; the wire names a part by one byte. The most in retail: 81 parts, 19 placements,
	// 9 holding locations, 7 cylinders, 5 spheres.
	static constexpr size_t MaximumSetupEntries = 256;

	bool DecodeDatSetup(const uint8_t* Bytes, size_t Size, FDatSetup& OutRecord)
	{
		OutRecord = {};
		FDatReader Reader(Bytes, Size);
		FDatSetup Record{};
		Record.Id = Reader.U32();
		if (Record.Id >> 24 != 2)
		{
			return false;
		}
		Record.Flags = Reader.U32();
		const size_t ParentBytes = (Record.Flags & 1) ? 4 : 0;
		const size_t ScaleBytes = (Record.Flags & 2) ? 12 : 0;
		const size_t PartCount = Reader.LimitedCount(4 + ParentBytes + ScaleBytes, MaximumSetupEntries);
		Record.Parts.resize(PartCount);
		for (uint32_t& Part : Record.Parts)
		{
			Part = Reader.U32();
		}
		Reader.Skip(PartCount * ParentBytes);
		if (ScaleBytes)
		{
			Record.PartScales.reserve(PartCount);
			for (size_t Index = 0; Index < PartCount; ++Index)
			{
				Record.PartScales.push_back(Reader.Vector());
			}
		}
		const size_t HoldingCount = Reader.LimitedCount(36, MaximumSetupEntries);
		for (size_t Index = 0; Index < HoldingCount; ++Index)
		{
			const uint32_t Key = Reader.U32();
			const uint32_t PartId = Reader.U32();
			Record.HoldingLocations.insert_or_assign(Key, FDatHoldingLocation{PartId, Reader.Frame()});
		}
		Reader.Skip(Reader.Count(36) * 36); // Connection points.
		// If a placement exists, its key and frames must fit, even in the x86 build.
		const uint32_t PlacementCount = Reader.U32();
		if (PlacementCount > MaximumSetupEntries)
		{
			return false;
		}
		if (PlacementCount)
		{
			const size_t FrameCount = Reader.Count(static_cast<uint32_t>(PartCount), 28);
			const size_t PlacementBytes = 8 + FrameCount * 28;
			const size_t Count = Reader.Count(PlacementCount, PlacementBytes);
			for (size_t Index = 0; Index < Count; ++Index)
			{
				const uint32_t Key = Reader.U32();
				std::vector<FDatFrame> Frames;
				Frames.reserve(FrameCount);
				for (size_t Part = 0; Part < FrameCount; ++Part)
				{
					Frames.push_back(Reader.Frame());
				}
				const size_t HookCount = Reader.Count(8);
				for (size_t Hook = 0; Hook < HookCount; ++Hook)
				{
					if (!SkipDatAnimationHook(Reader))
					{
						return false;
					}
				}
				Record.Placements.insert_or_assign(Key, std::move(Frames));
			}
		}
		Record.Cylinders.resize(Reader.LimitedCount(20, MaximumSetupEntries));
		for (FDatCylinder& Cylinder : Record.Cylinders)
		{
			Cylinder = {Reader.Vector(), Reader.Float(), Reader.Float()};
		}
		Record.Spheres.resize(Reader.LimitedCount(16, MaximumSetupEntries));
		for (FDatSphere& Sphere : Record.Spheres)
		{
			Sphere = Reader.Sphere();
		}
		Record.Height = Reader.Float();
		Record.Radius = Reader.Float();
		Record.StepUpHeight = Reader.Float();
		Record.StepDownHeight = Reader.Float();
		Record.SortingSphere = Reader.Sphere();
		Record.SelectionSphere = Reader.Sphere();
		Record.LightCount = static_cast<uint32_t>(Reader.Count(48));
		Reader.Skip(static_cast<size_t>(Record.LightCount) * 48); // Light geometry is presentation data.
		Record.DefaultAnimationId = Reader.U32();
		Record.DefaultScriptId = Reader.U32();
		Record.DefaultMotionTableId = Reader.U32();
		Record.DefaultSoundTableId = Reader.U32();
		Record.DefaultScriptTableId = Reader.U32();
		Reader.Align();
		if (!Reader.IsComplete())
		{
			return false;
		}
		OutRecord = std::move(Record);
		return true;
	}
}
