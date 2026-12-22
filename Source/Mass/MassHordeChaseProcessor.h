// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"

#include "Containers/Map.h"
#include "MassHordeChaseProcessor.generated.h"

struct FMassHordePathProgress
{
	FIntPoint Sector = FIntPoint(INDEX_NONE, INDEX_NONE);
	int32 SegmentIndex = INDEX_NONE;
};

/**
 * Mass horde movement using Unreal Navigation System paths shared by nearby
 * entities, with persistent per-entity progress along the route.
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

	// One Unreal NavMesh path per occupied horde sector.
	TMap<FIntPoint, TArray<FVector>> CachedSectorPaths;

	// Current path segment for each Mass entity (index + serial number).
	TMap<uint64, FMassHordePathProgress> EntityPathProgress;

	double LastPathRefreshTime = -1.0;
	FVector CachedPathGoal = FVector::ZeroVector;
};
