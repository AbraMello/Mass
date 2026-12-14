// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassHordeVisualReplicator.h"

#include "Animation/AnimSequence.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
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

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);

	static ConstructorHelpers::FObjectFinder<USkeletalMesh> MannyMesh(
		TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
	if (MannyMesh.Succeeded())
	{
		EnemyMesh = MannyMesh.Object;
	}
	else
	{
		UE_LOG(LogTemp, Error, TEXT("MASS HORDE: Could not load the Combat Variant Manny skeletal mesh."));
	}

	static ConstructorHelpers::FObjectFinder<UAnimSequence> JogAnimation(
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Fwd.MF_Unarmed_Jog_Fwd"));
	if (JogAnimation.Succeeded())
	{
		EnemyJogAnimation = JogAnimation.Object;
	}
	else
	{
		UE_LOG(LogTemp, Error, TEXT("MASS HORDE: Could not load the Manny unarmed jog animation."));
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

	if (!bInitializedVisuals)
	{
		return;
	}

	for (int32 Index = 0; Index < EnemyVisuals.Num(); ++Index)
	{
		USkeletalMeshComponent* Visual = EnemyVisuals[Index];
		if (!IsValid(Visual) || !TargetLocations.IsValidIndex(Index))
		{
			continue;
		}

		DisplayedLocations[Index] = FMath::VInterpTo(
			DisplayedLocations[Index],
			TargetLocations[Index],
			DeltaSeconds,
			12.0f);

		DisplayedRotations[Index] = FRotator(
			0.0f,
			FMath::RInterpTo(
				FRotator(0.0f, DisplayedRotations[Index].Yaw, 0.0f),
				FRotator(0.0f, TargetRotations[Index].Yaw, 0.0f),
				DeltaSeconds,
				8.0f).Yaw,
			0.0f);

		Visual->SetWorldLocationAndRotation(
			DisplayedLocations[Index] + FVector(0.0f, 0.0f, VisualMeshZOffset),
			DisplayedRotations[Index]);
	}
}

void AMassHordeVisualReplicator::UpdateEnemyPositions(
	const TArray<FVector>& Locations,
	const TArray<FVector>& FacingDirections)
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
		Item.Facing = FacingDirections.IsValidIndex(Index)
			? FacingDirections[Index].GetSafeNormal2D()
			: FVector::ForwardVector;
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
	TargetRotations.Reset(EnemyStates.Items.Num());

	for (const FMassHordeReplicatedEnemy& Item : EnemyStates.Items)
	{
		TargetLocations.Add(Item.Location);
		TargetRotations.Add(FRotator(0.0f, Item.Facing.Rotation().Yaw, 0.0f));
	}

	EnsureVisualComponents(TargetLocations.Num());

	if (!bInitializedVisuals || DisplayedLocations.Num() != TargetLocations.Num())
	{
		DisplayedLocations = TargetLocations;
		DisplayedRotations = TargetRotations;
		for (FRotator& Rotation : DisplayedRotations)
		{
			Rotation = FRotator(0.0f, Rotation.Yaw, 0.0f);
		}

		for (int32 Index = 0; Index < EnemyVisuals.Num(); ++Index)
		{
			if (USkeletalMeshComponent* Visual = EnemyVisuals[Index])
			{
				Visual->SetWorldLocationAndRotation(
					DisplayedLocations[Index] + FVector(0.0f, 0.0f, VisualMeshZOffset),
					DisplayedRotations[Index]);
			}
		}

		bInitializedVisuals = true;
	}
}

void AMassHordeVisualReplicator::EnsureVisualComponents(int32 RequiredCount)
{
	// Dedicated servers own the simulation and replication but do not need meshes.
	if (GetNetMode() == NM_DedicatedServer || EnemyMesh == nullptr)
	{
		return;
	}

	while (EnemyVisuals.Num() < RequiredCount)
	{
		const int32 NewIndex = EnemyVisuals.Num();
		const FName ComponentName(*FString::Printf(TEXT("HordeEnemyVisual_%d"), NewIndex));

		USkeletalMeshComponent* Visual = NewObject<USkeletalMeshComponent>(
			this,
			USkeletalMeshComponent::StaticClass(),
			ComponentName);

		if (Visual == nullptr)
		{
			break;
		}

		Visual->SetupAttachment(SceneRoot);
		Visual->SetSkeletalMesh(EnemyMesh);
		Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Visual->SetGenerateOverlapEvents(false);
		Visual->SetCanEverAffectNavigation(false);
		Visual->SetCastShadow(true);
		Visual->bEnableUpdateRateOptimizations = true;
		Visual->SetComponentTickInterval(1.0f / 30.0f);
		Visual->RegisterComponent();

		if (EnemyJogAnimation != nullptr)
		{
			Visual->PlayAnimation(EnemyJogAnimation, true);
		}

		EnemyVisuals.Add(Visual);
	}
}

void AMassHordeVisualReplicator::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AMassHordeVisualReplicator, EnemyStates);
}
