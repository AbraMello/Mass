// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassHordeChaseProcessor.generated.h"

/**
 * Shared multi-level NavMesh route following with reciprocal velocity obstacle avoidance.
 * Routes are generated per spatial/height region, so lower floors, ramps and
 * elevated platforms can use distinct paths to the same player goal.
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
	struct FSharedNavRoute
	{
		FVector Start = FVector::ZeroVector;
		TArray<FVector> Points;
		TMap<FIntVector, FVector> FlowDirections;
	};

	FMassEntityQuery EntityQuery;

	UPROPERTY()
	float MoveSpeed = 350.0f;

	UPROPERTY()
	float RVO2AgentRadius = 85.0f;

	UPROPERTY()
	float AttackRange = 180.0f;

	UPROPERTY()
	float RVO2NeighborDistance = 450.0f;

	UPROPERTY()
	float RVO2TimeHorizon = 2.0f;

	UPROPERTY()
	int32 RVO2MaxNeighbors = 10;

	UPROPERTY()
	float TurnRate = 8.0f;

	UPROPERTY()
	float RouteLookAhead = 350.0f;

	UPROPERTY()
	float RouteRegionSize = 900.0f;

	UPROPERTY()
	float RouteHeightLayerSize = 250.0f;

	TMap<FIntVector, FSharedNavRoute> SharedRoutes;
	TArray<TPair<FIntVector, FVector>> PendingRouteBuilds;
	int32 PendingRouteBuildIndex = 0;
	TSet<FIntVector> QueuedRouteKeys;
	TMap<FIntVector, double> RouteRetryAfter;
	double LastRouteBuildTime = -1.0;
	TArray<FVector> CachedRouteGoals;
};
