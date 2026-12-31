#include "AcRuntimeContentStressProof.h"

#include "AcBridgeLog.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeStaticMesh.h"
#include "AcScreenshot.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/PointLight.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMisc.h"
#include "MaterialDomain.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Materials/Material.h"
#include "RHI.h"
#include "RHIStats.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
	struct FVisualCase
	{
		FString Role;
		uint32 SourceId = 0;
		uint32 SurfaceId = 0;
		uint32 ReferenceSurfaceId = 0;
	};

	struct FStressSource
	{
		uint32 SourceId = 0;
		uint64 EstimatedChargeBytes = 0;
	};

	struct FGate
	{
		uint64 BudgetBytes = 0;
		int32 MinimumSourceCount = 0;
		int32 MinimumCommitCount = 0;
		int32 MinimumReloadCount = 0;
		int32 MinimumEvictionCount = 0;
		double MaximumFrameMs = 0.0;
		double MaximumP95FrameMs = 0.0;
		double MaximumCommitMs = 0.0;
		double MaximumDrainMs = 0.0;
		uint64 MaximumProcessDeltaBytes = 0;
		uint64 MaximumGpuDeltaBytes = 0;
		uint64 MaximumPreparedBytes = 0;
		double MaximumReloadMs = 0.0;
		double MaximumP95ReloadMs = 0.0;
		double MaximumEvictionsPerReload = 0.0;
	};

	enum class EPhase
	{
		WaitForWorld,
		StressWarmup,
		InitialLoad,
		PinPolicy,
		OverBudget,
		Reload,
		Cancellation,
		ShutdownDrain,
		VisualLoad,
		VisualWarmup,
		ScreenshotWait,
		Finish,
	};

	bool ParseHexId(const FString& Text, uint32& Out)
	{
		if (Text.Len() != 10 || !Text.StartsWith(TEXT("0x"), ESearchCase::IgnoreCase)) return false;
		for (int32 Index = 2; Index < Text.Len(); ++Index)
		{
			if (!FChar::IsHexDigit(Text[Index])) return false;
		}
		const uint64 Value = FCString::Strtoui64(*Text.Mid(2), nullptr, 16);
		if (Value == 0 || Value > MAX_uint32) return false;
		Out = static_cast<uint32>(Value);
		return true;
	}

	bool ReadJson(const FString& Path, TSharedPtr<FJsonObject>& Out, FString& Error)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path))
		{
			Error = FString::Printf(TEXT("cannot read JSON %s"), *Path);
			return false;
		}
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		if (!FJsonSerializer::Deserialize(Reader, Out) || !Out.IsValid())
		{
			Error = FString::Printf(TEXT("invalid JSON %s"), *Path);
			return false;
		}
		return true;
	}

	bool RequireNumber(
		const TSharedPtr<FJsonObject>& Json, const TCHAR* Name, double& Out, FString& Error)
	{
		if (!Json->TryGetNumberField(Name, Out) || !FMath::IsFinite(Out) || Out < 0.0)
		{
			Error = FString::Printf(TEXT("gate field %s is missing or invalid"), Name);
			return false;
		}
		return true;
	}

	bool RequireInteger(
		const TSharedPtr<FJsonObject>& Json, const TCHAR* Name, uint64 Maximum,
		uint64& Out, FString& Error)
	{
		double Value = 0.0;
		if (!RequireNumber(Json, Name, Value, Error) || Value != FMath::FloorToDouble(Value) ||
			Value > static_cast<double>(Maximum))
		{
			Error = FString::Printf(TEXT("gate field %s must be a bounded integer"), Name);
			return false;
		}
		Out = static_cast<uint64>(Value);
		return true;
	}

	double Percentile(TArray<double> Values, double Fraction)
	{
		if (Values.IsEmpty()) return 0.0;
		Values.Sort();
		const int32 Index = FMath::Clamp(
			FMath::CeilToInt(Fraction * static_cast<double>(Values.Num())) - 1,
			0, Values.Num() - 1);
		return Values[Index];
	}

	uint64 ProcessMemoryBytes()
	{
		return FPlatformMemory::GetStats().UsedPhysical;
	}

	bool GpuMemoryBytes(uint64& OutBytes)
	{
		FRHIMemoryStats Stats;
		RHIGetMemoryStats(Stats);
		OutBytes = Stats.IsValid() ? Stats.UsedLocal : 0;
		return Stats.IsValid();
	}

	int32 ConsoleInt(const TCHAR* Name)
	{
		const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
		return Variable ? Variable->GetInt() : -1;
	}

	class FPackagedStressHarness
	{
	public:
		bool Start()
		{
			if (!FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeContentStressArchive="), ArchivePath) ||
				!FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeContentStressManifest="), ManifestPath) ||
				!FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeContentStressGate="), GatePath) ||
				!FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeContentStressOutput="), OutputDir))
			{
				UE_LOG(LogAcRuntimeContent, Error,
					TEXT("MATTEKAR_RUNTIME_CONTENT_STRESS FAIL reason=missing-command-line-input"));
				FPlatformMisc::RequestExitWithStatus(false, 1);
				return true;
			}
			IFileManager::Get().MakeDirectory(*OutputDir, true);
			FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeContentStressMode="), Mode);
			if (Mode.IsEmpty()) Mode = TEXT("runtime");
			bRuntimeMode = Mode.Equals(TEXT("runtime"), ESearchCase::IgnoreCase);
			if (!bRuntimeMode && !Mode.Equals(TEXT("cooked"), ESearchCase::IgnoreCase))
			{
				Fail(TEXT("mode must be runtime or cooked"));
				Finish();
				return true;
			}
			if (!LoadInputs())
			{
				Finish();
				return true;
			}
			Ticker = FTSTicker::GetCoreTicker().AddTicker(
				FTickerDelegate::CreateRaw(this, &FPackagedStressHarness::Tick));
			return true;
		}

		void Stop()
		{
			if (Ticker.IsValid())
			{
				FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
				Ticker.Reset();
			}
			DestroyVisualScene();
			if (StressCache.IsValid()) StressCache->Deinitialize();
			if (VisualCache.IsValid()) VisualCache->Deinitialize();
		}

	private:
		bool LoadInputs()
		{
			FString Error;
			TSharedPtr<FJsonObject> Manifest;
			TSharedPtr<FJsonObject> GateJson;
			if (!ReadJson(ManifestPath, Manifest, Error) || !ReadJson(GatePath, GateJson, Error))
			{
				Fail(Error);
				return false;
			}
			FString Contract;
			double Schema = 0.0;
			if (!Manifest->TryGetNumberField(TEXT("schema"), Schema) || Schema != 1.0 ||
				!Manifest->TryGetStringField(TEXT("contract"), Contract) ||
				Contract != TEXT("mattekar.runtime-content-packaged-stress.v1"))
			{
				Fail(TEXT("manifest contract mismatch"));
				return false;
			}
			if (!GateJson->TryGetNumberField(TEXT("schema"), Schema) || Schema != 1.0 ||
				!GateJson->TryGetStringField(TEXT("contract"), Contract) ||
				Contract != TEXT("mattekar.runtime-content-packaged-stress-gate.v1"))
			{
				Fail(TEXT("gate contract mismatch"));
				return false;
			}
			const TArray<TSharedPtr<FJsonValue>>* SourceValues = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* VisualValues = nullptr;
			double ManifestSourceCount = 0.0;
			if (!Manifest->TryGetArrayField(TEXT("sources"), SourceValues) ||
				!Manifest->TryGetArrayField(TEXT("visual_cases"), VisualValues) ||
				!Manifest->TryGetNumberField(TEXT("source_count"), ManifestSourceCount) ||
				ManifestSourceCount != static_cast<double>(SourceValues->Num()))
			{
				Fail(TEXT("manifest sources or visual_cases are missing"));
				return false;
			}
			TSet<uint32> UniqueSourceIds;
			for (const TSharedPtr<FJsonValue>& Value : *SourceValues)
			{
				const TSharedPtr<FJsonObject> Object = Value->AsObject();
				FString Id;
				double EstimatedCharge = 0.0;
				if (!Object.IsValid() || !Object->TryGetStringField(TEXT("source_id"), Id) ||
					!Object->TryGetNumberField(TEXT("estimated_charge_bytes"), EstimatedCharge) ||
					!FMath::IsFinite(EstimatedCharge) || EstimatedCharge <= 0.0 ||
					EstimatedCharge != FMath::FloorToDouble(EstimatedCharge))
				{
					Fail(TEXT("manifest source is invalid"));
					return false;
				}
				uint32 ParsedId = 0;
				if (!ParseHexId(Id, ParsedId) || UniqueSourceIds.Contains(ParsedId))
				{
					Fail(TEXT("manifest source id is malformed or duplicated"));
					return false;
				}
				UniqueSourceIds.Add(ParsedId);
				SourceIds.Add(ParsedId);
				ReloadSources.Add({ParsedId, static_cast<uint64>(EstimatedCharge)});
			}
			ReloadSources.Sort([](const FStressSource& Left, const FStressSource& Right)
			{
				return Left.EstimatedChargeBytes != Right.EstimatedChargeBytes
					? Left.EstimatedChargeBytes > Right.EstimatedChargeBytes
					: Left.SourceId < Right.SourceId;
			});
			TSet<FString> VisualRoles;
			TSet<uint32> VisualSourceIds;
			for (const TSharedPtr<FJsonValue>& Value : *VisualValues)
			{
				const TSharedPtr<FJsonObject> Object = Value->AsObject();
				FVisualCase Case;
				FString SourceId;
				FString SurfaceId;
				FString ReferenceSurfaceId;
				if (!Object.IsValid() || !Object->TryGetStringField(TEXT("role"), Case.Role) ||
					!Object->TryGetStringField(TEXT("source_id"), SourceId) ||
					!Object->TryGetStringField(TEXT("surface_id"), SurfaceId) ||
					!Object->TryGetStringField(TEXT("reference_surface_id"), ReferenceSurfaceId))
				{
					Fail(TEXT("manifest visual case is invalid"));
					return false;
				}
				if (!ParseHexId(SourceId, Case.SourceId) || !ParseHexId(SurfaceId, Case.SurfaceId) ||
					!ParseHexId(ReferenceSurfaceId, Case.ReferenceSurfaceId) ||
					!UniqueSourceIds.Contains(Case.SourceId) || VisualRoles.Contains(Case.Role) ||
					VisualSourceIds.Contains(Case.SourceId))
				{
					Fail(TEXT("manifest visual case contains a malformed id"));
					return false;
				}
				VisualRoles.Add(Case.Role);
				VisualSourceIds.Add(Case.SourceId);
				VisualCases.Add(MoveTemp(Case));
			}
			const TArray<FString> RequiredRoles = {
				TEXT("opaque"), TEXT("masked"), TEXT("translucent"), TEXT("additive"),
				TEXT("palette_override"), TEXT("solid_color"), TEXT("single_sided"),
				TEXT("normal_tangent")};
			if (VisualRoles.Num() != RequiredRoles.Num() ||
				RequiredRoles.ContainsByPredicate(
					[&VisualRoles](const FString& Role) { return !VisualRoles.Contains(Role); }))
			{
				Fail(TEXT("manifest visual roles are incomplete or unknown"));
				return false;
			}

			double Number = 0.0;
			auto Read = [&](const TCHAR* Name, double& Target)
			{
				return RequireNumber(GateJson, Name, Target, Error);
			};
			uint64 Integer = 0;
			if (!RequireInteger(GateJson, TEXT("resident_budget_bytes"), MAX_int64, Integer, Error)) { Fail(Error); return false; }
			Gate.BudgetBytes = Integer;
			if (!RequireInteger(GateJson, TEXT("minimum_source_count"), MAX_int32, Integer, Error)) { Fail(Error); return false; }
			Gate.MinimumSourceCount = static_cast<int32>(Integer);
			if (!RequireInteger(GateJson, TEXT("minimum_commit_count"), MAX_int32, Integer, Error)) { Fail(Error); return false; }
			Gate.MinimumCommitCount = static_cast<int32>(Integer);
			if (!RequireInteger(GateJson, TEXT("minimum_reload_count"), MAX_int32, Integer, Error)) { Fail(Error); return false; }
			Gate.MinimumReloadCount = static_cast<int32>(Integer);
			if (!RequireInteger(GateJson, TEXT("minimum_eviction_count"), MAX_int32, Integer, Error)) { Fail(Error); return false; }
			Gate.MinimumEvictionCount = static_cast<int32>(Integer);
			if (!Read(TEXT("maximum_frame_milliseconds"), Gate.MaximumFrameMs) ||
				!Read(TEXT("maximum_p95_frame_milliseconds"), Gate.MaximumP95FrameMs) ||
				!Read(TEXT("maximum_commit_milliseconds"), Gate.MaximumCommitMs) ||
				!Read(TEXT("maximum_drain_milliseconds"), Gate.MaximumDrainMs))
			{
				Fail(Error); return false;
			}
			if (!RequireInteger(GateJson, TEXT("maximum_process_memory_delta_bytes"), MAX_int64, Integer, Error)) { Fail(Error); return false; }
			Gate.MaximumProcessDeltaBytes = Integer;
			if (!RequireInteger(GateJson, TEXT("maximum_gpu_memory_delta_bytes"), MAX_int64, Integer, Error)) { Fail(Error); return false; }
			Gate.MaximumGpuDeltaBytes = Integer;
			if (!RequireInteger(GateJson, TEXT("maximum_prepared_bytes"), MAX_int64, Integer, Error)) { Fail(Error); return false; }
			Gate.MaximumPreparedBytes = Integer;
			if (!Read(TEXT("maximum_reload_milliseconds"), Gate.MaximumReloadMs) ||
				!Read(TEXT("maximum_p95_reload_milliseconds"), Gate.MaximumP95ReloadMs) ||
				!Read(TEXT("maximum_evictions_per_reload"), Gate.MaximumEvictionsPerReload))
			{
				Fail(Error); return false;
			}
			if (SourceIds.Num() < Gate.MinimumSourceCount || VisualCases.Num() != 8)
			{
				Fail(TEXT("manifest does not meet the predeclared source/visual count"));
				return false;
			}
			return true;
		}

		bool Tick(float DeltaSeconds)
		{
			if (bFinished) return false;
			if (GIsEditor || IsRunningCommandlet())
			{
				Fail(TEXT("gate must run in a packaged game"));
				Finish();
				return false;
			}
			UWorld* World = GEngine && GEngine->GameViewport
				? GEngine->GameViewport->GetWorld() : nullptr;
			if (World == nullptr || World->GetFirstPlayerController() == nullptr)
			{
				if (++WaitFrames > 1800)
				{
					Fail(TEXT("game viewport timed out"));
					Finish();
					return false;
				}
				return true;
			}
			if (Phase == EPhase::WaitForWorld)
			{
				WorldPtr = World;
				if (bRuntimeMode) BeginStress();
				else BeginVisuals();
				return true;
			}
			if (bRecordStressFrame)
			{
				FrameMilliseconds.Add(static_cast<double>(DeltaSeconds) * 1000.0);
				PeakProcessBytes = FMath::Max(PeakProcessBytes, ProcessMemoryBytes());
				uint64 CurrentGpuBytes = 0;
				bGpuMemoryAvailable = GpuMemoryBytes(CurrentGpuBytes) && bGpuMemoryAvailable;
				PeakGpuBytes = FMath::Max(PeakGpuBytes, CurrentGpuBytes);
			}
			switch (Phase)
			{
			case EPhase::StressWarmup: TickStressWarmup(); break;
			case EPhase::InitialLoad: TickInitialLoad(); break;
			case EPhase::PinPolicy: TickPinPolicy(); break;
			case EPhase::OverBudget: TickOverBudget(); break;
			case EPhase::Reload: TickReload(); break;
			case EPhase::Cancellation: TickCancellation(); break;
			case EPhase::ShutdownDrain: TickShutdownDrain(); break;
			case EPhase::VisualLoad: TickVisualLoad(); break;
			case EPhase::VisualWarmup: TickVisualWarmup(); break;
			case EPhase::ScreenshotWait: TickScreenshotWait(); break;
			case EPhase::Finish: Finish(); return false;
			default: break;
			}
			return !bFinished;
		}

		void BeginStress()
		{
			StressCache.Reset(NewObject<UAcRuntimeContentCacheDomain>(GetTransientPackage()));
			FString Error;
			if (!StressCache.IsValid() ||
				!StressCache->ConfigureArchive(ArchivePath, Gate.BudgetBytes, Error))
			{
				Fail(FString::Printf(TEXT("cache configure failed: %s"), *Error));
				Phase = EPhase::Finish;
				return;
			}
			PhaseStartSeconds = FPlatformTime::Seconds();
			Phase = EPhase::StressWarmup;
		}

		void TickStressWarmup()
		{
			// Exclude one-time renderer/PSO/streaming allocation from cache-attributable deltas.
			// The measured interval begins only after five seconds of an idle packaged viewport.
			if (FPlatformTime::Seconds() - PhaseStartSeconds < 5.0) return;
			BaselineProcessBytes = ProcessMemoryBytes();
			bGpuMemoryAvailable = GpuMemoryBytes(BaselineGpuBytes);
			PeakProcessBytes = BaselineProcessBytes;
			PeakGpuBytes = BaselineGpuBytes;
			for (uint32 SourceId : SourceIds)
			{
				StressCache->RequestBoundStaticMesh(SourceId);
				StressCache->RequestBoundStaticMesh(SourceId);
			}
			bRecordStressFrame = true;
			PhaseStartSeconds = FPlatformTime::Seconds();
			Phase = EPhase::InitialLoad;
		}

		bool TimedOut(double Seconds = 60.0)
		{
			if (FPlatformTime::Seconds() - PhaseStartSeconds <= Seconds) return false;
			Fail(TEXT("phase timed out"));
			Phase = EPhase::Finish;
			return true;
		}

		bool Quiescent(const FAcRuntimeContentCacheStats& Stats) const
		{
			return Stats.QueuedCount == 0 && Stats.ActiveTasks == 0 && Stats.PreparedCount == 0;
		}

		void TickInitialLoad()
		{
			StressCache->Pump();
			const FAcRuntimeContentCacheStats Stats = StressCache->GetStats();
			if (!Quiescent(Stats)) { TimedOut(); return; }
			if (Stats.CommitCount < static_cast<uint64>(Gate.MinimumCommitCount) ||
				Stats.CoalescedRequests < static_cast<uint64>(SourceIds.Num()))
			{
				Fail(TEXT("initial concurrency/coalescing gate failed"));
				Phase = EPhase::Finish;
				return;
			}
			Phase = EPhase::PinPolicy;
			PhaseStartSeconds = FPlatformTime::Seconds();
		}

		void TickPinPolicy()
		{
			uint32 ResidentSource = 0;
			for (uint32 SourceId : SourceIds)
			{
				if (StressCache->FindBoundStaticMesh(SourceId)) { ResidentSource = SourceId; break; }
			}
			if (ResidentSource == 0)
			{
				Fail(TEXT("pin policy had no resident source")); Phase = EPhase::Finish; return;
			}
			UStaticMesh* Pinned = StressCache->AcquireBoundStaticMesh(ResidentSource);
			FString Error;
			const bool bPinnedReconfigureRejected = Pinned != nullptr &&
				!StressCache->ConfigureArchive(ArchivePath, Gate.BudgetBytes, Error) &&
				StressCache->FindBoundStaticMesh(ResidentSource) != nullptr;
			const bool bReleased = StressCache->ReleaseBoundStaticMesh(ResidentSource);
			const bool bBadPathRejected = !StressCache->ConfigureArchive(
				ArchivePath + TEXT(".missing"), Gate.BudgetBytes, Error) &&
				StressCache->FindBoundStaticMesh(ResidentSource) != nullptr;
			if (!bPinnedReconfigureRejected || !bReleased || !bBadPathRejected)
			{
				Fail(TEXT("pin or non-destructive reconfiguration gate failed"));
				Phase = EPhase::Finish; return;
			}
			if (!StressCache->SetBudgetBytes(1))
			{
				Fail(TEXT("could not enter over-budget phase")); Phase = EPhase::Finish; return;
			}
			RejectionsBefore = StressCache->GetStats().Rejections;
			StressCache->RequestBoundStaticMesh(SourceIds.Last());
			Phase = EPhase::OverBudget;
			PhaseStartSeconds = FPlatformTime::Seconds();
		}

		void TickOverBudget()
		{
			StressCache->Pump();
			const FAcRuntimeContentCacheStats Stats = StressCache->GetStats();
			if (Stats.Rejections <= RejectionsBefore)
			{
				TimedOut(); return;
			}
			if (!StressCache->SetBudgetBytes(Gate.BudgetBytes))
			{
				Fail(TEXT("could not restore cache budget")); Phase = EPhase::Finish; return;
			}
			ReloadIndex = 0;
			ReloadPhaseStartStats = StressCache->GetStats();
			BeginNextReload();
		}

		void BeginNextReload()
		{
			while (ReloadIndex < ReloadSources.Num())
			{
				ReloadSource = ReloadSources[ReloadIndex++].SourceId;
				if (StressCache->FindBoundStaticMesh(ReloadSource) == nullptr) break;
				ReloadSource = 0;
			}
			if (ReloadSource == 0)
			{
				Phase = EPhase::Cancellation;
				PhaseStartSeconds = FPlatformTime::Seconds();
				return;
			}
			ReloadStartSeconds = FPlatformTime::Seconds();
			const FAcRuntimeContentCacheStats Before = StressCache->GetStats();
			ReloadMissesBefore = Before.Misses;
			ReloadCommitsBefore = Before.CommitCount;
			ReloadEvictionsBefore = Before.Evictions;
			if (!StressCache->RequestBoundStaticMesh(ReloadSource))
			{
				Fail(FString::Printf(TEXT("reload request 0x%08X failed"), ReloadSource));
				Phase = EPhase::Finish; return;
			}
			if (StressCache->GetStats().Misses != ReloadMissesBefore + 1)
			{
				Fail(TEXT("reload request was not a cold cache miss"));
				Phase = EPhase::Finish; return;
			}
			Phase = EPhase::Reload;
			PhaseStartSeconds = ReloadStartSeconds;
		}

		void TickReload()
		{
			StressCache->Pump();
			if (StressCache->FindBoundStaticMesh(ReloadSource))
			{
				const FAcRuntimeContentCacheStats Stats = StressCache->GetStats();
				if (Stats.CommitCount <= ReloadCommitsBefore)
				{
					Fail(TEXT("reload became resident without a new commit"));
					Phase = EPhase::Finish; return;
				}
				ReloadMilliseconds.Add(
					(FPlatformTime::Seconds() - ReloadStartSeconds) * 1000.0);
				ReloadEvictionCounts.Add(Stats.Evictions - ReloadEvictionsBefore);
				ReloadSource = 0;
				BeginNextReload();
				return;
			}
			TimedOut();
		}

		void TickCancellation()
		{
			for (uint32 SourceId : SourceIds) StressCache->RequestBoundStaticMesh(SourceId);
			StressCache->Pump();
			FAcRuntimeContentCacheStats Before = StressCache->GetStats();
			FString Error;
			const double DrainStartSeconds = FPlatformTime::Seconds();
			if ((Before.QueuedCount + Before.ActiveTasks + Before.PreparedCount) == 0 ||
				!StressCache->ConfigureArchive(ArchivePath, Gate.BudgetBytes, Error))
			{
				Fail(FString::Printf(TEXT("cancellation reconfigure failed: %s"), *Error));
				Phase = EPhase::Finish; return;
			}
			MaximumSynchronousDrainMilliseconds = FMath::Max(
				MaximumSynchronousDrainMilliseconds,
				(FPlatformTime::Seconds() - DrainStartSeconds) * 1000.0);
			const FAcRuntimeContentCacheStats After = StressCache->GetStats();
			if (!After.bLastDrainComplete || After.LastDrainRequestCount < 1 ||
				After.Cancellations <= Before.Cancellations)
			{
				Fail(TEXT("cancellation drain accounting failed"));
				Phase = EPhase::Finish; return;
			}
			Phase = EPhase::ShutdownDrain;
			PhaseStartSeconds = FPlatformTime::Seconds();
		}

		void TickShutdownDrain()
		{
			for (uint32 SourceId : SourceIds) StressCache->RequestBoundStaticMesh(SourceId);
			StressCache->Pump();
			const FAcRuntimeContentCacheStats Before = StressCache->GetStats();
			if ((Before.QueuedCount + Before.ActiveTasks + Before.PreparedCount) == 0)
			{
				Fail(TEXT("shutdown phase had no outstanding work"));
				Phase = EPhase::Finish; return;
			}
			const double DrainStartSeconds = FPlatformTime::Seconds();
			StressCache->Deinitialize();
			MaximumSynchronousDrainMilliseconds = FMath::Max(
				MaximumSynchronousDrainMilliseconds,
				(FPlatformTime::Seconds() - DrainStartSeconds) * 1000.0);
			FinalStats = StressCache->GetStats();
			bRecordStressFrame = false;
			EvaluateStress();
			if (Failures.IsEmpty()) BeginVisuals();
			else Phase = EPhase::Finish;
		}

		void EvaluateStress()
		{
			const double MaxFrame = FrameMilliseconds.IsEmpty()
				? 0.0 : *Algo::MaxElement(FrameMilliseconds);
			const double P95Frame = Percentile(FrameMilliseconds, 0.95);
			const double MaxReload = ReloadMilliseconds.IsEmpty()
				? 0.0 : *Algo::MaxElement(ReloadMilliseconds);
			const double P95Reload = Percentile(ReloadMilliseconds, 0.95);
			uint64 ReloadEvictionTotal = 0;
			for (uint64 Count : ReloadEvictionCounts) ReloadEvictionTotal += Count;
			const uint64 MaximumEvictionsPerReload = ReloadEvictionCounts.IsEmpty()
				? 0 : *Algo::MaxElement(ReloadEvictionCounts);
			const uint64 ProcessDelta = PeakProcessBytes > BaselineProcessBytes
				? PeakProcessBytes - BaselineProcessBytes : 0;
			const uint64 GpuDelta = PeakGpuBytes > BaselineGpuBytes
				? PeakGpuBytes - BaselineGpuBytes : 0;
			const double Churn = ReloadMilliseconds.IsEmpty() ? 0.0 :
				static_cast<double>(ReloadEvictionTotal) / ReloadMilliseconds.Num();
			const double MaximumDrain = FMath::Max(
				FinalStats.MaximumDrainMilliseconds, MaximumSynchronousDrainMilliseconds);
			if (!FinalStats.bLastDrainComplete || FinalStats.ResidentCount != 0 ||
				FinalStats.QueuedCount != 0 || FinalStats.ActiveTasks != 0 ||
				FinalStats.PreparedCount != 0 ||
				FinalStats.MaximumResidentBytes > Gate.BudgetBytes ||
				FinalStats.MaximumPreparationPressureBytes > Gate.MaximumPreparedBytes ||
				FinalStats.MaximumCommitMilliseconds > Gate.MaximumCommitMs ||
				MaximumDrain > Gate.MaximumDrainMs ||
				ReloadMilliseconds.Num() < Gate.MinimumReloadCount ||
				ReloadEvictionCounts.Num() != ReloadMilliseconds.Num() ||
				ReloadEvictionTotal < static_cast<uint64>(Gate.MinimumEvictionCount) ||
				FinalStats.Misses < ReloadPhaseStartStats.Misses + ReloadMilliseconds.Num() ||
				FinalStats.CommitCount < ReloadPhaseStartStats.CommitCount + ReloadMilliseconds.Num() ||
				MaxFrame > Gate.MaximumFrameMs || P95Frame > Gate.MaximumP95FrameMs ||
				MaxReload > Gate.MaximumReloadMs || P95Reload > Gate.MaximumP95ReloadMs ||
				ProcessDelta > Gate.MaximumProcessDeltaBytes ||
				!bGpuMemoryAvailable || GpuDelta > Gate.MaximumGpuDeltaBytes ||
				MaximumEvictionsPerReload > Gate.MaximumEvictionsPerReload)
			{
				Fail(TEXT("one or more predeclared stress thresholds failed"));
			}
			StressSummary = MakeShared<FJsonObject>();
			StressSummary->SetNumberField(TEXT("frame_max_ms"), MaxFrame);
			StressSummary->SetNumberField(TEXT("frame_p95_ms"), P95Frame);
			StressSummary->SetNumberField(TEXT("commit_max_ms"), FinalStats.MaximumCommitMilliseconds);
			StressSummary->SetNumberField(TEXT("drain_max_ms"), MaximumDrain);
			StressSummary->SetNumberField(TEXT("cache_drain_max_ms"), FinalStats.MaximumDrainMilliseconds);
			StressSummary->SetNumberField(TEXT("synchronous_drain_max_ms"), MaximumSynchronousDrainMilliseconds);
			StressSummary->SetNumberField(TEXT("process_delta_bytes"), static_cast<double>(ProcessDelta));
			StressSummary->SetNumberField(TEXT("gpu_delta_bytes"), static_cast<double>(GpuDelta));
			StressSummary->SetNumberField(TEXT("peak_prepared_bytes"),
				static_cast<double>(FinalStats.MaximumPreparationPressureBytes));
			StressSummary->SetNumberField(TEXT("peak_completed_prepared_bytes"),
				static_cast<double>(FinalStats.MaximumPreparedBytes));
			StressSummary->SetNumberField(TEXT("peak_resident_bytes"), static_cast<double>(FinalStats.MaximumResidentBytes));
			StressSummary->SetNumberField(TEXT("commits"), static_cast<double>(FinalStats.CommitCount));
			StressSummary->SetNumberField(TEXT("evictions"), static_cast<double>(FinalStats.Evictions));
			StressSummary->SetNumberField(TEXT("reload_count"), ReloadMilliseconds.Num());
			StressSummary->SetNumberField(TEXT("reload_max_ms"), MaxReload);
			StressSummary->SetNumberField(TEXT("reload_p95_ms"), P95Reload);
			StressSummary->SetNumberField(TEXT("evictions_per_reload"), Churn);
			StressSummary->SetNumberField(TEXT("maximum_evictions_per_reload"),
				static_cast<double>(MaximumEvictionsPerReload));
			StressSummary->SetBoolField(TEXT("gpu_memory_available"), bGpuMemoryAvailable);
			StressSummary->SetNumberField(TEXT("cancellations"), static_cast<double>(FinalStats.Cancellations));
			StressSummary->SetNumberField(TEXT("final_queued"), FinalStats.QueuedCount);
			StressSummary->SetNumberField(TEXT("final_active"), FinalStats.ActiveTasks);
			StressSummary->SetNumberField(TEXT("final_prepared"), FinalStats.PreparedCount);
			StressSummary->SetNumberField(TEXT("final_resident"), FinalStats.ResidentCount);
			StressSummary->SetBoolField(TEXT("drain_complete"), FinalStats.bLastDrainComplete);
		}

		void BeginVisuals()
		{
			VisualIndex = 0;
			if (bRuntimeMode)
			{
				VisualCache.Reset(NewObject<UAcRuntimeContentCacheDomain>(GetTransientPackage()));
				FString Error;
				if (!VisualCache.IsValid() ||
					!VisualCache->ConfigureArchive(ArchivePath, Gate.BudgetBytes, Error))
				{
					Fail(FString::Printf(TEXT("visual cache configure failed: %s"), *Error));
					Phase = EPhase::Finish; return;
				}
			}
			GEngine->Exec(WorldPtr.Get(), TEXT("ShowFlag.Atmosphere 0"));
			GEngine->Exec(WorldPtr.Get(), TEXT("ShowFlag.Fog 0"));
			GEngine->Exec(WorldPtr.Get(), TEXT("r.BufferVisualizationTarget None"));
			GEngine->Exec(WorldPtr.Get(), TEXT("ShowFlag.VisualizeBuffer 0"));
			for (TActorIterator<AActor> Iterator(WorldPtr.Get()); Iterator; ++Iterator)
			{
				if (Iterator->FindComponentByClass<UStaticMeshComponent>() ||
					Iterator->IsA<ALight>())
				{
					Iterator->SetActorHiddenInGame(true);
				}
			}
			LumenDgi = ConsoleInt(TEXT("r.DynamicGlobalIlluminationMethod"));
			LumenReflections = ConsoleInt(TEXT("r.ReflectionMethod"));
			LumenHardwareRt = ConsoleInt(TEXT("r.Lumen.HardwareRayTracing"));
			ShadowQuality = ConsoleInt(TEXT("r.ShadowQuality"));
			if (LumenDgi != 1 || LumenReflections != 1 || LumenHardwareRt != 1 || ShadowQuality <= 0)
			{
				Fail(TEXT("required Lumen or raster-shadow path is inactive"));
				Phase = EPhase::Finish;
				return;
			}
			Phase = EPhase::VisualLoad;
			PhaseStartSeconds = FPlatformTime::Seconds();
		}

		UStaticMesh* CreateCookedDiagnostic(const FVisualCase& Case)
		{
			const FString MaterialPath = FString::Printf(
				TEXT("/Game/AcAssets/Shared/Materials/surface_0x%08X.surface_0x%08X"),
				Case.ReferenceSurfaceId, Case.ReferenceSurfaceId);
			UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, *MaterialPath);
			if (!Material)
			{
				Fail(FString::Printf(TEXT("cooked material missing: %s"), *MaterialPath));
				return nullptr;
			}
			FAcRuntimeStaticMeshData Data;
			Data.Sections.Add({Case.SurfaceId, 0, 6});
			Data.Vertices = {
				{FVector3f(-100, 0, -100), FVector3f(0, -1, 0), FVector2f(0, 1)},
				{FVector3f(-100, 0,  100), FVector3f(0, -1, 0), FVector2f(0, 0)},
				{FVector3f( 100, 0,  100), FVector3f(0, -1, 0), FVector2f(1, 0)},
				{FVector3f( 100, 0, -100), FVector3f(0, -1, 0), FVector2f(1, 1)},
			};
			Data.Indices = {0, 1, 2, 0, 2, 3};
			FString Error;
			UMaterialInterface* Materials[] = {Material};
			UStaticMesh* Mesh = FAcRuntimeStaticMesh::CreateTransient(
				WorldPtr.Get(), Data, Materials, Error);
			if (!Mesh) Fail(FString::Printf(TEXT("cooked diagnostic mesh failed: %s"), *Error));
			return Mesh;
		}

		UStaticMesh* LoadCookedMesh(uint32 SourceId)
		{
			const FString Stem = FString::Printf(TEXT("gfxobj_0x%08X"), SourceId);
			const FString Path = FString::Printf(
				TEXT("/Game/AcAssets/gfx/%s/%s/StaticMeshes/%s.%s"),
				*Stem, *Stem, *Stem, *Stem);
			UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *Path);
			if (!Mesh) Fail(FString::Printf(TEXT("cooked mesh missing: %s"), *Path));
			return Mesh;
		}

		void TickVisualLoad()
		{
			if (!VisualCases.IsValidIndex(VisualIndex))
			{
				Phase = EPhase::Finish; return;
			}
			const FVisualCase& Case = VisualCases[VisualIndex];
			UStaticMesh* Mesh = nullptr;
			if (bRuntimeMode)
			{
				VisualCache->RequestBoundStaticMesh(Case.SourceId);
				VisualCache->Pump();
				Mesh = VisualCache->FindBoundStaticMesh(Case.SourceId);
				if (!Mesh) { TimedOut(); return; }
			}
			else
			{
				Mesh = Case.Role == TEXT("normal_tangent")
					? LoadCookedMesh(Case.SourceId) : CreateCookedDiagnostic(Case);
				if (!Mesh) { Phase = EPhase::Finish; return; }
			}
			if (!CreateVisualScene(Mesh, Case))
			{
				Phase = EPhase::Finish; return;
			}
			if (Case.Role == TEXT("normal_tangent")) CaptureMeshSamples(Mesh);
			WarmupFrames = 0;
			ScreenshotStage = 0;
			Phase = EPhase::VisualWarmup;
		}

		bool CreateVisualScene(UStaticMesh* Mesh, const FVisualCase& Case)
		{
			DestroyVisualScene();
			UWorld* World = WorldPtr.Get();
			AActor* Actor = World ? World->SpawnActor<AActor>() : nullptr;
			UStaticMeshComponent* Component = Actor
				? NewObject<UStaticMeshComponent>(Actor, NAME_None, RF_Transient) : nullptr;
			if (!Actor || !Component) { Fail(TEXT("visual actor allocation failed")); return false; }
			Actor->SetFlags(RF_Transient);
			Actor->Tags.Add(TEXT("AcRuntimeContentStress"));
			Actor->SetRootComponent(Component);
			Actor->AddInstanceComponent(Component);
			Component->SetStaticMesh(Mesh);
			if (Case.Role == TEXT("single_sided"))
			{
				UMaterialInterface* CullMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
				if (!CullMaterial || CullMaterial->IsTwoSided())
				{
					Fail(TEXT("single-sided diagnostic material is unavailable"));
					return false;
				}
				Component->SetMaterial(0, CullMaterial);
			}
			Component->SetCastShadow(Case.Role != TEXT("single_sided"));
			const FBoxSphereBounds Bounds = Mesh->GetBounds();
			const float Scale = 120.0f / FMath::Max(Bounds.SphereRadius, 1.0f);
			Component->SetRelativeScale3D(FVector(Scale));
			Component->SetRelativeLocation(-Scale * FVector(Bounds.Origin));
			Component->RegisterComponentWithWorld(World);
			VisualActor.Reset(Actor);

			UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
			AActor* Ground = World->SpawnActor<AActor>();
			UStaticMeshComponent* GroundComponent = Ground
				? NewObject<UStaticMeshComponent>(Ground, NAME_None, RF_Transient) : nullptr;
			if (!Cube || !Ground || !GroundComponent)
			{
				Fail(TEXT("visual ground allocation failed")); return false;
			}
			Ground->SetRootComponent(GroundComponent);
			Ground->AddInstanceComponent(GroundComponent);
			GroundComponent->SetStaticMesh(Cube);
			GroundComponent->SetRelativeScale3D(FVector(5.0, 5.0, 0.05));
			GroundComponent->SetRelativeLocation(FVector(0, 80, -150));
			GroundComponent->RegisterComponentWithWorld(World);
			GroundActor.Reset(Ground);
			if (Case.Role != TEXT("single_sided"))
			{
				AActor* Backdrop = World->SpawnActor<AActor>();
				UStaticMeshComponent* BackdropComponent = Backdrop
					? NewObject<UStaticMeshComponent>(Backdrop, NAME_None, RF_Transient) : nullptr;
				if (!Backdrop || !BackdropComponent)
				{
					Fail(TEXT("visual backdrop allocation failed")); return false;
				}
				Backdrop->SetRootComponent(BackdropComponent);
				Backdrop->AddInstanceComponent(BackdropComponent);
				BackdropComponent->SetStaticMesh(Cube);
				BackdropComponent->SetRelativeScale3D(FVector(5.0, 0.05, 5.0));
				BackdropComponent->SetRelativeLocation(FVector(0, 130, 0));
				BackdropComponent->RegisterComponentWithWorld(World);
				BackdropActor.Reset(Backdrop);
			}

			if (Case.Role == TEXT("opaque"))
			{
				AActor* ShadowCaster = World->SpawnActor<AActor>();
				UStaticMeshComponent* ShadowCasterComponent = ShadowCaster
					? NewObject<UStaticMeshComponent>(ShadowCaster, NAME_None, RF_Transient) : nullptr;
				if (!ShadowCaster || !ShadowCasterComponent)
				{
					Fail(TEXT("visual shadow caster allocation failed")); return false;
				}
				ShadowCaster->SetRootComponent(ShadowCasterComponent);
				ShadowCaster->AddInstanceComponent(ShadowCasterComponent);
				ShadowCasterComponent->SetStaticMesh(Cube);
				ShadowCasterComponent->SetMaterial(0, UMaterial::GetDefaultMaterial(MD_Surface));
				ShadowCasterComponent->SetRelativeScale3D(FVector(0.5));
				ShadowCasterComponent->SetRelativeLocation(FVector(140, 0, 80));
				ShadowCasterComponent->SetCastShadow(true);
				ShadowCasterComponent->RegisterComponentWithWorld(World);
				ShadowCasterActor.Reset(ShadowCaster);
			}

			ADirectionalLight* Light = World->SpawnActor<ADirectionalLight>(
				FVector::ZeroVector, FRotator(-35.0, 45.0, 0.0));
			if (!Light) { Fail(TEXT("visual light allocation failed")); return false; }
			Light->GetLightComponent()->SetIntensity(0.125f);
			Light->GetLightComponent()->SetCastShadows(true);
			Light->GetLightComponent()->SetCastRaytracedShadows(ECastRayTracedShadow::Disabled);
			bRasterShadowForced = true;
			LightActor.Reset(Light);
			if (Case.Role == TEXT("opaque"))
			{
				APointLight* ShadowLight = World->SpawnActor<APointLight>(FVector(220, -300, 180), FRotator::ZeroRotator);
				if (!ShadowLight) { Fail(TEXT("visual shadow light allocation failed")); return false; }
				ShadowLight->PointLightComponent->SetIntensity(5000.0f);
				ShadowLight->PointLightComponent->SetAttenuationRadius(1500.0f);
				ShadowLight->PointLightComponent->SetCastShadows(true);
				ShadowLight->PointLightComponent->SetCastRaytracedShadows(ECastRayTracedShadow::Disabled);
				ShadowLightActor.Reset(ShadowLight);
			}

			const FVector CameraLocation(0, -700, 180);
			ACameraActor* Camera = World->SpawnActor<ACameraActor>(
				CameraLocation, (FVector::ZeroVector - CameraLocation).Rotation());
			APlayerController* Controller = World->GetFirstPlayerController();
			if (!Camera || !Controller) { Fail(TEXT("visual camera allocation failed")); return false; }
			UCameraComponent* CameraComponent = Camera->GetCameraComponent();
			CameraComponent->ProjectionMode = ECameraProjectionMode::Orthographic;
			CameraComponent->OrthoWidth = 420.0f;
			CameraComponent->PostProcessBlendWeight = 1.0f;
			FPostProcessSettings& Post = CameraComponent->PostProcessSettings;
			Post.bOverride_AutoExposureMethod = true;
			Post.AutoExposureMethod = AEM_Manual;
			Post.bOverride_AutoExposureBias = true;
			Post.AutoExposureBias = -2.0f;
			Post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
			Post.AutoExposureApplyPhysicalCameraExposure = false;
			Controller->SetViewTarget(Camera);
			CameraActor.Reset(Camera);
			ActiveVisualRole = Case.Role;
			return Component->IsRegistered();
		}

		void DestroyVisualScene()
		{
			for (TStrongObjectPtr<AActor>* Owner :
				{&VisualActor, &GroundActor, &BackdropActor, &ShadowCasterActor, &LightActor,
				 &ShadowLightActor, &CameraActor})
			{
				if (Owner->IsValid()) Owner->Get()->Destroy();
				Owner->Reset();
			}
		}

		void TickVisualWarmup()
		{
			if (++WarmupFrames < 60) return;
			FString Suffix = TEXT("color");
			if (ScreenshotStage == 1)
			{
				GEngine->Exec(WorldPtr.Get(), TEXT("r.BufferVisualizationTarget WorldNormal"));
				GEngine->Exec(WorldPtr.Get(), TEXT("ShowFlag.VisualizeBuffer 1"));
				Suffix = TEXT("world_normal");
			}
			else if (ScreenshotStage == 2)
			{
				GEngine->Exec(WorldPtr.Get(), TEXT("r.BufferVisualizationTarget None"));
				GEngine->Exec(WorldPtr.Get(), TEXT("ShowFlag.VisualizeBuffer 0"));
				if (CameraActor.IsValid())
				{
					const FVector Location(0, 700, 180);
					CameraActor->SetActorLocationAndRotation(
						Location, (FVector::ZeroVector - Location).Rotation());
				}
				Suffix = TEXT("backface");
			}
			else if (ScreenshotStage == 3)
			{
				for (const TStrongObjectPtr<AActor>* Owner : {&VisualActor, &ShadowCasterActor})
				{
					if (Owner->IsValid())
					{
						if (UStaticMeshComponent* Mesh = Owner->Get()->FindComponentByClass<UStaticMeshComponent>())
							Mesh->SetCastShadow(false);
					}
				}
				Suffix = TEXT("no_shadow");
			}
			const AcScreenshot::FMode* CaptureMode = AcScreenshot::FindMode(TEXT("viewport"));
			const FString Stem = FPaths::Combine(OutputDir,
				FString::Printf(TEXT("%s_%s_%s"), *Mode.ToLower(), *ActiveVisualRole, *Suffix));
			ScreenshotPath = AcScreenshot::Request(*CaptureMode, Stem);
			IFileManager::Get().Delete(*ScreenshotPath, false, true, true);
			ScreenshotWaitFrames = 0;
			Phase = EPhase::ScreenshotWait;
		}

		void TickScreenshotWait()
		{
			if (IFileManager::Get().FileSize(*ScreenshotPath) > 0)
			{
				ScreenshotPaths.Add(ScreenshotPath);
				const bool bNeedNormals = ActiveVisualRole == TEXT("normal_tangent") && ScreenshotStage == 0;
				const bool bNeedBackface = ActiveVisualRole == TEXT("single_sided") && ScreenshotStage == 0;
				const bool bNeedShadowProbe = ActiveVisualRole == TEXT("opaque") && ScreenshotStage == 0;
				if (bNeedNormals || bNeedBackface || bNeedShadowProbe)
				{
					ScreenshotStage = bNeedNormals ? 1 : bNeedBackface ? 2 : 3;
					WarmupFrames = 0;
					Phase = EPhase::VisualWarmup;
					return;
				}
				GEngine->Exec(WorldPtr.Get(), TEXT("r.BufferVisualizationTarget None"));
				GEngine->Exec(WorldPtr.Get(), TEXT("ShowFlag.VisualizeBuffer 0"));
				DestroyVisualScene();
				++VisualIndex;
				Phase = VisualCases.IsValidIndex(VisualIndex)
					? EPhase::VisualLoad : EPhase::Finish;
				PhaseStartSeconds = FPlatformTime::Seconds();
				return;
			}
			if (++ScreenshotWaitFrames > 300)
			{
				Fail(FString::Printf(TEXT("screenshot timeout: %s"), *ScreenshotPath));
				Phase = EPhase::Finish;
			}
		}

		void CaptureMeshSamples(UStaticMesh* Mesh)
		{
			if (!Mesh || !Mesh->GetRenderData() || Mesh->GetRenderData()->LODResources.IsEmpty())
			{
				Fail(TEXT("normal/tangent mesh has no render data")); return;
			}
			const FStaticMeshLODResources& Lod = Mesh->GetRenderData()->LODResources[0];
			const uint32 Count = FMath::Min(
				Lod.VertexBuffers.PositionVertexBuffer.GetNumVertices(),
				Lod.VertexBuffers.StaticMeshVertexBuffer.GetNumVertices());
			TArray<TSharedPtr<FJsonValue>> Values;
			Values.Reserve(Count);
			for (uint32 Index = 0; Index < Count; ++Index)
			{
				const FVector3f Position = Lod.VertexBuffers.PositionVertexBuffer.VertexPosition(Index);
				const FVector3f Normal = Lod.VertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(Index);
				const FVector3f Tangent = Lod.VertexBuffers.StaticMeshVertexBuffer.VertexTangentX(Index);
				const FVector3f TangentY = Lod.VertexBuffers.StaticMeshVertexBuffer.VertexTangentY(Index);
				const FVector2f Uv = Lod.VertexBuffers.StaticMeshVertexBuffer.GetVertexUV(Index, 0);
				TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
				auto Vector = [](float X, float Y, float Z)
				{
					TArray<TSharedPtr<FJsonValue>> Result;
					Result.Add(MakeShared<FJsonValueNumber>(X));
					Result.Add(MakeShared<FJsonValueNumber>(Y));
					Result.Add(MakeShared<FJsonValueNumber>(Z));
					return Result;
				};
				Object->SetArrayField(TEXT("position"), Vector(Position.X, Position.Y, Position.Z));
				Object->SetArrayField(TEXT("normal"), Vector(Normal.X, Normal.Y, Normal.Z));
				Object->SetArrayField(TEXT("tangent"), Vector(Tangent.X, Tangent.Y, Tangent.Z));
				Object->SetArrayField(TEXT("tangent_y"), Vector(TangentY.X, TangentY.Y, TangentY.Z));
				TArray<TSharedPtr<FJsonValue>> UvValues;
				UvValues.Add(MakeShared<FJsonValueNumber>(Uv.X));
				UvValues.Add(MakeShared<FJsonValueNumber>(Uv.Y));
				Object->SetArrayField(TEXT("uv"), MoveTemp(UvValues));
				Values.Add(MakeShared<FJsonValueObject>(Object));
			}
			MeshSamples = MoveTemp(Values);
		}

		void Fail(const FString& Reason)
		{
			Failures.Add(Reason);
			UE_LOG(LogAcRuntimeContent, Error, TEXT("MATTEKAR_RUNTIME_CONTENT_STRESS finding=%s"), *Reason);
		}

		void Finish()
		{
			if (bFinished) return;
			bFinished = true;
			DestroyVisualScene();
			TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetNumberField(TEXT("schema"), 1);
			Root->SetStringField(TEXT("contract"), TEXT("mattekar.runtime-content-packaged-stress-result.v1"));
			Root->SetStringField(TEXT("mode"), Mode.ToLower());
			Root->SetBoolField(TEXT("passed"), Failures.IsEmpty());
			Root->SetBoolField(TEXT("is_editor"), GIsEditor);
			Root->SetBoolField(TEXT("is_commandlet"), IsRunningCommandlet());
#if WITH_EDITORONLY_DATA
			Root->SetBoolField(TEXT("has_editor_data"), true);
#else
			Root->SetBoolField(TEXT("has_editor_data"), false);
#endif
			Root->SetNumberField(TEXT("lumen_dgi_method"), LumenDgi);
			Root->SetNumberField(TEXT("lumen_reflection_method"), LumenReflections);
			Root->SetNumberField(TEXT("lumen_hardware_rt"), LumenHardwareRt);
			Root->SetNumberField(TEXT("shadow_quality"), ShadowQuality);
			Root->SetBoolField(TEXT("raster_shadow_forced"), bRasterShadowForced);
			if (StressSummary.IsValid()) Root->SetObjectField(TEXT("stress"), StressSummary);
			TArray<TSharedPtr<FJsonValue>> FailureValues;
			for (const FString& Failure : Failures)
				FailureValues.Add(MakeShared<FJsonValueString>(Failure));
			Root->SetArrayField(TEXT("findings"), MoveTemp(FailureValues));
			TArray<TSharedPtr<FJsonValue>> ScreenshotValues;
			for (const FString& Path : ScreenshotPaths)
				ScreenshotValues.Add(MakeShared<FJsonValueString>(Path));
			Root->SetArrayField(TEXT("screenshots"), MoveTemp(ScreenshotValues));
			Root->SetArrayField(TEXT("mesh_samples"), MeshSamples);
			FString Text;
			const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
			FJsonSerializer::Serialize(Root, Writer);
			Text.AppendChar(TEXT('\n'));
			const FString OutputPath = FPaths::Combine(
				OutputDir, Mode.ToLower() + TEXT("_metrics.json"));
			if (!FFileHelper::SaveStringToFile(Text, *OutputPath,
				FFileHelper::EEncodingOptions::ForceAnsi))
			{
				UE_LOG(LogAcRuntimeContent, Error,
					TEXT("MATTEKAR_RUNTIME_CONTENT_STRESS FAIL reason=metrics-write path=%s"),
					*OutputPath);
			}
			if (Failures.IsEmpty())
			{
				UE_LOG(LogAcRuntimeContent, Display,
					TEXT("MATTEKAR_RUNTIME_CONTENT_STRESS PASS mode=%s output=%s ")
					TEXT("is_editor=%d is_commandlet=%d"),
					*Mode, *OutputPath, GIsEditor ? 1 : 0, IsRunningCommandlet() ? 1 : 0);
			}
			else
			{
				UE_LOG(LogAcRuntimeContent, Error,
					TEXT("MATTEKAR_RUNTIME_CONTENT_STRESS FAIL mode=%s output=%s ")
					TEXT("is_editor=%d is_commandlet=%d"),
					*Mode, *OutputPath, GIsEditor ? 1 : 0, IsRunningCommandlet() ? 1 : 0);
			}
			FPlatformMisc::RequestExitWithStatus(false, Failures.IsEmpty() ? 0 : 1);
		}

		FTSTicker::FDelegateHandle Ticker;
		FString ArchivePath;
		FString ManifestPath;
		FString GatePath;
		FString OutputDir;
		FString Mode;
		bool bRuntimeMode = false;
		bool bFinished = false;
		bool bRecordStressFrame = false;
		int32 WaitFrames = 0;
		EPhase Phase = EPhase::WaitForWorld;
		double PhaseStartSeconds = 0.0;
		TWeakObjectPtr<UWorld> WorldPtr;
		FGate Gate;
		TArray<uint32> SourceIds;
		TArray<FStressSource> ReloadSources;
		TArray<FVisualCase> VisualCases;
		TArray<FString> Failures;

		TStrongObjectPtr<UAcRuntimeContentCacheDomain> StressCache;
		FAcRuntimeContentCacheStats FinalStats;
		uint64 RejectionsBefore = 0;
		int32 ReloadIndex = 0;
		uint32 ReloadSource = 0;
		double ReloadStartSeconds = 0.0;
		uint64 ReloadMissesBefore = 0;
		uint64 ReloadCommitsBefore = 0;
		uint64 ReloadEvictionsBefore = 0;
		FAcRuntimeContentCacheStats ReloadPhaseStartStats;
		TArray<double> ReloadMilliseconds;
		TArray<uint64> ReloadEvictionCounts;
		TArray<double> FrameMilliseconds;
		double MaximumSynchronousDrainMilliseconds = 0.0;
		uint64 BaselineProcessBytes = 0;
		uint64 PeakProcessBytes = 0;
		uint64 BaselineGpuBytes = 0;
		uint64 PeakGpuBytes = 0;
		bool bGpuMemoryAvailable = false;
		TSharedPtr<FJsonObject> StressSummary;

		TStrongObjectPtr<UAcRuntimeContentCacheDomain> VisualCache;
		int32 VisualIndex = 0;
		int32 WarmupFrames = 0;
		int32 ScreenshotStage = 0;
		int32 ScreenshotWaitFrames = 0;
		FString ActiveVisualRole;
		FString ScreenshotPath;
		TArray<FString> ScreenshotPaths;
		TArray<TSharedPtr<FJsonValue>> MeshSamples;
		int32 LumenDgi = -1;
		int32 LumenReflections = -1;
		int32 LumenHardwareRt = -1;
		int32 ShadowQuality = -1;
		bool bRasterShadowForced = false;
		TStrongObjectPtr<AActor> VisualActor;
		TStrongObjectPtr<AActor> GroundActor;
		TStrongObjectPtr<AActor> BackdropActor;
		TStrongObjectPtr<AActor> ShadowCasterActor;
		TStrongObjectPtr<AActor> LightActor;
		TStrongObjectPtr<AActor> ShadowLightActor;
		TStrongObjectPtr<AActor> CameraActor;
	};

	TUniquePtr<FPackagedStressHarness> Harness;
}
#endif

void AcRuntimeContentStressProof::StartupIfRequested()
{
#if WITH_DEV_AUTOMATION_TESTS
	if (!FParse::Param(FCommandLine::Get(), TEXT("AcRuntimeContentStress"))) return;
	Harness = MakeUnique<FPackagedStressHarness>();
	if (!Harness->Start()) Harness.Reset();
#endif
}

void AcRuntimeContentStressProof::Shutdown()
{
#if WITH_DEV_AUTOMATION_TESTS
	if (Harness) Harness->Stop();
	Harness.Reset();
#endif
}
