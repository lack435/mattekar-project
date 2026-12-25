#include "AcTerrainAmbience.h"

#include "AcCore/AcDatContainer.h"
#include "AcCore/AcSphereTransition.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace AcCore
{
	static constexpr float TerrainVertexMeters = 24.0f;
	static constexpr float AmbientFullWeightSquared = 400.0f;
	static constexpr float AmbientRangeSquared = 14400.0f;
	static constexpr float AmbientSourceHalfExtent = 10.0f;
	static constexpr float AmbientCenterThreshold = 0.03f;
	static constexpr float AmbientSectorRadians = 0.78539816f;
	static constexpr float AmbientJitterRadians = 0.39269909f;
	static constexpr uint32_t SoundTableKind = 0x20;

	void FTerrainAmbience::Load(std::vector<FDatAmbientProfile> InProfiles)
	{
		Profiles = std::move(InProfiles);
		Sources.assign(Profiles.size(), FSourceBlend{});
		NextAttempts.clear();
		NextAttempts.reserve(Profiles.size());
		for (const FDatAmbientProfile& Profile : Profiles)
		{
			NextAttempts.emplace_back(Profile.Sounds.size(), 0.0);
		}
		LastListener.reset();
		TotalWeight = 0.0f;
	}

	void FTerrainAmbience::FDirectionRange::Add(float Near, float Far)
	{
		Minimum = bPresent ? std::min(Minimum, Near) : Near;
		Maximum = bPresent ? std::max(Maximum, Far) : Far;
		bPresent = true;
	}

	void FTerrainAmbience::AddVertex(FSourceBlend& Blend, float X, float Y, float Z)
	{
		const float DistanceSquared = X * X + Y * Y + Z * Z;
		if (!(DistanceSquared <= AmbientRangeSquared))
		{
			return;
		}
		const float Weight = DistanceSquared <= AmbientFullWeightSquared
			? 1.0f : AmbientFullWeightSquared / DistanceSquared;
		TotalWeight += Weight;
		Blend.Weight += Weight;
		if (X * X + Y * Y < AmbientFullWeightSquared * 0.5f)
		{
			for (FDirectionRange& Direction : Blend.Directions)
			{
				Direction.Add(4.0f, AmbientSourceHalfExtent);
			}
			return;
		}

		const float East = std::abs(X);
		const float North = std::abs(Y);
		size_t Sector = 0;
		if (North > 2.0f * East)
		{
			Sector = Y < 0.0f ? 4 : 0;
		}
		else if (East > 2.0f * North)
		{
			Sector = X < 0.0f ? 6 : 2;
		}
		else if (X < 0.0f)
		{
			Sector = Y < 0.0f ? 5 : 7;
		}
		else
		{
			Sector = Y < 0.0f ? 3 : 1;
		}
		const float Distance = std::sqrt(DistanceSquared);
		Blend.Directions[Sector].Add(Distance - AmbientSourceHalfExtent, Distance + AmbientSourceHalfExtent);
	}

	void FTerrainAmbience::Refresh(const FDatSceneryLookup& Lookup, const FSphereTransitionWorld& World,
		const std::array<float, 256>& Heights, const FObjectPosition& Listener)
	{
		if (LastListener && LastListener->CellId == Listener.CellId &&
			LastListener->Origin.X == Listener.Origin.X && LastListener->Origin.Y == Listener.Origin.Y &&
			LastListener->Origin.Z == Listener.Origin.Z)
		{
			return;
		}
		LastListener = Listener;
		std::fill(Sources.begin(), Sources.end(), FSourceBlend{});
		TotalWeight = 0.0f;
		if (!Listener.CellId || World.IsEnclosedCell(Listener.CellId))
		{
			return;
		}

		const int32_t ListenerX = static_cast<int32_t>(Listener.CellId >> 24);
		const int32_t ListenerY = static_cast<int32_t>((Listener.CellId >> 16) & 0xFFu);
		for (int32_t BlockX = std::max(0, ListenerX - 1); BlockX <= std::min(254, ListenerX + 1); ++BlockX)
		{
			for (int32_t BlockY = std::max(0, ListenerY - 1); BlockY <= std::min(254, ListenerY + 1); ++BlockY)
			{
				const uint32_t BlockId = (static_cast<uint32_t>(BlockX) << 24) |
					(static_cast<uint32_t>(BlockY) << 16);
				const FDatLandBlock* Block = World.FindLandBlock(BlockId);
				if (!Block)
				{
					continue;
				}
				constexpr int32_t SideCells = 8;
				const float BlockOffsetX = (BlockX - ListenerX) * SideCells * TerrainVertexMeters - Listener.Origin.X;
				const float BlockOffsetY = (BlockY - ListenerY) * SideCells * TerrainVertexMeters - Listener.Origin.Y;
				for (int32_t X = 0; X < SideCells; ++X)
				{
					for (int32_t Y = 0; Y < SideCells; ++Y)
					{
						const size_t Vertex = X * (SideCells + 1) + Y;
						const std::optional<uint32_t> Scene = Lookup.FindSceneType(Block->Terrain[Vertex]);
						if (!Scene)
						{
							continue;
						}
						const uint32_t Profile = Lookup.AmbientProfileBySceneType[*Scene];
						if (Profile < Profiles.size() && (Profiles[Profile].SoundTableId >> 24) == SoundTableKind)
						{
							AddVertex(Sources[Profile], BlockOffsetX + X * TerrainVertexMeters,
								BlockOffsetY + Y * TerrainVertexMeters, Heights[Block->Heights[Vertex]] - Listener.Origin.Z);
						}
					}
				}
			}
		}
	}

	FObjectPosition FTerrainAmbience::PlaceIntermittent(const FSourceBlend& Blend, const FObjectPosition& Listener,
		const std::function<float()>& Draw) const
	{
		std::array<size_t, 8> Sectors{};
		size_t Count = 0;
		for (size_t Index = 0; Index < Blend.Directions.size(); ++Index)
		{
			if (Blend.Directions[Index].bPresent)
			{
				Sectors[Count++] = Index;
			}
		}
		const size_t Sector = Sectors[static_cast<size_t>(Draw() * Count)];
		const FDirectionRange& Range = Blend.Directions[Sector];
		const float Heading = Sector * AmbientSectorRadians + (Draw() - 0.5f) * AmbientJitterRadians;
		const float RadiusDraw = Draw();
		const float Radius = Range.Minimum + (Range.Maximum - Range.Minimum) * RadiusDraw * RadiusDraw;
		FObjectPosition Source = Listener;
		Source.Origin.X += Radius * std::sin(Heading);
		Source.Origin.Y += Radius * std::cos(Heading);
		return Source;
	}

	std::vector<FTerrainAmbientPlay> FTerrainAmbience::Tick(const FDatSceneryLookup& Lookup,
		const FSphereTransitionWorld& World, const std::array<float, 256>& Heights,
		const std::function<const std::vector<uint8_t>&(uint32_t)>& FindSoundTable, const FObjectPosition& Listener, double Now, const std::function<float()>& Draw)
	{
		std::vector<FTerrainAmbientPlay> Plays;
		if (Profiles.empty())
		{
			return Plays;
		}
		Refresh(Lookup, World, Heights, Listener);
		for (size_t ProfileIndex = 0; ProfileIndex < Profiles.size(); ++ProfileIndex)
		{
			const FDatAmbientProfile& Profile = Profiles[ProfileIndex];
			const FSourceBlend& Blend = Sources[ProfileIndex];
			if (Blend.Weight <= 0.0f)
			{
				continue;
			}
			const float Share = Blend.Weight / TotalWeight;
			const std::vector<uint8_t>& Sounds = FindSoundTable(Profile.SoundTableId);
			for (size_t SoundIndex = 0; SoundIndex < Profile.Sounds.size(); ++SoundIndex)
			{
				const FDatAmbientSound& Entry = Profile.Sounds[SoundIndex];
				double& Next = NextAttempts[ProfileIndex][SoundIndex];
				if (Now < Next || !std::isfinite(Entry.MinInterval) || !std::isfinite(Entry.MaxInterval) ||
					!std::isfinite(Entry.BaseChance) || !std::isfinite(Entry.Volume))
				{
					continue;
				}
				const bool bCentered = Entry.BaseChance == 0.0f;
				const float Volume = bCentered ? Entry.Volume * Share : Entry.Volume;
				if (bCentered && Volume < AmbientCenterThreshold)
				{
					continue;
				}
				const bool bPlay = bCentered || Draw() < Share * Entry.BaseChance;
				const float Interval = bCentered ? Entry.MinInterval :
					Entry.MinInterval + (Entry.MaxInterval - Entry.MinInterval) * Draw();
				Next = Now + std::max(0.001f, Interval);
				if (!bPlay || Sounds.empty())
				{
					continue;
				}
				FTerrainAmbientPlay Play;
				if (!SelectDatSound(Sounds.data(), Sounds.size(), Entry.SoundType, Draw(), Play.Sound) ||
					!PassesSoundProbability(Play.Sound.Probability, static_cast<uint16_t>(Draw() * 32768.0f)))
				{
					continue;
				}
				const FObjectPosition Source = bCentered ? Listener : PlaceIntermittent(Blend, Listener, Draw);
				Play.Placement = PlaceSound(Listener, Source, Volume);
				if (Play.Placement.bAudible)
				{
					Play.SoundType = Entry.SoundType;
					Play.Volume = Volume;
					Play.bCentered = bCentered;
					Plays.push_back(Play);
				}
			}
		}
		return Plays;
	}
}
