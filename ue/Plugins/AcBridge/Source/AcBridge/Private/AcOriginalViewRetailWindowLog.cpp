#include "AcOriginalViewRetailArt.h"
#include "Containers/StringConv.h"

void FAcRetailWindow::SetLogFont(uint32 ElementId, uint32 FontId)
{
	LogFonts.Add(ElementId, FontId);
	bDirty |= bBuilt && Panel.SetLogFont(ElementId, FontId, Resources);
}

void FAcRetailWindow::ClearLog(uint32 ElementId)
{
	Logs.FindOrAdd(ElementId).Reset();
	bool bPinned = false;
	// Set up the scrollbar on an empty log, including before its first line has arrived.
	bDirty |= bBuilt && (Panel.ClearLog(ElementId) || Panel.AppendLogLine(ElementId, {}, Resources, bPinned));
}

bool FAcRetailWindow::SelectLogAt(uint32 ElementId, const FIntPoint& Pixel, bool bExtend)
{
	const bool bSelected = bBuilt && Panel.SelectLogAt(ElementId, Pixel.X, Pixel.Y, bExtend);
	bDirty |= bSelected;
	return bSelected;
}

void FAcRetailWindow::RebuildLogPreservingSelection(uint32 ElementId, TFunctionRef<void()> Rebuild)
{
	Panel.RebuildLogPreservingSelection(ElementId, [&Rebuild] { Rebuild(); });
}

void FAcRetailWindow::ClearLogSelection(uint32 ElementId)
{
	bDirty |= bBuilt && Panel.ClearLogSelection(ElementId);
}

static FString FromLogCodeUnits(const std::u16string& Text)
{
	const FUTF16ToTCHAR Converted(reinterpret_cast<const UTF16CHAR*>(Text.data()), static_cast<int32>(Text.size()));
	return FString(Converted.Length(), Converted.Get());
}

FString FAcRetailWindow::GetLogSelectionText(uint32 ElementId) const
{
	return bBuilt ? FromLogCodeUnits(Panel.GetLogSelectionText(ElementId)) : FString();
}

FAcOriginalViewTextTag FAcRetailWindow::FindLogTagAt(uint32 ElementId, const FIntPoint& Pixel) const
{
	FAcOriginalViewTextTag Result;
	if (bBuilt)
	{
		const AcCore::FUiTextTag Tag = Panel.FindLogTagAt(ElementId, Pixel.X, Pixel.Y);
		Result.Text = FromLogCodeUnits(Tag.Text);
		if (Tag.PluginId.has_value())
		{
			Result.PluginId = *Tag.PluginId;
		}
	}
	return Result;
}

FString FAcRetailWindow::ResolveTableText(uint32 TableId, uint32 StringId) const
{
	FString Text;
	if (Resources.FindString)
	{
		const std::u16string Units = Resources.FindString(StringId, TableId);
		Text.Reserve(static_cast<int32>(Units.size()));
		for (const char16_t Unit : Units)
		{
			Text.AppendChar(static_cast<TCHAR>(Unit));
		}
	}
	return Text;
}

void FAcRetailWindow::SetTableText(uint32 ElementId, uint32 TableId, uint32 StringId)
{
	if (Resources.FindString)
	{
		const FString Text = ResolveTableText(TableId, StringId);
		if (Text.Contains(TEXT("\n")) || Logs.Contains(ElementId))
		{
			TArray<FString> Lines;
			Text.ParseIntoArrayLines(Lines, false);
			SetTextDocument(ElementId, Lines);
		}
		else
		{
			SetText(ElementId, Text);
		}
	}
}

void FAcRetailWindow::SetTextDocument(uint32 ElementId, const TArray<FString>& Lines)
{
	const int32 Scroll = bBuilt ? Panel.GetItemListScroll(ElementId) : 0;
	ClearLog(ElementId);
	for (const FString& Line : Lines)
	{
		bool bPinned = false;
		AppendLogLine(ElementId, {{Line}}, bPinned);
	}
	if (bBuilt)
	{
		bDirty |= Panel.ScrollItemList(ElementId, Scroll - Panel.GetItemListScroll(ElementId));
	}
}

void FAcRetailWindow::ScrollLogToEnd(uint32 ElementId)
{
	const int32 Before = bBuilt ? Panel.GetItemListScroll(ElementId) : 0;
	bDirty |= bBuilt && Panel.ScrollLogToEnd(ElementId) && Panel.GetItemListScroll(ElementId) != Before;
}

TOptional<int32> FAcRetailWindow::GetUnpinnedLogScroll(uint32 ElementId) const
{
	if (bBuilt && Logs.Contains(ElementId) && !Panel.IsLogFollowingEnd(ElementId))
	{
		return Panel.GetItemListScroll(ElementId);
	}
	return {};
}

void FAcRetailWindow::ScrollLogToOffset(uint32 ElementId, int32 Offset)
{
	if (bBuilt)
	{
		bDirty |= Panel.ScrollItemList(ElementId, Offset - Panel.GetItemListScroll(ElementId));
	}
}
