#include "AcVideoMemoryEstimate.h"
#include "AcSettingsModel.h"
#include "Misc/ConfigCacheIni.h"

static constexpr double GAcMegabyte = 1024.0 * 1024.0;

FAcVideoMemoryModel FAcVideoMemoryModel::Load(const FString& Section, const FString& Ini)
{
	FAcVideoMemoryModel Model;
	if (!GConfig) { return Model; }
	for (const TCHAR* Group : {TEXT("ViewDistance"), TEXT("AntiAliasing"), TEXT("Shadow"), TEXT("GlobalIllumination"),
		TEXT("Reflection"), TEXT("PostProcess"), TEXT("Texture"), TEXT("Effects"), TEXT("Foliage"), TEXT("Shading"),
		TEXT("Landscape")})
	{
		FString Row;
		if (!GConfig->GetString(*Section, Group, Row, Ini)) { continue; }
		TArray<FString> Cells;
		Row.ParseIntoArrayWS(Cells);
		if (Cells.Num() != 4) { continue; }
		TArray<double, TInlineAllocator<4>>& Levels = Model.GroupMegabytes.Add(Group);
		for (const FString& Cell : Cells) { Levels.Add(FCString::Atod(*Cell)); }
	}
	GConfig->GetDouble(*Section, TEXT("InternalPixelBytes"), Model.InternalPixelBytes, Ini);
	GConfig->GetDouble(*Section, TEXT("OutputPixelBytes"), Model.OutputPixelBytes, Ini);
	GConfig->GetDouble(*Section, TEXT("WorldBaselineMB"), Model.WorldBaselineMegabytes, Ini);
	return Model;
}

const FAcVideoMemoryModel& FAcVideoMemoryModel::Get()
{
	static const FAcVideoMemoryModel Model = Load(TEXT("Mattekar.VideoMemory"), GScalabilityIni);
	return Model;
}

double FAcVideoMemoryModel::CostMegabytes(const FMattekarEngineSettingsValues& Settings) const
{
	const TPair<const TCHAR*, int32> Levels[] = {
		{TEXT("ViewDistance"), Settings.ViewDistanceQuality}, {TEXT("AntiAliasing"), Settings.AntiAliasingQuality},
		{TEXT("Shadow"), Settings.ShadowQuality}, {TEXT("GlobalIllumination"), Settings.GlobalIlluminationQuality},
		{TEXT("Reflection"), Settings.ReflectionQuality}, {TEXT("PostProcess"), Settings.PostProcessQuality},
		{TEXT("Texture"), Settings.TextureQuality}, {TEXT("Effects"), Settings.EffectsQuality},
		{TEXT("Foliage"), Settings.FoliageQuality}, {TEXT("Shading"), Settings.ShadingQuality},
		{TEXT("Landscape"), Settings.LandscapeQuality}};
	double Megabytes = 0.0;
	for (const TPair<const TCHAR*, int32>& Level : Levels)
	{
		const TArray<double, TInlineAllocator<4>>* Costs = GroupMegabytes.Find(Level.Key);
		if (Costs) { Megabytes += (*Costs)[FMath::Clamp(Level.Value, 0, 3)]; }
	}
	const double OutputPixels = double(FMath::Max(Settings.Resolution.X, 0)) * FMath::Max(Settings.Resolution.Y, 0);
	const double Scale = FMath::Clamp(Settings.ResolutionScale, 1.0f, 100.0f) / 100.0;
	Megabytes += (OutputPixels * Scale * Scale * InternalPixelBytes + OutputPixels * OutputPixelBytes) / GAcMegabyte;
	return Megabytes;
}

EAcVideoMemoryBand AcVideoMemory::BandFor(uint64 Bytes, uint64 BudgetBytes)
{
	if (BudgetBytes == 0) { return EAcVideoMemoryBand::Unknown; }
	const double Share = double(Bytes) / double(BudgetBytes);
	return Share < 0.8 ? EAcVideoMemoryBand::Comfortable : Share <= 0.9 ? EAcVideoMemoryBand::Tight : EAcVideoMemoryBand::Over;
}

FAcVideoMemoryEstimate AcVideoMemory::Estimate(const FAcVideoMemoryModel& Model, const FAcVideoMemoryReading& Live,
	bool bInWorld, const FMattekarEngineSettingsValues& Committed, const FMattekarEngineSettingsValues& Draft)
{
	FAcVideoMemoryEstimate Out;
	if (!Live.IsValid()) { return Out; }
	Out.BudgetBytes = Live.BudgetBytes;
	Out.bApproximate = !bInWorld;
	const double Megabytes = bInWorld
		? Live.UsageBytes / GAcMegabyte - Model.CostMegabytes(Committed) + Model.CostMegabytes(Draft)
		: Model.WorldBaselineMegabytes + Model.CostMegabytes(Draft);
	Out.Bytes = static_cast<uint64>(FMath::Max(Megabytes, 0.0) * GAcMegabyte);
	Out.Band = BandFor(Out.Bytes, Out.BudgetBytes);
	return Out;
}
