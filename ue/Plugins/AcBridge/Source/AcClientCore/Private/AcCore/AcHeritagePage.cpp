#include "AcCore/AcHeritagePage.h"

#include "AcCore/AcDatContainer.h"
#include "AcCore/AcUiLayoutDat.h"
#include "AcCore/AcUiStrings.h"

#include <algorithm>
#include <map>
#include <vector>

namespace AcCore
{
	static constexpr uint32_t HeritagePageLayout = 0x21000046u;
	static constexpr uint32_t HeritageButtonPicture = 0x100003C0u;
	static constexpr uint32_t UnselectedState = 0x10000016u;
	static constexpr uint32_t TextProperty = 0x17u;

	struct FHeritageButton
	{
		uint32_t Element = 0;
		uint32_t Heritage = 0;
	};

	// The client holds these ids itself, so every server's page has them.
	static constexpr FHeritageButton HeritageButtons[] = {
		{0x100003BFu, 1}, {0x100003C1u, 2}, {0x100003C2u, 3}, {0x100003C3u, 4}, {0x10000590u, 5}, {0x100005A9u, 6},
		{0x100005E8u, 7}, {0x100005F1u, 8}, {0x100005C4u, 9}, {0x10000591u, 10}, {0x100005BFu, 11}, {0x100005C7u, 12},
		{0x100005C8u, 13},
	};

	static const FUiLayoutElement* FindElement(const std::vector<FUiLayoutElement>& Elements, uint32_t Id)
	{
		for (const FUiLayoutElement& Element : Elements)
		{
			if (Element.Id == Id)
			{
				return &Element;
			}
			if (const FUiLayoutElement* Child = FindElement(Element.Children, Id))
			{
				return Child;
			}
		}
		return nullptr;
	}

	static bool HasNoWords(const FUiLayoutElement& Button, const FHeritageWords& FindWords)
	{
		const std::vector<FUiLayoutProperty>& Properties = Button.BaseState.Properties;
		const auto Text = std::find_if(Properties.begin(), Properties.end(),
			[](const FUiLayoutProperty& Property) { return Property.Name == TextProperty; });
		if (Text == Properties.end() || !Text->InlineText.empty() || Text->StringId == 0)
		{
			return false;
		}
		const std::optional<std::u16string> Words = FindWords(Text->StringId, Text->TableId);
		return Words && Words->find_first_not_of(u" \t\r\n") == std::u16string::npos;
	}

	static bool HasNoPicture(const FUiLayoutElement& Button)
	{
		const FUiLayoutElement* Picture = FindElement(Button.Children, HeritageButtonPicture);
		if (!Picture)
		{
			return false;
		}
		const auto State = std::find_if(Picture->States.begin(), Picture->States.end(),
			[](const FUiLayoutState& Candidate) { return Candidate.Id == UnselectedState; });
		return State != Picture->States.end() && !State->Images.empty() &&
			std::all_of(State->Images.begin(), State->Images.end(), [](const FUiLayoutImage& Image) { return Image.File == 0; });
	}

	std::set<uint32_t> FindWithheldHeritages(const FUiLayoutDat& Page, const FHeritageWords& FindWords)
	{
		std::set<uint32_t> Withheld;
		for (const FHeritageButton& Known : HeritageButtons)
		{
			const FUiLayoutElement* Button = FindElement(Page.Elements, Known.Element);
			if (Button && HasNoWords(*Button, FindWords) && HasNoPicture(*Button))
			{
				Withheld.insert(Known.Heritage);
			}
		}
		return Withheld;
	}

	std::set<uint32_t> ReadWithheldHeritages(const std::filesystem::path& Directory)
	{
		FUiLayoutDat Page;
		FDatContainer Language;
		if (!ReadUiLayoutDat(Directory, HeritagePageLayout, Page) || !Language.Open(Directory / "client_local_English.dat"))
		{
			return {};
		}
		std::map<uint32_t, FUiStringTable> Tables;
		return FindWithheldHeritages(Page, [&](uint32_t RowId, uint32_t TableId) -> std::optional<std::u16string>
		{
			const auto [Table, bNew] = Tables.try_emplace(TableId);
			std::vector<uint8_t> Bytes;
			if (bNew && Language.ReadBytes(TableId, Bytes))
			{
				FUiStringTable::Decode(Bytes.data(), Bytes.size(), Table->second);
			}
			const FUiStringRow* Row = Table->second.FindRow(RowId);
			return Row && Row->RedirectTable == 0 ? std::optional<std::u16string>(RenderUiString(*Row)) : std::nullopt;
		});
	}
}
