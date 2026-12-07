#pragma once

#include "AcCore/AcCoreApi.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace AcCore
{
	// The property value types the master property table declares.
	enum class EUiPropertyType : uint32_t
	{
		Bool = 1,
		Integer = 2,
		Float = 4,
		Vector = 5,
		Color = 6,
		String = 7,
		StringInfo = 8,
		Enum = 9,
		DataFile = 10,
		Bitfield64 = 16,
		Array = 17,
		Struct = 18,
		TriState = 21,
	};

	// A top-level property of a state. Word holds Bool, TriState, Integer, Color, Enum and
	// DataFile values; Float a Float; StringId and TableId a table StringInfo reference, or
	// InlineText an inline one; Words an Array's word-typed elements in order (a font or colour
	// list). Other values are skipped, not retained.
	struct FUiLayoutProperty
	{
		uint32_t Name = 0;
		EUiPropertyType Type = EUiPropertyType::Integer;
		uint32_t Word = 0;
		float Float = 0.0f;
		uint32_t StringId = 0;
		uint32_t TableId = 0;
		std::u16string InlineText;
		std::vector<uint32_t> Words;
		// A Struct's word-typed members (name, value) in order (the radar's centre point).
		std::vector<std::pair<uint32_t, uint32_t>> Members;
	};

	// An image media entry, in media order.
	struct FUiLayoutImage
	{
		uint32_t File = 0;
		uint32_t DrawMode = 0;
	};

	// The media kinds a state's media machine plays in order (re/wire/ui-layout-dat.md): an image, a pause and a
	// change of the element's own state. Other kinds are skipped.
	enum class EUiMediaKind : uint32_t
	{
		Image = 5,
		Pause = 8,
		State = 10,
	};

	// One media entry: Image uses File and DrawMode, Pause its minimum and maximum seconds, State the state id
	// and the probability it is taken.
	struct FUiLayoutMedia
	{
		EUiMediaKind Kind = EUiMediaKind::Image;
		uint32_t File = 0;
		uint32_t DrawMode = 0;
		float MinimumSeconds = 0.0f;
		float MaximumSeconds = 0.0f;
		uint32_t StateId = 0;
		float Probability = 0.0f;
	};

	struct FUiLayoutState
	{
		uint32_t Id = 0;
		bool bPassToChildren = false;
		uint32_t IncorporationFlags = 0;
		std::vector<FUiLayoutProperty> Properties;
		// The image entries alone, in media order.
		std::vector<FUiLayoutImage> Images;
		// The images, pauses and state changes in media order. A state built without it plays Images at once.
		std::vector<FUiLayoutMedia> Media;
	};

	struct FUiLayoutElement
	{
		uint32_t Key = 0;
		uint32_t Id = 0;
		uint32_t Type = 0;
		uint32_t ReadOrder = 0;
		uint32_t BaseElement = 0;
		uint32_t BaseLayout = 0;
		uint32_t DefaultState = 0;
		// The element's own embedded state, then its named states in record order.
		FUiLayoutState BaseState;
		std::vector<FUiLayoutState> States;
		std::optional<int32_t> X;
		std::optional<int32_t> Y;
		std::optional<int32_t> Width;
		std::optional<int32_t> Height;
		std::optional<int32_t> ZLevel;
		std::array<uint32_t, 4> Edges{};
		std::vector<FUiLayoutElement> Children;
	};

	struct FUiLayoutDat
	{
		uint32_t Id = 0;
		uint32_t DisplayWidth = 0;
		uint32_t DisplayHeight = 0;
		std::vector<FUiLayoutElement> Elements;
	};

	// Reads descriptor geometry, states, scalar properties and image media without loading
	// localized text, textures, or font atlases. Type-zero elements retain their base
	// references for callers that need inherited fields.
	AC_CORE_API bool DecodeUiLayoutDat(const uint8_t* LayoutBytes, size_t LayoutSize,
		const uint8_t* PropertyBytes, size_t PropertySize, FUiLayoutDat& OutLayout);
	AC_CORE_API bool ReadUiLayoutDat(const std::filesystem::path& Directory, uint32_t Id,
		FUiLayoutDat& OutLayout);
}
