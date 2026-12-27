// Copyright (c) AbraMello. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "AnimToTextureInstancePlaybackHelpers.h"
#include "MassVATPlaybackLibrary.generated.h"

class UAnimToTextureDataAsset;
class UInstancedStaticMeshComponent;

/**
 * C++ helpers for driving Epic's AnimToTexture Bone Animation playback on ISM/HISM instances.
 *
 * The AnimToTexture material evaluates the animation on the GPU. These functions only
 * populate the per-instance custom data; they do not create a ticking actor or MID per enemy.
 */
UCLASS()
class MASS_API UMassVATPlaybackLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Builds the per-instance autoplay values for one animation in an AnimToTexture data asset. */
	UFUNCTION(BlueprintCallable, Category = "Mass|VAT", meta = (DisplayName = "Build VAT Auto Play Data"))
	static bool BuildAutoPlayData(
		const UAnimToTextureDataAsset* DataAsset,
		int32 AnimationIndex,
		float TimeOffset,
		float PlayRate,
		FAnimToTextureAutoPlayData& OutAutoPlayData);

	/**
	 * Allocates AnimToTexture custom data for NumInstances, then assigns transforms and autoplay data.
	 * The component must already have its AnimToTexture-compatible static mesh and material.
	 * Transforms and AutoPlayData must contain the same number of entries.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mass|VAT", meta = (DisplayName = "Initialize VAT Instances"))
	static bool InitializeInstances(
		UInstancedStaticMeshComponent* InstancedMesh,
		const TArray<FTransform>& Transforms,
		const TArray<FAnimToTextureAutoPlayData>& AutoPlayData);

	/** Changes the animation played by an existing instance without rebuilding the component. */
	UFUNCTION(BlueprintCallable, Category = "Mass|VAT", meta = (DisplayName = "Set VAT Instance Animation"))
	static bool SetInstanceAnimation(
		UInstancedStaticMeshComponent* InstancedMesh,
		int32 InstanceIndex,
		const FAnimToTextureAutoPlayData& AutoPlayData,
		bool bMarkRenderStateDirty = true);

	/** Batch-updates transforms and animation playback data for all instances. */
	UFUNCTION(BlueprintCallable, Category = "Mass|VAT", meta = (DisplayName = "Batch Update VAT Instances"))
	static bool BatchUpdateInstances(
		UInstancedStaticMeshComponent* InstancedMesh,
		const TArray<FTransform>& Transforms,
		const TArray<FAnimToTextureAutoPlayData>& AutoPlayData,
		bool bMarkRenderStateDirty = true);
};
