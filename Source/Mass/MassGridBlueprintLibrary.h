// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "MassGridBlueprintLibrary.generated.h"

class UMassEntityConfigAsset;

/**
 * Blueprint utility that creates Mass entities in a deterministic square grid
 * using the native Mass Spawner subsystem and its spawn-location initializer.
 */
UCLASS()
class MASS_API UMassGridBlueprintLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Spawns the requested number of Mass entities in a regular grid.
	 * Call from the server (or standalone) after the world has begun play.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mass|Spawning", meta = (DisplayName = "Spawn Mass Grid", WorldContext = "WorldContextObject", AdvancedDisplay = "bCenterGrid"))
	static bool SpawnMassGrid(
		const UObject* WorldContextObject,
		UMassEntityConfigAsset* EntityConfig,
		int32 EntityCount,
		int32 Columns,
		float Spacing,
		FVector Origin,
		bool bCenterGrid,
		int32& OutSpawnedCount);
};
