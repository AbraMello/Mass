// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Engine/NetSerialization.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "MassHordeVisualReplicator.generated.h"

USTRUCT()
struct FMassHordeReplicatedEnemy : public FFastArraySerializerItem
{
	GENERATED_BODY()

	UPROPERTY()
	int32 EnemyId = INDEX_NONE;

	UPROPERTY()
	FVector_NetQuantize10 Location = FVector::ZeroVector;
};

USTRUCT()
struct FMassHordeReplicatedEnemyArray : public FFastArraySerializer
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FMassHordeReplicatedEnemy> Items;

	bool NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParams)
	{
		return FFastArraySerializer::FastArrayDeltaSerialize<FMassHordeReplicatedEnemy, FMassHordeReplicatedEnemyArray>(
			Items, DeltaParams, *this);
	}
};

template<>
struct TStructOpsTypeTraits<FMassHordeReplicatedEnemyArray> : public TStructOpsTypeTraitsBase2<FMassHordeReplicatedEnemyArray>
{
	enum
	{
		WithNetDeltaSerializer = true
	};
};

/**
 * One replicated bridge for the entire Mass horde.
 * The authoritative entities remain Mass entities; this actor only sends compact
 * position snapshots and renders them as client-side instanced meshes.
 */
UCLASS(NotBlueprintable)
class MASS_API AMassHordeVisualReplicator : public AActor
{
	GENERATED_BODY()

public:
	AMassHordeVisualReplicator();

	void UpdateEnemyPositions(const TArray<FVector>& Locations);

protected:
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

private:
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<class UInstancedStaticMeshComponent> EnemyInstances;

	UPROPERTY(ReplicatedUsing=OnRep_EnemyStates)
	FMassHordeReplicatedEnemyArray EnemyStates;

	UFUNCTION()
	void OnRep_EnemyStates();

	void RefreshVisualTargets();

	TArray<FVector> TargetLocations;
	TArray<FVector> DisplayedLocations;
	bool bInitializedInstances = false;
};
