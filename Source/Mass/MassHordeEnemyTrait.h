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

	/** Approximate supporting-surface up vector; used for visual slope alignment. */
	UPROPERTY()
	FVector Up = FVector::UpVector;
};

/** Bitmask-based local avoidance filtering. Agents only consider neighbors
 * whose group is enabled by their mask, and must also be enabled by the
 * neighbor's mask. This supports creatures, vehicles, aircraft and allies. */
USTRUCT()
struct FMassHordeAvoidanceFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Horde|Avoidance")
	uint32 Group = 1u;

	UPROPERTY(EditAnywhere, Category = "Horde|Avoidance")
	uint32 Mask = 0xFFFFFFFFu;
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
