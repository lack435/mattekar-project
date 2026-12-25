#pragma once

#include "AcCore/AcServerSound.h"
#include "AcDatScenery.h"

#include <array>
#include <functional>
#include <optional>

namespace AcCore
{
	class FSphereTransitionWorld;

	class FTerrainAmbience final
	{
	public:
		void Load(std::vector<FDatAmbientProfile> InProfiles);
		std::vector<FTerrainAmbientPlay> Tick(const FDatSceneryLookup& Lookup, const FSphereTransitionWorld& World,
			const std::array<float, 256>& Heights,
			const std::function<const std::vector<uint8_t>&(uint32_t)>& FindSoundTable, const FObjectPosition& Listener,
			double Now, const std::function<float()>& Draw);

	private:
		struct FDirectionRange
		{
			float Minimum = 0.0f;
			float Maximum = 0.0f;
			bool bPresent = false;

			void Add(float Near, float Far);
		};

		struct FSourceBlend
		{
			float Weight = 0.0f;
			std::array<FDirectionRange, 8> Directions{};
		};

		void Refresh(const FDatSceneryLookup& Lookup, const FSphereTransitionWorld& World,
			const std::array<float, 256>& Heights, const FObjectPosition& Listener);
		void AddVertex(FSourceBlend& Blend, float X, float Y, float Z);
		FObjectPosition PlaceIntermittent(const FSourceBlend& Blend, const FObjectPosition& Listener,
			const std::function<float()>& Draw) const;

		std::vector<FDatAmbientProfile> Profiles;
		std::vector<FSourceBlend> Sources;
		std::vector<std::vector<double>> NextAttempts;
		std::optional<FObjectPosition> LastListener;
		float TotalWeight = 0.0f;
	};
}
