#pragma once

// Helpers shared by the generated weather and contact-burst Niagara systems.

#include "CoreMinimal.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Materials/Material.h"
#include "Misc/PackageName.h"
#include "NiagaraSystem.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "Stateless/Modules/NiagaraStatelessModule_SolveVelocitiesAndForces.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace AcNiagaraGen
{
	template <typename T>
	T* AddMaterialExpression(UMaterial& Material)
	{
		T* Expression = NewObject<T>(&Material, NAME_None, RF_Transactional);
		Material.GetExpressionCollection().AddExpression(Expression);
		return Expression;
	}

	template <typename T>
	T* FindModule(UNiagaraStatelessEmitter& Emitter)
	{
		return Cast<T>(Emitter.GetModule(T::StaticClass()));
	}

	template <typename T>
	T* FindOrAddModule(UNiagaraStatelessEmitter& Emitter)
	{
		if (T* Existing = FindModule<T>(Emitter))
		{
			return Existing;
		}
		TArray<TObjectPtr<UNiagaraStatelessModule>>& Modules =
			const_cast<TArray<TObjectPtr<UNiagaraStatelessModule>>&>(Emitter.GetModules());
		T* Added = NewObject<T>(&Emitter, NAME_None, RF_Transactional);
		const int32 SolveIndex = Modules.IndexOfByPredicate([](const UNiagaraStatelessModule* Module)
		{
			return Module && Module->IsA<UNiagaraStatelessModule_SolveVelocitiesAndForces>();
		});
		Modules.Insert(Added, SolveIndex == INDEX_NONE ? Modules.Num() : SolveIndex);
		return Added;
	}

	/** Load /Game/Mattekar/Weather/<AssetName>, or duplicate Source into it. */
	inline UNiagaraSystem* LoadOrDuplicateSystem(UNiagaraSystem& Source, const TCHAR* AssetName)
	{
		const FString PackageName = FString::Printf(TEXT("/Game/Mattekar/Weather/%s"), AssetName);
		const FString ObjectPath = FString::Printf(TEXT("%s.%s"), *PackageName, AssetName);
		if (UNiagaraSystem* Existing = LoadObject<UNiagaraSystem>(nullptr, *ObjectPath))
		{
			return Existing;
		}
		UPackage* Package = CreatePackage(*PackageName);
		UNiagaraSystem* System = FindObject<UNiagaraSystem>(Package, AssetName);
		if (!System)
		{
			System = Cast<UNiagaraSystem>(StaticDuplicateObject(
				&Source, Package, AssetName, RF_Public | RF_Standalone | RF_Transactional));
			if (System)
			{
				FAssetRegistryModule::AssetCreated(System);
			}
		}
		return System;
	}

	inline bool SavePackageFor(UObject& Asset)
	{
		const FString Filename = FPackageName::LongPackageNameToFilename(
			Asset.GetOutermost()->GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		Args.SaveFlags = SAVE_NoError;
		return UPackage::SavePackage(Asset.GetOutermost(), &Asset, *Filename, Args);
	}

	inline bool SaveSystem(UNiagaraSystem& System)
	{
		System.bFixedBounds = true;
		System.SetFixedBounds(FBox(FVector(-6000.0f), FVector(6000.0f)));
		System.PostEditChange();
		// Existing generated systems can otherwise serialize new stateless-module values
		// while retaining their previous compiled runtime data. Force and finish the compile
		// before saving so iterative visual tuning is actually reflected in the next PIE run.
		System.RequestCompile(true);
		System.WaitForCompilationComplete(true, false);
		System.MarkPackageDirty();
		return SavePackageFor(System);
	}
}
