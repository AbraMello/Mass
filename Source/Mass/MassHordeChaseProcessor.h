// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"

#include "Containers/Map.h"
#include "MassHordeChaseProcessor.generated.h"

/**
 * Flock-style horde steering: chase, cohesion, alignment, separation and player encirclement.
 */
UCLASS()
class MASS_API UMassHordeChaseProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassHordeChaseProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

private:
	FMassEntityQuery EntityQuery;

	UPROPERTY()
	float MoveSpeed = 350.0f;

	// Shared route cache: one NavMesh path per coarse horde sector.
	TMap<FIntPoint, TArray<FVector>> CachedSectorPaths;
	double LastPathRefreshTime = -1.0;
	FVector CachedPathGoal = FVector::ZeroVector;
};
