// Copyright Daniel Raquel. All Rights Reserved.

#include "Animation/VCAppearanceComponent.h"

#include "Animation/AnimClassInterface.h"
#include "Animation/AnimInstance.h"
#include "Algo/Compare.h"
#include "Animation/VCCharacterAppearance.h"
#include "Animation/VCServerJoinLoads.h"
#include "ClothingSimulationInteractor.h"
#include "Components/LODSyncComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "UObject/UObjectIterator.h"
#include "VoxelCharacterPlugin.h"

namespace
{
	/** The skeletal mesh component's post-process LOD threshold: a private property, set as a Blueprint would. */
	const FIntProperty* PostProcessLODThreshold()
	{
		static const FIntProperty* Threshold = FindFProperty<FIntProperty>(USkeletalMeshComponent::StaticClass(), TEXT("PostProcessAnimBPLODThreshold"));
		return Threshold;
	}

	void OnPartsOnBodyLODChanged(IConsoleVariable*)
	{
		for (TObjectIterator<UVCAppearanceComponent> It; It; ++It)
		{
			if (!It->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) && It->GetWorld())
			{
				It->ApplyPartsLOD();
			}
		}
	}

	TAutoConsoleVariable<int32> CVarPartsOnBodyLOD(
		TEXT("vc.Appearance.PartsOnBodyLOD"),
		2,
		TEXT("A/B (G278, D195): how a worn body's parts (a MetaHuman's) take their LOD; as it ships, the parts actor's LOD sync forces every part to the LOD its face wants, which flips at each bow draw. ")
		TEXT("2: the leader-pose parts (trousers, shoes) out of the sync, on the body's LOD, and the sync (face, hoodie, grooms) forced to the body's LOD: no flip; the hair draws as strands to the body's first step (6 m). ")
		TEXT("1: the leader-pose parts only (the face's flip re-caches its rig, about 5 ms). 0: as the MetaHuman ships (a flip also rebuilds the body's animation, 12 ms more)."),
		FConsoleVariableDelegate::CreateStatic(&OnPartsOnBodyLODChanged));
}

UVCAppearanceComponent::UVCAppearanceComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
}

TSoftObjectPtr<UVCCharacterAppearance> UVCAppearanceComponent::PickAppearance(const TSoftObjectPtr<UVCCharacterAppearance>& Chosen,
	const TSoftObjectPtr<UVCCharacterAppearance>& ForGameMode, const TMap<EMeshingMode, TSoftObjectPtr<UVCCharacterAppearance>>& ByMeshing,
	const TSoftObjectPtr<UVCCharacterAppearance>& Default, bool bHasWorld, EMeshingMode Meshing)
{
	if (!Chosen.IsNull())
	{
		return Chosen;
	}
	if (!ForGameMode.IsNull())
	{
		return ForGameMode;
	}
	if (bHasWorld)
	{
		if (const TSoftObjectPtr<UVCCharacterAppearance>* ForMode = ByMeshing.Find(Meshing); ForMode && !ForMode->IsNull())
		{
			return *ForMode;
		}
	}
	return Default;
}

UClass* UVCAppearanceComponent::GetAppearanceAnimClass() const
{
	return Current && !Current->AnimClass.IsNull() ? Current->AnimClass.LoadSynchronous() : nullptr;
}

bool UVCAppearanceComponent::HasIKFootBones() const
{
	return !Current || Current->bHasIKFootBones;
}

int32 UVCAppearanceComponent::PartsClassRequests = 0;

bool UVCAppearanceComponent::ApplyAppearance(const UVCCharacterAppearance* Appearance)
{
	const ACharacter* Character = Cast<ACharacter>(GetOwner());
	USkeletalMeshComponent* Mesh = Character ? Character->GetMesh() : nullptr;
	if (!Mesh)
	{
		return false;
	}
	CaptureOriginal(*Mesh);
	RemoveParts();
	Current = Appearance;

	// A world that draws nothing (a dedicated server's) needs the body alone. Its join loads read it ahead from the parts
	// class (G321): then the class, a MetaHuman's face, grooms and outfit, is not loaded here at all.
	UWorld* World = GetWorld();
	USkeletalMesh* ServerBody = nullptr;
	if (Appearance && Appearance->BodyMesh.IsNull() && UVCServerJoinLoads::IsDrawlessWorld(World))
	{
		if (const UVCServerJoinLoads* JoinLoads = World->GetSubsystem<UVCServerJoinLoads>())
		{
			ServerBody = JoinLoads->FindServerBody(Appearance);
		}
	}

	// The parts actor, where the character is drawn: its body component lends the mesh and the materials
	USkeletalMeshComponent* PartsBody = nullptr;
	UClass* PartsClass = nullptr;
	if (Appearance && !ServerBody && !Appearance->PartsActorClass.IsNull())
	{
		++PartsClassRequests;
		PartsClass = Appearance->PartsActorClass.LoadSynchronous();
	}
	if (Appearance && !ServerBody && !Appearance->PartsActorClass.IsNull() && !PartsClass)
	{
		UE_LOG(LogVoxelCharacter, Warning, TEXT("%s: the appearance %s's parts actor %s does not load"),
			*GetNameSafe(Character), *Appearance->GetName(), *Appearance->PartsActorClass.ToString());
		return false;
	}
	const bool bDrawless = UVCServerJoinLoads::IsDrawlessWorld(World);
	if (PartsClass && World && !bDrawless)
	{
		FActorSpawnParameters Params;
		Params.Owner = GetOwner();
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Params.ObjectFlags |= RF_Transient;
		PartsActor = World->SpawnActor<AActor>(PartsClass, Mesh->GetComponentTransform(), Params);
		if (!PartsActor)
		{
			return false;
		}
		PartsActor->SetActorEnableCollision(false);
		PartsActor->AttachToComponent(Mesh, FAttachmentTransformRules::SnapToTargetNotIncludingScale);
		TArray<USkeletalMeshComponent*> Parts;
		PartsActor->GetComponents<USkeletalMeshComponent>(Parts);
		for (USkeletalMeshComponent* Part : Parts)
		{
			if (Part->GetFName() == Appearance->PartsBodyComponent)
			{
				PartsBody = Part;
			}
		}
	}

	// The body: the appearance's mesh, the parts actor's body (its class's default where none is spawned: a dedicated
	// server animates the same skeleton as its clients), or the class's own
	USkeletalMesh* Body = OriginalMesh;
	if (Appearance)
	{
		if (USkeletalMesh* Named = Appearance->BodyMesh.LoadSynchronous())
		{
			Body = Named;
		}
		else if (PartsBody && PartsBody->GetSkeletalMeshAsset())
		{
			Body = PartsBody->GetSkeletalMeshAsset();
		}
		else if (ServerBody)
		{
			Body = ServerBody;
		}
		else if (const USkeletalMeshComponent* Template = PartsClass ? Cast<USkeletalMeshComponent>(AActor::GetActorClassDefaultComponentByName(
			PartsClass, USkeletalMeshComponent::StaticClass(), Appearance->PartsBodyComponent)) : nullptr; Template && Template->GetSkeletalMeshAsset())
		{
			Body = Template->GetSkeletalMeshAsset();
		}
	}
	if (Mesh->GetSkeletalMeshAsset() != Body)
	{
		Mesh->SetSkeletalMesh(Body, /*bReinitPose=*/ true);
	}
	Mesh->EmptyOverrideMaterials();
	if (PartsBody)
	{
		for (int32 Slot = 0; Slot < PartsBody->GetNumMaterials(); ++Slot)
		{
			Mesh->SetMaterial(Slot, PartsBody->GetMaterial(Slot));
		}
	}
	else if (Body == OriginalMesh)
	{
		for (int32 Slot = 0; Slot < OriginalMaterials.Num(); ++Slot)
		{
			if (OriginalMaterials[Slot])
			{
				Mesh->SetMaterial(Slot, OriginalMaterials[Slot]);
			}
		}
	}

	// The other parts follow the animated mesh: by leader pose, or on their own AnimBP re-initialised on the new parent
	// (a leader pose its Blueprint gave it would hold the part to the hidden body)
	if (PartsActor)
	{
		TArray<USkeletalMeshComponent*> Parts;
		PartsActor->GetComponents<USkeletalMeshComponent>(Parts);
		for (USkeletalMeshComponent* Part : Parts)
		{
			if (Part == PartsBody)
			{
				Part->SetVisibility(false);
				Part->SetComponentTickEnabled(false);
				continue;
			}
			Part->AttachToComponent(Mesh, FAttachmentTransformRules::SnapToTargetNotIncludingScale);
			if (Appearance->PartsWithOwnAnimation.Contains(Part->GetFName()))
			{
				Part->SetLeaderPoseComponent(nullptr);
				Part->InitAnim(true);
			}
			else
			{
				Part->SetLeaderPoseComponent(Mesh);
				LeaderPoseParts.Add(Part->GetFName());
			}
		}
		SetPartsOwnerNoSee(Mesh->bOwnerNoSee, Mesh->bCastHiddenShadow);
		if (ULODSyncComponent* Sync = PartsActor->FindComponentByClass<ULODSyncComponent>())
		{
			PartsLODSync = Sync;
			OriginalPartsSync = Sync->ComponentsToSync;
			OriginalPartsSyncForcedLOD = Sync->ForcedLOD;
			ApplyPartsLOD();
		}
	}
	ApplyBodyPostProcess();
	RefreshSimulations();
	UE_LOG(LogVoxelCharacter, Log, TEXT("%s wears %s: body %s%s"), *GetNameSafe(Character), Appearance ? *Appearance->GetName() : TEXT("its own body"),
		*GetNameSafe(Mesh->GetSkeletalMeshAsset()), PartsActor ? *FString::Printf(TEXT(", parts from %s"), *PartsActor->GetClass()->GetName()) : TEXT(""));
	// A client starts its loads ahead after its first dressing (G330)
	if (UVCServerJoinLoads* Loads = World ? World->GetSubsystem<UVCServerJoinLoads>() : nullptr)
	{
		Loads->NotifyDressed();
	}
	return true;
}

void UVCAppearanceComponent::SetPartsOwnerNoSee(bool bOwnerNoSee, bool bCastHiddenShadow)
{
	if (!PartsActor)
	{
		return;
	}
	TArray<UPrimitiveComponent*> Primitives;
	PartsActor->GetComponents<UPrimitiveComponent>(Primitives);
	for (UPrimitiveComponent* Primitive : Primitives)
	{
		Primitive->SetOwnerNoSee(bOwnerNoSee);
		Primitive->bCastHiddenShadow = bCastHiddenShadow;
	}
}

void UVCAppearanceComponent::RefreshSimulations()
{
	Simulations.Reset();
	ClothMeshes.Reset();
	// The engine's rigid-body node exports no StaticStruct: found by name, its two gravity members by reflection
	static const UScriptStruct* RigidBody = FindObject<UScriptStruct>(nullptr, TEXT("/Script/AnimGraphRuntime.AnimNode_RigidBody"));
	const ACharacter* Character = Cast<ACharacter>(GetOwner());
	TArray<USkeletalMeshComponent*> Meshes;
	if (Character && Character->GetMesh())
	{
		Meshes.Add(Character->GetMesh());
	}
	if (PartsActor)
	{
		TArray<USkeletalMeshComponent*> Parts;
		PartsActor->GetComponents<USkeletalMeshComponent>(Parts);
		Meshes.Append(Parts);
	}
	for (USkeletalMeshComponent* Mesh : Meshes)
	{
		if (Mesh->GetSkeletalMeshAsset() && !Mesh->GetSkeletalMeshAsset()->GetMeshClothingAssets().IsEmpty())
		{
			ClothMeshes.Add(Mesh);
		}
		for (UAnimInstance* Instance : { Mesh->GetAnimInstance(), Mesh->GetPostProcessInstance() })
		{
			const IAnimClassInterface* AnimClass = Instance && RigidBody ? IAnimClassInterface::GetFromClass(Instance->GetClass()) : nullptr;
			if (!AnimClass)
			{
				continue;
			}
			for (const FStructProperty* Property : AnimClass->GetAnimNodeProperties())
			{
				if (Property->Struct->IsChildOf(RigidBody))
				{
					Simulations.Add({ Instance, Property->ContainerPtrToValuePtr<void>(Instance) });
				}
			}
		}
	}
	SetComponentTickEnabled(!Simulations.IsEmpty() || !ClothMeshes.IsEmpty() || bPartsSyncOnBody);
	UpdateSimulationGravity();
}

void UVCAppearanceComponent::UpdateSimulationGravity()
{
	static const UScriptStruct* RigidBody = FindObject<UScriptStruct>(nullptr, TEXT("/Script/AnimGraphRuntime.AnimNode_RigidBody"));
	static const FBoolProperty* Override = RigidBody ? CastField<FBoolProperty>(RigidBody->FindPropertyByName(TEXT("bOverrideWorldGravity"))) : nullptr;
	static const FStructProperty* Gravity = RigidBody ? CastField<FStructProperty>(RigidBody->FindPropertyByName(TEXT("OverrideWorldGravity"))) : nullptr;
	const ACharacter* Character = Cast<ACharacter>(GetOwner());
	const UCharacterMovementComponent* Movement = Character ? Character->GetCharacterMovement() : nullptr;
	if (!Movement)
	{
		return;
	}
	const FVector WorldGravity = Movement->GetGravityDirection() * FMath::Abs(Movement->GetGravityZ());
	for (const FSimulation& Simulation : Simulations)
	{
		if (Override && Gravity && Simulation.Instance.IsValid())
		{
			Override->SetPropertyValue_InContainer(Simulation.Node, true);
			*Gravity->ContainerPtrToValuePtr<FVector>(Simulation.Node) = WorldGravity;
		}
	}
	for (const TWeakObjectPtr<USkeletalMeshComponent>& Mesh : ClothMeshes)
	{
		if (UClothingSimulationInteractor* Cloth = Mesh.IsValid() ? Mesh->GetClothingSimulationInteractor() : nullptr)
		{
			Cloth->EnableGravityOverride(WorldGravity);
		}
	}
}

void UVCAppearanceComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	UpdateSimulationGravity();
	UpdatePartsSyncOnBody();
}

void UVCAppearanceComponent::SetBodyHiddenFromView(bool bHidden)
{
	if (bBodyHiddenFromView != bHidden)
	{
		bBodyHiddenFromView = bHidden;
		ApplyBodyPostProcess();
	}
}

void UVCAppearanceComponent::CaptureOriginal(const USkeletalMeshComponent& Mesh)
{
	if (bCapturedOriginal)
	{
		return;
	}
	OriginalMesh = Mesh.GetSkeletalMeshAsset();
	OriginalMaterials = Mesh.OverrideMaterials;
	if (const FIntProperty* Threshold = PostProcessLODThreshold())
	{
		OriginalPostProcessLOD = Threshold->GetPropertyValue_InContainer(&Mesh);
	}
	bOriginalPostProcessDisabled = Mesh.GetDisablePostProcessBlueprint();
	bCapturedOriginal = true;
}

void UVCAppearanceComponent::ApplyBodyPostProcess()
{
	const ACharacter* Character = Cast<ACharacter>(GetOwner());
	USkeletalMeshComponent* Mesh = Character ? Character->GetMesh() : nullptr;
	if (!Mesh)
	{
		return;
	}
	CaptureOriginal(*Mesh);
	if (const FIntProperty* Threshold = PostProcessLODThreshold())
	{
		Threshold->SetPropertyValue_InContainer(Mesh, Current ? Current->BodyPostProcessMaxLOD : OriginalPostProcessLOD);
	}
	const bool bOff = Current ? !Current->bBodyPostProcess : bOriginalPostProcessDisabled;
	if (Mesh->GetDisablePostProcessBlueprint() != (bOff || bBodyHiddenFromView))
	{
		Mesh->SetDisablePostProcessBlueprint(bOff || bBodyHiddenFromView);
	}
}

int32 UVCAppearanceComponent::SetPartsOnBodyLOD(ULODSyncComponent& Sync, const TArray<FComponentSync>& Original, const TArray<FName>& OnBody)
{
	TArray<FComponentSync> Wanted = Original;
	Wanted.RemoveAll([&OnBody](const FComponentSync& Entry) { return OnBody.Contains(Entry.Name); });
	const bool bSame = Wanted.Num() == Sync.ComponentsToSync.Num() && Algo::Compare(Wanted, Sync.ComponentsToSync,
		[](const FComponentSync& A, const FComponentSync& B) { return A.Name == B.Name && A.SyncOption == B.SyncOption; });
	if (!bSame)
	{
		Sync.ComponentsToSync = MoveTemp(Wanted);
		// The sync sets the LODs of what it lists again at once; a part it no longer lists keeps the last LOD forced on it
		Sync.RefreshSyncComponents();
	}
	if (!OnBody.IsEmpty() && Sync.GetOwner())
	{
		TArray<USkinnedMeshComponent*> Parts;
		Sync.GetOwner()->GetComponents<USkinnedMeshComponent>(Parts);
		for (USkinnedMeshComponent* Part : Parts)
		{
			if (OnBody.Contains(Part->GetFName()) && Part->GetForcedLOD() != 0)
			{
				Part->SetForcedLOD(0);
			}
		}
	}
	return Sync.ComponentsToSync.Num();
}

int32 UVCAppearanceComponent::PickBodySyncLOD(int32 BodyLOD, int32 NumLODs)
{
	if (BodyLOD < 0)
	{
		return INDEX_NONE;
	}
	// A forced LOD past the sync's count is ignored by it: the sync would fall back to what its face wants
	return NumLODs > 0 ? FMath::Min(BodyLOD, NumLODs - 1) : BodyLOD;
}

void UVCAppearanceComponent::ApplyPartsLOD()
{
	ULODSyncComponent* Sync = PartsLODSync.Get();
	if (!Sync)
	{
		return;
	}
	const int32 Mode = CVarPartsOnBodyLOD.GetValueOnGameThread();
	SetPartsOnBodyLOD(*Sync, OriginalPartsSync, Mode >= 1 ? LeaderPoseParts : TArray<FName>());

	// D195: the parts left in the sync (face, hoodie, grooms) step with the body, so the sync's own LOD mapping keeps
	// the grooms on the face's LOD; the face no longer flips between the aim camera and the third-person camera
	bPartsSyncOnBody = Mode >= 2;
	if (!bPartsSyncOnBody)
	{
		Sync->ForcedLOD = OriginalPartsSyncForcedLOD;
	}
	UpdatePartsSyncOnBody();
	SetComponentTickEnabled(!Simulations.IsEmpty() || !ClothMeshes.IsEmpty() || bPartsSyncOnBody);
}

void UVCAppearanceComponent::UpdatePartsSyncOnBody()
{
	ULODSyncComponent* Sync = PartsLODSync.Get();
	const ACharacter* Character = Cast<ACharacter>(GetOwner());
	const USkeletalMeshComponent* Body = Character ? Character->GetMesh() : nullptr;
	if (!bPartsSyncOnBody || !Sync || !Body)
	{
		return;
	}
#if !UE_BUILD_SHIPPING
	// vc.Appearance.PartsForcedLOD (dev) forces every sync itself
	static const IConsoleVariable* DevForced = IConsoleManager::Get().FindConsoleVariable(TEXT("vc.Appearance.PartsForcedLOD"));
	if (DevForced && DevForced->GetInt() >= 0)
	{
		return;
	}
#endif
	const int32 Wanted = PickBodySyncLOD(Body->GetPredictedLODLevel(), Sync->NumLODs);
	Sync->ForcedLOD = Wanted >= 0 ? Wanted : OriginalPartsSyncForcedLOD;
}

void UVCAppearanceComponent::RemoveParts()
{
	PartsLODSync.Reset();
	OriginalPartsSync.Reset();
	OriginalPartsSyncForcedLOD = INDEX_NONE;
	LeaderPoseParts.Reset();
	bPartsSyncOnBody = false;
	if (PartsActor)
	{
		PartsActor->Destroy();
		PartsActor = nullptr;
	}
}

void UVCAppearanceComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	RemoveParts();
	Super::EndPlay(EndPlayReason);
}
