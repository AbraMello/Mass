// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Engine/NetSerialization.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "MassHordeVisualReplicator.generated.h"

class USceneComponent;

USTRUCT()
struct FMassHordeReplicatedEnemy : public FFastArraySerializerItem
{
	GENERATED_BODY()

	UPROPERTY()
	int32 EnemyId = INDEX_NONE;

	UPROPERTY()
	FVector_NetQuantize10 Location = FVector::ZeroVector;

	UPROPERTY()
	FVector_NetQuantizeNormal Facing = FVector::ForwardVector;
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
 * The authoritative population remains Mass entities. This bridge only sends
 * compact snapshots; each machine creates local, non-replicated skeletal visuals.
 */
UCLASS(NotBlueprintable)
class MASS_API AMassHordeVisualReplicator : public AActor
{
	GENERATED_BODY()

public:
	AMassHordeVisualReplicator();

	void UpdateEnemyPositions(
		const TArray<FVector>& Locations,
		const TArray<FVector>& FacingDirections);

protected:
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

private:
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(Transient)
	TObjectPtr<class USkeletalMesh> EnemyMesh;

	UPROPERTY(Transient)
	TObjectPtr<class UAnimSequence> EnemyJogAnimation;

	UPROPERTY(Transient)
	TArray<TObjectPtr<class USkeletalMeshComponent>> EnemyVisuals;

	UPROPERTY(ReplicatedUsing=OnRep_EnemyStates)
	FMassHordeReplicatedEnemyArray EnemyStates;

	UFUNCTION()
	void OnRep_EnemyStates();

	void RefreshVisualTargets();
	void EnsureVisualComponents(int32 RequiredCount);

	TArray<FVector> TargetLocations;
	TArray<FVector> DisplayedLocations;
	TArray<FRotator> TargetRotations;
	TArray<FRotator> DisplayedRotations;
	bool bInitializedVisuals = false;

	static constexpr float VisualMeshZOffset = -88.0f;
};
