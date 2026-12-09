#pragma once

#include "AcCore/AcDatAnimation.h"
#include "AcCore/AcDatContainer.h"
#include "AcNativeOriginalViewFrame.h"
#include "AcOriginalViewDatSource.h"
#include "Containers/ArrayView.h"
#include "Misc/SecureHash.h"
#include "ac_bridge_protocol.h"

#if WITH_DEV_AUTOMATION_TESTS
class FAcOriginalViewNativeEntitiesTest;
#endif

namespace AcOriginalView
{
	class FNativeEntityParts final
	{
	public:
		explicit FNativeEntityParts(const FDatSource& InDatSource = {}) : DatSource(InDatSource) {}
		struct FPalette
		{
			AcPalette Value{};
			FSHAHash Digest{};
		};

		void Build(const AcBridgeFrame& Frame, const FAcNativeOriginalViewFrame& Source,
			AcOriginalViewEntityFrame& Out, AcOriginalViewActorRoomFrame& OutActorRooms,
			uint32 ExamineObjectId = 0);
		const FPalette* FindPalette(uint32 ObjectId, const FAcNativeOriginalViewAppearance& Appearance);

	private:
#if WITH_DEV_AUTOMATION_TESTS
		friend class ::FAcOriginalViewNativeEntitiesTest;
#endif
		struct FCachedPalette
		{
			uint32 Base = 0;
			std::vector<AcCore::FSubpalette> Subpalettes;
			FPalette Palette;
		};

		bool EnsurePortal();
		const AcCore::FDatSetup* FindSetup(uint32 Id);
		const std::vector<AcCore::FDatFrame>* FindAnimationFrame(uint32 Id, float Frame);
		void Append(const AcObject& Object, const FAcNativeOriginalViewAppearance* Appearance,
			AcOriginalViewEntityFrame& Out, bool bExamine = false);

		FDatSource DatSource;
		AcCore::FDatContainer Portal;
		std::map<uint32, AcCore::FDatSetup> Setups;
		std::map<uint32, AcCore::FDatAnimation> Animations;
		TMap<uint32, FCachedPalette> Palettes;
		bool bTriedOpen = false;
		bool bOpened = false;
	};
}
