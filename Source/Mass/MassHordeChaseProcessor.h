// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassHordeChaseProcessor.generated.h"

/**
 * Shared NavMesh-sampled integration/direction field for large horde movement.
 * Agents sample the same field and use RVO2 only for short-range crowd avoidance.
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

	UPROPERTY()
	float AttackRange = 180.0f;

	UPROPERTY()
	float RVO2AgentRadius = 65.0f;

	UPROPERTY()
	float RVO2NeighborDistance = 450.0f;

	UPROPERTY()
	float RVO2TimeHorizon = 1.25f;

	UPROPERTY()
	int32 RVO2MaxNeighbors = 24;

	UPROPERTY()
	float FlowCellSize = 250.0f;

	UPROPERTY()
	int32 MaxFlowFieldCells = 24000;

	UPROPERTY()
	float FlowTargetRefreshDistance = 500.0f;

	TMap<FIntVector, FVector> FlowDirections;
	TMap<FIntVector, float> FlowSlopes;
	TMap<FIntVector, FVector> FlowPositions;
	FVector CachedFlowTarget = FVector::ZeroVector;
	FBox CachedFlowBounds = FBox(ForceInit);
	double LastFlowBuildTime = -1.0;
};
