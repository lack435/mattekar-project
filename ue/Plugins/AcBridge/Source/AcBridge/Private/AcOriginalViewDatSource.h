#pragma once

#include "Containers/UnrealString.h"
#include "Misc/Optional.h"

class FAcBridgeReader;

namespace AcCore { class FDatContainer; }

namespace AcOriginalView
{
	struct FDatSource
	{
		FString Directory;
		bool bNative = false;

		bool operator==(const FDatSource&) const = default;
		bool Open(AcCore::FDatContainer& Container, const TCHAR* Filename) const;
		static FDatSource Resolve(const FAcBridgeReader* Reader);
		static FDatSource Select(bool bNative, const FString* NativeDirectory, const FString& RetailDirectory);
	};

	/** Report when readers must drop their open DATs and anything decoded from them. */
	class FDatSourceTracker final
	{
	public:
		bool Refresh(const FDatSource& Source, bool bReloadOnPortalRecords = true);

	private:
		TOptional<FDatSource> Current;
		uint64 PortalGeneration = 0;
	};
}
