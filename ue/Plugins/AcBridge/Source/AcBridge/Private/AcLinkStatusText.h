#pragma once

#include "AcLinkStatusModel.h"
#include "AcTextStyle.h"
#include "Internationalization/Text.h"

/** ADR 0039 presentation policy: the link status' colour band. Thresholds are presentation, not a contract. */
enum class EAcLinkStatusBand : uint8
{
	/** No link data (no model, an invalid snapshot, or a stale one the domain demoted). */
	Unavailable,
	/** The link is up and recent. */
	Good,
	/** The link is starting up, or no packet has arrived for a while. */
	Degraded,
	/** Disconnected, or no packet for long enough that retail would show red. */
	Bad,
};

/** What both link-status surfaces (the System Menu line and the HUD dot) show for one model. */
struct FAcLinkStatusText
{
	EAcLinkStatusBand Band = EAcLinkStatusBand::Unavailable;
	/** "Latency: 18 ms" or "Latency: Unavailable": the System Menu line. */
	FText MainLine;
	/** The tooltip's detail lines (connection, packet loss, last packet, latency sample). */
	FText Detail;
	/** MainLine and Detail together, for screen readers. */
	FText Accessible;
};

/**
 * ADR 0039: the one formatter for the link status, shared by the System Menu and the HUD dot.
 * Stateless; staleness lives in UAcLinkStatusDomain, which demotes a stale model to unavailable.
 */
namespace AcLinkStatusText
{
	/** Retail's yellow: no packet for this long (and the client's own connecting states). */
	inline constexpr int32 DegradedHeartbeatMs = 5000;
	/** Retail's red: no packet for this long. */
	inline constexpr int32 BadHeartbeatMs = 20000;

	/**
	 * Grey with no valid data; red when disconnected or the last packet is 20 s old or more;
	 * yellow while starting, initialized or connecting, or once the last packet is 5 s old; else
	 * green (connected with no heartbeat reading yet is green, #2219 decision 2).
	 */
	EAcLinkStatusBand ClassifyBand(bool bValid, EAcLinkConnectionState State, bool bHeartbeatValid,
		int32 HeartbeatAgeMs);
	/** ClassifyBand on a model; null is Unavailable. */
	EAcLinkStatusBand ClassifyBand(const UAcLinkStatusModel* Model);

	/** The lines both surfaces show; null or invalid reads "Latency: Unavailable". */
	FAcLinkStatusText Describe(const UAcLinkStatusModel* Model);

	/** The palette role a band's dot is drawn in. */
	AcTextStyle::EAcPaletteRole GetBandRole(EAcLinkStatusBand Band);
}
