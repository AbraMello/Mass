// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassGridSpawnLibrary.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "MassEntityConfigAsset.h"
#include "MassEntityTemplate.h"
#include "MassEntitySubsystem.h"
#include "MassSpawnerSubsystem.h"
#include "MassRepresentationFragments.h"
#include "MassRepresentationSubsystem.h"
#include "MassLODSubsystem.h"
#include "Mass/EntityFragments.h"

static int32 SpawnMassGridInternal(
	UObject* WorldContextObject,
	UMassEntityConfigAsset* EntityConfig,
	int32 TotalCount,
	int32 Columns,
	float Spacing,
	FVector Center,
	int32 RetryCount)
{
	if (!WorldContextObject || !EntityConfig)
	{
		UE_LOG(LogTemp, Error, TEXT("Spawn Mass Grid: World Context or Entity Config is null."));
		return 0;
	}

	UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
	if (!World)
	{
		UE_LOG(LogTemp, Error, TEXT("Spawn Mass Grid: Could not resolve a valid World."));
		return 0;
	}

	if (World->GetNetMode() == NM_Client)
	{
		UE_LOG(LogTemp, Warning, TEXT("Spawn Mass Grid: Skipped on client; spawn this grid on the server."));
		return 0;
	}

	TotalCount = FMath::Clamp(TotalCount, 0, 100000);
	Columns = FMath::Max(1, Columns);
	Spacing = FMath::Max(0.0f, Spacing);

	if (TotalCount == 0)
	{
		return 0;
	}

	UMassSpawnerSubsystem* SpawnerSubsystem = World->GetSubsystem<UMassSpawnerSubsystem>();
	UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>();
	if (!SpawnerSubsystem || !EntitySubsystem)
	{
		UE_LOG(LogTemp, Error, TEXT("Spawn Mass Grid: Mass Spawner or Entity subsystem is unavailable."));
		return 0;
	}

	const FMassEntityTemplate& EntityTemplate = EntityConfig->GetOrCreateEntityTemplate(*World);
	if (!EntityTemplate.IsValid())
	{
		UE_LOG(LogTemp, Error, TEXT("Spawn Mass Grid: Entity Config did not produce a valid Mass Entity template."));
		return 0;
	}

	// IMPORTANT: Use the EntityTemplate overload. This runs the config's full
	// InitializationPipeline (including representation/LOD initialization).
	// The SpawnData + InitializerClass overload used previously only ran the
	// supplied spawn initializer, which could leave visualization traits uninitialized.
	UMassRepresentationSubsystem* RepresentationSubsystem = World->GetSubsystem<UMassRepresentationSubsystem>();
	UMassLODSubsystem* LODSubsystem = World->GetSubsystem<UMassLODSubsystem>();
	const int32 ViewerCount = LODSubsystem ? LODSubsystem->GetSynchronizedViewers().Num() : -1;
	if (RetryCount == 0 || ViewerCount > 0 || RetryCount % 30 == 0)
	{
		UE_LOG(LogTemp, Display,
			TEXT("Spawn Mass Grid Diagnostics: RepresentationSubsystem=%s LODSubsystem=%s SynchronizedViewers=%d Retry=%d"),
			RepresentationSubsystem ? TEXT("VALID") : TEXT("MISSING"),
			LODSubsystem ? TEXT("VALID") : TEXT("MISSING"),
			ViewerCount,
			RetryCount);
	}

	// BeginPlay can run before the PlayerController/camera has been registered
	// by MassLODSubsystem. Retry on subsequent frames instead of creating entities
	// that remain permanently at Representation=None / LOD=Max.
	if (ViewerCount == 0 && RetryCount < 300)
	{
		TWeakObjectPtr<UObject> WeakWorldContext(WorldContextObject);
		TWeakObjectPtr<UMassEntityConfigAsset> WeakEntityConfig(EntityConfig);
		World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda(
			[WeakWorldContext, WeakEntityConfig, TotalCount, Columns, Spacing, Center, RetryCount]()
			{
				if (WeakWorldContext.IsValid() && WeakEntityConfig.IsValid())
				{
					SpawnMassGridInternal(WeakWorldContext.Get(), WeakEntityConfig.Get(),
						TotalCount, Columns, Spacing, Center, RetryCount + 1);
				}
			}));
		return 0;
	}

	if (ViewerCount == 0)
	{
		UE_LOG(LogTemp, Error, TEXT("Spawn Mass Grid: No Mass LOD viewer registered after 300 frames; aborting spawn."));
		return 0;
	}

	TArray<FMassEntityHandle> SpawnedEntities;
	TSharedPtr<FMassEntityManager::FEntityCreationContext> CreationContext =
		SpawnerSubsystem->SpawnEntities(EntityTemplate, static_cast<uint32>(TotalCount), SpawnedEntities);

	// Keep the creation context alive while assigning the initial transforms.
	// Releasing it flushes Mass observers/deferred commands, including representation
	// creation. If released first, spawned Actor representations can be created at
	// the default origin (0,0,0) before the grid positions are written.
	FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();

	const int32 RowCount = FMath::DivideAndRoundUp(TotalCount, Columns);
	const int32 UsedColumns = FMath::Min(Columns, TotalCount);
	const float GridWidth = (UsedColumns - 1) * Spacing;
	const float GridDepth = (RowCount - 1) * Spacing;
	const float StartX = Center.X - GridWidth * 0.5f;
	const float StartY = Center.Y - GridDepth * 0.5f;

	int32 TransformCount = 0;
	for (int32 Index = 0; Index < SpawnedEntities.Num(); ++Index)
	{
		const int32 Column = Index % Columns;
		const int32 Row = Index / Columns;

		const FVector Location(
			StartX + Column * Spacing,
			StartY + Row * Spacing,
			Center.Z);

		if (FTransformFragment* TransformFragment = EntityManager.GetFragmentDataPtr<FTransformFragment>(SpawnedEntities[Index]))
		{
			TransformFragment->SetTransform(FTransform(FRotator::ZeroRotator, Location));
			++TransformCount;
		}

		if (Index < 10)
		{
			const FMassRepresentationFragment* Representation = EntityManager.GetFragmentDataPtr<FMassRepresentationFragment>(SpawnedEntities[Index]);
			const FMassRepresentationLODFragment* RepresentationLOD = EntityManager.GetFragmentDataPtr<FMassRepresentationLODFragment>(SpawnedEntities[Index]);
			UE_LOG(LogTemp, Display,
				TEXT("Spawn Mass Grid Entity[%d]: Transform=%s RepresentationFragment=%s RepresentationLODFragment=%s CurrentRepresentation=%d HighResTemplateActorIndex=%d LOD=%d Visibility=%d"),
				Index,
				EntityManager.GetFragmentDataPtr<FTransformFragment>(SpawnedEntities[Index]) ? TEXT("YES") : TEXT("NO"),
				Representation ? TEXT("YES") : TEXT("NO"),
				RepresentationLOD ? TEXT("YES") : TEXT("NO"),
				Representation ? static_cast<int32>(Representation->CurrentRepresentation) : -1,
				Representation ? static_cast<int32>(Representation->HighResTemplateActorIndex) : -1,
				RepresentationLOD ? static_cast<int32>(RepresentationLOD->LOD) : -1,
				RepresentationLOD ? static_cast<int32>(RepresentationLOD->Visibility) : -1);
		}
	}

	UE_LOG(LogTemp, Display,
		TEXT("Spawn Mass Grid: Requested=%d Spawned=%d TransformsSet=%d Columns=%d Rows=%d Spacing=%.1f Center=%s"),
		TotalCount,
		SpawnedEntities.Num(),
		TransformCount,
		UsedColumns,
		RowCount,
		Spacing,
		*Center.ToString());

	// Now that every entity has its real grid transform, flush creation observers
	// so Mass Representation spawns Actors at those positions instead of the origin.
	CreationContext.Reset();

	if (TransformCount != SpawnedEntities.Num())
	{
		UE_LOG(LogTemp, Error,
			TEXT("Spawn Mass Grid: Some entities do not contain FTransformFragment. Check the Entity Config traits."));
	}

	return SpawnedEntities.Num();
}


int32 UMassGridSpawnLibrary::SpawnMassGrid(
	UObject* WorldContextObject,
	UMassEntityConfigAsset* EntityConfig,
	int32 TotalCount,
	int32 Columns,
	float Spacing,
	FVector Center)
{
	return SpawnMassGridInternal(WorldContextObject, EntityConfig, TotalCount, Columns, Spacing, Center, 0);
}
