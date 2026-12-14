// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MassEntityTypes.h"
#include "Mass/EntityHandle.h"
#include "Subsystems/WorldSubsystem.h"
#include "MassHordeSubsystem.generated.h"

class AMassHordeVisualReplicator;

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

	UPROPERTY()
	FVector Facing = FVector::ForwardVector;
};

/**
 * Owns the shared server-side Mass horde.
 * Authoritative movement and local separation operate on Mass fragments;
 * one replicated visual bridge renders the same population on every machine.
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
	bool bPopulationInitialized = false;

	static constexpr int32 InitialTestEnemyCount = 100;
	static constexpr int32 TestGridWidth = 10;
	static constexpr float TestGridSpacing = 450.0f;
	static constexpr float EnemyMoveSpeed = 520.0f;
	static constexpr float PlayerStopDistance = 180.0f;
	static constexpr float SeparationRadius = 250.0f;
	static constexpr float EnemyCapsuleRadius = 38.0f;
	static constexpr float EnemyCapsuleHalfHeight = 88.0f;
	static constexpr float GroundTraceUp = 500.0f;
	static constexpr float GroundTraceDown = 1000.0f;
	static constexpr float MovementStep = 0.05f;
	static constexpr float ReplicationStep = 0.10f;
};
