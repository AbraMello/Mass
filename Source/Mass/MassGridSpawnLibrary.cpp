// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassGridSpawnLibrary.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "MassEntityConfigAsset.h"
#include "MassEntityTemplate.h"
#include "MassSpawnerSubsystem.h"
#include "MassSpawnLocationProcessor.h"
#include "MassSpawnerTypes.h"
#include "StructUtils/StructView.h"

int32 UMassGridSpawnLibrary::SpawnMassGrid(
	UObject* WorldContextObject,
	UMassEntityConfigAsset* EntityConfig,
	int32 TotalCount,
	int32 Columns,
	float Spacing,
	FVector Center)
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

	// Mass entities must be created by the authoritative world. Clients receive
	// their representation through the project's Mass replication setup.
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
	if (!SpawnerSubsystem)
	{
		UE_LOG(LogTemp, Error, TEXT("Spawn Mass Grid: MassSpawnerSubsystem is unavailable. Check that MassGameplay is enabled."));
		return 0;
	}

	const FMassEntityTemplate& EntityTemplate = EntityConfig->GetOrCreateEntityTemplate(*World);
	if (!EntityTemplate.IsValid())
	{
		UE_LOG(LogTemp, Error, TEXT("Spawn Mass Grid: Entity Config did not produce a valid Mass Entity template."));
		return 0;
	}

	FMassTransformsSpawnData SpawnData;
	SpawnData.bRandomize = false;
	SpawnData.Transforms.Reserve(TotalCount);

	const int32 RowCount = FMath::DivideAndRoundUp(TotalCount, Columns);
	const float GridWidth = (FMath::Min(Columns, TotalCount) - 1) * Spacing;
	const float GridDepth = (RowCount - 1) * Spacing;
	const float StartX = Center.X - GridWidth * 0.5f;
	const float StartY = Center.Y - GridDepth * 0.5f;

	for (int32 Index = 0; Index < TotalCount; ++Index)
	{
		const int32 Column = Index % Columns;
		const int32 Row = Index / Columns;

		const FVector Location(
			StartX + Column * Spacing,
			StartY + Row * Spacing,
			Center.Z);

		SpawnData.Transforms.Emplace(FTransform(FRotator::ZeroRotator, Location));
	}

	TArray<FMassEntityHandle> SpawnedEntities;
	SpawnerSubsystem->SpawnEntities(
		EntityTemplate.GetTemplateID(),
		static_cast<uint32>(TotalCount),
		FConstStructView::Make(SpawnData),
		UMassSpawnLocationProcessor::StaticClass(),
		SpawnedEntities);

	const int32 ActualSpawnedCount = SpawnedEntities.Num();
	UE_LOG(LogTemp, Display,
		TEXT("Spawn Mass Grid: Requested=%d Spawned=%d Columns=%d Rows=%d Spacing=%.1f Center=%s"),
		TotalCount,
		ActualSpawnedCount,
		FMath::Min(Columns, TotalCount),
		RowCount,
		Spacing,
		*Center.ToString());

	return ActualSpawnedCount;
}
