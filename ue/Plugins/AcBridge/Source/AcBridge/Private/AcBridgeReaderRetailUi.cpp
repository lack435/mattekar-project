// v182 (#5387): the retail client's UI layout state; window moves go through FAcBridgeInputWriter::RequestRetailUiWindow.

#include "AcBridgeReader.h"

#include "HAL/PlatformMisc.h"

bool FAcBridgeReader::ReadRetailSpellbook(AcSpellbookSnapshot& Out) const
{
	if (!Shared || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	const AcSpellbookSnapshot& Source = Shared->spellbook.snapshot;
	const volatile uint32& Sequence = Source.seq;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Before = Sequence;
		if (Before == 0u || (Before & 1u) != 0u)
		{
			continue;
		}
		FPlatformMisc::MemoryBarrier();
		Out = Source;
		FPlatformMisc::MemoryBarrier();
		if (Sequence == Before)
		{
			return true;
		}
	}
	return false;
}

bool FAcBridgeReader::ReadRetailUiLayout(uint32& InOutSeq, FAcRetailUiLayoutSnapshot& Out) const
{
	if (Shared == nullptr || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	const AcRetailUiLayout& Layout = Shared->retail_ui.layout;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq = Layout.seq;
		if (Seq == 0u || (Seq & 1u) != 0u)
		{
			continue;
		}
		if (Seq == InOutSeq)
		{
			return false;
		}
		FPlatformMisc::MemoryBarrier();
		const AcRetailUiLayout Copy = Layout;
		// v195: the windows' display rows, written with the layout under its seqlock.
		const AcRetailUiWindowDisplay Display = Shared->retail_ui_display;
		FPlatformMisc::MemoryBarrier();
		if (Layout.seq != Seq)
		{
			continue;
		}
		InOutSeq = Seq;
		Out = FAcRetailUiLayoutSnapshot();
		Out.bValid = (Copy.flags & AC_RETAIL_UI_LAYOUT_VALID) != 0u;
		Out.bLayoutFileOpened = (Copy.flags & AC_RETAIL_UI_LAYOUT_FILE_FLAG) != 0u;
		Out.Generation = Copy.generation;
		if ((Copy.flags & AC_RETAIL_UI_LAYOUT_WORLD_NAME) != 0u)
		{
			int32 Length = 0;
			while (Length < static_cast<int32>(AC_RETAIL_UI_WORLD_NAME_MAX) && Copy.world_name[Length] != 0u)
			{
				Out.WorldName.AppendChar(static_cast<TCHAR>(Copy.world_name[Length]));
				++Length;
			}
		}
		const uint32 Count = FMath::Min(Copy.window_count, AC_RETAIL_UI_WINDOW_COUNT);
		for (uint32 Index = 0; Out.bValid && Index < Count; ++Index)
		{
			const AcRetailUiWindowOptions& Window = Copy.windows[Index];
			if (Window.element_id == 0u)
			{
				continue;
			}
			FAcRetailUiWindowState& State = Out.Windows.AddDefaulted_GetRef();
			State.ElementId = Window.element_id;
			State.WindowId = Window.window_id;
			State.bHasPosition = (Window.flags & AC_RETAIL_UI_WINDOW_HAS_POSITION) != 0u;
			State.bHasSize = (Window.flags & AC_RETAIL_UI_WINDOW_HAS_SIZE) != 0u;
			State.X = Window.x;
			State.Y = Window.y;
			State.Width = Window.width;
			State.Height = Window.height;
			const AcRetailUiWindowDisplayRow& Row = Display.windows[Index];
			if (Row.element_id == Window.element_id)
			{
				State.bHasSavedVisibility = (Row.flags & AC_RETAIL_UI_DISPLAY_SAVED_VISIBILITY) != 0u;
				State.bSavedVisible = Row.saved_visibility != 0u;
				State.bHasLiveVisible = (Row.flags & AC_RETAIL_UI_DISPLAY_LIVE_VISIBLE) != 0u;
				State.bLiveVisible = Row.live_visible != 0u;
				State.bHasOpacity = (Row.flags & AC_RETAIL_UI_DISPLAY_OPACITY) != 0u;
				State.DefaultOpacity = Row.default_opacity;
				State.ActiveOpacity = Row.active_opacity;
			}
		}
		return true;
	}
	return false;
}

TUniquePtr<AcRetailChatSnapshot> FAcBridgeReader::ReadRetailChatHistory(uint32 Request, uint32 Player, uint32 Epoch) const
{
	if (!Shared || !Request || !Player || !Epoch || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return nullptr;
	}
	const AcRetailChatSnapshot& Source = Shared->retail_chat_history.snapshot;
	const uint32 Before = Source.seq;
	if ((Before & 1u) != 0u)
	{
		return nullptr;
	}
	FPlatformMisc::MemoryBarrier();
	if (Source.request_seq != Request || Source.player_iid != Player || Source.player_epoch != Epoch)
	{
		return nullptr;
	}
	TUniquePtr<AcRetailChatSnapshot> Copy = MakeUnique<AcRetailChatSnapshot>();
	FMemory::Memcpy(Copy.Get(), &Source, sizeof(Source));
	FPlatformMisc::MemoryBarrier();
	if (Source.seq != Before || Copy->request_seq != Request || Copy->player_iid != Player || Copy->player_epoch != Epoch)
	{
		return nullptr;
	}
	return Copy;
}

bool FAcBridgeReader::ReadRetailChatFilters(uint32 Player, uint32 Epoch, AcRetailChatFilters& Out) const
{
	if (!Shared || !Player || !Epoch || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	const volatile uint32& Sequence = Shared->retail_ui.layout.seq;
	const uint32 Before = Sequence;
	if ((Before & 1u) != 0u)
	{
		return false;
	}
	FPlatformMisc::MemoryBarrier();
	const AcRetailChatFilters Copy = Shared->retail_chat_filters;
	FPlatformMisc::MemoryBarrier();
	if (Sequence != Before || Copy.player_iid != Player || Copy.player_epoch != Epoch)
	{
		return false;
	}
	Out = Copy;
	return true;
}

bool FAcBridgeReader::ReadRetailSpellFormulaSeed(uint32 Player, uint32 Epoch, uint32& OutSeed) const
{
	if (!Shared || !Player || !Epoch || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	const volatile uint32& Sequence = Shared->retail_ui.layout.seq;
	const uint32 Before = Sequence;
	if ((Before & 1u) != 0u)
	{
		return false;
	}
	FPlatformMisc::MemoryBarrier();
	const AcRetailSpellFormulaSeed Copy = Shared->retail_spell_formula_seed;
	FPlatformMisc::MemoryBarrier();
	if (Sequence != Before || Copy.player_iid != Player || Copy.player_epoch != Epoch)
	{
		return false;
	}
	OutSeed = Copy.seed;
	return true;
}
