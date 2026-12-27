// Copyright (c) AbraMello. All Rights Reserved.

#include "MassVATActorComponent.h"

#include "AnimToTextureDataAsset.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

namespace MassVAT
{
	static const FName Frame(TEXT("Frame"));
	static const FName StartFrame(TEXT("StartFrame"));
	static const FName EndFrame(TEXT("EndFrame"));
	static const FName NumFrames(TEXT("NumFrames"));
	static const FName SampleRate(TEXT("SampleRate"));
	static const FName NumBones(TEXT("NumBones"));
	static const FName RowsPerFrame(TEXT("RowsPerFrame"));
	static const FName BoneWeightRowsPerFrame(TEXT("BoneWeightRowsPerFrame"));
	static const FName MinBBox(TEXT("MinBBox"));
	static const FName SizeBBox(TEXT("SizeBBox"));
	static const FName BonePositionTexture(TEXT("BonePositionTexture"));
	static const FName BoneRotationTexture(TEXT("BoneRotationTexture"));
	static const FName BoneWeightsTexture(TEXT("BoneWeightsTexture"));

	static FMaterialParameterInfo LayerParameter(const FName& Name, const int32 LayerIndex)
	{
		return FMaterialParameterInfo(Name, EMaterialParameterAssociation::LayerParameter, LayerIndex);
	}
}

UMassVATActorComponent::UMassVATActorComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
}

void UMassVATActorComponent::BeginPlay()
{
	Super::BeginPlay();
	InitializeVAT();
}

bool UMassVATActorComponent::ResolveTargetMesh()
{
	AActor* Owner = GetOwner();
	if (!IsValid(Owner) || !IsValid(VATDataAsset))
	{
		return false;
	}

	if (!IsValid(TargetMesh))
	{
		TargetMesh = Owner->FindComponentByClass<UStaticMeshComponent>();
	}

	if (!IsValid(TargetMesh))
	{
		TargetMesh = NewObject<UStaticMeshComponent>(Owner, TEXT("MassVATMesh"));
		if (!TargetMesh)
		{
			return false;
		}

		Owner->AddInstanceComponent(TargetMesh);
		if (USceneComponent* Root = Owner->GetRootComponent())
		{
			TargetMesh->SetupAttachment(Root);
		}
		else
		{
			Owner->SetRootComponent(TargetMesh);
		}
		TargetMesh->RegisterComponent();
	}

	if (TargetMesh->GetStaticMesh() != VATDataAsset->GetStaticMesh())
	{
		TargetMesh->SetStaticMesh(VATDataAsset->GetStaticMesh());
	}

	return IsValid(TargetMesh->GetStaticMesh());
}

bool UMassVATActorComponent::InitializeVAT()
{
	if (!IsValid(VATDataAsset))
	{
		return false;
	}

	// The Data Asset stores these as soft references; resolve them explicitly at runtime.
	VATDataAsset->StaticMesh.LoadSynchronous();
	VATDataAsset->BonePositionTexture.LoadSynchronous();
	VATDataAsset->BoneRotationTexture.LoadSynchronous();
	VATDataAsset->BoneWeightTexture.LoadSynchronous();

	if (!ResolveTargetMesh())
	{
		UE_LOG(LogTemp, Warning, TEXT("Mass VAT: missing Data Asset or target static mesh on %s"), *GetNameSafe(GetOwner()));
		return false;
	}

	if (!VATDataAsset->GetBonePositionTexture() ||
		!VATDataAsset->GetBoneRotationTexture() ||
		!VATDataAsset->GetBoneWeightTexture())
	{
		UE_LOG(LogTemp, Error, TEXT("Mass VAT: Data Asset %s is missing one or more Bone VAT textures"), *GetNameSafe(VATDataAsset));
		return false;
	}

	const int32 AnimIndex = VATDataAsset->AnimationIndex;
	if (!VATDataAsset->Animations.IsValidIndex(AnimIndex))
	{
		UE_LOG(LogTemp, Error, TEXT("Mass VAT: Data Asset %s contains no baked animation at index %d"), *GetNameSafe(VATDataAsset), AnimIndex);
		return false;
	}

	AnimationStartFrame = VATDataAsset->Animations[AnimIndex].StartFrame;
	AnimationEndFrame = VATDataAsset->Animations[AnimIndex].EndFrame;
	PlaybackTime = 0.0f;
	ApplyDataAssetToMaterials();

	bNeedsCPUFrameDrive = !VATDataAsset->bAutoPlay;
	SetComponentTickEnabled(bNeedsCPUFrameDrive);
	if (bNeedsCPUFrameDrive)
	{
		UpdateFrame(0.0f);
		UE_LOG(LogTemp, Warning, TEXT("Mass VAT: %s has Auto Play disabled; using per-Actor Frame updates. Enable Auto Play in the AnimToTexture Data Asset and rebake for crowd-scale playback."), *GetNameSafe(VATDataAsset));
	}

	return VATMaterials.Num() > 0;
}

void UMassVATActorComponent::ApplyDataAssetToMaterials()
{
	VATMaterials.Reset();
	if (!IsValid(TargetMesh))
	{
		return;
	}

	for (int32 Slot = 0; Slot < TargetMesh->GetNumMaterials(); ++Slot)
	{
		UMaterialInterface* SourceMaterial = TargetMesh->GetMaterial(Slot);
		if (!IsValid(SourceMaterial))
		{
			continue;
		}

		UMaterialInstanceDynamic* MID = TargetMesh->CreateDynamicMaterialInstance(Slot, SourceMaterial);
		if (!MID)
		{
			continue;
		}

		MID->SetTextureParameterValueByInfo(MassVAT::LayerParameter(MassVAT::BonePositionTexture, MaterialLayerIndex), VATDataAsset->GetBonePositionTexture());
		MID->SetTextureParameterValueByInfo(MassVAT::LayerParameter(MassVAT::BoneRotationTexture, MaterialLayerIndex), VATDataAsset->GetBoneRotationTexture());
		MID->SetTextureParameterValueByInfo(MassVAT::LayerParameter(MassVAT::BoneWeightsTexture, MaterialLayerIndex), VATDataAsset->GetBoneWeightTexture());
		MID->SetScalarParameterValueByInfo(MassVAT::LayerParameter(MassVAT::NumFrames, MaterialLayerIndex), static_cast<float>(VATDataAsset->NumFrames));
		MID->SetScalarParameterValueByInfo(MassVAT::LayerParameter(MassVAT::SampleRate, MaterialLayerIndex), VATDataAsset->SampleRate);
		MID->SetScalarParameterValueByInfo(MassVAT::LayerParameter(MassVAT::NumBones, MaterialLayerIndex), static_cast<float>(VATDataAsset->NumBones));
		MID->SetScalarParameterValueByInfo(MassVAT::LayerParameter(MassVAT::RowsPerFrame, MaterialLayerIndex), static_cast<float>(VATDataAsset->BoneRowsPerFrame));
		MID->SetScalarParameterValueByInfo(MassVAT::LayerParameter(MassVAT::BoneWeightRowsPerFrame, MaterialLayerIndex), static_cast<float>(VATDataAsset->BoneWeightRowsPerFrame));
		MID->SetVectorParameterValueByInfo(MassVAT::LayerParameter(MassVAT::MinBBox, MaterialLayerIndex), FLinearColor(
			VATDataAsset->BoneMinBBox.X, VATDataAsset->BoneMinBBox.Y, VATDataAsset->BoneMinBBox.Z, 0.0f));
		MID->SetVectorParameterValueByInfo(MassVAT::LayerParameter(MassVAT::SizeBBox, MaterialLayerIndex), FLinearColor(
			VATDataAsset->BoneSizeBBox.X, VATDataAsset->BoneSizeBBox.Y, VATDataAsset->BoneSizeBBox.Z, 0.0f));
		MID->SetScalarParameterValueByInfo(MassVAT::LayerParameter(MassVAT::StartFrame, MaterialLayerIndex), static_cast<float>(AnimationStartFrame));
		MID->SetScalarParameterValueByInfo(MassVAT::LayerParameter(MassVAT::EndFrame, MaterialLayerIndex), static_cast<float>(AnimationEndFrame));
		VATMaterials.Add(MID);
	}

	if (VATMaterials.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("Mass VAT: %s has no valid material slots. Assign the baked AnimToTexture Bone material to the static mesh."), *GetNameSafe(TargetMesh));
	}
}

void UMassVATActorComponent::TickComponent(
	const float DeltaTime,
	const ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	UpdateFrame(DeltaTime);
}

void UMassVATActorComponent::UpdateFrame(const float DeltaTime)
{
	if (VATMaterials.IsEmpty() || !IsValid(VATDataAsset) || AnimationEndFrame < AnimationStartFrame)
	{
		return;
	}

	PlaybackTime += DeltaTime * FMath::Max(0.01f, PlayRate);
	const float FrameCount = static_cast<float>(AnimationEndFrame - AnimationStartFrame + 1);
	float FrameOffset = PlaybackTime * FMath::Max(1.0f, VATDataAsset->SampleRate);
	FrameOffset = bLoop ? FMath::Fmod(FrameOffset, FrameCount) : FMath::Min(FrameOffset, FrameCount - 1.0f);

	const float CurrentFrame = static_cast<float>(AnimationStartFrame) + FrameOffset;
	for (UMaterialInstanceDynamic* MID : VATMaterials)
	{
		if (IsValid(MID))
		{
			MID->SetScalarParameterValueByInfo(MassVAT::LayerParameter(MassVAT::Frame, MaterialLayerIndex), CurrentFrame);
		}
	}
}
