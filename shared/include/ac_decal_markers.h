#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

// Private, local Windows section between one native character session (UE, x64) and its x86 Decal
// sidecar: the world markers Decal plugins make through D3DService (UtilityBelt's Nametags, GoArrow's
// pointers), as the retail bridge publishes them in AcMarkers (ADR 0008 B2, ADR 0059 section 5,
// #5544). UE's marker mirror places them against its own actors, camera and depth.
//
// The native session creates the section beside its message ring, with the same endpoint suffix,
// and owns its lifetime. The sidecar writes everything else. A changed layout bumps MarkersVersion,
// which is part of the section name.
namespace AcDecal
{
	inline constexpr uint32_t MarkersVersion = 2;
	inline constexpr wchar_t MarkersPrefix[] = L"Local\\Mattekar.Decal.Markers.v2.";

	struct FWorldMarker
	{
		AcMarker Marker; // Marker.scale is X. Preserve independent Y/Z scales in the native section.
		float ScaleY;
		float ScaleZ;
	};

	// Sequence is a seqlock (odd while the sidecar writes); the reader copies Count markers when it
	// changed and re-checks it afterwards. The sidecar publishes its whole live set on each change. A
	// new producer (a restarted sidecar) changes Generation; a reader drops the set when the producer
	// process is gone, so a dead sidecar never leaves stale marks in the world.
	struct FMarkersHeader
	{
		uint32_t Version;             // MarkersVersion, written by the session
		volatile uint32_t Sequence;
		uint32_t Generation;
		uint32_t ProcessId;
		uint64_t ProcessCreationTime; // FILETIME; with ProcessId it identifies the live sidecar
		uint32_t Count;               // live markers in Markers[], at most AC_BRIDGE_MAX_MARKERS
		uint32_t Reserved;
	};

	struct FMarkersSection
	{
		FMarkersHeader Header;
		FWorldMarker Markers[AC_BRIDGE_MAX_MARKERS];
	};

	static_assert(sizeof(FMarkersHeader) == 32, "Decal markers header must agree across x86 and x64");
	static_assert(sizeof(AcMarker) == 152, "AcMarker must agree across x86 and x64");
	static_assert(sizeof(FWorldMarker) == 160, "Native marker record must agree across x86 and x64");
	static_assert(sizeof(FMarkersSection) == 32 + 160 * AC_BRIDGE_MAX_MARKERS, "Decal markers section layout");
}
