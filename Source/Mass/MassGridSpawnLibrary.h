// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "MassGridSpawnLibrary.generated.h"

class UMassEntityConfigAsset;

/**
 * Blueprint utility for spawning a Mass Entity configuration in a regular grid.
 * Uses MassSpawner's entity templates and spawn-location initialization pipeline.
 */
UCLASS()
class MASS_API UMassGridSpawnLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Spawns TotalCount entities from EntityConfig in a centered XY grid.
	 * Call from the server (or in standalone). The grid is centered on Center.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mass|Spawning",
		meta = (WorldContext = "WorldContextObject", DisplayName = "Spawn Mass Grid"))
	static int32 SpawnMassGrid(
		UObject* WorldContextObject,
		UMassEntityConfigAsset* EntityConfig,
		int32 TotalCount = 1000,
		int32 Columns = 100,
		float Spacing = 250.0f,
		FVector Center = FVector::ZeroVector);
};
