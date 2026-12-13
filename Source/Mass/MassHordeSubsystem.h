// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MassEntityTypes.h"
#include "Subsystems/TickableWorldSubsystem.h"
#include "MassHordeSubsystem.generated.h"

/**
 * Transform data owned by this project for each horde entity.
 * This is Mass data, not an Actor transform.
 */
USTRUCT()
struct FMassHordeTransformFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY()
	FTransform Transform = FTransform::Identity;
};

/** Minimal authoritative gameplay data carried by each horde entity. */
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
 * Server-owned horde population and initial movement proof.
 * Movement updates Mass fragments; it does not spawn or move per-enemy Actors.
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

	TArray<FMassEntityHandle> HordeEntities;

	static constexpr int32 InitialTestEnemyCount = 100;
	static constexpr int32 TestGridWidth = 10;
	static constexpr float TestGridSpacing = 250.0f;
	static constexpr float TestGridHeight = 100.0f;
	static constexpr float EnemyMoveSpeed = 150.0f;
	static constexpr float PlayerStopDistance = 150.0f;
};
