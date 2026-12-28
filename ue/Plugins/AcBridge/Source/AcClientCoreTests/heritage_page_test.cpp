#undef NDEBUG
#include "AcCore/AcHeritagePage.h"
#include "AcCore/AcUiLayoutDat.h"

#include <cassert>
#include <cstdio>

namespace
{
	constexpr uint32_t Table = 0x23000002u;
	constexpr uint32_t WordedRow = 1;
	constexpr uint32_t BlankRow = 2;
	constexpr uint32_t MissingRow = 3;

	std::optional<std::u16string> FindWords(uint32_t Row, uint32_t TableId)
	{
		assert(TableId == Table);
		return Row == WordedRow ? std::optional<std::u16string>(u"Viamontian")
			: Row == BlankRow ? std::optional<std::u16string>(u" ") : std::nullopt;
	}

	AcCore::FUiLayoutElement MakeButton(uint32_t Id, uint32_t Row, uint32_t Picture)
	{
		AcCore::FUiLayoutElement Image;
		Image.Id = 0x100003C0u;
		AcCore::FUiLayoutState Unselected;
		Unselected.Id = 0x10000016u;
		Unselected.Images = {{Picture, 3}};
		// Dark Destiny leaves the selected picture in place.
		AcCore::FUiLayoutState Selected;
		Selected.Id = 0x10000017u;
		Selected.Images = {{0x06006E21u, 3}};
		Image.States = {Unselected, Selected};
		AcCore::FUiLayoutElement Button;
		Button.Id = Id;
		AcCore::FUiLayoutProperty Text;
		Text.Name = 0x17u;
		Text.Type = AcCore::EUiPropertyType::StringInfo;
		Text.StringId = Row;
		Text.TableId = Table;
		Button.BaseState.Properties = {Text};
		Button.Children = {Image};
		return Button;
	}
}

int main(int ArgumentCount, char** Arguments)
{
	constexpr uint32_t Picture = 0x06006E35u;
	constexpr uint32_t Buttons[] = {0x100003BFu, 0x100003C1u, 0x100003C2u, 0x100003C3u, 0x10000590u, 0x100005A9u,
		0x100005E8u, 0x100005F1u, 0x100005C4u, 0x10000591u, 0x100005BFu, 0x100005C7u, 0x100005C8u};
	// A server that keeps all thirteen, and one that blanks the ten later ones.
	AcCore::FUiLayoutDat All;
	AcCore::FUiLayoutDat Three;
	AcCore::FUiLayoutElement AllPage;
	AcCore::FUiLayoutElement ThreePage;
	for (size_t Index = 0; Index < 13; ++Index)
	{
		AllPage.Children.push_back(MakeButton(Buttons[Index], WordedRow, Picture));
		ThreePage.Children.push_back(MakeButton(Buttons[Index], Index < 3 ? WordedRow : BlankRow, Index < 3 ? Picture : 0));
	}
	All.Elements = {AllPage};
	Three.Elements = {ThreePage};
	assert(AcCore::FindWithheldHeritages(All, FindWords).empty());
	assert((AcCore::FindWithheldHeritages(Three, FindWords) == std::set<uint32_t>{4, 5, 6, 7, 8, 9, 10, 11, 12, 13}));

	// Anything a player could still see, or that can't be read, keeps its heritage.
	AcCore::FUiLayoutDat Partly;
	Partly.Elements = {MakeButton(Buttons[3], BlankRow, Picture), MakeButton(Buttons[4], WordedRow, 0),
		MakeButton(Buttons[5], MissingRow, 0)};
	assert(AcCore::FindWithheldHeritages(Partly, FindWords).empty());
	assert(AcCore::FindWithheldHeritages({}, FindWords).empty());

	// Optional local check of real DATs; CI has none.
	for (int Index = 1; Index < ArgumentCount; ++Index)
	{
		std::printf("%s withholds", Arguments[Index]);
		for (const uint32_t Heritage : AcCore::ReadWithheldHeritages(Arguments[Index]))
		{
			std::printf(" %u", Heritage);
		}
		std::printf("\n");
	}
}
