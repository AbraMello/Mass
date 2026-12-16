// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MassMovableVisualizationTrait.h"
#include "MassHordeEnemyTrait.generated.h"

/** Epic movable visualization plus the horde's Mass-to-Actor transform bridge. */
UCLASS(meta = (DisplayName = "Horde Enemy (Complete Visualization)"))
class MASS_API UMassHordeEnemyTrait : public UMassMovableVisualizationTrait
{
	GENERATED_BODY()

public:
	UMassHordeEnemyTrait();
	virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;
};
