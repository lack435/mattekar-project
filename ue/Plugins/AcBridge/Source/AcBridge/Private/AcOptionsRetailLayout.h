#pragma once

#include "HAL/Platform.h"

/** Retail's Options window, the panels window's page 10 (re/wire/ui-options.md). */
namespace AcOptionsRetail
{
	inline constexpr uint32 Layout = 0x2100002Bu;
	inline constexpr uint32 Root = 0x10000208u;
	inline constexpr uint32 Close = 0x10000210u;
	/** The tab template's states (0x1000043A in 0x2100004D), as the spellbook's and Social's tabs use them. */
	inline constexpr uint32 OpenTab = 0x0Cu;
	inline constexpr uint32 ClosedTab = 0x0Bu;

	struct FTab
	{
		uint32 Button;
		uint32 Page;
	};

	/** In the tab strip's order: Gameplay Options, Character, Chat, Config. */
	inline constexpr FTab Tabs[] = {
		{0x1000020Du, 0x10000212u},
		{0x1000020Eu, 0x10000211u},
		{0x1000050Bu, 0x1000050Cu},
		{0x1000020Fu, 0x10000213u},
	};
	inline constexpr int32 GameplayTab = 0;
	inline constexpr int32 CharacterTab = 1;
	inline constexpr int32 ChatTab = 2;
	inline constexpr int32 ConfigTab = 3;

	/** The Gameplay Options page's buttons (layout 0x2100002A). */
	namespace Gameplay
	{
		inline constexpr uint32 LeaveWorld = 0x10000203u;
		inline constexpr uint32 Quit = 0x10000617u;
		inline constexpr uint32 Keyboard = 0x10000204u;
		inline constexpr uint32 MouseTurning = 0x100005CCu;
		inline constexpr uint32 Help = 0x10000205u;
		inline constexpr uint32 UrgentAssistance = 0x10000206u;
		inline constexpr uint32 ReportAbuse = 0x10000207u;
	}
}
