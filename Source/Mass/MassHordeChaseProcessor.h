// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassHordeChaseProcessor.generated.h"

/**
 * Server-side lightweight chase movement for the Mass horde.
 * Each entity moves toward its nearest player-controlled pawn.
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
	float StopDistance = 150.0f;
};
