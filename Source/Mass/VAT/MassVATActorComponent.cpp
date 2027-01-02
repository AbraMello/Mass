// Copyright (c) AbraMello. All Rights Reserved.

#include "MassVATActorComponent.h"

#include "AnimToTextureDataAsset.h"
#include "Animation/AnimSequence.h"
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
	static const FName BoneWeightRowsPerFrame(TEXT("BoneWeightsRowsPerFrame"));
	static const FName MinBBox(TEXT("MinBBox"));
	static const FName SizeBBox(TEXT("SizeBBox"));
	static const FName BonePositionTexture(TEXT("BonePositionTexture"));
	static const FName BoneRotationTexture(TEXT("BoneRotationTexture"));
	static const FName BoneWeightTexture(TEXT("BoneWeightTexture"));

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

	ApplyDataAssetToMaterials();
	if (VATMaterials.IsEmpty())
	{
		return false;
	}

	const bool bStarted = !StartupAnimation.IsNone()
		? PlayAnimation(StartupAnimation, bLoop, PlayRate)
		: PlayAnimationByIndex(VATDataAsset->AnimationIndex, bLoop, PlayRate);

	if (!bStarted)
	{
		UE_LOG(LogTemp, Error, TEXT("Mass VAT: could not start an animation on %s. Check the Data Asset Anim Sequences and material layer."), *GetNameSafe(GetOwner()));
	}
	return bStarted;
}

TArray<FName> UMassVATActorComponent::GetAvailableAnimations() const
{
	TArray<FName> Names;
	if (!IsValid(VATDataAsset))
	{
		return Names;
	}

	for (const FAnimToTextureAnimSequenceInfo& SequenceInfo : VATDataAsset->AnimSequences)
	{
		if (SequenceInfo.bEnabled && IsValid(SequenceInfo.AnimSequence))
		{
			Names.Add(SequenceInfo.AnimSequence->GetFName());
		}
	}
	return Names;
}

bool UMassVATActorComponent::PlayAnimation(const FName AnimationName, const bool bShouldLoop, const float InPlayRate)
{
	if (!IsValid(VATDataAsset) || AnimationName.IsNone())
	{
		return false;
	}

	for (int32 Index = 0; Index < VATDataAsset->AnimSequences.Num(); ++Index)
	{
		const FAnimToTextureAnimSequenceInfo& SequenceInfo = VATDataAsset->AnimSequences[Index];
		if (SequenceInfo.bEnabled && IsValid(SequenceInfo.AnimSequence) &&
			SequenceInfo.AnimSequence->GetFName() == AnimationName)
		{
			return PlayAnimationByIndex(Index, bShouldLoop, InPlayRate);
		}
	}

	UE_LOG(LogTemp, Warning, TEXT("Mass VAT: animation '%s' was not found in Data Asset %s"), *AnimationName.ToString(), *GetNameSafe(VATDataAsset));
	return false;
}

bool UMassVATActorComponent::PlayAnimationByIndex(const int32 AnimationIndex, const bool bShouldLoop, const float InPlayRate)
{
	if (!IsValid(VATDataAsset) || !VATDataAsset->AnimSequences.IsValidIndex(AnimationIndex))
	{
		UE_LOG(LogTemp, Warning, TEXT("Mass VAT: invalid animation index %d on %s"), AnimationIndex, *GetNameSafe(VATDataAsset));
		return false;
	}

	const FAnimToTextureAnimSequenceInfo& SequenceInfo = VATDataAsset->AnimSequences[AnimationIndex];
	if (!SequenceInfo.bEnabled || !IsValid(SequenceInfo.AnimSequence) ||
		!GetAnimationFrameRange(AnimationIndex, AnimationStartFrame, AnimationEndFrame))
	{
		return false;
	}

	if (CurrentAnimationIndex != INDEX_NONE && bLoop)
	{
		PreviousLoopingAnimationIndex = CurrentAnimationIndex;
		PreviousLoopingPlayRate = PlayRate;
	}

	CurrentAnimationIndex = AnimationIndex;
	CurrentAnimationName = SequenceInfo.AnimSequence->GetFName();
	bIsOneShotPlayback = !bShouldLoop;

	bLoop = bShouldLoop;
	PlayRate = FMath::Max(0.01f, InPlayRate);
	PlaybackTime = 0.0f;
	bAnimationFinished = false;
	SetAnimationFrameRange();
	UpdateFrame(0.0f);
	SetComponentTickEnabled(true);
	return true;
}

bool UMassVATActorComponent::GetAnimationFrameRange(const int32 SequenceIndex, int32& OutStartFrame, int32& OutEndFrame) const
{
	if (!IsValid(VATDataAsset) || !VATDataAsset->AnimSequences.IsValidIndex(SequenceIndex))
	{
		return false;
	}

	// The baked Animations array contains enabled sequences only, so translate
	// the source Anim Sequences index to its compact baked-array index.
	int32 BakedAnimationIndex = INDEX_NONE;
	for (int32 Index = 0; Index <= SequenceIndex; ++Index)
	{
		if (VATDataAsset->AnimSequences[Index].bEnabled)
		{
			++BakedAnimationIndex;
		}
	}

	if (!VATDataAsset->Animations.IsValidIndex(BakedAnimationIndex))
	{
		return false;
	}

	OutStartFrame = VATDataAsset->Animations[BakedAnimationIndex].StartFrame;
	OutEndFrame = VATDataAsset->Animations[BakedAnimationIndex].EndFrame;
	return OutEndFrame >= OutStartFrame;
}

void UMassVATActorComponent::SetAnimationFrameRange()
{
	for (UMaterialInstanceDynamic* MID : VATMaterials)
	{
		if (IsValid(MID))
		{
			MID->SetScalarParameterValueByInfo(MassVAT::LayerParameter(MassVAT::StartFrame, MaterialLayerIndex), static_cast<float>(AnimationStartFrame));
			MID->SetScalarParameterValueByInfo(MassVAT::LayerParameter(MassVAT::EndFrame, MaterialLayerIndex), static_cast<float>(AnimationEndFrame));
		}
	}
}

void UMassVATActorComponent::ApplyDataAssetToMaterials()
{
	VATMaterials.Reset();
	if (!IsValid(TargetMesh))
	{
		return;
	}

	// This is a dedicated Bone VAT material built from ML_BoneAnimation_Mod.
	// Never derive the VAT MID from the mannequin's ordinary material: that shader
	// has no bone-texture deformation and will leave the mesh in its bind pose.
	static const TCHAR* VATMaterialPath = TEXT("/Game/Mass/VertexAnimation/MI_MassVAT_Bone.MI_MassVAT_Bone");
	UMaterialInterface* VATParentMaterial = LoadObject<UMaterialInterface>(nullptr, VATMaterialPath);
	if (!IsValid(VATParentMaterial))
	{
		UE_LOG(LogTemp, Error, TEXT("Mass VAT: missing generated material %s. Run CreateMassVATMaterial.py in the UE editor first."), VATMaterialPath);
		return;
	}

	for (int32 Slot = 0; Slot < TargetMesh->GetNumMaterials(); ++Slot)
	{
		TargetMesh->SetMaterial(Slot, VATParentMaterial);
		UMaterialInstanceDynamic* MID = TargetMesh->CreateDynamicMaterialInstance(Slot, VATParentMaterial);
		if (!MID)
		{
			continue;
		}

		MID->SetTextureParameterValueByInfo(MassVAT::LayerParameter(MassVAT::BonePositionTexture, MaterialLayerIndex), VATDataAsset->GetBonePositionTexture());
		MID->SetTextureParameterValueByInfo(MassVAT::LayerParameter(MassVAT::BoneRotationTexture, MaterialLayerIndex), VATDataAsset->GetBoneRotationTexture());
		MID->SetTextureParameterValueByInfo(MassVAT::LayerParameter(MassVAT::BoneWeightTexture, MaterialLayerIndex), VATDataAsset->GetBoneWeightTexture());
		MID->SetScalarParameterValueByInfo(MassVAT::LayerParameter(MassVAT::NumFrames, MaterialLayerIndex), static_cast<float>(VATDataAsset->NumFrames));
		MID->SetScalarParameterValueByInfo(MassVAT::LayerParameter(MassVAT::SampleRate, MaterialLayerIndex), VATDataAsset->SampleRate);
		MID->SetScalarParameterValueByInfo(MassVAT::LayerParameter(MassVAT::NumBones, MaterialLayerIndex), static_cast<float>(VATDataAsset->NumBones));
		MID->SetScalarParameterValueByInfo(MassVAT::LayerParameter(MassVAT::RowsPerFrame, MaterialLayerIndex), static_cast<float>(VATDataAsset->BoneRowsPerFrame));
		MID->SetScalarParameterValueByInfo(MassVAT::LayerParameter(MassVAT::BoneWeightRowsPerFrame, MaterialLayerIndex), static_cast<float>(VATDataAsset->BoneWeightRowsPerFrame));
		MID->SetVectorParameterValueByInfo(MassVAT::LayerParameter(MassVAT::MinBBox, MaterialLayerIndex), FLinearColor(
			VATDataAsset->BoneMinBBox.X, VATDataAsset->BoneMinBBox.Y, VATDataAsset->BoneMinBBox.Z, 0.0f));
		MID->SetVectorParameterValueByInfo(MassVAT::LayerParameter(MassVAT::SizeBBox, MaterialLayerIndex), FLinearColor(
			VATDataAsset->BoneSizeBBox.X, VATDataAsset->BoneSizeBBox.Y, VATDataAsset->BoneSizeBBox.Z, 0.0f));
		VATMaterials.Add(MID);
	}

	if (VATMaterials.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("Mass VAT: %s has no valid material slots for the generated Bone VAT material."), *GetNameSafe(TargetMesh));
	}
}

void UMassVATActorComponent::TickComponent(
	const float DeltaTime,
	const ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	UpdateMovementAnimation(DeltaTime);
	UpdateFrame(DeltaTime);
}

void UMassVATActorComponent::SetVisualFacingDirection(const FVector& WorldDirection)
{
	if (!IsValid(TargetMesh) || WorldDirection.IsNearlyZero())
	{
		return;
	}
	AActor* Owner = GetOwner();
	if (!IsValid(Owner))
	{
		return;
	}
	if (!bHasInitialMeshRelativeRotation)
	{
		InitialMeshRelativeRotation = TargetMesh->GetRelativeRotation();
		bHasInitialMeshRelativeRotation = true;
	}
	const float DesiredWorldYaw = WorldDirection.Rotation().Yaw;
	const float OwnerWorldYaw = Owner->GetActorRotation().Yaw;
	const float RelativeYaw = DesiredWorldYaw - OwnerWorldYaw + InitialMeshRelativeRotation.Yaw;
	const FRotator DesiredRelativeRotation(InitialMeshRelativeRotation.Pitch, RelativeYaw, InitialMeshRelativeRotation.Roll);
	TargetMesh->SetRelativeRotation(FMath::RInterpTo(
		TargetMesh->GetRelativeRotation(), DesiredRelativeRotation,
		GetWorld() ? GetWorld()->GetDeltaSeconds() : 0.016f, 12.0f));
}

void UMassVATActorComponent::SetVisualOrientation(
	const FVector& WorldDirection, const FVector& WorldUp, const float DeltaTime)
{
	if (!IsValid(TargetMesh) || WorldDirection.IsNearlyZero() || WorldUp.IsNearlyZero()) return;
	AActor* Owner = GetOwner();
	if (!IsValid(Owner)) return;
	if (!bHasInitialMeshRelativeRotation)
	{
		InitialMeshRelativeRotation = TargetMesh->GetRelativeRotation();
		bHasInitialMeshRelativeRotation = true;
	}
	const FVector Forward = WorldDirection.GetSafeNormal();
	const FVector Up = (WorldUp - FVector::DotProduct(WorldUp, Forward) * Forward).GetSafeNormal();
	if (Up.IsNearlyZero()) return;
	const FQuat DesiredWorld = FRotationMatrix::MakeFromXZ(Forward, Up).ToQuat();
	const FQuat DesiredRelative = Owner->GetActorQuat().Inverse() * DesiredWorld * InitialMeshRelativeRotation.Quaternion();
	const FQuat SmoothedRelative = FMath::QInterpTo(TargetMesh->GetRelativeRotation().Quaternion(), DesiredRelative, FMath::Max(0.0f, DeltaTime), 10.0f);
	TargetMesh->SetRelativeRotation(SmoothedRelative);
}
void UMassVATActorComponent::UpdateMovementAnimation(const float DeltaTime)
{
	if (!bAutoSelectMovementAnimations || bIsOneShotPlayback || DeltaTime <= SMALL_NUMBER)
	{
		return;
	}

	AActor* Owner = GetOwner();
	if (!IsValid(Owner))
	{
		return;
	}

	const FVector CurrentLocation = Owner->GetActorLocation();
	if (!bHasPreviousOwnerLocation)
	{
		PreviousOwnerLocation = CurrentLocation;
		bHasPreviousOwnerLocation = true;
		return;
	}

	const float Speed = FVector::Dist(CurrentLocation, PreviousOwnerLocation) / DeltaTime;
	PreviousOwnerLocation = CurrentLocation;

	const FName DesiredAnimation = Speed > MovementSpeedThreshold ? WalkAnimationName : IdleAnimationName;
	if (!DesiredAnimation.IsNone() && DesiredAnimation != CurrentAnimationName)
	{
		if (!PlayAnimation(DesiredAnimation, true, PlayRate))
		{
			bAutoSelectMovementAnimations = false;
			UE_LOG(LogTemp, Warning, TEXT("Mass VAT: automatic locomotion switching disabled. Check IdleAnimationName and WalkAnimationName on %s."), *GetNameSafe(this));
		}
	}
}

void UMassVATActorComponent::UpdateFrame(const float DeltaTime)
{
	if (VATMaterials.IsEmpty() || !IsValid(VATDataAsset) ||
		CurrentAnimationIndex == INDEX_NONE || AnimationEndFrame < AnimationStartFrame ||
		bAnimationFinished)
	{
		return;
	}

	PlaybackTime += DeltaTime * FMath::Max(0.01f, PlayRate);
	const float FrameCount = static_cast<float>(AnimationEndFrame - AnimationStartFrame + 1);
	const float FrameOffset = PlaybackTime * FMath::Max(1.0f, VATDataAsset->SampleRate);

	if (bLoop)
	{
		const float LoopOffset = FMath::Fmod(FrameOffset, FrameCount);
		const float CurrentFrame = static_cast<float>(AnimationStartFrame) + LoopOffset;
		for (UMaterialInstanceDynamic* MID : VATMaterials)
		{
			if (IsValid(MID))
			{
				MID->SetScalarParameterValueByInfo(MassVAT::LayerParameter(MassVAT::Frame, MaterialLayerIndex), CurrentFrame);
			}
		}
		return;
	}

	if (FrameOffset >= FrameCount - 1.0f)
	{
		const int32 FinishedAnimation = CurrentAnimationIndex;
		bAnimationFinished = true;

		bIsOneShotPlayback = false;
		if (PreviousLoopingAnimationIndex != INDEX_NONE && PreviousLoopingAnimationIndex != FinishedAnimation)
		{
			const int32 ReturnIndex = PreviousLoopingAnimationIndex;
			const float ReturnRate = PreviousLoopingPlayRate;
			PreviousLoopingAnimationIndex = INDEX_NONE;
			PlayAnimationByIndex(ReturnIndex, true, ReturnRate);
			return;
		}
	}

	const float CurrentFrame = static_cast<float>(AnimationStartFrame) + FMath::Min(FrameOffset, FrameCount - 1.0f);
	for (UMaterialInstanceDynamic* MID : VATMaterials)
	{
		if (IsValid(MID))
		{
			MID->SetScalarParameterValueByInfo(MassVAT::LayerParameter(MassVAT::Frame, MaterialLayerIndex), CurrentFrame);
		}
	}
}
