#include "AcCore/AcDerivedQualities.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcDatContainer.h"
#include "AcPackedText.h"

#include <algorithm>
#include <string>
#include <utility>

namespace AcCore
{
	static constexpr uint32_t VitalTableId = 0x0e000003u;
	static constexpr uint32_t SkillTableId = 0x0e000004u;
	static constexpr uint32_t ExperienceTableId = 0x0e000018u;

	static bool ReadFormula(FByteReader& Reader, FQualityFormula& OutFormula)
	{
		return Reader.ReadU32(OutFormula.Constant) && Reader.ReadU32(OutFormula.FirstFactor) &&
			Reader.ReadU32(OutFormula.SecondFactor) && Reader.ReadU32(OutFormula.Divisor) &&
			Reader.ReadU32(OutFormula.FirstAttribute) && Reader.ReadU32(OutFormula.SecondAttribute);
	}

	static bool ReadVitalFormulas(FByteReader& Reader, FQualityTables& OutTables)
	{
		for (FQualityFormula& Formula : OutTables.VitalFormulas)
		{
			if (!ReadFormula(Reader, Formula))
			{
				return false;
			}
		}
		return !Reader.GetRemaining();
	}

	static bool ReadSkillFormulas(FByteReader& Reader, FQualityTables& OutTables)
	{
		uint16_t Count = 0;
		uint16_t Buckets = 0;
		if (!Reader.ReadU16(Count) || !Reader.ReadU16(Buckets) || (!Buckets && Count) ||
			Count > Reader.GetRemaining() / 80u)
		{
			return false;
		}

		for (uint32_t Index = 0; Index < Count; ++Index)
		{
			uint32_t Id = 0;
			std::string Description;
			const uint8_t* Ignored = nullptr;
			FSkillFormula Definition{};
			if (!Reader.ReadU32(Id) || !ReadPackedText(Reader, Description) || !ReadPackedText(Reader, Definition.Name) ||
				!Reader.ReadBytes(4, Ignored) || !Reader.ReadI32(Definition.TrainingCreditCost) ||
				!Reader.ReadBytes(12, Ignored) || !Reader.ReadU32(Definition.MinimumClass) ||
				!ReadFormula(Reader, Definition.Formula) || !Reader.ReadBytes(24, Ignored) ||
				!OutTables.Skills.emplace(Id, std::move(Definition)).second)
			{
				return false;
			}
		}
		return !Reader.GetRemaining();
	}

	static bool ReadExperience(FByteReader& Reader, FQualityTables& OutTables)
	{
		std::array<uint32_t, 5> Maxima{};
		for (uint32_t& Maximum : Maxima)
		{
			if (!Reader.ReadU32(Maximum))
			{
				return false;
			}
		}
		const auto ReadCurve = [&Reader](uint32_t Maximum, std::vector<uint32_t>& OutExperience)
		{
			const uint64_t Count = uint64_t{Maximum} + 1;
			if (Count > Reader.GetRemaining() / 4u)
			{
				return false;
			}
			OutExperience.resize(static_cast<size_t>(Count));
			for (uint32_t& Experience : OutExperience)
			{
				Reader.ReadU32(Experience);
			}
			return std::is_sorted(OutExperience.begin(), OutExperience.end());
		};
		const uint64_t LevelCount = uint64_t{Maxima[4]} + 1;
		if (!ReadCurve(Maxima[0], OutTables.AttributeExperience) ||
			!ReadCurve(Maxima[1], OutTables.VitalExperience) ||
			!ReadCurve(Maxima[2], OutTables.TrainedExperience) ||
			!ReadCurve(Maxima[3], OutTables.SpecializedExperience) ||
			LevelCount * 12u != Reader.GetRemaining())
		{
			return false;
		}
		OutTables.CharacterLevelExperience.resize(static_cast<size_t>(LevelCount));
		for (uint64_t& Experience : OutTables.CharacterLevelExperience)
		{
			uint32_t Low = 0;
			uint32_t High = 0;
			Reader.ReadU32(Low);
			Reader.ReadU32(High);
			Experience = Low | (uint64_t{High} << 32);
		}
		if (!std::is_sorted(OutTables.CharacterLevelExperience.begin(), OutTables.CharacterLevelExperience.end()))
		{
			OutTables.CharacterLevelExperience.clear();
		}
		return true;
	}

	bool LoadQualityTables(const FDatContainer& PortalDat, FQualityTables& OutTables)
	{
		OutTables = {};
		FQualityTables Tables{};
		std::vector<uint8_t> Bytes;
		const auto ReadRecord = [&PortalDat, &Tables, &Bytes](uint32_t Id, bool (*Read)(FByteReader&, FQualityTables&))
		{
			if (!PortalDat.ReadBytes(Id, Bytes))
			{
				return false;
			}
			FByteReader Reader(Bytes.data(), Bytes.size());
			uint32_t RecordId = 0;
			return Reader.ReadU32(RecordId) && RecordId == Id && Read(Reader, Tables);
		};
		if (!ReadRecord(VitalTableId, ReadVitalFormulas) || !ReadRecord(SkillTableId, ReadSkillFormulas) ||
			!ReadRecord(ExperienceTableId, ReadExperience))
		{
			return false;
		}
		OutTables = std::move(Tables);
		return true;
	}
}
