// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassGridBlueprintLibrary.h"

#include "Engine/World.h"
#include "MassEntityConfigAsset.h"
#include "MassEntityTemplate.h"
#include "MassSpawnLocationProcessor.h"
#include "MassSpawnerSubsystem.h"
#include "MassSpawnerTypes.h"
#include "StructUtils/StructView.h"

bool UMassGridBlueprintLibrary::SpawnMassGrid(
	const UObject* WorldContextObject,
	UMassEntityConfigAsset* EntityConfig,
	const int32 EntityCount,
	const int32 Columns,
	const float Spacing,
	const FVector Origin,
	const bool bCenterGrid,
	int32& OutSpawnedCount)
{
	OutSpawnedCount = 0;

	if (!WorldContextObject || !EntityConfig || EntityCount <= 0 || Columns <= 0 || Spacing < 0.0f)
	{
		UE_LOG(LogTemp, Warning, TEXT("Spawn Mass Grid: invalid input. Check Entity Config, Count, Columns and Spacing."));
		return false;
	}

	UWorld* World = WorldContextObject->GetWorld();
	if (!World)
	{
		UE_LOG(LogTemp, Warning, TEXT("Spawn Mass Grid: WorldContextObject has no valid World."));
		return false;
	}

	// Horde simulation is authoritative. Never create duplicate entities on clients.
	if (World->GetNetMode() == NM_Client)
	{
		UE_LOG(LogTemp, Warning, TEXT("Spawn Mass Grid: skipped on client; run this node on the server."));
		return false;
	}

	UMassSpawnerSubsystem* SpawnerSubsystem = World->GetSubsystem<UMassSpawnerSubsystem>();
	if (!SpawnerSubsystem)
	{
		UE_LOG(LogTemp, Error, TEXT("Spawn Mass Grid: MassSpawnerSubsystem is unavailable. Check that MassGameplay is enabled."));
		return false;
	}

	const FMassEntityTemplate& EntityTemplate = EntityConfig->GetOrCreateEntityTemplate(*World);
	if (!EntityTemplate.IsValid())
	{
		UE_LOG(LogTemp, Error, TEXT("Spawn Mass Grid: Entity Config did not produce a valid Mass template."));
		return false;
	}

	FMassTransformsSpawnData SpawnData;
	SpawnData.bRandomize = false;
	SpawnData.Transforms.Reserve(EntityCount);

	const int32 SafeColumns = FMath::Min(Columns, EntityCount);
	const int32 Rows = FMath::DivideAndRoundUp(EntityCount, SafeColumns);

	for (int32 Index = 0; Index < EntityCount; ++Index)
	{
		const int32 Column = Index % SafeColumns;
		const int32 Row = Index / SafeColumns;

		float X = static_cast<float>(Column) * Spacing;
		float Y = static_cast<float>(Row) * Spacing;

		if (bCenterGrid)
		{
			X -= static_cast<float>(SafeColumns - 1) * Spacing * 0.5f;
			Y -= static_cast<float>(Rows - 1) * Spacing * 0.5f;
		}

		const FVector Location = Origin + FVector(X, Y, 0.0f);
		SpawnData.Transforms.Emplace(FTransform(FRotator::ZeroRotator, Location, FVector::OneVector));
	}

	TArray<FMassEntityHandle> SpawnedEntities;
	const TSharedPtr<FMassEntityManager::FEntityCreationContext> CreationContext =
		SpawnerSubsystem->SpawnEntities(
			EntityTemplate.GetTemplateID(),
			static_cast<uint32>(EntityCount),
			FConstStructView::Make(SpawnData),
			UMassSpawnLocationProcessor::StaticClass(),
			SpawnedEntities);

	if (!CreationContext.IsValid())
	{
		UE_LOG(LogTemp, Error, TEXT("Spawn Mass Grid: Mass Spawner failed to create an entity creation context."));
		return false;
	}

	OutSpawnedCount = SpawnedEntities.Num();
	UE_LOG(LogTemp, Display, TEXT("MASS GRID: requested %d, created %d entities, columns=%d, rows=%d, spacing=%.1f cm, origin=%s"),
		EntityCount, OutSpawnedCount, SafeColumns, Rows, Spacing, *Origin.ToCompactString());

	return OutSpawnedCount == EntityCount;
}
