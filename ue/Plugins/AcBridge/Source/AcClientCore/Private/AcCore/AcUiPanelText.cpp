#include "AcCore/AcUiPanel.h"

#include <algorithm>

// Static labels, text logs and the editable caret. Logs wrap colored runs with GlyphList's rules;
// labels keep their authored margins, justification and truncation when code colors a range.
namespace AcCore
{
	static constexpr uint32_t PropertyText = 0x17;
	static constexpr uint32_t PropertyTruncationTrailer = 0xC7;
	static constexpr uint32_t PropertyTruncationTooltip = 0xD0;
	static constexpr uint32_t TypeText = 0x0C;
	static constexpr uint32_t PropertyHorizontalJustification = 0x14;
	static constexpr uint32_t PropertyVerticalJustification = 0x15;
	static constexpr uint32_t PropertyFonts = 0x1A;
	static constexpr uint32_t PropertyFontColors = 0x1B;
	static constexpr uint32_t PropertyTagColors = 0x1D;
	static constexpr uint32_t PropertyOutline = 0x21;
	static constexpr uint32_t PropertyOutlineColor = 0x22;
	static constexpr uint32_t PropertyLeftMargin = 0x23;
	static constexpr uint32_t PropertyRightMargin = 0x24;
	static constexpr uint32_t PropertyTopMargin = 0x25;
	static constexpr uint32_t PropertyBottomMargin = 0x26;
	static constexpr uint32_t PropertyMaxWidth = 0x3D;
	static constexpr uint32_t JustifyCenter = 1;
	static constexpr uint32_t JustifyLeft = 2;
	static constexpr uint32_t JustifyRight = 3;
	static constexpr uint32_t JustifyTop = 4;
	static constexpr uint32_t JustifyBottom = 5;
	static constexpr uint32_t DefaultFont = 0x40000002;
	static constexpr uint32_t DefaultTagColor = 0xFF00B200u;
	static constexpr uint32_t DefaultChatColor = 0xFF80FF7Fu;
	static constexpr uint32_t DefaultTextColor = 0xFFFFFFFFu;
	static constexpr uint32_t DefaultOutlineColor = 0xFF000000u;
	// ChatInterface trims a log past this many characters back to the kept count.
	static constexpr size_t LogCharacterCap = 10000;
	static constexpr size_t LogCharacterKeep = 7500;

	bool FUiPanel::IsForegroundText(size_t Index, const FUiPanelTextLayer& TextLayer) const
	{
		if (TextLayer.ForegroundRootCount == 0)
		{
			return false;
		}
		const uint32_t* First = TextLayer.ForegroundRoots;
		const uint32_t* End = First + TextLayer.ForegroundRootCount;
		for (; Index < Nodes.size(); Index = Nodes[Index].Parent)
		{
			if (std::find(First, End, Nodes[Index].Element->Id) != End)
			{
				return true;
			}
		}
		return false;
	}

	uint32_t GetChatTextColor(uint32_t TextType)
	{
		switch (TextType)
		{
		case 2:
			return 0xFFFFFFFFu;
		case 3:
		case 10:
		case 19:
		case 31:
			return 0xFFFFFF3Fu;
		case 4:
		case 11:
			return 0xFFD2D264u;
		case 5:
			return 0xFFFF7FFFu;
		case 6:
		case 15:
		case 21:
			return 0xFFFF3F3Fu;
		case 7:
		case 17:
			return 0xFF3FBFFFu;
		case 8:
		case 9:
			return 0xFFFF9696u;
		case 12:
			return 0xFFD2D2C7u;
		case 13:
			return 0xFF3FDCDCu;
		case 14:
		case 27:
		case 28:
		case 29:
		case 30:
		case 32:
			return 0xFFB4DCF0u;
		case 18:
		case 33:
			return 0xFFEE921Eu;
		case 22:
			return 0xFFF57572u;
		case 26:
			return 0xFFFF0000u;
		default:
			return DefaultChatColor;
		}
	}

	static bool IsLogWhitespace(char16_t CodeUnit)
	{
		return CodeUnit == u'\t' || CodeUnit == u'\r' || CodeUnit == u' ';
	}

	static bool IsEastAsian(char16_t CodeUnit)
	{
		return (CodeUnit >= 0x1100 && CodeUnit <= 0x11FF) || (CodeUnit >= 0x3000 && CodeUnit <= 0xD7AF) ||
			(CodeUnit >= 0xF900 && CodeUnit <= 0xFAFF) || (CodeUnit >= 0xFF00 && CodeUnit <= 0xFFDC);
	}

	static bool IsNoLineStart(char16_t CodeUnit)
	{
		switch (CodeUnit)
		{
		case u'!':
		case u')':
		case u',':
		case u'.':
		case u'?':
		case 0x3001:
		case 0x3002:
		case 0x30FC:
		case 0xFF01:
		case 0xFF09:
		case 0xFF1F:
		case 0xFF70:
		case 0xFF9E:
		case 0xFF9F:
			return true;
		default:
			return false;
		}
	}

	// LinebreakUtils' rule for a break before Current: after a line feed always; otherwise after white space or
	// beside an East Asian character, unless Current may not start a line or Previous may not end one.
	static bool CanBreakBefore(char16_t Previous, char16_t Current)
	{
		if (Previous == u'\n')
		{
			return true;
		}
		const bool bOpportunity = IsLogWhitespace(Previous) || IsEastAsian(Previous) || IsEastAsian(Current);
		return bOpportunity && !IsNoLineStart(Current) && Previous != u'(' && Previous != 0xFF08;
	}

	// Bearings and width as a byte. WrapLog trims line feeds at breaks, then keeps the final line's full width.
	static int32_t LogAdvance(const FUiFont& Font, char16_t CodeUnit)
	{
		const FUiGlyph* Glyph = Font.FindGlyph(CodeUnit);
		return Glyph ? static_cast<uint8_t>(static_cast<uint8_t>(Glyph->BearingBefore) +
			static_cast<uint8_t>(Glyph->BearingAfter) + Glyph->Width) : 0;
	}

	// CalcJustification: the margin before, plus the content's place in the extent the margins leave.
	static int32_t Justify(uint32_t Mode, int64_t Visible, int64_t Scrollable, uint32_t MarginBefore,
		uint32_t MarginAfter, uint32_t Content)
	{
		const uint32_t Extent = static_cast<uint32_t>(std::max(Visible, Scrollable)) - MarginAfter - MarginBefore;
		uint32_t Offset = 0;
		if (Mode == JustifyCenter)
		{
			Offset = (Extent >> 1) - (Content >> 1);
		}
		else if (Mode == JustifyRight || Mode == JustifyBottom)
		{
			Offset = Extent - Content;
		}
		return static_cast<int32_t>(MarginBefore + Offset);
	}

	static FUiRect IntersectRect(const FUiRect& Left, const FUiRect& Right)
	{
		return {std::max(Left.Left, Right.Left), std::max(Left.Top, Right.Top), std::min(Left.Right, Right.Right),
			std::min(Left.Bottom, Right.Bottom)};
	}

	const FUiFont* FUiPanel::FindNodeFont(const FNode& Node, const FUiPanelResources& Resources) const
	{
		if (!Resources.FindFont)
		{
			return nullptr;
		}
		const FUiLayoutProperty* Fonts = FindProperty(Node, PropertyFonts);
		const FUiFont* Font = Fonts && !Fonts->Words.empty() && Fonts->Words[0] ? Resources.FindFont(Fonts->Words[0]) : nullptr;
		return Font ? Font : Resources.FindFont(DefaultFont);
	}

	// GlyphList::Recalculate over the log at the element's width less its margins, then the scrollable height.
	void FUiPanel::WrapLog(size_t Node)
	{
		FNode& Log = Nodes[Node];
		const auto Word = [&](uint32_t Name)
		{
			const FUiLayoutProperty* Property = FindProperty(Log, Name);
			return Property ? static_cast<int32_t>(Property->Word) : 0;
		};
		const int32_t Width = Log.Box.X1 - Log.Box.X0 + 1;
		const int32_t Available = Width - Word(PropertyLeftMargin) - Word(PropertyRightMargin);
		const int32_t GlyphHeight = static_cast<int32_t>(Log.LogFont->GetMetrics().MaxCharHeight);
		const std::vector<FLogGlyph>& Glyphs = Log.LogGlyphs;
		Log.LogLines.clear();
		int32_t Top = 0;
		const auto Emit = [&](size_t Start, int32_t LineWidth, int32_t LineHeight)
		{
			Log.LogLines.push_back({Start, LineWidth, LineHeight, Top});
			Top += LineHeight;
		};
		size_t LineStart = 0;
		int32_t LineWidth = 0;
		int32_t WordWidth = 0;
		int32_t LineHeight = 0;
		size_t BreakAt = 0;
		bool bHasBreak = false;
		int32_t BreakHeight = 0;
		for (size_t Current = 0; Current < Glyphs.size(); ++Current)
		{
			const char16_t Unit = Glyphs[Current].CodeUnit;
			const int32_t Advance = LogAdvance(*Log.LogFont, Unit);
			const bool bBlank = IsLogWhitespace(Unit) || Unit == u'\n';
			bool bForce = false;
			if (Current > LineStart && CanBreakBefore(Glyphs[Current - 1].CodeUnit, Unit))
			{
				BreakAt = Current;
				bHasBreak = true;
				BreakHeight = LineHeight;
				WordWidth = 0;
				bForce = Glyphs[Current - 1].CodeUnit == u'\n';
			}
			else if (!bBlank && WordWidth + Advance > Available && Current > LineStart)
			{
				// A word wider than the line splits at the first character that overflows.
				BreakAt = Current;
				bHasBreak = true;
				BreakHeight = LineHeight;
				WordWidth = 0;
			}
			LineWidth += Advance;
			WordWidth += Advance;
			const int32_t Visible = LineWidth - (bBlank ? Advance : 0);
			if (bHasBreak && (bForce || Visible > Available))
			{
				const char16_t Before = Glyphs[BreakAt - 1].CodeUnit;
				const int32_t Trimmed = IsLogWhitespace(Before) || Before == u'\n' ? LogAdvance(*Log.LogFont, Before) : 0;
				Emit(LineStart, LineWidth - WordWidth - Trimmed, BreakHeight);
				LineStart = BreakAt;
				LineWidth = WordWidth;
				LineHeight = 0;
				bHasBreak = false;
			}
			LineHeight = std::max(LineHeight, GlyphHeight);
		}
		if (!Glyphs.empty())
		{
			Emit(LineStart, LineWidth, LineHeight);
			if (Glyphs.back().CodeUnit == u'\n')
			{
				Emit(Glyphs.size(), 0, GlyphHeight);
			}
		}
		Log.ContentHeight = Top + Word(PropertyTopMargin) + Word(PropertyBottomMargin);
	}

	int32_t FUiPanel::GetLogLineAt(size_t Node, int32_t Y) const
	{
		const std::vector<FLogLine>& Lines = Nodes[Node].LogLines;
		for (size_t Line = 0; Line < Lines.size(); ++Line)
		{
			if (Y < Lines[Line].Top + Lines[Line].Height)
			{
				return static_cast<int32_t>(Line);
			}
		}
		return Lines.empty() ? -1 : static_cast<int32_t>(Lines.size() - 1);
	}

	// IsAtVerticalEnd: an empty log, or its last character's line in view.
	bool FUiPanel::IsLogAtEnd(size_t Node) const
	{
		const FNode& Log = Nodes[Node];
		if (Log.LogGlyphs.empty() || Log.LogLines.empty())
		{
			return true;
		}
		const size_t Last = Log.LogGlyphs.size() - 1;
		const FLogLine* Line = &Log.LogLines.front();
		for (const FLogLine& Candidate : Log.LogLines)
		{
			if (Candidate.Start <= Last)
			{
				Line = &Candidate;
			}
		}
		const int32_t View = GetLogViewHeight(Log);
		const int32_t Cell = std::min(static_cast<int32_t>(Log.LogFont->GetMetrics().MaxCharHeight), View);
		return Log.ScrollOffset <= Line->Top && Line->Top + Cell <= Log.ScrollOffset + View;
	}

	int32_t FUiPanel::GetLogViewHeight(const FNode& Log) const
	{
		const FUiLayoutProperty* Top = FindProperty(Log, PropertyTopMargin);
		const FUiLayoutProperty* Bottom = FindProperty(Log, PropertyBottomMargin);
		return Log.Box.Y1 - Log.Box.Y0 + 1 - (Top ? static_cast<int32_t>(Top->Word) : 0)
			- (Bottom ? static_cast<int32_t>(Bottom->Word) : 0);
	}

	// ScrollToPosition at the end of the log: its last line's top, or that line's bottom at the view's bottom when
	// it is below the view, within the room the content has.
	void FUiPanel::PinLog(size_t Node)
	{
		FNode& Log = Nodes[Node];
		const int32_t View = GetLogViewHeight(Log);
		int32_t Offset = 0;
		if (!Log.LogLines.empty())
		{
			const FLogLine& Line = Log.LogLines.back();
			const int32_t Cell = std::min(static_cast<int32_t>(Log.LogFont->GetMetrics().MaxCharHeight), View);
			Offset = Log.ScrollOffset + View < Line.Top + Cell ? Line.Top + Line.Height - View : Line.Top;
		}
		SetClampedLogScroll(Node, Offset);
	}

	void FUiPanel::SetClampedLogScroll(size_t Node, int32_t Offset)
	{
		const FNode& Log = Nodes[Node];
		const int32_t Room = std::max(Log.ContentHeight - (Log.Box.Y1 - Log.Box.Y0 + 1), 0);
		const int32_t Clamped = std::clamp(Offset, 0, Room);
		SetListScroll(Node, Clamped, Room > 0 ? static_cast<float>(static_cast<double>(Clamped) / Room) : 0.0f);
	}

	bool FUiPanel::AppendLogLine(uint32_t ElementId, const std::vector<FUiTextRun>& Runs,
		const FUiPanelResources& Resources, bool& OutPinned)
	{
		OutPinned = false;
		FNode* Found = FindNode(ElementId);
		if (!Found || Found->Element->Type != TypeText)
		{
			return false;
		}
		const FUiFont* Font = Found->LogFont ? Found->LogFont : FindNodeFont(*Found, Resources);
		if (!Font)
		{
			return false;
		}
		const size_t Node = static_cast<size_t>(Found - Nodes.data());
		FNode& Log = Nodes[Node];
		Log.bHasLog = true;
		Log.bIsStreamingLog = true;
		Log.LogFont = Font;
		const FUiLayoutProperty* Tags = FindProperty(Log, PropertyTagColors);
		const uint32_t TagColor = Tags && !Tags->Words.empty() ? Tags->Words[0] : DefaultTagColor;
		// Lines are separated, not ended: the break takes the new line's colour (never a tag's).
		if (!Log.LogGlyphs.empty())
		{
			Log.LogGlyphs.push_back({u'\n', Runs.empty() ? DefaultChatColor : Runs.front().Color});
			WrapLog(Node);
		}
		const bool bAtEnd = IsLogAtEnd(Node);
		for (const FUiTextRun& Run : Runs)
		{
			const bool bRunTagged = Run.bTag || Run.PluginTag;
			const uint32_t Color = bRunTagged ? TagColor : Run.Color;
			for (char16_t Unit : Run.Text)
			{
				if (Unit == u'\n' || Font->ContainsCodeUnit(Unit))
				{
					const bool bGlyphTagged = bRunTagged && Unit != u'\n';
					Log.LogGlyphs.push_back({Unit, Color, bGlyphTagged, bGlyphTagged ? Run.PluginTag : nullptr});
				}
			}
		}
		size_t Removed = 0;
		int32_t RemovedHeight = 0;
		if (Log.LogGlyphs.size() > LogCharacterCap)
		{
			// The trimmed text's height, with the new line already in: the view keeps its place in what stays.
			WrapLog(Node);
			RemovedHeight = Log.ContentHeight;
			// TruncateChatLog: cut at a line feed within a tenth of the log before or after the cut, else exactly.
			const size_t Count = Log.LogGlyphs.size();
			const size_t Cut = Count - LogCharacterKeep;
			const size_t Reach = Count / 10;
			Removed = Cut;
			for (size_t Back = 0; Back < Reach && Back < Cut; ++Back)
			{
				if (Log.LogGlyphs[Cut - 1 - Back].CodeUnit == u'\n')
				{
					Removed = Cut - Back;
					break;
				}
			}
			if (Removed == Cut)
			{
				for (size_t Ahead = 0; Ahead < Reach && Cut + Ahead < Count; ++Ahead)
				{
					if (Log.LogGlyphs[Cut + Ahead].CodeUnit == u'\n')
					{
						Removed = Cut + Ahead + 1;
						break;
					}
				}
			}
			if (Log.LogGlyphs[Removed - 1].bTag)
			{
				// A truncated name no longer identifies the recipient, even though its tail still draws.
				for (size_t Position = Removed; Position < Count && Log.LogGlyphs[Position].bTag; ++Position)
				{
					Log.LogGlyphs[Position].bTag = false;
				}
			}
			Log.LogGlyphs.erase(Log.LogGlyphs.begin(), Log.LogGlyphs.begin() + static_cast<std::ptrdiff_t>(Removed));
			Log.SelectionAnchor -= std::min(Log.SelectionAnchor, Removed);
			Log.SelectionEnd -= std::min(Log.SelectionEnd, Removed);
		}
		const int32_t Offset = Log.ScrollOffset;
		WrapLog(Node);
		if (Removed)
		{
			RemovedHeight -= Log.ContentHeight;
		}
		if (bAtEnd)
		{
			PinLog(Node);
		}
		else
		{
			// The view keeps the text it showed: a trim moves it up by what went.
			SetClampedLogScroll(Node, Offset - RemovedHeight);
		}
		OutPinned = bAtEnd;
		return true;
	}

	bool FUiPanel::SetText(uint32_t ElementId, const std::u16string& Text)
	{
		FNode* Node = FindNode(ElementId);
		if (Node)
		{
			Node->Text = Text;
			Node->bHasText = true;
		}
		return Node != nullptr;
	}

	bool FUiPanel::SetWrappedText(uint32_t ElementId, const std::u16string& Text, const FUiPanelResources& Resources)
	{
		FNode* Found = FindNode(ElementId);
		return Found && SetWrappedTextAt(static_cast<size_t>(Found - Nodes.data()), Text, Resources);
	}

	bool FUiPanel::SetWrappedTextAt(size_t Node, std::u16string_view Text, const FUiPanelResources& Resources)
	{
		FNode& Wrapped = Nodes[Node];
		if (Wrapped.Element->Type != TypeText)
		{
			return false;
		}
		const FUiFont* Font = Wrapped.LogFont ? Wrapped.LogFont : FindNodeFont(Wrapped, Resources);
		if (!Font)
		{
			return false;
		}
		Wrapped.bHasLog = true;
		Wrapped.bIsStreamingLog = false;
		Wrapped.LogFont = Font;
		const FUiLayoutProperty* Colors = FindProperty(Wrapped, PropertyFontColors);
		const uint32_t Color = Colors && !Colors->Words.empty() ? Colors->Words[0] : DefaultTextColor;
		Wrapped.LogGlyphs.clear();
		Wrapped.SelectionAnchor = 0;
		Wrapped.SelectionEnd = 0;
		for (char16_t Unit : Text)
		{
			if (Unit == u'\n' || Font->ContainsCodeUnit(Unit))
			{
				Wrapped.LogGlyphs.push_back({Unit, Color});
			}
		}
		WrapLog(Node);
		SetListScroll(Node, 0, 0.0f);
		return true;
	}

	void FUiPanel::FitListText(size_t Node, const FUiPanelResources& Resources)
	{
		constexpr uint32_t FitTextProperty = 0x29;
		constexpr uint32_t TextProperty = 0x17;
		FNode& Row = Nodes[Node];
		const FUiLayoutProperty* Fit = FindProperty(Row, FitTextProperty);
		const FUiLayoutProperty* Text = Fit && Fit->Word ? FindProperty(Row, TextProperty) : nullptr;
		if (Text && !Text->InlineText.empty() && SetWrappedTextAt(Node, Text->InlineText, Resources))
		{
			Resize(Node, Row.Box.X1 - Row.Box.X0 + 1, std::max(1, Row.ContentHeight));
		}
	}

	bool FUiPanel::SetFittedTooltipText(uint32_t ElementId, const std::u16string& Text,
		const FUiPanelResources& Resources)
	{
		FNode* Label = FindNode(ElementId);
		if (!Label || Label == &Nodes.front() || Label->Element->Type != TypeText)
		{
			return false;
		}
		const FBox& Original = Label->Original;
		const FBox& Frame = Nodes.front().Original;
		const int32_t PaddingX = (Frame.X1 - Frame.X0) - (Original.X1 - Original.X0);
		const int32_t PaddingY = (Frame.Y1 - Frame.Y0) - (Original.Y1 - Original.Y0);
		const FUiLayoutProperty* Limit = FindProperty(*Label, PropertyMaxWidth);
		const int32_t MaxWidth = Limit ? static_cast<int32_t>(Limit->Word) : Original.X1 - Original.X0 + 1;
		if (!ResizeElement(ElementId, MaxWidth, Original.Y1 - Original.Y0 + 1) ||
			!SetWrappedText(ElementId, Text, Resources))
		{
			return false;
		}
		int32_t LineWidth = 0;
		for (const FLogLine& Line : Label->LogLines)
		{
			LineWidth = std::max(LineWidth, Line.Width);
		}
		const FUiLayoutProperty* Left = FindProperty(*Label, PropertyLeftMargin);
		const FUiLayoutProperty* Right = FindProperty(*Label, PropertyRightMargin);
		const int32_t Margins = (Left ? static_cast<int32_t>(Left->Word) : 0) +
			(Right ? static_cast<int32_t>(Right->Word) : 0);
		const int32_t Width = std::clamp(LineWidth + Margins, 1, MaxWidth);
		const int32_t Height = std::max(Label->ContentHeight, 1);
		return ResizeRoot(Width + PaddingX, Height + PaddingY) && ResizeElement(ElementId, Width, Height);
	}

	std::optional<int32_t> FUiPanel::GetTextScrollHeight(uint32_t ElementId) const
	{
		for (const FNode& Node : Nodes)
		{
			if (Node.Element->Id == ElementId)
			{
				return Node.bHasLog ? std::optional<int32_t>(Node.ContentHeight) : std::nullopt;
			}
		}
		return std::nullopt;
	}

	bool FUiPanel::SetLogFont(uint32_t ElementId, uint32_t FontId, const FUiPanelResources& Resources)
	{
		FNode* Log = FindNode(ElementId);
		const FUiFont* Font = Resources.FindFont ? Resources.FindFont(FontId) : nullptr;
		if (!Log || Log->Element->Type != TypeText || !Font || Font == Log->LogFont)
		{
			return false;
		}
		const size_t Node = static_cast<size_t>(Log - Nodes.data());
		Log->LogFont = Font;
		if (Log->bHasLog)
		{
			WrapLog(Node);
			SetClampedLogScroll(Node, Log->ScrollOffset);
		}
		return true;
	}

	bool FUiPanel::ClearLog(uint32_t ElementId)
	{
		FNode* Found = FindNode(ElementId);
		if (!Found || !Found->bHasLog)
		{
			return false;
		}
		const size_t Node = static_cast<size_t>(Found - Nodes.data());
		Nodes[Node].LogGlyphs.clear();
		Nodes[Node].SelectionAnchor = 0;
		Nodes[Node].SelectionEnd = 0;
		WrapLog(Node);
		SetListScroll(Node, 0, 0.0f);
		return true;
	}

	bool FUiPanel::ScrollLogToEnd(uint32_t ElementId)
	{
		FNode* Found = FindNode(ElementId);
		if (!Found || !Found->bHasLog)
		{
			return false;
		}
		PinLog(static_cast<size_t>(Found - Nodes.data()));
		return true;
	}

	bool FUiPanel::IsLogFollowingEnd(uint32_t ElementId) const
	{
		for (size_t Index = 0; Index < Nodes.size(); ++Index)
		{
			const FNode& Node = Nodes[Index];
			if (Node.Element->Id == ElementId && Node.bIsStreamingLog)
			{
				return IsLogAtEnd(Index);
			}
		}
		return false;
	}

	bool FUiPanel::SetTextCaret(uint32_t ElementId, std::optional<size_t> CaretIndex)
	{
		FNode* Found = FindNode(ElementId);
		if (!Found || Found->Element->Type != TypeText)
		{
			return false;
		}
		Found->Caret = CaretIndex;
		if (CaretIndex && Found->bHasLog && !Found->bIsStreamingLog && !Found->LogLines.empty())
		{
			const auto AfterLine = std::upper_bound(Found->LogLines.begin(), Found->LogLines.end(), *CaretIndex,
				[](size_t Character, const FLogLine& Line) { return Character < Line.Start; });
			const FLogLine& Line = *(AfterLine - 1);
			const int32_t Top = Found->ScrollOffset;
			const int32_t Bottom = Top + GetLogViewHeight(*Found);
			int32_t Desired = Top;
			if (Line.Top < Top)
			{
				Desired = Line.Top;
			}
			else if (Line.Top + Line.Height > Bottom)
			{
				Desired = Line.Top + Line.Height - GetLogViewHeight(*Found);
			}
			SetClampedLogScroll(static_cast<size_t>(Found - Nodes.data()), Desired);
		}
		return true;
	}

	std::optional<size_t> FUiPanel::FindWrappedTextCaretAt(uint32_t ElementId, int32_t X, int32_t Y) const
	{
		FUiRect Box{};
		const size_t Index = FindVisibleLog(ElementId, X, Y, false, Box, false);
		if (Index == Nodes.size())
		{
			return std::nullopt;
		}
		return FindLogPosition(Index, Box, X, Y);
	}

	std::optional<size_t> FUiPanel::MoveWrappedTextCaret(uint32_t ElementId, size_t CaretIndex, int32_t Lines) const
	{
		const auto Found = std::find_if(Nodes.begin(), Nodes.end(), [ElementId](const FNode& Node)
		{
			return Node.Element->Id == ElementId;
		});
		if (Found == Nodes.end() || !Found->bHasLog || Found->bIsStreamingLog || Found->LogLines.empty() || !Found->LogFont)
		{
			return std::nullopt;
		}
		const FNode& Log = *Found;
		const size_t Caret = std::min(CaretIndex, Log.LogGlyphs.size());
		// The caret's line as DrawLog places it: the last line starting at or before it.
		const auto After = std::upper_bound(Log.LogLines.begin(), Log.LogLines.end(), Caret,
			[](size_t Character, const FLogLine& Line) { return Character < Line.Start; });
		const int64_t LineIndex = (After - Log.LogLines.begin()) - 1;
		const int64_t Target = LineIndex + Lines;
		if (Target < 0 || Target >= static_cast<int64_t>(Log.LogLines.size()))
		{
			return std::nullopt;
		}
		// In the element's own pixels: the caret's pen on its line, then the same place on the target line.
		const FUiRect Box{0, 0, Log.Box.X1 - Log.Box.X0 + 1, Log.Box.Y1 - Log.Box.Y0 + 1};
		const FLogPlacement Placement = PlaceLog(Log, Box);
		const FLogLine& Line = Log.LogLines[static_cast<size_t>(LineIndex)];
		int32_t X = Placement.GetLineLeft(Line.Width);
		for (size_t Position = Line.Start; Position < Caret; ++Position)
		{
			X += LogAdvance(*Log.LogFont, Log.LogGlyphs[Position].CodeUnit);
		}
		const int32_t Y = Placement.Top + Log.LogLines[static_cast<size_t>(Target)].Top;
		return FindLogPosition(static_cast<size_t>(Found - Nodes.begin()), Box, X, Y);
	}

	int32_t FUiPanel::FLogPlacement::GetLineLeft(int32_t LineWidth) const
	{
		return Left + Justify(HorizontalMode, Width, ScrollWidth, MarginLeft, MarginRight, static_cast<uint32_t>(LineWidth));
	}

	FUiPanel::FLogPlacement FUiPanel::PlaceLog(const FNode& Node, const FUiRect& Box) const
	{
		const auto Word = [&](uint32_t Name, uint32_t Default)
		{
			const FUiLayoutProperty* Property = FindProperty(Node, Name);
			return Property ? Property->Word : Default;
		};
		const uint32_t MarginLeft = Word(PropertyLeftMargin, 0);
		const uint32_t MarginRight = Word(PropertyRightMargin, 0);
		const uint32_t MarginTop = Word(PropertyTopMargin, 0);
		const uint32_t MarginBottom = Word(PropertyBottomMargin, 0);
		int32_t WidestLine = 0;
		for (const FLogLine& Line : Node.LogLines)
		{
			WidestLine = std::max(WidestLine, Line.Width);
		}
		const int64_t Height = Box.Bottom - Box.Top;
		const uint32_t FontHeight = Node.LogFont->GetMetrics().MaxCharHeight;
		const int32_t Top = Box.Top - Node.ScrollOffset + Justify(Word(PropertyVerticalJustification, JustifyTop), Height,
			Node.ContentHeight, MarginTop, MarginBottom, std::max<uint32_t>(FontHeight, static_cast<uint32_t>(Node.ContentHeight)));
		return {Box.Left, Top, Box.Right - Box.Left, int64_t{WidestLine} + MarginLeft + MarginRight,
			MarginLeft, MarginRight, Word(PropertyHorizontalJustification, JustifyLeft)};
	}

	size_t FUiPanel::FindLogPosition(size_t Index, const FUiRect& Box, int32_t X, int32_t Y, bool bCaret) const
	{
		const FNode& Log = Nodes[Index];
		const FLogPlacement Placement = PlaceLog(Log, Box);
		const int32_t LocalY = Y - Placement.Top;
		const size_t LineIndex = static_cast<size_t>(GetLogLineAt(Index, LocalY));
		const FLogLine& Line = Log.LogLines[LineIndex];
		const bool bHasNextLine = LineIndex + 1 < Log.LogLines.size();
		const size_t End = bHasNextLine ? Log.LogLines[LineIndex + 1].Start : Log.LogGlyphs.size();
		int32_t Pixels = X - Placement.GetLineLeft(Line.Width);
		if (!bCaret && (Pixels < 0 || Pixels >= Line.Width || LocalY < Line.Top || LocalY >= Line.Top + Line.Height))
		{
			return Log.LogGlyphs.size();
		}
		if (Pixels > Line.Width)
		{
			if (bHasNextLine && End > Line.Start)
			{
				const char16_t Last = Log.LogGlyphs[End - 1].CodeUnit;
				// Keep log selection on this line. An editing caret can go after its last visible glyph.
				if (Log.bIsStreamingLog || Last == u'\n' || IsLogWhitespace(Last))
				{
					return End - 1;
				}
			}
			return End;
		}
		for (size_t Position = Line.Start; Position < End; ++Position)
		{
			const char16_t Unit = Log.LogGlyphs[Position].CodeUnit;
			const int32_t Advance = LogAdvance(*Log.LogFont, Unit);
			if (Unit == u'\n' || (bCaret ? Pixels <= Advance / 2 : Pixels < Advance))
			{
				return Position;
			}
			Pixels -= Advance;
		}
		return End;
	}

	size_t FUiPanel::FindVisibleLog(uint32_t ElementId, int32_t X, int32_t Y, bool bAllowOutside, FUiRect& OutBox,
		bool bStreaming) const
	{
		size_t Found = Nodes.size();
		VisitShown([&](size_t Index, const FUiRect& Box, const FUiRect& Clip)
		{
			const FNode& Log = Nodes[Index];
			const bool bInside = X >= Clip.Left && X < Clip.Right && Y >= Clip.Top && Y < Clip.Bottom;
			if (Found == Nodes.size() && Log.Element->Id == ElementId && Log.bHasLog && Log.bIsStreamingLog == bStreaming &&
				!Log.LogLines.empty() && (bAllowOutside || bInside))
			{
				Found = Index;
				OutBox = Box;
			}
		});
		return Found;
	}

	bool FUiPanel::SelectLogAt(uint32_t ElementId, int32_t X, int32_t Y, bool bExtend)
	{
		FUiRect Box{};
		const size_t Index = FindVisibleLog(ElementId, X, Y, bExtend, Box);
		if (Index == Nodes.size())
		{
			return false;
		}
		FNode& Log = Nodes[Index];
		Log.SelectionEnd = FindLogPosition(Index, Box, X, Y);
		if (!bExtend)
		{
			Log.SelectionAnchor = Log.SelectionEnd;
		}
		const auto After = std::upper_bound(Log.LogLines.begin(), Log.LogLines.end(), Log.SelectionEnd,
			[](size_t Position, const FLogLine& Line) { return Position < Line.Start; });
		const FLogLine& Line = *(After - 1);
		const int32_t View = GetLogViewHeight(Log);
		const int32_t Cell = std::min(static_cast<int32_t>(Log.LogFont->GetMetrics().MaxCharHeight), View);
		if (Line.Top < Log.ScrollOffset || Line.Top + Cell > Log.ScrollOffset + View)
		{
			// Retail shows the cursor's line if the drag reaches outside the visible rows.
			const int32_t Offset = Line.Top < Log.ScrollOffset ? Line.Top : Line.Top + Line.Height - View;
			SetClampedLogScroll(Index, Offset);
		}
		return true;
	}

	bool FUiPanel::ClearLogSelection(uint32_t ElementId)
	{
		FNode* Log = FindNode(ElementId);
		if (!Log || Log->SelectionAnchor == Log->SelectionEnd)
		{
			return false;
		}
		Log->SelectionAnchor = Log->SelectionEnd;
		return true;
	}

	std::u16string FUiPanel::GetLogSelectionText(uint32_t ElementId) const
	{
		for (const FNode& Log : Nodes)
		{
			if (Log.Element->Id == ElementId && Log.bIsStreamingLog)
			{
				const auto [Start, End] = std::minmax(Log.SelectionAnchor, Log.SelectionEnd);
				return GetLogText(Log, Start, End);
			}
		}
		return {};
	}

	void FUiPanel::RebuildLogPreservingSelection(uint32_t ElementId, const std::function<void()>& Rebuild)
	{
		const FNode* Before = FindNode(ElementId);
		if (!Before || Before->SelectionAnchor == Before->SelectionEnd)
		{
			Rebuild();
			return;
		}
		const size_t Start = std::min(Before->SelectionAnchor, Before->SelectionEnd);
		const size_t End = std::max(Before->SelectionAnchor, Before->SelectionEnd);
		const bool bBackwards = Before->SelectionAnchor > Before->SelectionEnd;
		const std::u16string OldText = GetLogText(*Before, 0, Before->LogGlyphs.size());
		Rebuild();
		FNode* Log = FindNode(ElementId);
		if (!Log)
		{
			return;
		}
		const std::u16string NewText = GetLogText(*Log, 0, Log->LogGlyphs.size());
		const auto CommonEnd = std::mismatch(OldText.rbegin(), OldText.rend(), NewText.rbegin(), NewText.rend());
		const size_t CommonLength = static_cast<size_t>(CommonEnd.first - OldText.rbegin());
		size_t NewStart = 0;
		// An unchanged tail identifies the original occurrence even if the same words appear elsewhere.
		if (Start >= OldText.size() - CommonLength)
		{
			NewStart = NewText.size() - (OldText.size() - Start);
		}
		else
		{
			// Formatting can change the surrounding text. Restore only an unambiguous match.
			const std::u16string Selected = OldText.substr(Start, End - Start);
			NewStart = NewText.find(Selected);
			if (NewStart == std::u16string::npos || NewText.find(Selected, NewStart + 1) != std::u16string::npos)
			{
				return;
			}
		}
		const size_t NewEnd = NewStart + (End - Start);
		Log->SelectionAnchor = bBackwards ? NewEnd : NewStart;
		Log->SelectionEnd = bBackwards ? NewStart : NewEnd;
	}

	FUiTextTag FUiPanel::FindLogTagAt(uint32_t ElementId, int32_t X, int32_t Y) const
	{
		FUiRect Box{};
		const size_t Index = FindVisibleLog(ElementId, X, Y, false, Box);
		if (Index == Nodes.size())
		{
			return {};
		}
		const FNode& Log = Nodes[Index];
		const size_t Glyph = FindLogPosition(Index, Box, X, Y, false);
		if (Glyph < Log.LogGlyphs.size() && Log.LogGlyphs[Glyph].PluginTag)
		{
			return *Log.LogGlyphs[Glyph].PluginTag;
		}
		const auto IsSpeaker = [](const FLogGlyph& Candidate) { return Candidate.bTag && !Candidate.PluginTag; };
		const size_t Position = FindLogPosition(Index, Box, X, Y);
		if (Position >= Log.LogGlyphs.size() || !IsSpeaker(Log.LogGlyphs[Position]))
		{
			return {};
		}
		size_t Start = Position;
		size_t End = Position + 1;
		while (Start > 0 && IsSpeaker(Log.LogGlyphs[Start - 1]))
		{
			--Start;
		}
		while (End < Log.LogGlyphs.size() && IsSpeaker(Log.LogGlyphs[End]))
		{
			++End;
		}
		return {GetLogText(Log, Start, End), std::nullopt};
	}

	std::u16string FUiPanel::GetLogText(const FNode& Log, size_t Start, size_t End)
	{
		std::u16string Text;
		Text.reserve(End - Start);
		for (size_t Position = Start; Position < End; ++Position)
		{
			Text.push_back(Log.LogGlyphs[Position].CodeUnit);
		}
		return Text;
	}

	static void InvertLogSelection(FUiCanvas& Canvas, const FUiRect& Box, const FUiRect& Clip)
	{
		const FUiRect Bounds{0, 0, static_cast<int32_t>(Canvas.Width), static_cast<int32_t>(Canvas.Height)};
		const FUiRect Area = IntersectRect(IntersectRect(Box, Clip), Bounds);
		for (int32_t Y = Area.Top; Y < Area.Bottom; ++Y)
		{
			for (int32_t X = Area.Left; X < Area.Right; ++X)
			{
				Canvas.Pixels[static_cast<size_t>(Y) * Canvas.Width + static_cast<size_t>(X)] ^= 0x00FFFFFFu;
			}
		}
	}

	// UIElement_Text::DrawSelf over a log: each line from its justified start, each character in its own colour,
	// line feeds neither drawn nor advancing; the lines scrolled up by the view's offset.
	void FUiPanel::DrawLog(FUiCanvas& Canvas, const FNode& Node, const FUiRect& Box, const FUiRect& Clip,
		const FUiPanelResources& Resources) const
	{
		if (!Node.LogFont)
		{
			return;
		}
		const FUiFont& Font = *Node.LogFont;
		const FLogPlacement Placement = PlaceLog(Node, Box);
		const std::optional<size_t> Caret = Node.Caret && !Node.bIsStreamingLog
			? std::optional<size_t>(std::min(*Node.Caret, Node.LogGlyphs.size())) : std::nullopt;
		const FUiLayoutProperty* Colors = FindProperty(Node, PropertyFontColors);
		const uint32_t CaretColor = Colors && !Colors->Words.empty() ? Colors->Words[0] : DefaultTextColor;
		if (Node.LogLines.empty())
		{
			if (Caret)
			{
				DrawCaret(Canvas, Font, Placement.GetLineLeft(0), Placement.Top, Clip, CaretColor);
			}
			return;
		}
		const FUiFontAtlases Atlases = Resources.FindAtlases ? Resources.FindAtlases(Font) : FUiFontAtlases{};
		const FUiLayoutProperty* Outline = FindProperty(Node, PropertyOutline);
		const bool bOutline = Outline && Outline->Word != 0;
		const FUiLayoutProperty* OutlineInk = FindProperty(Node, PropertyOutlineColor);
		const uint32_t OutlineColor = OutlineInk ? OutlineInk->Word : DefaultOutlineColor;
		const auto [SelectionStart, SelectionEnd] = std::minmax(Node.SelectionAnchor, Node.SelectionEnd);
		const auto IsSelected = [&](size_t Position) { return Position >= SelectionStart && Position < SelectionEnd; };
		std::vector<uint16_t> Run;
		for (size_t Index = 0; Index < Node.LogLines.size(); ++Index)
		{
			const FLogLine& Line = Node.LogLines[Index];
			const int32_t Y = Placement.Top + Line.Top;
			if (Y >= Clip.Bottom)
			{
				break;
			}
			if (Y + Line.Height <= Clip.Top)
			{
				continue;
			}
			const size_t End = Index + 1 < Node.LogLines.size() ? Node.LogLines[Index + 1].Start : Node.LogGlyphs.size();
			int32_t PenX = Placement.GetLineLeft(Line.Width);
			const int32_t LineLeft = PenX;
			size_t Character = Line.Start;
			while (Character < End)
			{
				const uint32_t Color = Node.LogGlyphs[Character].Color;
				const bool bSelected = IsSelected(Character);
				Run.clear();
				// Invert a selected cell as soon as its glyph draws, before the next glyph can overlap it.
				while (Character < End && Node.LogGlyphs[Character].Color == Color && IsSelected(Character) == bSelected &&
					(!bSelected || Run.empty()))
				{
					if (Node.LogGlyphs[Character].CodeUnit != u'\n')
					{
						Run.push_back(static_cast<uint16_t>(Node.LogGlyphs[Character].CodeUnit));
					}
					++Character;
				}
				if (!Run.empty())
				{
					const int32_t Advance = static_cast<int32_t>(DrawUiTextLine(Canvas, Clip, PenX - Clip.Left, Y - Clip.Top,
						Font, Atlases, Run.data(), Run.size(), Color, OutlineColor, bOutline));
					if (bSelected)
					{
						InvertLogSelection(Canvas, {PenX, Y, PenX + Advance, Y + Line.Height}, Clip);
					}
					PenX += Advance;
				}
			}
			if (Caret && *Caret >= Line.Start && (*Caret < End || Index + 1 == Node.LogLines.size()))
			{
				int32_t CaretX = LineLeft;
				for (size_t Position = Line.Start; Position < *Caret; ++Position)
				{
					CaretX += LogAdvance(Font, Node.LogGlyphs[Position].CodeUnit);
				}
				DrawCaret(Canvas, Font, CaretX, Y, Clip, CaretColor);
			}
		}
	}

	// The caret: a one-pixel bar in the text colour, as tall as the font's cell, at the pen.
	void FUiPanel::DrawCaret(FUiCanvas& Canvas, const FUiFont& Font, int32_t PenX, int32_t PenY, const FUiRect& Clip,
		uint32_t Color)
	{
		const int32_t CellHeight = static_cast<int32_t>(Font.GetMetrics().MaxCharHeight);
		const FUiRect CanvasRect{0, 0, static_cast<int32_t>(Canvas.Width), static_cast<int32_t>(Canvas.Height)};
		const FUiRect Bar = IntersectRect(IntersectRect({PenX, PenY, PenX + 1, PenY + CellHeight}, Clip), CanvasRect);
		for (int32_t Y = Bar.Top; Y < Bar.Bottom; ++Y)
		{
			for (int32_t X = Bar.Left; X < Bar.Right; ++X)
			{
				Canvas.Pixels[static_cast<size_t>(Y) * Canvas.Width + static_cast<size_t>(X)] = Color;
			}
		}
	}

	static uint32_t CenterOffset(uint32_t Extent, uint32_t Content)
	{
		return (Extent >> 1) - (Content >> 1);
	}

	static std::u16string ResolveLabelString(const FUiLayoutProperty* Entry, const FUiPanelResources& Resources)
	{
		if (!Entry)
		{
			return {};
		}
		if (!Entry->InlineText.empty())
		{
			return Entry->InlineText;
		}
		return Entry->StringId && Resources.FindString ? Resources.FindString(Entry->StringId, Entry->TableId)
			: std::u16string();
	}

	static uint32_t LabelGlyphAdvance(const FUiFont& Font, char16_t CodeUnit)
	{
		const FUiGlyph* Glyph = Font.FindGlyph(CodeUnit);
		return Glyph ? static_cast<uint8_t>(static_cast<uint8_t>(Glyph->BearingBefore) +
			static_cast<uint8_t>(Glyph->BearingAfter) + Glyph->Width) : 0u;
	}

	std::u16string FUiPanel::FindTruncationTooltip(const FNode& Node, const FUiPanelResources& Resources) const
	{
		const FUiLayoutProperty* Tooltip = FindProperty(Node, PropertyTruncationTooltip);
		if (!Tooltip || !Tooltip->Word || Node.bHasLog || Node.Caret || !FindProperty(Node, PropertyTruncationTrailer))
		{
			return {};
		}
		const FUiFont* Font = FindNodeFont(Node, Resources);
		if (!Font)
		{
			return {};
		}
		const auto Margin = [&](uint32_t Name)
		{
			const FUiLayoutProperty* Property = FindProperty(Node, Name);
			return Property ? Property->Word : 0u;
		};
		const int64_t Available = int64_t{Node.Box.X1} - Node.Box.X0 + 1 -
			int64_t{Margin(PropertyLeftMargin)} - Margin(PropertyRightMargin);
		std::u16string Text = Node.bHasText ? Node.Text : ResolveLabelString(FindProperty(Node, PropertyText), Resources);
		// The widest line, as DrawText breaks and truncates each line on its own.
		uint32_t Width = 0;
		uint32_t LineWidth = 0;
		for (char16_t Unit : Text)
		{
			if (Unit == u'\n')
			{
				LineWidth = 0;
			}
			else if (Font->ContainsCodeUnit(Unit))
			{
				LineWidth += LabelGlyphAdvance(*Font, Unit);
				Width = std::max(Width, LineWidth);
			}
		}
		return Width > std::max<int64_t>(0, Available) ? std::move(Text) : std::u16string();
	}

	void FUiPanel::DrawText(FUiCanvas& Canvas, const FNode& Node, const FUiRect& Box, const FUiRect& Clip,
		const FUiPanelResources& Resources) const
	{
		if (Node.bHasLog)
		{
			DrawLog(Canvas, Node, Box, Clip, Resources);
			return;
		}
		const FUiFont* Font = FindNodeFont(Node, Resources);
		const std::u16string OwnText = Node.bHasText ? std::u16string()
			: ResolveLabelString(FindProperty(Node, PropertyText), Resources);
		const std::u16string& Text = Node.bHasText ? Node.Text : OwnText;
		if (!Font || (Text.empty() && !Node.Caret))
		{
			return;
		}
		const auto Word = [&](uint32_t Name, uint32_t Default)
		{
			const FUiLayoutProperty* Property = FindProperty(Node, Name);
			return Property ? Property->Word : Default;
		};
		const FUiLayoutProperty* Colors = FindProperty(Node, PropertyFontColors);
		const uint32_t TextColor = Colors && !Colors->Words.empty() ? Colors->Words[0] : DefaultTextColor;
		const int32_t Width = Box.Right - Box.Left;
		const int32_t Height = Box.Bottom - Box.Top;
		// The margins are unsigned words clamped to the box before they narrow.
		const int32_t MarginTop = static_cast<int32_t>(std::min<int64_t>(Word(PropertyTopMargin, 0), Height));
		const int32_t MarginBottom = static_cast<int32_t>(
			std::min<int64_t>(Word(PropertyBottomMargin, 0), Height - MarginTop));
		const int32_t MarginLeft = static_cast<int32_t>(std::min<int64_t>(Word(PropertyLeftMargin, 0), Width));
		const int32_t MarginRight = static_cast<int32_t>(
			std::min<int64_t>(Word(PropertyRightMargin, 0), Width - MarginLeft));

		// The lines: a newline starts the next one (a text element's own line break, as the map's "Date: ...\nTime: ..."
		// label has); an edit field is one line. Each line's width is its glyphs' layout widths (bearings added
		// unsigned, kept to a byte); the height is the tallest glyph font's. Units the font lacks lay out and draw as
		// nothing.
		struct FLine
		{
			std::u16string Drawn;
			std::vector<uint32_t> Colors;
			uint32_t Width = 0;
		};
		// The first line is kept in place: one-line text (nearly every label) allocates no line storage.
		FLine FirstLine;
		std::vector<FLine> MoreLines;
		const auto LineAt = [&](uint32_t LineIndex) -> FLine&
		{
			return LineIndex == 0 ? FirstLine : MoreLines[LineIndex - 1];
		};
		int32_t LineHeight = 0;
		// The caret's place along the line: the advances of the characters before it.
		uint32_t CaretAdvance = 0;
		for (size_t Index = 0; Index < Text.size(); ++Index)
		{
			const char16_t CodeUnit = Text[Index];
			if (CodeUnit == u'\n' && !Node.Caret)
			{
				MoreLines.emplace_back();
				continue;
			}
			if (!Font->ContainsCodeUnit(CodeUnit))
			{
				continue;
			}
			FLine& Current = MoreLines.empty() ? FirstLine : MoreLines.back();
			Current.Drawn.push_back(CodeUnit);
			if (!Node.TextColors.empty())
			{
				uint32_t Color = TextColor;
				for (const FUiTextColorRange& Range : Node.TextColors)
				{
					if (Index >= Range.Start && Index - Range.Start < Range.Count)
					{
						Color = Range.Color;
					}
				}
				Current.Colors.push_back(Color);
			}
			const uint32_t Advance = LabelGlyphAdvance(*Font, CodeUnit);
			Current.Width += Advance;
			if (Node.Caret && Index < *Node.Caret)
			{
				CaretAdvance += Advance;
			}
			LineHeight = std::max(LineHeight, static_cast<int32_t>(Font->GetMetrics().MaxCharHeight));
		}
		const uint32_t TextWidth = static_cast<uint32_t>(Width - MarginLeft - MarginRight);
		const FUiLayoutProperty* Trailer = Node.Caret ? nullptr : FindProperty(Node, PropertyTruncationTrailer);
		const uint32_t LineCount = static_cast<uint32_t>(MoreLines.size()) + 1u;
		uint32_t LineWidth = 0;
		for (uint32_t LineIndex = 0; LineIndex < LineCount; ++LineIndex)
		{
			FLine& Line = LineAt(LineIndex);
			if (Trailer && Line.Width > TextWidth)
			{
				const std::u16string Suffix = ResolveLabelString(Trailer, Resources);
				uint32_t SuffixWidth = 0;
				for (char16_t CodeUnit : Suffix)
				{
					SuffixWidth += LabelGlyphAdvance(*Font, CodeUnit);
				}
				while (!Line.Drawn.empty() && Line.Width + SuffixWidth > TextWidth)
				{
					Line.Width -= LabelGlyphAdvance(*Font, Line.Drawn.back());
					Line.Drawn.pop_back();
					if (!Line.Colors.empty())
					{
						Line.Colors.pop_back();
					}
				}
				Line.Drawn.append(Suffix);
				if (!Node.TextColors.empty())
				{
					Line.Colors.resize(Line.Drawn.size(), TextColor);
				}
				Line.Width += SuffixWidth;
			}
			LineWidth = std::max(LineWidth, Line.Width);
		}
		const uint32_t ScrollWidth = LineWidth + static_cast<uint32_t>(MarginLeft + MarginRight);
		const uint32_t ScrollHeight = static_cast<uint32_t>(LineHeight) * LineCount +
			static_cast<uint32_t>(MarginTop + MarginBottom);
		const auto Justify = [&](uint32_t Content, bool bHorizontal)
		{
			const uint32_t Extent = bHorizontal
				? static_cast<uint32_t>(std::max<int64_t>(Width, ScrollWidth)) - MarginRight - MarginLeft
				: static_cast<uint32_t>(std::max<int64_t>(Height, ScrollHeight)) - MarginBottom - MarginTop;
			const uint32_t Mode = bHorizontal ? Word(PropertyHorizontalJustification, JustifyLeft)
				: Word(PropertyVerticalJustification, JustifyTop);
			uint32_t Offset = 0;
			if (Mode == JustifyCenter)
			{
				Offset = CenterOffset(Extent, Content);
			}
			else if (Mode == JustifyRight || Mode == JustifyBottom)
			{
				Offset = Extent - Content;
			}
			return static_cast<int32_t>(static_cast<uint32_t>(bHorizontal ? MarginLeft : MarginTop) + Offset);
		};
		const uint32_t FontHeight = Font->GetMetrics().MaxCharHeight;
		// A one-line field with a caret scrolls to keep it in view, two pixels clear of the right edge.
		const int32_t CaretShift = Node.Caret
			? std::max<int32_t>(0, MarginLeft + static_cast<int32_t>(CaretAdvance) + 2 - Width) : 0;
		const int32_t PenX = Box.Left + Justify(FirstLine.Width, true) - CaretShift;
		const int32_t PenY = Box.Top + Justify(std::max(FontHeight * LineCount, ScrollHeight), false);
		const bool bOutline = Word(PropertyOutline, 0) != 0;
		for (uint32_t LineIndex = 0; LineIndex < LineCount; ++LineIndex)
		{
			const FLine& Line = LineAt(LineIndex);
			// Each line justifies across the box on its own; the lines stack a font height apart.
			const int32_t LinePenX = LineIndex == 0 ? PenX : Box.Left + Justify(Line.Width, true);
			const int32_t LinePenY = PenY + static_cast<int32_t>(FontHeight * LineIndex);
			DrawUiTextLine(Canvas, Clip, LinePenX - Clip.Left, LinePenY - Clip.Top, *Font,
				Resources.FindAtlases ? Resources.FindAtlases(*Font) : FUiFontAtlases{},
				reinterpret_cast<const uint16_t*>(Line.Drawn.data()), Line.Drawn.size(), TextColor,
				Word(PropertyOutlineColor, DefaultOutlineColor), bOutline,
				Line.Colors.empty() ? nullptr : Line.Colors.data());
		}
		if (Node.Caret)
		{
			DrawCaret(Canvas, *Font, PenX + static_cast<int32_t>(CaretAdvance), PenY, Clip, TextColor);
		}
	}
}
