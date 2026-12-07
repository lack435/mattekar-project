#pragma once

#include "HAL/Platform.h"

/**
 * Retail's floating indicators window (gmFloatyIndicatorsUI, layout 0x21000071): the link, effects, vitae, burden and
 * mini-game indicators and the logoff button; re/wire/ui-indicators.md.
 */
namespace AcIndicatorsRetail
{
	inline constexpr uint32 LayoutId = 0x21000071u;
	inline constexpr uint32 RootKey = 0x10000610u;

	inline constexpr uint32 LinkStatus = 0x100000F8u;
	inline constexpr uint32 PositiveEffects = 0x100000F5u;
	inline constexpr uint32 NegativeEffects = 0x100000F6u;
	inline constexpr uint32 Vitae = 0x100000F4u;
	inline constexpr uint32 Burden = 0x100000F7u;
	inline constexpr uint32 MiniGame = 0x100000F3u;
	inline constexpr uint32 LogoffButton = 0x100000FAu;

	/** An on-off indicator's states: lit (its condition holds) and dark. */
	inline constexpr uint32 LitState = 0x01u;
	inline constexpr uint32 DarkState = 0x0Du;
	/** The burden indicator's states: under one capacity, under two, and two or more. */
	inline constexpr uint32 UnencumberedState = 0x0Eu;
	inline constexpr uint32 EncumberedState = 0x0Fu;
	inline constexpr uint32 OverloadedState = 0x10u;
	/** The link indicator's states: green, yellow, red (the flashing band's red) and red for a lost link. */
	inline constexpr uint32 LinkGoodState = 0x11u;
	inline constexpr uint32 LinkLateState = 0x12u;
	inline constexpr uint32 LinkFailingState = 0x13u;
	inline constexpr uint32 LinkLostState = 0x14u;

	/** The link indicator reads the link this often, and flashes this often while failing (seconds). */
	inline constexpr double LinkEvaluationSeconds = 4.0;
	inline constexpr double LinkFlashSeconds = 0.75;
	/** The heartbeat ages past which the link is late, failing and lost (milliseconds). */
	inline constexpr int32 LinkLateMs = 5000;
	inline constexpr int32 LinkFailingMs = 20000;
	inline constexpr int32 LinkLostMs = 40000;

	/** The logoff button's question: the client string table (enum 0x10000001) row gmGamePlayUI asks with. */
	inline constexpr uint32 ClientStringTable = 0x10000001u;
	inline constexpr const char* LogoffQuestionRow = "ID_Client_EndCharacterSessionConfirm";
}
