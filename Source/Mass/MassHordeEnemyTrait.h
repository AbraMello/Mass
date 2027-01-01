// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MassMovableVisualizationTrait.h"
#include "MassEntityTypes.h"
#include "MassHordeEnemyTrait.generated.h"

UENUM()
enum class EMassHordeBehaviorState : uint8
{
	Chase,
	Attack
};

USTRUCT()
struct FMassHordeVelocityFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY()
	FVector2D Velocity = FVector2D::ZeroVector;
};

/** Visual-only facing direction consumed by the Actor sync bridge. */
USTRUCT()
struct FMassHordeVisualFacingFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY()
	FVector Direction = FVector::ForwardVector;
};

USTRUCT()
struct FMassHordeBehaviorFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY()
	EMassHordeBehaviorState State = EMassHordeBehaviorState::Chase;
};

/** Epic movable visualization plus the horde's Mass-to-Actor transform bridge. */
UCLASS(meta = (DisplayName = "Horde Enemy (Complete Visualization)"))
class MASS_API UMassHordeEnemyTrait : public UMassMovableVisualizationTrait
{
	GENERATED_BODY()

public:
	UMassHordeEnemyTrait();
	virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;
};
