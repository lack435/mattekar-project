#include "AcCore/AcUiLayoutDat.h"
#include "AcCore/AcDatContainer.h"
#include "AcDatReader.h"
#include <map>
#include <unordered_set>
#include <utility>

namespace AcCore
{
	static constexpr uint32_t UiMasterPropertyId = 0x39000001;
	static constexpr unsigned MaximumUiDescriptorDepth = 64;
	using FUiPropertyTypes = std::map<uint32_t, EUiPropertyType>;

	template<class ReadEntryType>
	static bool ReadUiTable(FDatReader& Reader, size_t MinimumEntrySize, ReadEntryType ReadEntry)
	{
		if (Reader.U8() >= 23)
		{
			return false;
		}
		const size_t Count = Reader.Count(Reader.PackedCount(), MinimumEntrySize);
		std::unordered_set<uint32_t> Keys;
		for (size_t Index = 0; Index < Count; ++Index)
		{
			const uint32_t Key = Reader.U32();
			if (!Keys.insert(Key).second || !ReadEntry(Key) || !Reader.IsValid())
			{
				return false;
			}
		}
		return Reader.IsValid();
	}

	static void SkipUiString(FDatReader& Reader, size_t CodeUnitSize = 1)
	{
		const size_t Count = Reader.Count(Reader.PackedCount(), CodeUnitSize);
		Reader.Skip(Count * CodeUnitSize);
	}

	static bool SkipUiStringInfo(FDatReader& Reader, FUiLayoutProperty* OutProperty = nullptr)
	{
		if (Reader.U8() == 1)
		{
			const size_t Units = Reader.Count(Reader.PackedCount(), 2);
			for (size_t Index = 0; Index < Units && Reader.IsValid(); ++Index)
			{
				const char16_t Unit = static_cast<char16_t>(Reader.U16());
				if (OutProperty)
				{
					OutProperty->InlineText.push_back(Unit);
				}
			}
		}
		else
		{
			const uint32_t StringId = Reader.U32();
			const uint32_t TableId = Reader.U32();
			if (OutProperty)
			{
				OutProperty->StringId = StringId;
				OutProperty->TableId = TableId;
			}
		}
		const uint8_t HasToken = Reader.U8();
		if (HasToken > 1)
		{
			return false;
		}
		if (HasToken == 1)
		{
			SkipUiString(Reader);
			SkipUiString(Reader);
			SkipUiString(Reader);
		}
		return Reader.U8() < 23 && Reader.PackedCount() == 0 && Reader.IsValid();
	}

	static bool SkipUiProperty(FDatReader& Reader, const FUiPropertyTypes& Types, unsigned Depth);

	static bool SkipUiProperties(FDatReader& Reader, const FUiPropertyTypes& Types, unsigned Depth)
	{
		return ReadUiTable(Reader, 8, [&](uint32_t)
		{
			return SkipUiProperty(Reader, Types, Depth);
		});
	}

	static bool SkipUiValue(FDatReader& Reader, const FUiPropertyTypes& Types,
		EUiPropertyType Type, unsigned Depth)
	{
		if (Depth > MaximumUiDescriptorDepth)
		{
			return false;
		}
		switch (Type)
		{
		case EUiPropertyType::Bool:
		case EUiPropertyType::TriState:
			Reader.Skip(1);
			break;
		case EUiPropertyType::Integer:
		case EUiPropertyType::Color:
		case EUiPropertyType::Enum:
		case EUiPropertyType::DataFile:
		case EUiPropertyType::Float:
			Reader.Skip(4);
			break;
		case EUiPropertyType::Bitfield64:
			Reader.Skip(8);
			break;
		case EUiPropertyType::Vector:
			Reader.Skip(12);
			break;
		case EUiPropertyType::String:
			SkipUiString(Reader);
			break;
		case EUiPropertyType::StringInfo:
			return SkipUiStringInfo(Reader);
		case EUiPropertyType::Array:
		{
			const size_t Count = Reader.Count(4);
			for (size_t Index = 0; Index < Count; ++Index)
			{
				if (!SkipUiProperty(Reader, Types, Depth + 1))
				{
					return false;
				}
			}
			break;
		}
		case EUiPropertyType::Struct:
			return SkipUiProperties(Reader, Types, Depth + 1);
		default:
			return false;
		}
		return Reader.IsValid();
	}

	static bool SkipUiProperty(FDatReader& Reader, const FUiPropertyTypes& Types, unsigned Depth)
	{
		const auto Type = Types.find(Reader.U32());
		return Type != Types.end() && SkipUiValue(Reader, Types, Type->second, Depth);
	}

	// A state's own property table, keeping each scalar value.
	static bool ReadUiProperties(FDatReader& Reader, const FUiPropertyTypes& Types,
		std::vector<FUiLayoutProperty>& OutProperties)
	{
		return ReadUiTable(Reader, 8, [&](uint32_t)
		{
			FUiLayoutProperty Property;
			Property.Name = Reader.U32();
			const auto Type = Types.find(Property.Name);
			if (Type == Types.end())
			{
				return false;
			}
			Property.Type = Type->second;
			switch (Property.Type)
			{
			case EUiPropertyType::Bool:
			case EUiPropertyType::TriState:
				Property.Word = Reader.U8();
				break;
			case EUiPropertyType::Integer:
			case EUiPropertyType::Color:
			case EUiPropertyType::Enum:
			case EUiPropertyType::DataFile:
				Property.Word = Reader.U32();
				break;
			case EUiPropertyType::Float:
				Property.Float = Reader.Float();
				break;
			case EUiPropertyType::StringInfo:
				if (!SkipUiStringInfo(Reader, &Property))
				{
					return false;
				}
				break;
			case EUiPropertyType::Array:
			{
				const size_t Count = Reader.Count(4);
				for (size_t Index = 0; Index < Count; ++Index)
				{
					const auto Element = Types.find(Reader.U32());
					if (Element == Types.end())
					{
						return false;
					}
					switch (Element->second)
					{
					case EUiPropertyType::Integer:
					case EUiPropertyType::Color:
					case EUiPropertyType::Enum:
					case EUiPropertyType::DataFile:
						Property.Words.push_back(Reader.U32());
						break;
					default:
						if (!SkipUiValue(Reader, Types, Element->second, 1))
						{
							return false;
						}
					}
				}
				break;
			}
			case EUiPropertyType::Struct:
				if (!ReadUiTable(Reader, 8, [&](uint32_t)
				{
					const uint32_t Member = Reader.U32();
					const auto MemberType = Types.find(Member);
					if (MemberType == Types.end())
					{
						return false;
					}
					switch (MemberType->second)
					{
					case EUiPropertyType::Integer:
					case EUiPropertyType::Color:
					case EUiPropertyType::Enum:
					case EUiPropertyType::DataFile:
						Property.Members.emplace_back(Member, Reader.U32());
						return Reader.IsValid();
					default:
						return SkipUiValue(Reader, Types, MemberType->second, 1);
					}
				}))
				{
					return false;
				}
				break;
			default:
				return SkipUiValue(Reader, Types, Property.Type, 0);
			}
			if (Reader.IsValid())
			{
				OutProperties.push_back(Property);
			}
			return Reader.IsValid();
		});
	}

	static bool ReadUiPropertyTypes(FDatReader& Reader, FUiPropertyTypes& OutTypes)
	{
		if (Reader.U32() != UiMasterPropertyId)
		{
			return false;
		}
		Reader.Skip(8); // Name mapper ID and base mapper ID.
		if (!ReadUiTable(Reader, 5, [&](uint32_t) { SkipUiString(Reader); return Reader.IsValid(); }))
		{
			return false;
		}
		return ReadUiTable(Reader, 48, [&](uint32_t Key)
		{
			Reader.Skip(4); // Descriptor name; the table key controls property lookup.
			const EUiPropertyType Type = static_cast<EUiPropertyType>(Reader.U32());
			Reader.Skip(16); // Group, provider, data, patch flags.
			for (unsigned Bound = 0; Bound < 3; ++Bound)
			{
				if (Reader.U8() != 0 && !SkipUiValue(Reader, OutTypes, Type, 0))
				{
					return false;
				}
			}
			Reader.Skip(16); // Timeout, four policy bytes, eight flags.
			if (!ReadUiTable(Reader, 8, [&](uint32_t) { Reader.Skip(4); return Reader.IsValid(); }))
			{
				return false;
			}
			OutTypes.emplace(Key, Type);
			return true;
		}) && Reader.IsComplete();
	}

	static bool ReadUiMedia(FDatReader& Reader, FUiLayoutState& OutState)
	{
		const uint32_t Kind = Reader.U32();
		if (Kind != Reader.U32())
		{
			return false;
		}
		switch (Kind)
		{
		case 1:
			SkipUiString(Reader);
			Reader.Skip(1);
			break;
		case 2:
			Reader.Skip(4);
			break;
		case 3:
			Reader.Skip(8);
			Reader.Skip(Reader.Count(4) * 4);
			break;
		case 4:
		case 11:
			Reader.Skip(12);
			break;
		case 5:
		{
			FUiLayoutImage Image;
			Image.File = Reader.U32();
			Image.DrawMode = Reader.U32();
			OutState.Images.push_back(Image);
			FUiLayoutMedia Media;
			Media.Kind = EUiMediaKind::Image;
			Media.File = Image.File;
			Media.DrawMode = Image.DrawMode;
			OutState.Media.push_back(Media);
			break;
		}
		case 8:
		{
			FUiLayoutMedia Media;
			Media.Kind = EUiMediaKind::Pause;
			Media.MinimumSeconds = Reader.Float();
			Media.MaximumSeconds = Reader.Float();
			OutState.Media.push_back(Media);
			break;
		}
		case 10:
		{
			FUiLayoutMedia Media;
			Media.Kind = EUiMediaKind::State;
			Media.StateId = Reader.U32();
			Media.Probability = Reader.Float();
			OutState.Media.push_back(Media);
			break;
		}
		case 6:
		case 7:
		case 9:
			Reader.Skip(8);
			break;
		default:
			return false;
		}
		return Reader.IsValid();
	}

	static bool ReadUiState(FDatReader& Reader, const FUiPropertyTypes& Types, FUiLayoutState& OutState)
	{
		OutState.Id = Reader.U32();
		OutState.bPassToChildren = Reader.U8() != 0;
		OutState.IncorporationFlags = Reader.U32();
		if (!ReadUiProperties(Reader, Types, OutState.Properties))
		{
			return false;
		}
		const size_t Count = Reader.Count(Reader.PackedCount(), 8);
		for (size_t Index = 0; Index < Count; ++Index)
		{
			if (!ReadUiMedia(Reader, OutState))
			{
				return false;
			}
		}
		return Reader.IsValid();
	}

	static bool ReadUiElements(FDatReader& Reader, const FUiPropertyTypes& Types,
		std::vector<FUiLayoutElement>& OutElements, unsigned Depth)
	{
		return ReadUiTable(Reader, 48, [&](uint32_t Key)
		{
			FUiLayoutElement Element;
			if (Depth > MaximumUiDescriptorDepth || !ReadUiState(Reader, Types, Element.BaseState))
			{
				return false;
			}
			const uint32_t Flags = Element.BaseState.IncorporationFlags;
			Element.Key = Key;
			Element.ReadOrder = Reader.U32();
			Element.Id = Reader.U32();
			Element.Type = Reader.U32();
			Element.BaseElement = Reader.U32();
			Element.BaseLayout = Reader.U32();
			Element.DefaultState = Reader.U32();
			const auto ReadPlacement = [&](uint32_t Bit) -> std::optional<int32_t>
			{
				return (Flags & Bit) != 0 ? std::optional<int32_t>(Reader.I32()) : std::nullopt;
			};
			Element.X = ReadPlacement(0x02);
			Element.Y = ReadPlacement(0x04);
			Element.Width = ReadPlacement(0x08);
			Element.Height = ReadPlacement(0x10);
			Element.ZLevel = ReadPlacement(0x20);
			for (uint32_t& Edge : Element.Edges)
			{
				Edge = Reader.U32();
			}
			if (!ReadUiTable(Reader, 16, [&](uint32_t)
				{
					FUiLayoutState State;
					if (!ReadUiState(Reader, Types, State))
					{
						return false;
					}
					Element.States.push_back(std::move(State));
					return true;
				}) || !ReadUiElements(Reader, Types, Element.Children, Depth + 1))
			{
				return false;
			}
			OutElements.push_back(std::move(Element));
			return true;
		});
	}

	bool DecodeUiLayoutDat(const uint8_t* LayoutBytes, size_t LayoutSize,
		const uint8_t* PropertyBytes, size_t PropertySize, FUiLayoutDat& OutLayout)
	{
		OutLayout = {};
		FUiPropertyTypes Types;
		FDatReader Properties(PropertyBytes, PropertySize);
		if (!ReadUiPropertyTypes(Properties, Types))
		{
			return false;
		}
		FDatReader Layout(LayoutBytes, LayoutSize);
		FUiLayoutDat Candidate;
		Candidate.Id = Layout.U32();
		Candidate.DisplayWidth = Layout.U32();
		Candidate.DisplayHeight = Layout.U32();
		if ((Candidate.Id >> 24) != 0x21 || !ReadUiElements(Layout, Types, Candidate.Elements, 0)
			|| !Layout.IsComplete())
		{
			return false;
		}
		OutLayout = std::move(Candidate);
		return true;
	}

	bool ReadUiLayoutDat(const std::filesystem::path& Directory, uint32_t Id, FUiLayoutDat& OutLayout)
	{
		OutLayout = {};
		FDatContainer Portal;
		FDatContainer Language;
		std::vector<uint8_t> PropertyBytes;
		std::vector<uint8_t> LayoutBytes;
		FUiLayoutDat Candidate;
		if (!Portal.Open(Directory / "client_portal.dat") || !Language.Open(Directory / "client_local_English.dat")
			|| !Portal.ReadBytes(UiMasterPropertyId, PropertyBytes) || !Language.ReadBytes(Id, LayoutBytes)
			|| !DecodeUiLayoutDat(LayoutBytes.data(), LayoutBytes.size(), PropertyBytes.data(), PropertyBytes.size(), Candidate)
			|| Candidate.Id != Id)
		{
			return false;
		}
		OutLayout = std::move(Candidate);
		return true;
	}
}
