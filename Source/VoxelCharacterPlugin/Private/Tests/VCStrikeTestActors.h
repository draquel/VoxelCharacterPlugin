// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Components/ActorComponent.h"
#include "Interfaces/CGFDamageableInterface.h"
#include "VCStrikeTestActors.generated.h"

/**
 * Test-only damageable actor for the VoxelCharacter.Strike tests: it implements ICGFDamageableInterface and overrides
 * nothing, so a strike meets the interface's defaults. Lives outside the WITH_AUTOMATION_TESTS guard because UHT
 * cannot skip a conditional UCLASS.
 */
UCLASS(NotBlueprintable, NotPlaceable)
class AVCStrikeTestDamageableActor : public AActor, public ICGFDamageableInterface
{
	GENERATED_BODY()
};

/**
 * Test-only damageable component for the VoxelCharacter.Strike tests: it implements ICGFDamageableInterface and
 * overrides nothing, so a strike on its owner is found on the component and meets the interface's defaults.
 */
UCLASS(NotBlueprintable)
class UVCStrikeTestDamageableComponent : public UActorComponent, public ICGFDamageableInterface
{
	GENERATED_BODY()
};
