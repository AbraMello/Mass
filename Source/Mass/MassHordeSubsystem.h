// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MassEntityTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "MassHordeSubsystem.generated.h"

/**
 * Minimal authoritative data carried by each test horde entity.
 * This is gameplay state only; it is not an Actor and is not replicated yet.
 */
USTRUCT()
struct FMassHordeFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY()
	int32 EnemyId = INDEX_NONE;

	UPROPERTY()
	float Health = 100.0f;
};

/**
 * World-scoped owner for the server's Mass horde population.
 * The initial implementation creates a small server-only test population.
 */
UCLASS()
class MASS_API UMassHordeSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

private:
	void SpawnInitialTestPopulation(UWorld& World);

	static constexpr int32 InitialTestEnemyCount = 100;
	static constexpr int32 TestGridWidth = 10;
	static constexpr float TestGridSpacing = 250.0f;
	static constexpr float TestGridHeight = 100.0f;
};
