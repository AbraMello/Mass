// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "HordeMassSpawner.generated.h"

class UMassEntityConfigAsset;

/**
 * Automatically spawns a Mass horde centered on this actor's world location.
 * Place BP_Horde_Spawner in the level; no Blueprint spawn node is required.
 */
UCLASS(Blueprintable)
class MASS_API AHordeMassSpawner : public AActor
{
	GENERATED_BODY()

public:
	AHordeMassSpawner();

protected:
	virtual void PostInitializeComponents() override;

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Horde|Spawning")
	TObjectPtr<UMassEntityConfigAsset> EntityConfig;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Horde|Spawning", meta = (ClampMin = "0", UIMin = "0"))
	int32 EnemyCount = 1000;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Horde|Spawning", meta = (ClampMin = "1", UIMin = "1"))
	int32 Columns = 100;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Horde|Spawning", meta = (ClampMin = "0.0", UIMin = "0.0"))
	float Spacing = 250.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Horde|Spawning")
	bool bSpawnOnBeginPlay = true;
};
