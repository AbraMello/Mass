// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassHordeVisualReplicator.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Net/UnrealNetwork.h"
#include "UObject/ConstructorHelpers.h"

AMassHordeVisualReplicator::AMassHordeVisualReplicator()
{
	bReplicates = true;
	bAlwaysRelevant = true;
	NetUpdateFrequency = 10.0f;
	SetReplicateMovement(false);

	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;

	EnemyInstances = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("EnemyInstances"));
	SetRootComponent(EnemyInstances);
	EnemyInstances->SetMobility(EComponentMobility::Movable);
	EnemyInstances->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	EnemyInstances->SetGenerateOverlapEvents(false);
	EnemyInstances->SetCanEverAffectNavigation(false);
	EnemyInstances->SetCastShadow(false);
	EnemyInstances->SetReceivesDecals(false);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CapsuleMesh(TEXT("/Engine/BasicShapes/Capsule.Capsule"));
	if (CapsuleMesh.Succeeded())
	{
		EnemyInstances->SetStaticMesh(CapsuleMesh.Object);
	}
	else
	{
		UE_LOG(LogTemp, Error, TEXT("MASS HORDE: Could not load /Engine/BasicShapes/Capsule.Capsule."));
	}
}

void AMassHordeVisualReplicator::BeginPlay()
{
	Super::BeginPlay();
	RefreshVisualTargets();
}

void AMassHordeVisualReplicator::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (!bInitializedInstances || TargetLocations.Num() != DisplayedLocations.Num())
	{
		return;
	}

	bool bAnyChanged = false;
	for (int32 Index = 0; Index < TargetLocations.Num(); ++Index)
	{
		const FVector NewLocation = FMath::VInterpTo(
			DisplayedLocations[Index],
			TargetLocations[Index],
			DeltaSeconds,
			12.0f);

		if (!NewLocation.Equals(DisplayedLocations[Index], 0.1f))
		{
			DisplayedLocations[Index] = NewLocation;
			EnemyInstances->UpdateInstanceTransform(
				Index,
				FTransform(FRotator::ZeroRotator, NewLocation, FVector(0.75f, 0.75f, 1.0f)),
				false,
				false,
				false);
			bAnyChanged = true;
		}
	}

	if (bAnyChanged)
	{
		EnemyInstances->MarkRenderStateDirty();
	}
}

void AMassHordeVisualReplicator::UpdateEnemyPositions(const TArray<FVector>& Locations)
{
	if (!HasAuthority())
	{
		return;
	}

	const bool bCountChanged = EnemyStates.Items.Num() != Locations.Num();
	if (bCountChanged)
	{
		EnemyStates.Items.SetNum(Locations.Num());
	}

	for (int32 Index = 0; Index < Locations.Num(); ++Index)
	{
		FMassHordeReplicatedEnemy& Item = EnemyStates.Items[Index];
		Item.EnemyId = Index;
		Item.Location = Locations[Index];
		EnemyStates.MarkItemDirty(Item);
	}

	if (bCountChanged)
	{
		EnemyStates.MarkArrayDirty();
	}

	RefreshVisualTargets();
	ForceNetUpdate();
}

void AMassHordeVisualReplicator::OnRep_EnemyStates()
{
	RefreshVisualTargets();
}

void AMassHordeVisualReplicator::RefreshVisualTargets()
{
	TargetLocations.Reset(EnemyStates.Items.Num());
	for (const FMassHordeReplicatedEnemy& Item : EnemyStates.Items)
	{
		TargetLocations.Add(Item.Location);
	}

	if (!bInitializedInstances || DisplayedLocations.Num() != TargetLocations.Num())
	{
		EnemyInstances->ClearInstances();
		DisplayedLocations = TargetLocations;

		for (const FVector& Location : DisplayedLocations)
		{
			EnemyInstances->AddInstance(
				FTransform(FRotator::ZeroRotator, Location, FVector(0.75f, 0.75f, 1.0f)));
		}

		bInitializedInstances = true;
		return;
	}
}

void AMassHordeVisualReplicator::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AMassHordeVisualReplicator, EnemyStates);
}
