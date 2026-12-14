// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassHordeSubsystem.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "Mass/EntityFragments.h"
#include "MassHordeVisualReplicator.h"

namespace MassHordeMovement
{
	static FCollisionObjectQueryParams MakeWorldCollisionQuery()
	{
		FCollisionObjectQueryParams ObjectTypes;
		ObjectTypes.AddObjectTypesToQuery(ECC_WorldStatic);
		ObjectTypes.AddObjectTypesToQuery(ECC_WorldDynamic);
		return ObjectTypes;
	}

	static bool FindGround(UWorld& World, const FVector& DesiredCenter, FVector& OutCenter)
	{
		FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(MassHordeGround), false);
		FCollisionObjectQueryParams GroundObjects;
		GroundObjects.AddObjectTypesToQuery(ECC_WorldStatic);

		const FVector TraceStart = DesiredCenter + FVector(0.0f, 0.0f, 500.0f);
		const FVector TraceEnd = DesiredCenter - FVector(0.0f, 0.0f, 1000.0f);
		FHitResult GroundHit;
		if (!World.LineTraceSingleByObjectType(
			GroundHit, TraceStart, TraceEnd, GroundObjects, QueryParams))
		{
			return false;
		}

		// Reject near-vertical surfaces; they are walls, not walkable ground.
		if (GroundHit.ImpactNormal.Z < 0.60f)
		{
			return false;
		}

		OutCenter = GroundHit.ImpactPoint + FVector(0.0f, 0.0f, 88.0f);
		return true;
	}

	static FVector SweepAndSlide(
		UWorld& World,
		const FVector& Current,
		const FVector& DesiredVelocity,
		const FVector& SeekDirection,
		int32 EnemyId,
		float DeltaTime)
	{
		const FVector Displacement = DesiredVelocity * DeltaTime;
		if (Displacement.IsNearlyZero())
		{
			return Current;
		}

		const FCollisionShape Capsule = FCollisionShape::MakeCapsule(38.0f, 88.0f);
		const FCollisionObjectQueryParams WorldObjects = MakeWorldCollisionQuery();
		FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(MassHordeObstacle), false);
		QueryParams.AddIgnoredActor(nullptr);

		FHitResult DirectHit;
		if (!World.SweepSingleByObjectType(
			DirectHit,
			Current,
			Current + Displacement,
			FQuat::Identity,
			WorldObjects,
			Capsule,
			QueryParams))
		{
			return Current + Displacement;
		}

		// Slide along the obstacle instead of continuing to push into it.
		FVector WallNormal = DirectHit.ImpactNormal.GetSafeNormal2D();
		if (WallNormal.IsNearlyZero())
		{
			WallNormal = (-Displacement).GetSafeNormal2D();
		}

		const FVector TangentA(-WallNormal.Y, WallNormal.X, 0.0f);
		const FVector TangentB = -TangentA;
		const FVector PreferredDirection =
			(SeekDirection + DesiredVelocity.GetSafeNormal2D() * 0.15f).GetSafeNormal2D();

		const float ScoreA = FVector::DotProduct(TangentA, PreferredDirection);
		const float ScoreB = FVector::DotProduct(TangentB, PreferredDirection);
		const bool bAFirst = !FMath::IsNearlyEqual(ScoreA, ScoreB)
			? ScoreA > ScoreB
			: (EnemyId & 1) == 0;

		const FVector FirstTangent = bAFirst ? TangentA : TangentB;
		const FVector SecondTangent = bAFirst ? TangentB : TangentA;
		const FVector TangentDisplacement =
			FirstTangent * FMath::Max(DesiredVelocity.Size2D(), 180.0f) * DeltaTime;

		FHitResult SlideHit;
		if (!World.SweepSingleByObjectType(
			SlideHit,
			Current,
			Current + TangentDisplacement,
			FQuat::Identity,
			WorldObjects,
			Capsule,
			QueryParams))
		{
			return Current + TangentDisplacement;
		}

		const FVector OtherTangentDisplacement =
			SecondTangent * FMath::Max(DesiredVelocity.Size2D(), 180.0f) * DeltaTime;
		FHitResult OtherSlideHit;
		if (!World.SweepSingleByObjectType(
			OtherSlideHit,
			Current,
			Current + OtherTangentDisplacement,
			FQuat::Identity,
			WorldObjects,
			Capsule,
			QueryParams))
		{
			return Current + OtherTangentDisplacement;
		}

		// Move up to the contact point if neither side is open.
		return DirectHit.Time > 0.01f ? DirectHit.Location : Current;
	}
}

void UMassHordeSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	if (InWorld.GetNetMode() == NM_Client)
	{
		return;
	}

	SpawnInitialTestPopulation(InWorld);
}

void UMassHordeSubsystem::Tick(float DeltaTime)
{
	UWorld* World = GetWorld();
	if (World == nullptr || World->GetNetMode() == NM_Client)
	{
		return;
	}

	if (!bPopulationInitialized)
	{
		SpawnInitialTestPopulation(*World);
		if (!bPopulationInitialized)
		{
			return;
		}
	}

	if (HordeEntities.IsEmpty())
	{
		return;
	}

	MovementAccumulator += FMath::Min(DeltaTime, 0.25f);
	while (MovementAccumulator >= MovementStep)
	{
		TickHordeMovement(*World, MovementStep);
		MovementAccumulator -= MovementStep;
	}

	ReplicationAccumulator += DeltaTime;
	if (ReplicationAccumulator >= ReplicationStep)
	{
		PublishVisualSnapshot();
		ReplicationAccumulator = FMath::Fmod(ReplicationAccumulator, ReplicationStep);
	}
}

TStatId UMassHordeSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UMassHordeSubsystem, STATGROUP_Tickables);
}

bool UMassHordeSubsystem::IsTickable() const
{
	const UWorld* World = GetWorld();
	return World != nullptr
		&& World->IsGameWorld()
		&& World->GetNetMode() != NM_Client
		&& (!bPopulationInitialized || !HordeEntities.IsEmpty());
}

void UMassHordeSubsystem::SpawnInitialTestPopulation(UWorld& World)
{
	if (bPopulationInitialized || World.GetNetMode() == NM_Client)
	{
		return;
	}

	FVector SpawnAnchor = FVector::ZeroVector;
	bool bFoundPlayerPawn = false;
	for (TActorIterator<APawn> It(&World); It; ++It)
	{
		const APawn* Pawn = *It;
		if (IsValid(Pawn) && Pawn->IsPlayerControlled())
		{
			SpawnAnchor = Pawn->GetActorLocation();
			bFoundPlayerPawn = true;
			break;
		}
	}

	if (!bFoundPlayerPawn)
	{
		return;
	}

	UMassEntitySubsystem* MassEntitySubsystem = World.GetSubsystem<UMassEntitySubsystem>();
	if (MassEntitySubsystem == nullptr)
	{
		UE_LOG(LogTemp, Error, TEXT("MASS HORDE: UMassEntitySubsystem is unavailable."));
		return;
	}

	FMassEntityManager& EntityManager = MassEntitySubsystem->GetMutableEntityManager();
	TArray<const UScriptStruct*> FragmentTypes;
	FragmentTypes.Add(FTransformFragment::StaticStruct());
	FragmentTypes.Add(FMassHordeFragment::StaticStruct());

	const FMassArchetypeHandle HordeArchetype =
		EntityManager.CreateArchetype(FragmentTypes, FMassArchetypeCreationParams());

	FMassArchetypeSharedFragmentValues SharedFragmentValues;
	EntityManager.BatchCreateEntities(
		HordeArchetype, SharedFragmentValues, InitialTestEnemyCount, HordeEntities);

	for (int32 Index = 0; Index < HordeEntities.Num(); ++Index)
	{
		const int32 GridX = Index % TestGridWidth;
		const int32 GridY = Index / TestGridWidth;
		FVector SpawnLocation = SpawnAnchor + FVector(
			(GridX - (TestGridWidth - 1) * 0.5f) * TestGridSpacing,
			(GridY - (TestGridWidth - 1) * 0.5f) * TestGridSpacing,
			0.0f);

		FVector GroundedLocation;
		if (MassHordeMovement::FindGround(World, SpawnLocation, GroundedLocation))
		{
			SpawnLocation = GroundedLocation;
		}

		FTransformFragment& TransformFragment =
			EntityManager.GetFragmentDataChecked<FTransformFragment>(HordeEntities[Index]);
		TransformFragment.GetMutableTransform().SetLocation(SpawnLocation);

		FMassHordeFragment& HordeFragment =
			EntityManager.GetFragmentDataChecked<FMassHordeFragment>(HordeEntities[Index]);
		HordeFragment.EnemyId = Index;
		HordeFragment.Health = 100.0f;
		HordeFragment.Velocity = FVector::ZeroVector;
		HordeFragment.Facing = FVector::ForwardVector;
	}

	bPopulationInitialized = true;

	FActorSpawnParameters SpawnParameters;
	SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	VisualReplicator = World.SpawnActor<AMassHordeVisualReplicator>(
		AMassHordeVisualReplicator::StaticClass(), FTransform::Identity, SpawnParameters);

	if (VisualReplicator == nullptr)
	{
		UE_LOG(LogTemp, Error, TEXT("MASS HORDE: Failed to spawn visual replication bridge."));
	}
	else
	{
		PublishVisualSnapshot();
	}

	UE_LOG(
		LogTemp,
		Display,
		TEXT("MASS HORDE: Server created %d Mass enemies. NetMode=%d"),
		HordeEntities.Num(),
		static_cast<int32>(World.GetNetMode()));
}

void UMassHordeSubsystem::TickHordeMovement(UWorld& World, float DeltaTime)
{
	UMassEntitySubsystem* MassEntitySubsystem = World.GetSubsystem<UMassEntitySubsystem>();
	if (MassEntitySubsystem == nullptr)
	{
		return;
	}

	TArray<FVector> PlayerLocations;
	for (TActorIterator<APawn> It(&World); It; ++It)
	{
		const APawn* Pawn = *It;
		if (IsValid(Pawn) && Pawn->IsPlayerControlled())
		{
			PlayerLocations.Add(Pawn->GetActorLocation());
		}
	}
	if (PlayerLocations.IsEmpty())
	{
		return;
	}

	FMassEntityManager& EntityManager = MassEntitySubsystem->GetMutableEntityManager();
	TArray<FVector> Positions;
	Positions.SetNum(HordeEntities.Num());
	TMap<FIntPoint, TArray<int32>> SpatialBuckets;
	SpatialBuckets.Reserve(HordeEntities.Num());

	for (int32 Index = 0; Index < HordeEntities.Num(); ++Index)
	{
		const FMassEntityHandle Entity = HordeEntities[Index];
		if (!EntityManager.IsEntityValid(Entity))
		{
			continue;
		}

		const FVector Location = EntityManager
			.GetFragmentDataChecked<FTransformFragment>(Entity)
			.GetTransform().GetLocation();
		Positions[Index] = Location;
		const FIntPoint Cell(
			FMath::FloorToInt(Location.X / SeparationRadius),
			FMath::FloorToInt(Location.Y / SeparationRadius));
		SpatialBuckets.FindOrAdd(Cell).Add(Index);
	}

	const float StopDistanceSquared = FMath::Square(PlayerStopDistance);
	const float SeparationRadiusSquared = FMath::Square(SeparationRadius);
	const float MaxSpeedSquared = FMath::Square(EnemyMoveSpeed);

	for (int32 Index = 0; Index < HordeEntities.Num(); ++Index)
	{
		const FMassEntityHandle Entity = HordeEntities[Index];
		if (!EntityManager.IsEntityValid(Entity))
		{
			continue;
		}

		FTransformFragment& TransformFragment =
			EntityManager.GetFragmentDataChecked<FTransformFragment>(Entity);
		FMassHordeFragment& HordeFragment =
			EntityManager.GetFragmentDataChecked<FMassHordeFragment>(Entity);
		const FVector CurrentLocation = Positions[Index];

		FVector NearestPlayerLocation = PlayerLocations[0];
		float NearestDistanceSquared = FVector::DistSquared2D(CurrentLocation, NearestPlayerLocation);
		for (int32 PlayerIndex = 1; PlayerIndex < PlayerLocations.Num(); ++PlayerIndex)
		{
			const float DistanceSquared =
				FVector::DistSquared2D(CurrentLocation, PlayerLocations[PlayerIndex]);
			if (DistanceSquared < NearestDistanceSquared)
			{
				NearestDistanceSquared = DistanceSquared;
				NearestPlayerLocation = PlayerLocations[PlayerIndex];
			}
		}

		FVector SeekDirection = FVector::ZeroVector;
		if (NearestDistanceSquared > StopDistanceSquared)
		{
			SeekDirection = (NearestPlayerLocation - CurrentLocation).GetSafeNormal2D();
		}

		const FIntPoint CurrentCell(
			FMath::FloorToInt(CurrentLocation.X / SeparationRadius),
			FMath::FloorToInt(CurrentLocation.Y / SeparationRadius));
		FVector Separation = FVector::ZeroVector;

		for (int32 OffsetY = -1; OffsetY <= 1; ++OffsetY)
		{
			for (int32 OffsetX = -1; OffsetX <= 1; ++OffsetX)
			{
				const TArray<int32>* Neighbors = SpatialBuckets.Find(
					CurrentCell + FIntPoint(OffsetX, OffsetY));
				if (Neighbors == nullptr)
				{
					continue;
				}

				for (const int32 OtherIndex : *Neighbors)
				{
					if (OtherIndex == Index)
					{
						continue;
					}

					const FVector Offset = CurrentLocation - Positions[OtherIndex];
					const float DistanceSquared = Offset.SizeSquared2D();
					if (DistanceSquared >= SeparationRadiusSquared)
					{
						continue;
					}

					if (DistanceSquared <= KINDA_SMALL_NUMBER)
					{
						const float Side = Index < OtherIndex ? -1.0f : 1.0f;
						Separation += FVector(Side, (Index & 1) == 0 ? 0.5f : -0.5f, 0.0f);
					}
					else
					{
						const float Distance = FMath::Sqrt(DistanceSquared);
						const float Penetration = (SeparationRadius - Distance) / SeparationRadius;
						Separation += (Offset / Distance) * Penetration;
					}
				}
			}
		}

		FVector DesiredVelocity = SeekDirection * EnemyMoveSpeed;
		if (!Separation.IsNearlyZero())
		{
			DesiredVelocity += Separation.GetSafeNormal2D() * EnemyMoveSpeed * 1.5f;
		}
		if (DesiredVelocity.SizeSquared2D() > MaxSpeedSquared)
		{
			DesiredVelocity = DesiredVelocity.GetSafeNormal2D() * EnemyMoveSpeed;
		}

		HordeFragment.Velocity = FMath::VInterpTo(
			HordeFragment.Velocity, DesiredVelocity, DeltaTime, 12.0f);

		FVector NewLocation = MassHordeMovement::SweepAndSlide(
			World,
			CurrentLocation,
			HordeFragment.Velocity,
			SeekDirection,
			HordeFragment.EnemyId,
			DeltaTime);

		FVector GroundedLocation;
		if (MassHordeMovement::FindGround(World, NewLocation, GroundedLocation))
		{
			NewLocation = GroundedLocation;
		}
		else
		{
			// Do not walk off ledges or leave the baked floor surface.
			NewLocation = CurrentLocation;
			HordeFragment.Velocity = FVector::ZeroVector;
		}

		const FVector ActualMoveDirection = (NewLocation - CurrentLocation).GetSafeNormal2D();
		if (!ActualMoveDirection.IsNearlyZero())
		{
			HordeFragment.Facing = ActualMoveDirection;
		}
		TransformFragment.GetMutableTransform().SetLocation(NewLocation);
	}
}

void UMassHordeSubsystem::PublishVisualSnapshot()
{
	if (VisualReplicator == nullptr)
	{
		return;
	}

	UWorld* World = GetWorld();
	UMassEntitySubsystem* MassEntitySubsystem =
		World != nullptr ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
	if (MassEntitySubsystem == nullptr)
	{
		return;
	}

	FMassEntityManager& EntityManager = MassEntitySubsystem->GetMutableEntityManager();
	TArray<FVector> Locations;
	TArray<FVector> FacingDirections;
	Locations.Reserve(HordeEntities.Num());
	FacingDirections.Reserve(HordeEntities.Num());

	for (const FMassEntityHandle Entity : HordeEntities)
	{
		if (EntityManager.IsEntityValid(Entity))
		{
			Locations.Add(EntityManager
				.GetFragmentDataChecked<FTransformFragment>(Entity)
				.GetTransform().GetLocation());
			FacingDirections.Add(EntityManager
				.GetFragmentDataChecked<FMassHordeFragment>(Entity).Facing);
		}
	}

	VisualReplicator->UpdateEnemyPositions(Locations, FacingDirections);
}
