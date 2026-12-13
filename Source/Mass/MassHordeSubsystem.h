// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MassEntityTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "MassHordeSubsystem.generated.h"

class AMassHordeVisualReplicator;

/** Transform data owned by the authoritative Mass entity. */
USTRUCT()
struct FMassHordeTransformFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY()
	FTransform Transform = FTransform::Identity;
};

/** Gameplay and steering state for one Mass enemy. */
USTRUCT()
struct FMassHordeFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY()
	int32 EnemyId = INDEX_NONE;

	UPROPERTY()
	float Health = 100.0f;

	UPROPERTY()
	FVector Velocity = FVector::ZeroVector;
};

/**
 * Owns the shared server-side Mass horde.
 * Movement and local separation operate on Mass fragments; one replicated
 * visual bridge sends compact snapshots to connected clients.
 */
UCLASS()
class MASS_API UMassHordeSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickable() const override;

private:
	void SpawnInitialTestPopulation(UWorld& World);
	void TickHordeMovement(UWorld& World, float DeltaTime);
	void PublishVisualSnapshot();

	UPROPERTY(Transient)
	TObjectPtr<AMassHordeVisualReplicator> VisualReplicator;

	TArray<FMassEntityHandle> HordeEntities;
	float MovementAccumulator = 0.0f;
	float ReplicationAccumulator = 0.0f;

	static constexpr int32 InitialTestEnemyCount = 100;
	static constexpr int32 TestGridWidth = 10;
	static constexpr float TestGridSpacing = 250.0f;
	static constexpr float TestGridHeight = 100.0f;
	static constexpr float EnemyMoveSpeed = 240.0f;
	static constexpr float PlayerStopDistance = 150.0f;
	static constexpr float SeparationRadius = 190.0f;
	static constexpr float MovementStep = 0.05f;
	static constexpr float ReplicationStep = 0.10f;
};
