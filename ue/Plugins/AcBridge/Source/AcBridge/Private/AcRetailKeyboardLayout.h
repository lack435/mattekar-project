#pragma once

#include "HAL/Platform.h"
#include "Math/IntPoint.h"

/** The installed classic_keyboard layout (re/wire/ui-keyboard.md). */
namespace AcRetailKeyboard
{
	inline constexpr uint32 Layout = 0x21000009u;
	inline constexpr uint32 Root = 0x1000001Fu;
	inline const FIntPoint RootSize{800, 600};
	inline constexpr uint32 ListTemplate = 0x10000025u;
	// Every page inherits the same list ID. The hosted list has its own ID and uses the same template and scrollbar.
	inline constexpr uint32 HostedList = 0x70000001u;
	inline constexpr uint32 Contents = 0x10000211u;
	inline constexpr uint32 Load = 0x10000027u;
	inline constexpr uint32 FileName = 0x10000028u;
	inline constexpr uint32 SaveAs = 0x10000029u;
	inline constexpr uint32 Defaults = 0x1000002Au;
	inline constexpr uint32 Revert = 0x1000002Bu;
	inline constexpr uint32 Ok = 0x1000002Cu;
	inline constexpr uint32 Cancel = 0x1000002Du;
	inline constexpr uint32 Heading = 0x1000002Eu;
	inline constexpr uint32 Command = 0x1000002Fu;
	inline constexpr uint32 MappingSlots[] = {0x10000030u, 0x10000031u, 0x10000032u};
	inline constexpr uint32 CommandStrings = 0x23000005u;

	struct FTab
	{
		uint32 Button;
		uint32 Page;
	};

	inline constexpr FTab Tabs[] = {
		{0x1000049Cu, 0x1000049Du},
		{0x1000049Eu, 0x1000049Fu},
		{0x100004A0u, 0x100004A1u},
		{0x100004A2u, 0x100004A3u},
		{0x1000020Eu, 0x10000211u},
		{0x100004A4u, 0x100004A5u},
	};
}
