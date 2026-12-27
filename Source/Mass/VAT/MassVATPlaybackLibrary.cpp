// Copyright (c) AbraMello. All Rights Reserved.

#include "MassVATPlaybackLibrary.h"

#include "AnimToTextureDataAsset.h"
#include "Components/InstancedStaticMeshComponent.h"

bool UMassVATPlaybackLibrary::BuildAutoPlayData(
	const UAnimToTextureDataAsset* DataAsset,
	const int32 AnimationIndex,
	const float TimeOffset,
	const float PlayRate,
	FAnimToTextureAutoPlayData& OutAutoPlayData)
{
	if (!IsValid(DataAsset) || AnimationIndex < 0 || PlayRate == 0.0f)
	{
		return false;
	}

	return UAnimToTextureInstancePlaybackLibrary::GetAutoPlayDataFromDataAsset(
		DataAsset,
		AnimationIndex,
		OutAutoPlayData,
		TimeOffset,
		PlayRate);
}

bool UMassVATPlaybackLibrary::InitializeInstances(
	UInstancedStaticMeshComponent* InstancedMesh,
	const TArray<FTransform>& Transforms,
	const TArray<FAnimToTextureAutoPlayData>& AutoPlayData)
{
	if (!IsValid(InstancedMesh) || Transforms.IsEmpty() || Transforms.Num() != AutoPlayData.Num())
	{
		return false;
	}

	// AnimToTexture allocates its per-instance custom-data layout here.
	if (!UAnimToTextureInstancePlaybackLibrary::SetupInstancedMeshComponent(
		InstancedMesh, Transforms.Num(), true))
	{
		return false;
	}

	return UAnimToTextureInstancePlaybackLibrary::BatchUpdateInstancesAutoPlayData(
		InstancedMesh,
		AutoPlayData,
		Transforms,
		true);
}

bool UMassVATPlaybackLibrary::SetInstanceAnimation(
	UInstancedStaticMeshComponent* InstancedMesh,
	const int32 InstanceIndex,
	const FAnimToTextureAutoPlayData& AutoPlayData,
	const bool bMarkRenderStateDirty)
{
	if (!IsValid(InstancedMesh) || InstanceIndex < 0 || InstanceIndex >= InstancedMesh->GetInstanceCount())
	{
		return false;
	}

	return UAnimToTextureInstancePlaybackLibrary::UpdateInstanceAutoPlayData(
		InstancedMesh,
		InstanceIndex,
		AutoPlayData,
		bMarkRenderStateDirty);
}

bool UMassVATPlaybackLibrary::BatchUpdateInstances(
	UInstancedStaticMeshComponent* InstancedMesh,
	const TArray<FTransform>& Transforms,
	const TArray<FAnimToTextureAutoPlayData>& AutoPlayData,
	const bool bMarkRenderStateDirty)
{
	if (!IsValid(InstancedMesh) || Transforms.Num() != AutoPlayData.Num())
	{
		return false;
	}

	return UAnimToTextureInstancePlaybackLibrary::BatchUpdateInstancesAutoPlayData(
		InstancedMesh,
		AutoPlayData,
		Transforms,
		bMarkRenderStateDirty);
}
