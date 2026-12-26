// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassHordeChaseProcessor.generated.h"

/**
 * Crowd movement driven by a shared grid flow field.
 * The field is rebuilt from the current NavMesh around the horde and player,
 * then every Mass entity samples the same precomputed direction field.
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
	float CellSize = 250.0f;

	UPROPERTY()
	float SeparationRadius = 170.0f;

	UPROPERTY()
	float SeparationStrength = 0.22f;

	UPROPERTY()
	float TurnRate = 8.0f;

	FVector GridOrigin = FVector::ZeroVector;
	int32 GridWidth = 0;
	int32 GridHeight = 0;
	TArray<uint8> WalkableCells;
	TArray<float> IntegrationField;
	TArray<FVector> FlowDirections;

	double LastFlowFieldBuildTime = -1.0;
	FVector CachedFlowGoal = FVector::ZeroVector;
};
