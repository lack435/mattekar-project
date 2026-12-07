#include "AcCore/AcPlayerStateActions.h"
#include "AcCore/AcUiLayoutState.h"
#include "AcCore/AcUiPanel.h"

#include <cassert>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

using AcCore::FPlayerDescriptionGameplayOptions;
using AcCore::FUiLayoutElement;
using AcCore::FUiLayoutFileEntry;
using AcCore::FUiWindowOptions;

static void KeepsWindowOptionsLikeThePlayerModule()
{
	FPlayerDescriptionGameplayOptions Options;
	// Nothing saved: every field keeps the layout's default.
	FUiWindowOptions Found = AcCore::FindUiWindowOptions(Options, 0x0A);
	assert(!Found.X && !Found.Y && !Found.Width && !Found.Height && !Found.Visibility);

	// The toolbar (window 10) moves: the array is created and grows with empty structs up to element 9.
	assert(AcCore::SetUiWindowPosition(Options, 0x0A, 714, 598));
	assert(Options.Properties.Entries.size() == 1 && Options.Properties.Entries[0].Name == 0x1000008Cu);
	const auto& Elements = std::get<std::vector<AcCore::FPlayerDescriptionGameplayProperty>>(Options.Properties.Entries[0].Value);
	assert(Elements.size() == 10 && Elements[0].Name == 0x1000008Bu && !Elements[0].Key);
	Found = AcCore::FindUiWindowOptions(Options, 0x0A);
	assert(Found.X == 714 && Found.Y == 598 && !Found.Width);
	assert(!AcCore::FindUiWindowOptions(Options, 0x02).X);
	// The same position again changes nothing (no dirty module); a new one does.
	assert(!AcCore::SetUiWindowPosition(Options, 0x0A, 714, 598));
	assert(AcCore::SetUiWindowPosition(Options, 0x0A, 714, 600));
	assert(AcCore::SetUiWindowSize(Options, 0x0A, 310, 132));
	Found = AcCore::FindUiWindowOptions(Options, 0x0A);
	assert(Found.Y == 600 && Found.Width == 310 && Found.Height == 132);
	// A lower window id reuses the grown array.
	assert(AcCore::SetUiWindowPosition(Options, 0x0E, 904, 0) && AcCore::SetUiWindowPosition(Options, 0x02, 0, 35));
	assert(AcCore::FindUiWindowOptions(Options, 0x02).Y == 35 && AcCore::FindUiWindowOptions(Options, 0x0E).X == 904);
	assert(!AcCore::SetUiWindowPosition(Options, 0, 1, 1));

	// The edited archive survives the wire: encode, decode and read the same fields.
	Options.WireVersionHeader = 2;
	const std::vector<uint8_t> Bytes = AcCore::EncodeGameplayOptionsArchive(Options);
	FPlayerDescriptionGameplayOptions Decoded;
	size_t Consumed = 0;
	assert(AcCore::DecodeGameplayOptionsArchive(Bytes.data(), Bytes.size(), Decoded, Consumed) && Consumed == Bytes.size());
	Found = AcCore::FindUiWindowOptions(Decoded, 0x0A);
	assert(Found.X == 714 && Found.Y == 600 && Found.Width == 310 && Found.Height == 132);

	// Visibility and the two opacities are read as their wire types.
	AcCore::FPlayerDescriptionGameplayProperties& Radar =
		std::get<AcCore::FPlayerDescriptionGameplayProperties>(
			std::get<std::vector<AcCore::FPlayerDescriptionGameplayProperty>>(Decoded.Properties.Entries[0].Value)[0x0D].Value);
	Radar.Entries.push_back({0x1000008Au, 0x1000008Au, uint8_t{0}});
	Radar.Entries.push_back({0x10000080u, 0x10000080u, 0.5f});
	Found = AcCore::FindUiWindowOptions(Decoded, 0x0E);
	assert(Found.Visibility == 0 && Found.Opacity == 0.5f && !Found.InactiveOpacity);

	AcCore::FPlayerDescriptionOptions Player;
	assert(!AcCore::IsUiLocked(Player));
	Player.SecondaryOptions |= 0x01000000u;
	assert(AcCore::IsUiLocked(Player));
}

static void ReadsAndWritesLayoutFilesLikeRetail()
{
	// A file the 2015 client wrote at 1024 x 768 (two of its lines), with lines LoadScreenLayout skips: an unknown tag,
	// a tag without brackets and a line missing a number. Spacing follows the C library's scan.
	const std::string Text = "<TBAR> X:714 Y: 598 W: 310 H: 132\r\n"
		"<RADA> X:904 Y: 0 W: 120 H: 140\r\n"
		"<NOPE> X:1 Y: 2 W: 3 H: 4\r\n"
		"TBAR X:1 Y: 2 W: 3 H: 4\r\n"
		"<CHAT> X:0 Y: 668 W: 410\r\n"
		"  <VITS>   X: -5 Y:7  W:160 H:58";
	const std::vector<FUiLayoutFileEntry> Entries = AcCore::ParseUiLayoutFile(Text);
	assert(Entries.size() == 3);
	assert(Entries[0].ElementId == 0x10000603u && Entries[0].X == 714 && Entries[0].Y == 598 && Entries[0].Width == 310
		&& Entries[0].Height == 132);
	assert(Entries[1].ElementId == 0x100006D2u && Entries[1].X == 904);
	assert(Entries[2].ElementId == 0x100005FAu && Entries[2].X == -5 && Entries[2].Y == 7 && Entries[2].Height == 58);

	// Written back in the table's order (vitals before toolbar before radar), each line ending as the text file does.
	assert(AcCore::FormatUiLayoutFile(Entries) == "<VITS> X:-5 Y: 7 W: 160 H: 58\r\n"
		"<TBAR> X:714 Y: 598 W: 310 H: 132\r\n"
		"<RADA> X:904 Y: 0 W: 120 H: 140\r\n");
	assert(AcCore::GetUiLayoutFileWindows().size() == 16);

	assert(AcCore::MakeUiLayoutFileName("#auto", "ACEmulator", "+Futigofe", 1024, 768) == "UI-ACEmulator-+Futigofe-1024-768.txt");
	assert(AcCore::MakeUiLayoutFileName("", "ACEmulator", "+Futigofe", 1024, 768) == "UI-Default.txt");
	assert(AcCore::MakeUiLayoutFileName("raid", "ACEmulator", "+Futigofe", 1024, 768) == "raid.txt");
}

static FUiLayoutElement MakeWindow(uint32_t Id, int32_t X, int32_t Y, int32_t Width, int32_t Height)
{
	FUiLayoutElement Element;
	Element.Key = Id;
	Element.Id = Id;
	Element.Type = 3;
	Element.X = X;
	Element.Y = Y;
	Element.Width = Width;
	Element.Height = Height;
	Element.BaseState.IncorporationFlags = 0x1E;
	return Element;
}

static AcCore::FUiLayoutProperty Word(uint32_t Name, uint32_t Value)
{
	AcCore::FUiLayoutProperty Property;
	Property.Name = Name;
	Property.Word = Value;
	return Property;
}

static void PlacesGameplayWindows()
{
	// An 80 x 60 gameplay root: a window anchored to the bottom right (window 10), a hidden one (window 2) and an
	// element without a window id.
	FUiLayoutElement Root = MakeWindow(0x10000495u, 0, 0, 80, 60);
	Root.Edges = {1, 1, 1, 1};
	FUiLayoutElement Toolbar = MakeWindow(0x10000603u, 49, 50, 31, 10);
	Toolbar.Edges = {2, 2, 1, 1};
	Toolbar.BaseState.Properties = {Word(0x1000007E, 0x0A)};
	FUiLayoutElement Chat = MakeWindow(0x10000505u, 0, 3, 25, 10);
	Chat.BaseState.Properties = {Word(0x1000007E, 0x02), Word(0x3B, 1)};
	FUiLayoutElement Plain = MakeWindow(0x100004D1u, 0, 0, 4, 4);
	Root.Children = {Toolbar, Chat, Plain};
	AcCore::FUiPanel Panel;
	assert(Panel.Build(Root, 80, 60, 100, 70));
	const std::vector<AcCore::FUiGameplayWindow> Windows = AcCore::FindUiGameplayWindows(Panel);
	assert(Windows.size() == 2);
	const AcCore::FUiGameplayWindow& Bar = Windows[0].WindowId == 0x0A ? Windows[0] : Windows[1];
	const AcCore::FUiGameplayWindow& Floating = Windows[0].WindowId == 0x0A ? Windows[1] : Windows[0];
	// Edges 2 move the toolbar by the screen's extra 20 x 10 and keep its size.
	assert(Bar.ElementId == 0x10000603u && Bar.Box.Left == 69 && Bar.Box.Top == 60 && Bar.Box.Right == 100
		&& Bar.Box.Bottom == 70 && Bar.bShown);
	assert(Floating.WindowId == 0x02 && !Floating.bShown);

	// Defaults, then saved options, then a loaded layout file.
	FUiWindowOptions Saved;
	AcCore::FUiWindowPlacement Placement = AcCore::PlaceUiWindow(Bar, Saved, nullptr);
	assert(Placement.X == 69 && Placement.Y == 60 && Placement.Width == 31 && Placement.Height == 10 && Placement.bShown);
	Saved.X = 5;
	Placement = AcCore::PlaceUiWindow(Bar, Saved, nullptr);
	assert(Placement.X == 69);
	Saved.Y = 6;
	Saved.Height = 12;
	Placement = AcCore::PlaceUiWindow(Bar, Saved, nullptr);
	assert(Placement.X == 5 && Placement.Y == 6 && Placement.Height == 10);
	Saved.Width = 31;
	Saved.Visibility = uint8_t{0};
	Placement = AcCore::PlaceUiWindow(Bar, Saved, nullptr);
	assert(Placement.Height == 12 && !Placement.bShown);
	const FUiLayoutFileEntry File{0x10000603u, 1, 2, 31, 13};
	Placement = AcCore::PlaceUiWindow(Bar, Saved, &File);
	assert(Placement.X == 1 && Placement.Y == 2 && Placement.Height == 13 && !Placement.bShown);
	Saved.Visibility = uint8_t{1};
	assert(AcCore::PlaceUiWindow(Floating, Saved, nullptr).bShown);
}

static void LoadsAndSavesTheWholeLayout()
{
	// Two windows at their default boxes; the radar saved as hidden, and a layout file that moves and resizes the toolbar.
	const std::vector<AcCore::FUiGameplayWindow> Windows = {
		{0x10000603u, 0x0A, {714, 668, 1024, 768}, true},
		{0x100006D2u, 0x0E, {904, 0, 1024, 140}, true},
	};
	FPlayerDescriptionGameplayOptions Saved;
	assert(AcCore::SetUiWindowPosition(Saved, 0x0E, 900, 4));
	const std::vector<FUiLayoutFileEntry> File = AcCore::ParseUiLayoutFile("<TBAR> X:714 Y: 598 W: 310 H: 132\r\n");

	// No options yet (before the PlayerDescription): the defaults.
	std::vector<AcCore::FUiWindowPlacement> Placements = AcCore::PlaceUiGameplayWindows(Windows, nullptr, {});
	assert(Placements.size() == 2 && Placements[0].Y == 668 && Placements[1].X == 904);
	// Saved options, then the file on top of them for the windows it names.
	Placements = AcCore::PlaceUiGameplayWindows(Windows, &Saved, File);
	assert(Placements[0].Y == 598 && Placements[0].Height == 132 && Placements[1].X == 900 && Placements[1].Y == 4);

	// The automatic file opened at login: no window reads its saved geometry, so the radar keeps its default box.
	const std::vector<AcCore::FUiWindowPlacement> FileOnly = AcCore::PlaceUiGameplayWindows(Windows, &Saved, File, true);
	assert(FileOnly[0].Y == 598 && FileOnly[1].X == 904 && FileOnly[1].Y == 0);

	// Loading the file stores its boxes in the options, as the windows' own ResizeTo and MoveTo do; again changes nothing.
	assert(AcCore::StoreUiLayoutFile(Saved, Windows, File));
	const FUiWindowOptions Toolbar = AcCore::FindUiWindowOptions(Saved, 0x0A);
	assert(Toolbar.X == 714 && Toolbar.Y == 598 && Toolbar.Width == 310 && Toolbar.Height == 132);
	assert(!AcCore::StoreUiLayoutFile(Saved, Windows, File));

	// Saving writes every window's current box in the file's order.
	assert(AcCore::FormatUiLayoutFile(AcCore::CaptureUiLayoutFile(Windows, Placements)) ==
		"<TBAR> X:714 Y: 598 W: 310 H: 132\r\n<RADA> X:900 Y: 4 W: 120 H: 140\r\n");
}

static void KeepsVisibilityOnlyForItsEightWindows()
{
	// The main chat, the floating chats, the toolbar, the indicators and the power bar; not the panels or the radar.
	for (const uint32_t WindowId : {0x02u, 0x03u, 0x04u, 0x05u, 0x08u, 0x0Au, 0x0Cu, 0x0Du})
	{
		assert(AcCore::IsUiWindowVisibilityKept(WindowId));
	}
	for (const uint32_t WindowId : {0x00u, 0x06u, 0x07u, 0x09u, 0x0Bu, 0x0Eu, 0x0Fu, 0x10u, 0x11u})
	{
		assert(!AcCore::IsUiWindowVisibilityKept(WindowId));
	}

	// A kept window shows and hides by its saved visibility; the radar and the panels window keep their defaults.
	const AcCore::FUiGameplayWindow Toolbar{0x10000603u, 0x0A, {714, 668, 1024, 768}, true};
	const AcCore::FUiGameplayWindow Floating{0x10000505u, 0x02, {0, 35, 250, 139}, false};
	const AcCore::FUiGameplayWindow Radar{0x100006D2u, 0x0E, {904, 0, 1024, 140}, true};
	const AcCore::FUiGameplayWindow Panels{0x100005FFu, 0x09, {714, 268, 1024, 640}, false};
	FUiWindowOptions Hidden;
	Hidden.Visibility = uint8_t{0};
	FUiWindowOptions Shown;
	Shown.Visibility = uint8_t{1};
	assert(!AcCore::PlaceUiWindow(Toolbar, Hidden, nullptr).bShown);
	assert(AcCore::PlaceUiWindow(Floating, Shown, nullptr).bShown);
	assert(AcCore::PlaceUiWindow(Radar, Hidden, nullptr).bShown);
	assert(!AcCore::PlaceUiWindow(Panels, Shown, nullptr).bShown);

	// SetUiWindowVisibility creates the field as a byte and reports changes only.
	FPlayerDescriptionGameplayOptions Options;
	assert(AcCore::SetUiWindowVisibility(Options, 0x03, true));
	assert(AcCore::FindUiWindowOptions(Options, 0x03).Visibility == 1);
	assert(!AcCore::SetUiWindowVisibility(Options, 0x03, true));
	assert(AcCore::SetUiWindowVisibility(Options, 0x03, false));
	assert(AcCore::SetUiWindowVisibility(Options, 0x0A, true));
	assert(!AcCore::SetUiWindowVisibility(Options, 0, true));

	// Placing the whole layout reads the stored values for kept windows only.
	assert(AcCore::SetUiWindowVisibility(Options, 0x0E, false) && AcCore::SetUiWindowVisibility(Options, 0x09, true));
	const std::vector<AcCore::FUiWindowPlacement> Placements =
		AcCore::PlaceUiGameplayWindows({Toolbar, Floating, Radar, Panels}, &Options, {}, true);
	assert(Placements[0].bShown && !Placements[1].bShown && Placements[2].bShown && !Placements[3].bShown);

	// The byte survives the wire.
	Options.WireVersionHeader = 2;
	const std::vector<uint8_t> Bytes = AcCore::EncodeGameplayOptionsArchive(Options);
	FPlayerDescriptionGameplayOptions Decoded;
	size_t Consumed = 0;
	assert(AcCore::DecodeGameplayOptionsArchive(Bytes.data(), Bytes.size(), Decoded, Consumed) && Consumed == Bytes.size());
	assert(AcCore::FindUiWindowOptions(Decoded, 0x03).Visibility == 0);
	assert(AcCore::FindUiWindowOptions(Decoded, 0x0A).Visibility == 1);
	assert(!AcCore::FindUiWindowOptions(Decoded, 0x02).Visibility);
}

static void LeavesTheSavedThreeDViewBox()
{
	// #7342: a 3D view box stored at 1920 x 1080 (by another client, or an older build) must not shrink the 3D view on a
	// 4K screen; the 3D view never reads the module, so it takes its layout box. A layout file still places it.
	const AcCore::FUiGameplayWindow SmartBox{0x1000049Au, 0x10, {0, 0, 3840, 2128}, true};
	const AcCore::FUiGameplayWindow Radar{0x100006D2u, 0x0E, {3720, 0, 3840, 140}, true};
	assert(!AcCore::IsUiWindowBoxKept(0x10) && AcCore::IsUiWindowBoxKept(0x0E) && AcCore::IsUiWindowBoxKept(0x08));
	FPlayerDescriptionGameplayOptions Saved;
	assert(AcCore::SetUiWindowPosition(Saved, 0x10, 0, 0) && AcCore::SetUiWindowSize(Saved, 0x10, 1918, 1080));
	assert(AcCore::SetUiWindowPosition(Saved, 0x0E, 900, 4));
	std::vector<AcCore::FUiWindowPlacement> Placements = AcCore::PlaceUiGameplayWindows({SmartBox, Radar}, &Saved, {});
	assert(Placements[0].X == 0 && Placements[0].Y == 0 && Placements[0].Width == 3840 && Placements[0].Height == 2128);
	assert(Placements[1].X == 900 && Placements[1].Y == 4);
	const std::vector<FUiLayoutFileEntry> File = AcCore::ParseUiLayoutFile("<SBOX> X:0 Y: 0 W: 1600 H: 900\r\n");
	Placements = AcCore::PlaceUiGameplayWindows({SmartBox, Radar}, &Saved, File);
	assert(Placements[0].Width == 1600 && Placements[0].Height == 900);
	// Loading that file stores nothing for the 3D view, as its ResizeTo and MoveTo store nothing.
	FPlayerDescriptionGameplayOptions Empty;
	assert(!AcCore::StoreUiLayoutFile(Empty, {SmartBox, Radar}, File));
	assert(!AcCore::FindUiWindowOptions(Empty, 0x10).Width);
}

static void KeepsChatOptionsLikeTheChatPage()
{
	// A filter is stored whole in the window's struct; the window's other fields survive.
	FPlayerDescriptionGameplayOptions Options;
	assert(AcCore::SetUiWindowPosition(Options, 0x03, 10, 20));
	assert(AcCore::SetUiWindowChatTextFilter(Options, 0x03, 0x40C00u));
	assert(!AcCore::SetUiWindowChatTextFilter(Options, 0x03, 0x40C00u));
	assert(!AcCore::SetUiWindowChatTextFilter(Options, 0, 1u));
	assert(AcCore::FindUiWindowOptions(Options, 0x03).ChatTextFilter == 0x40C00u);
	assert(AcCore::FindUiWindowOptions(Options, 0x03).X == 10);
	assert(!AcCore::FindUiWindowOptions(Options, 0x02).ChatTitle);
	assert(AcCore::SetUiWindowChatTitle(Options, 0x02, u"Loot window"));
	assert(!AcCore::SetUiWindowChatTitle(Options, 0x02, u"Loot window"));
	assert(!AcCore::SetUiWindowChatTitle(Options, 0x08, u"Main"));
	assert(!AcCore::SetUiWindowChatTitle(Options, 0x02, u""));
	assert(!AcCore::SetUiWindowChatTitle(Options, 0x02, std::u16string(99, u'A')));
	assert(AcCore::SetUiWindowChatTitle(Options, 0x05, std::u16string(98, u'A')));

	// A row toggle sets or clears only that row's bits: Society's high bit and the other rows' bits survive.
	const uint64_t Mask = AcCore::GetUiChatFilterDefault(0x08) | 0x100000000ull;
	const uint64_t Combat = 0x600040u;
	uint64_t Toggled = AcCore::ToggleUiChatFilterRow(Mask, Combat, false);
	assert(Toggled == (Mask & ~Combat));
	assert(AcCore::FindUiChatFilterRowState(Toggled, Combat) == AcCore::EUiChatFilterRowState::Off);
	Toggled = AcCore::ToggleUiChatFilterRow(Toggled, Combat, true);
	assert(Toggled == Mask);
	assert(AcCore::FindUiChatFilterRowState(0x40u, Combat) == AcCore::EUiChatFilterRowState::Partial);
	assert(AcCore::FindUiChatFilterRowState(Toggled, Combat) == AcCore::EUiChatFilterRowState::On);
	// The page's defaults, and the one row only the floating chats show.
	assert(AcCore::GetUiChatFilterDefault(0x02) == 0x101Cu && AcCore::GetUiChatFilterDefault(0x05) == 0x78000000u);
	assert(AcCore::GetUiChatFilterDefault(0x0A) == 0u);
	const std::vector<AcCore::FUiChatFilterRow>& Rows = AcCore::GetUiChatFilterRows();
	assert(Rows.size() == 13 && Rows[0].bFloatingOnly && !Rows[1].bFloatingOnly);

	// The global opacities live at the archive's top level, apart from any window's struct.
	assert(!AcCore::FindUiChatOpacity(Options).Resting && !AcCore::FindUiChatOpacity(Options).Active);
	assert(AcCore::SetUiChatOpacity(Options, 0.25f, 0.75f));
	assert(!AcCore::SetUiChatOpacity(Options, 0.25f, 0.75f));
	assert(!AcCore::FindUiWindowOptions(Options, 0x03).Opacity);
	Options.WireVersionHeader = 2;
	const std::vector<uint8_t> Bytes = AcCore::EncodeGameplayOptionsArchive(Options);
	FPlayerDescriptionGameplayOptions Decoded;
	size_t Consumed = 0;
	assert(AcCore::DecodeGameplayOptionsArchive(Bytes.data(), Bytes.size(), Decoded, Consumed) && Consumed == Bytes.size());
	const AcCore::FUiSavedChatOpacity Saved = AcCore::FindUiChatOpacity(Decoded);
	assert(Saved.Resting == 0.25f && Saved.Active == 0.75f);
	assert(AcCore::FindUiWindowOptions(Decoded, 0x03).ChatTextFilter == 0x40C00u);
	assert(AcCore::FindUiWindowOptions(Decoded, 0x02).ChatTitle == u"Loot window");
	assert(AcCore::FindUiWindowOptions(Decoded, 0x05).ChatTitle->size() == 98);

	// The setters keep resting at or below active: the value set wins and the other follows.
	AcCore::FUiChatOpacity Opacity{0.5f, 1.0f};
	AcCore::SetUiChatActiveOpacity(Opacity, 0.3f);
	assert(Opacity.Resting == 0.3f && Opacity.Active == 0.3f);
	AcCore::SetUiChatRestingOpacity(Opacity, 0.8f);
	assert(Opacity.Resting == 0.8f && Opacity.Active == 0.8f);

	// At login each saved value goes through its setter, resting first; a window without saved values keeps its own.
	const AcCore::FUiChatOpacity Floating{0.5f, 1.0f};
	Opacity = AcCore::ApplyUiChatOpacity(Floating, {});
	assert(Opacity.Resting == 0.5f && Opacity.Active == 1.0f);
	Opacity = AcCore::ApplyUiChatOpacity(Floating, Saved);
	assert(Opacity.Resting == 0.25f && Opacity.Active == 0.75f);
	Opacity = AcCore::ApplyUiChatOpacity(Floating, {std::nullopt, 0.2f});
	assert(Opacity.Resting == 0.2f && Opacity.Active == 0.2f);

	// The page's values copied back: a value the source lacks goes, every other option stays.
	FPlayerDescriptionGameplayOptions Before;
	assert(AcCore::SetUiWindowChatTextFilter(Before, 0x02, 0x101Cu));
	FPlayerDescriptionGameplayOptions After = Before;
	assert(AcCore::SetUiWindowChatTextFilter(After, 0x02, 0x1018u));
	assert(AcCore::SetUiWindowChatTextFilter(After, 0x05, 0x8000000u));
	assert(AcCore::SetUiChatOpacity(After, 0.4f, 0.6f));
	assert(AcCore::SetUiWindowPosition(After, 0x05, 3, 4));
	assert(AcCore::CopyUiChatOptions(After, Before));
	assert(!AcCore::CopyUiChatOptions(After, Before));
	assert(AcCore::FindUiWindowOptions(After, 0x02).ChatTextFilter == 0x101Cu);
	assert(!AcCore::FindUiWindowOptions(After, 0x05).ChatTextFilter && AcCore::FindUiWindowOptions(After, 0x05).X == 3);
	assert(!AcCore::FindUiChatOpacity(After).Resting && !AcCore::FindUiChatOpacity(After).Active);
}

int main()
{
	KeepsWindowOptionsLikeThePlayerModule();
	ReadsAndWritesLayoutFilesLikeRetail();
	PlacesGameplayWindows();
	LoadsAndSavesTheWholeLayout();
	KeepsVisibilityOnlyForItsEightWindows();
	LeavesTheSavedThreeDViewBox();
	KeepsChatOptionsLikeTheChatPage();
	return 0;
}
