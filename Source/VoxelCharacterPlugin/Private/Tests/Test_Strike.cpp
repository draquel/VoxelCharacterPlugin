// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Testing/VCTestWorld.h"

#if WITH_AUTOMATION_TESTS

#include "Tests/VCStrikeTestActors.h"
#include "Combat/VCCombatComponent.h"
#include "Combat/VCCombatStatics.h"
#include "Core/VCNPCCharacterBase.h"
#include "Utilities/CGFCombatStatics.h"
#include "Tags/CGFGameplayTags.h"
#include "AbilitySystemComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include <limits>

#if WITH_EQUIPMENT_PLUGIN && WITH_INVENTORY_PLUGIN
#include "Components/EquipmentManagerComponent.h"
#include "Data/Fragments/ItemFragment_Equipment.h"
#include "Data/Fragments/ItemFragment_Shield.h"
#include "Data/ItemDefinition.h"
#include "Subsystems/ItemDatabaseSubsystem.h"
#include "Testing/CGFTestGameInstance.h"
#include "Types/CGFEquipmentTypes.h"
#include "EngineUtils.h"
#endif

// ---------------------------------------------------------------------------
// Harness: a standalone Game world (authority) with begun play, torn down per test.
// ---------------------------------------------------------------------------
namespace VCStrikeTestHelpers
{
	/** A game world that has begun play (VCTesting::FPlayWorld), destroyed as it is. */
	struct FWorldHarness : VCTesting::FPlayWorld
	{
		FWorldHarness() : VCTesting::FPlayWorld(TEXT("VCStrikeTestWorld"), /*bDestroyActorsFirst=*/false) {}
	};

	/** A strike with something in every part: a hurt, a push and a knock-down. */
	FCGFStrike FullStrike()
	{
		FCGFStrike Strike;
		Strike.Damage.BaseDamage = 40.f;
		Strike.PushVelocity = FVector(800.f, 0.f, 300.f);
		Strike.bKnockDown = true;
		Strike.DownSeconds = 2.5f;
		return Strike;
	}

	/** Test that a strike's result is the given damage result with nothing pushed and nothing put down. */
	void TestRefused(FAutomationTestBase& Test, const TCHAR* What, const FCGFStrikeResult& Result, ECGFDamageResult Expected)
	{
		Test.TestEqual(FString::Printf(TEXT("%s: damage result"), What),
			StaticEnum<ECGFDamageResult>()->GetNameStringByValue(static_cast<int64>(Result.Damage)),
			StaticEnum<ECGFDamageResult>()->GetNameStringByValue(static_cast<int64>(Expected)));
		Test.TestFalse(FString::Printf(TEXT("%s: not pushed"), What), Result.bPushed);
		Test.TestFalse(FString::Printf(TEXT("%s: not knocked down"), What), Result.bKnockedDown);
	}

	/** The name of a damage result, for messages and comparisons. */
	FString ResultName(ECGFDamageResult Result)
	{
		return StaticEnum<ECGFDamageResult>()->GetNameStringByValue(static_cast<int64>(Result));
	}

	/** Spawn an NPC combatant of the given class with the given stats, AI off; BeginPlay has run on return. */
	template <typename TNPC = AVCNPCCharacterBase>
	TNPC* SpawnCombatant(UWorld* World, FGameplayTag Faction, float MaxHealth, float AttackPower, float Defense,
		const FVector& Location = FVector::ZeroVector)
	{
		const FTransform Transform(Location);
		TNPC* NPC = World->SpawnActorDeferred<TNPC>(TNPC::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!NPC)
		{
			return nullptr;
		}
		NPC->StartingMaxHealth = MaxHealth;
		NPC->StartingAttackPower = AttackPower;
		NPC->StartingDefense = Defense;
		NPC->DestroyAfterDeathDelay = 0.f;
		NPC->bAIEnabled = false;
		NPC->CombatComponent->FactionTag = Faction;
		NPC->FinishSpawning(Transform);
		return NPC;
	}

	/** A strike by Instigator with the given base damage and push, attack power left out as a vehicle's is; no knock-down. */
	FCGFStrike MakeStrike(AActor* Instigator, float BaseDamage, const FVector& Push, bool bIgnoreFaction = false)
	{
		FCGFStrike Strike;
		Strike.Damage = UVCCombatStatics::MakeDamageContext(Instigator, Instigator, BaseDamage, FGameplayTag(), bIgnoreFaction);
		Strike.Damage.ContextTags.AddTag(CGFGameplayTags::Damage_Trait_NoAttackPower);
		Strike.PushVelocity = Push;
		return Strike;
	}

	/** One movement tick of a character with no controller (a pending launch is taken in it). */
	void TickMovement(ACharacter* Character, float DeltaSeconds = 1.f / 60.f)
	{
		UCharacterMovementComponent* Move = Character->GetCharacterMovement();
		Move->bRunPhysicsWithNoController = true;
		Move->TickComponent(DeltaSeconds, LEVELTICK_All, nullptr);
	}

	/** Test that a character has no velocity and no launch waiting. */
	void TestNotMoved(FAutomationTestBase& Test, const TCHAR* What, const ACharacter* Character)
	{
		const UCharacterMovementComponent* Move = Character->GetCharacterMovement();
		Test.TestTrue(FString::Printf(TEXT("%s: velocity unchanged (%s)"), What, *Move->Velocity.ToCompactString()), Move->Velocity.IsNearlyZero());
		Test.TestTrue(FString::Printf(TEXT("%s: no launch pending (%s)"), What, *Move->PendingLaunchVelocity.ToCompactString()),
			Move->PendingLaunchVelocity.IsNearlyZero());
	}

	/** The push the strike tests use, cm/s. */
	const FVector StrikePush(600.0, 600.0, 300.0);
}

#define VC_STRIKE_FLAGS (EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_NoTarget, "VoxelCharacter.Strike.NoTarget", VC_STRIKE_FLAGS)
bool FVCStrike_NoTarget::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers; // in the body, not at file scope: a unity blob shares it with the next file
	FWorldHarness H;
	if (!TestNotNull(TEXT("World"), H.World))
	{
		return false;
	}

	TestRefused(*this, TEXT("Null target"), UCGFCombatStatics::StrikeActor(nullptr, FullStrike()), ECGFDamageResult::Rejected_NoTarget);

	AActor* Plain = H.World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity);
	if (!TestNotNull(TEXT("Plain actor"), Plain))
	{
		return false;
	}
	TestRefused(*this, TEXT("Plain actor"), UCGFCombatStatics::StrikeActor(Plain, FullStrike()), ECGFDamageResult::Rejected_NoTarget);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_DefaultRefuses, "VoxelCharacter.Strike.DefaultRefuses", VC_STRIKE_FLAGS)
bool FVCStrike_DefaultRefuses::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers;
	FWorldHarness H;
	if (!TestNotNull(TEXT("World"), H.World))
	{
		return false;
	}

	// The actor itself is the damageable and keeps the interface's default.
	AVCStrikeTestDamageableActor* Damageable = H.World->SpawnActor<AVCStrikeTestDamageableActor>(
		AVCStrikeTestDamageableActor::StaticClass(), FTransform::Identity);
	if (!TestNotNull(TEXT("Damageable actor"), Damageable))
	{
		return false;
	}
	TestRefused(*this, TEXT("Damageable actor"), UCGFCombatStatics::StrikeActor(Damageable, FullStrike()), ECGFDamageResult::Rejected_ByTarget);

	// The damageable is one of the actor's components: the static finds it as FindDamageable does.
	AActor* Owner = H.World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity);
	if (!TestNotNull(TEXT("Owner"), Owner))
	{
		return false;
	}
	UVCStrikeTestDamageableComponent* Component = NewObject<UVCStrikeTestDamageableComponent>(Owner);
	Component->RegisterComponent();
	TestTrue(TEXT("FindDamageable finds the component"), UCGFCombatStatics::FindDamageable(Owner).GetObject() == Component);
	TestRefused(*this, TEXT("Damageable component"), UCGFCombatStatics::StrikeActor(Owner, FullStrike()), ECGFDamageResult::Rejected_ByTarget);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_TagsExist, "VoxelCharacter.Strike.TagsExist", VC_STRIKE_FLAGS)
bool FVCStrike_TagsExist::RunTest(const FString& Parameters)
{
	struct FNamedTag
	{
		const TCHAR* Name;
		FGameplayTag Native;
	};
	const FNamedTag Tags[] = {
		{ TEXT("State.KnockedDown"), CGFGameplayTags::State_KnockedDown },
		{ TEXT("Event.Combat.KnockedDown"), CGFGameplayTags::Event_Combat_KnockedDown },
		{ TEXT("Damage.Source.Vehicle"), CGFGameplayTags::Damage_Source_Vehicle },
		{ TEXT("Damage.Trait.NoAttackPower"), CGFGameplayTags::Damage_Trait_NoAttackPower },
	};
	for (const FNamedTag& Entry : Tags)
	{
		const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(FName(Entry.Name), /*ErrorIfNotFound=*/false);
		TestTrue(FString::Printf(TEXT("%s is a registered tag"), Entry.Name), Tag.IsValid());
		TestTrue(FString::Printf(TEXT("%s is the native tag"), Entry.Name), Tag == Entry.Native);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_Refusals, "VoxelCharacter.Strike.Refusals", VC_STRIKE_FLAGS)
bool FVCStrike_Refusals::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers;
	FWorldHarness H;
	AVCNPCCharacterBase* Attacker = SpawnCombatant(H.World, CGFGameplayTags::Faction_Player, 100.f, 0.f, 0.f, FVector(-2000, 0, 0));
	AVCNPCCharacterBase* Remote = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(0, 0, 0));
	AVCNPCCharacterBase* Dead = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(1000, 0, 0));
	AVCNPCCharacterBase* Invulnerable = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(2000, 0, 0));
	AVCStrikeTestImmuneNPC* Immune = SpawnCombatant<AVCStrikeTestImmuneNPC>(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(3000, 0, 0));
	if (!Attacker || !Remote || !Dead || !Invulnerable || !Immune) { AddError(TEXT("Spawn failed")); return false; }
	TestTrue(TEXT("The immune NPC has the immune component"), Immune->CombatComponent->IsA<UVCStrikeTestImmuneCombatComponent>());

	struct FCase
	{
		const TCHAR* Name;
		AVCNPCCharacterBase* Target;
		ECGFDamageResult Expected;
	};
	Dead->CombatComponent->Kill(FCGFDamageContext());
	Invulnerable->GetAbilitySystemComponent()->AddLooseGameplayTag(CGFGameplayTags::State_Invulnerable);
	const FCase Cases[] = {
		{ TEXT("No authority"), Remote, ECGFDamageResult::Rejected_NotAuthority },
		{ TEXT("Dead"), Dead, ECGFDamageResult::Rejected_Dead },
		{ TEXT("Invulnerable by the tag"), Invulnerable, ECGFDamageResult::Rejected_Invulnerable },
		{ TEXT("Immune by the interface"), Immune, ECGFDamageResult::Rejected_ByTarget },
	};
	for (const FCase& Case : Cases)
	{
		const float HealthBefore = Case.Target->CombatComponent->GetHealth();
		if (Case.Target == Remote)
		{
			Remote->SetRole(ROLE_SimulatedProxy);
		}
		const FCGFStrikeResult Result = UCGFCombatStatics::StrikeActor(Case.Target, MakeStrike(Attacker, 51.f, StrikePush));
		if (Case.Target == Remote)
		{
			Remote->SetRole(ROLE_Authority);
		}
		TestRefused(*this, Case.Name, Result, Case.Expected);
		TestEqual(FString::Printf(TEXT("%s: health unchanged"), Case.Name), Case.Target->CombatComponent->GetHealth(), HealthBefore);
		TestNotMoved(*this, Case.Name, Case.Target);
		TestTrue(FString::Printf(TEXT("%s: no death push"), Case.Name), Case.Target->CombatComponent->GetDeathPush().IsZero());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_HurtAndPush, "VoxelCharacter.Strike.HurtAndPush", VC_STRIKE_FLAGS)
bool FVCStrike_HurtAndPush::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers;
	FWorldHarness H;
	// The attacker's attack power (20) is left out by the strike's tag: the fall is 51 less the defence (3).
	AVCNPCCharacterBase* Attacker = SpawnCombatant(H.World, CGFGameplayTags::Faction_Player, 100.f, 20.f, 0.f, FVector(-2000, 0, 0));
	AVCNPCCharacterBase* Target = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 3.f);
	if (!Attacker || !Target) { AddError(TEXT("Spawn failed")); return false; }

	const FCGFStrikeResult Result = UCGFCombatStatics::StrikeActor(Target, MakeStrike(Attacker, 51.f, StrikePush));
	TestEqual(TEXT("Damage applied"), ResultName(Result.Damage), ResultName(ECGFDamageResult::Applied));
	TestEqual(TEXT("100 - (51 - 3)"), Target->CombatComponent->GetHealth(), 52.f);
	TestTrue(TEXT("Pushed"), Result.bPushed);
	TestFalse(TEXT("Not knocked down (Task 7)"), Result.bKnockedDown);
	TestFalse(TEXT("Alive"), Target->IsDead());

	TestTrue(TEXT("The launch is the push, both parts overridden"), Target->GetCharacterMovement()->PendingLaunchVelocity.Equals(StrikePush, 1.0e-3));

	// The movement tick takes the launch, then falls for 1/60 s under the character's own air braking (the movement
	// component's BrakingFriction 1 times BrakingFrictionFactor 3: 5% of the horizontal speed a tick) and gravity.
	const UCharacterMovementComponent* Move = Target->GetCharacterMovement();
	const double Braked = 1.0 - Move->BrakingFriction * Move->BrakingFrictionFactor / 60.0;
	TickMovement(Target);
	const FVector Velocity = Move->Velocity;
	TestEqual(TEXT("After the tick: X is the push's, less a tick of air braking"), Velocity.X, StrikePush.X * Braked, 1.0);
	TestEqual(TEXT("After the tick: Y is the push's, less a tick of air braking"), Velocity.Y, StrikePush.Y * Braked, 1.0);
	TestEqual(TEXT("After the tick: Z is the push's, less a tick of gravity"), Velocity.Z, StrikePush.Z, 40.0);
	TestEqual(TEXT("Falling after the launch"), static_cast<int32>(Move->MovementMode.GetValue()), static_cast<int32>(MOVE_Falling));
	TestTrue(TEXT("A living target keeps no death push"), Target->CombatComponent->GetDeathPush().IsZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_FriendlyStillPushed, "VoxelCharacter.Strike.FriendlyStillPushed", VC_STRIKE_FLAGS)
bool FVCStrike_FriendlyStillPushed::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers;
	FWorldHarness H;
	AVCNPCCharacterBase* Attacker = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(-2000, 0, 0));
	AVCNPCCharacterBase* Target = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f);
	if (!Attacker || !Target) { AddError(TEXT("Spawn failed")); return false; }

	const FCGFStrikeResult Result = UCGFCombatStatics::StrikeActor(Target, MakeStrike(Attacker, 51.f, StrikePush, /*bIgnoreFaction=*/false));
	TestEqual(TEXT("Refused as friendly"), ResultName(Result.Damage), ResultName(ECGFDamageResult::Rejected_Friendly));
	TestEqual(TEXT("Health unchanged"), Target->CombatComponent->GetHealth(), 100.f);
	TestTrue(TEXT("Still pushed"), Result.bPushed);
	TestTrue(TEXT("The launch is the push"), Target->GetCharacterMovement()->PendingLaunchVelocity.Equals(StrikePush, 1.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_NoDamageOnlyPushes, "VoxelCharacter.Strike.NoDamageOnlyPushes", VC_STRIKE_FLAGS)
bool FVCStrike_NoDamageOnlyPushes::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers;
	FWorldHarness H;
	AVCNPCCharacterBase* Attacker = SpawnCombatant(H.World, CGFGameplayTags::Faction_Player, 100.f, 0.f, 0.f, FVector(-2000, 0, 0));
	AVCNPCCharacterBase* Target = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f);
	if (!Attacker || !Target) { AddError(TEXT("Spawn failed")); return false; }

	int32 DamagedEvents = 0;
	Target->GetAbilitySystemComponent()->GenericGameplayEventCallbacks.FindOrAdd(CGFGameplayTags::Event_Combat_Damaged)
		.AddLambda([&DamagedEvents](const FGameplayEventData*) { ++DamagedEvents; });
	UVCStrikeTestDamageListener* Listener = NewObject<UVCStrikeTestDamageListener>();
	Target->CombatComponent->OnDamaged.AddDynamic(Listener, &UVCStrikeTestDamageListener::HandleDamaged);

	const FCGFStrikeResult Result = UCGFCombatStatics::StrikeActor(Target, MakeStrike(Attacker, 0.f, StrikePush));
	TestEqual(TEXT("Applied"), ResultName(Result.Damage), ResultName(ECGFDamageResult::Applied));
	TestTrue(TEXT("Pushed"), Result.bPushed);
	TestEqual(TEXT("Health unchanged"), Target->CombatComponent->GetHealth(), 100.f);
	TestEqual(TEXT("No Event.Combat.Damaged"), DamagedEvents, 0);
	TestEqual(TEXT("OnDamaged not broadcast"), Listener->DamagedCount, 0);

	// The control: a strike with damage in it raises both, once.
	UCGFCombatStatics::StrikeActor(Target, MakeStrike(Attacker, 10.f, StrikePush));
	TestEqual(TEXT("Control: one Event.Combat.Damaged"), DamagedEvents, 1);
	TestEqual(TEXT("Control: OnDamaged once"), Listener->DamagedCount, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_Kills, "VoxelCharacter.Strike.Kills", VC_STRIKE_FLAGS)
bool FVCStrike_Kills::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers;
	FWorldHarness H;
	AVCNPCCharacterBase* Attacker = SpawnCombatant(H.World, CGFGameplayTags::Faction_Player, 100.f, 0.f, 0.f, FVector(-2000, 0, 0));
	AVCNPCCharacterBase* Target = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f);
	if (!Attacker || !Target) { AddError(TEXT("Spawn failed")); return false; }
	UVCCombatComponent* Combat = Target->CombatComponent;

	FCGFStrike Strike = MakeStrike(Attacker, 1000.f, StrikePush);
	Strike.bKnockDown = true;
	Strike.DownSeconds = 2.5f;
	const FCGFStrikeResult Result = UCGFCombatStatics::StrikeActor(Target, Strike);
	TestEqual(TEXT("Applied"), ResultName(Result.Damage), ResultName(ECGFDamageResult::Applied));
	TestTrue(TEXT("Dead"), Target->IsDead());
	TestFalse(TEXT("Not pushed: the body takes the push"), Result.bPushed);
	TestFalse(TEXT("Not knocked down"), Result.bKnockedDown);
	TestTrue(*FString::Printf(TEXT("The death push is the push (%s)"), *Combat->GetDeathPush().ToCompactString()),
		Combat->GetDeathPush().Equals(StrikePush, 0.1));

	TestTrue(TEXT("Revive"), Combat->Revive(1.f));
	TestTrue(TEXT("A revive clears the death push"), Combat->GetDeathPush().IsZero());

	UCGFCombatStatics::StrikeActor(Target, Strike);
	TestTrue(TEXT("Killed again"), Target->IsDead());
	TestFalse(TEXT("The second death has its push"), Combat->GetDeathPush().IsZero());
	Combat->InitializeWithAbilitySystem(Target->GetAbilitySystemComponent());
	TestTrue(TEXT("A new ability system clears the death push"), Combat->GetDeathPush().IsZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_PlainDeathNoPush, "VoxelCharacter.Strike.PlainDeathNoPush", VC_STRIKE_FLAGS)
bool FVCStrike_PlainDeathNoPush::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers;
	FWorldHarness H;
	AVCNPCCharacterBase* Attacker = SpawnCombatant(H.World, CGFGameplayTags::Faction_Player, 100.f, 0.f, 0.f, FVector(-2000, 0, 0));
	AVCNPCCharacterBase* Target = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f);
	if (!Attacker || !Target) { AddError(TEXT("Spawn failed")); return false; }

	// A strike that does not kill leaves nothing behind for a later death.
	TestTrue(TEXT("A strike that does not kill pushes"), UCGFCombatStatics::StrikeActor(Target, MakeStrike(Attacker, 10.f, StrikePush)).bPushed);
	TestEqual(TEXT("A plain lethal hit"), ResultName(UVCCombatStatics::ApplyDamageToActor(Target,
		UVCCombatStatics::MakeDamageContext(Attacker, Attacker, 1000.f, FGameplayTag(), false))), ResultName(ECGFDamageResult::Applied));
	TestTrue(TEXT("Dead"), Target->IsDead());
	TestTrue(TEXT("A plain death has no push"), Target->CombatComponent->GetDeathPush().IsZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_Edges, "VoxelCharacter.Strike.Edges", VC_STRIKE_FLAGS)
bool FVCStrike_Edges::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers;
	FWorldHarness H;
	AVCNPCCharacterBase* Attacker = SpawnCombatant(H.World, CGFGameplayTags::Faction_Player, 100.f, 0.f, 0.f, FVector(-2000, 0, 0));
	AVCNPCCharacterBase* NotANumber = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(0, 0, 0));
	AVCNPCCharacterBase* Enormous = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(1000, 0, 0));
	AVCNPCCharacterBase* Still = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(2000, 0, 0));
	if (!Attacker || !NotANumber || !Enormous || !Still) { AddError(TEXT("Spawn failed")); return false; }

	// A push with a component that is not a number is no push; the hurt still lands.
	FVector NaNPush = StrikePush;
	NaNPush.X = std::numeric_limits<double>::quiet_NaN();
	const FCGFStrikeResult NaNResult = UCGFCombatStatics::StrikeActor(NotANumber, MakeStrike(Attacker, 10.f, NaNPush));
	TestEqual(TEXT("Not a number: the hurt applies"), ResultName(NaNResult.Damage), ResultName(ECGFDamageResult::Applied));
	TestFalse(TEXT("Not a number: not pushed"), NaNResult.bPushed);
	TestNotMoved(*this, TEXT("Not a number"), NotANumber);
	TickMovement(NotANumber);
	TestFalse(TEXT("Not a number: the velocity stays a number"), NotANumber->GetCharacterMovement()->Velocity.ContainsNaN());

	// An enormous push is cut to the most a strike launches.
	const FCGFStrikeResult BigResult = UCGFCombatStatics::StrikeActor(Enormous, MakeStrike(Attacker, 10.f, FVector(1.0e9, 0.0, 1.0e9)));
	TestTrue(TEXT("Enormous: pushed"), BigResult.bPushed);
	const FVector Launch = Enormous->GetCharacterMovement()->PendingLaunchVelocity;
	TestTrue(*FString::Printf(TEXT("Enormous: the launch is at most 3000 cm/s (%.1f)"), Launch.Size()), Launch.Size() <= 3000.0 + 0.01);
	TestTrue(TEXT("Enormous: the launch keeps its direction"), Launch.GetSafeNormal().Equals(FVector(1.0, 0.0, 1.0).GetSafeNormal(), 1.0e-4));
	TickMovement(Enormous);
	const double SpeedAfter = Enormous->GetCharacterMovement()->Velocity.Size();
	TestTrue(*FString::Printf(TEXT("Enormous: the speed after is at most 3000 cm/s (%.1f)"), SpeedAfter), SpeedAfter <= 3000.0 && SpeedAfter > 2000.0);

	// A movement mode of none (seated, dead) is not pushed.
	Still->GetCharacterMovement()->DisableMovement();
	const FCGFStrikeResult StillResult = UCGFCombatStatics::StrikeActor(Still, MakeStrike(Attacker, 10.f, StrikePush));
	TestEqual(TEXT("Movement none: the hurt applies"), ResultName(StillResult.Damage), ResultName(ECGFDamageResult::Applied));
	TestFalse(TEXT("Movement none: not pushed"), StillResult.bPushed);
	TestNotMoved(*this, TEXT("Movement none"), Still);
	return true;
}

#if WITH_EQUIPMENT_PLUGIN && WITH_INVENTORY_PLUGIN
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_GuardKeepsPush, "VoxelCharacter.Strike.GuardKeepsPush", VC_STRIKE_FLAGS)
bool FVCStrike_GuardKeepsPush::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers;
	// A game instance for the item database (the shield's definition), its world begun play.
	CGFTesting::FTestGameInstance Game;
	UWorld* World = Game.World;
	World->InitializeActorsForPlay(FURL());
	if (AWorldSettings* Settings = World->GetWorldSettings())
	{
		Settings->NotifyBeginPlay();
	}
	UItemDatabaseSubsystem* Database = Game.GetSubsystem<UItemDatabaseSubsystem>();
	if (!TestNotNull(TEXT("The item database"), Database))
	{
		return false;
	}
	UItemDefinition* ShieldDef = NewObject<UItemDefinition>(GetTransientPackage(), TEXT("StrikeTestShield"));
	ShieldDef->AddToRoot();
	ShieldDef->MaxStackSize = 1;
	ShieldDef->ItemTags = FGameplayTagContainer(CGFGameplayTags::Item_Category_Weapon);
	{
		UItemFragment_Equipment* Equip = NewObject<UItemFragment_Equipment>(ShieldDef);
		Equip->EquipmentSlotTag = CGFGameplayTags::Equipment_Slot_OffHand;
		UItemFragment_Shield* Shield = NewObject<UItemFragment_Shield>(ShieldDef);
		Shield->BlockDamageReduction = 0.8f;
		Shield->BlockHalfAngle = 60.f;
		ShieldDef->Fragments = { Equip, Shield };
	}
	Database->RegisterDefinition(ShieldDef->GetPrimaryAssetId(), ShieldDef);

	bool bOk = true;
	{
		// The source stands 2 m before the guard, which faces +X.
		AVCNPCCharacterBase* Attacker = SpawnCombatant(World, CGFGameplayTags::Faction_Player, 100.f, 0.f, 0.f, FVector(200, 0, 1000));
		AVCNPCCharacterBase* Guard = SpawnCombatant(World, CGFGameplayTags::Faction_Monster, 1000.f, 0.f, 0.f, FVector(0, 0, 1000));
		if (!Attacker || !Guard)
		{
			AddError(TEXT("Spawn failed"));
			bOk = false;
		}
		else
		{
			UEquipmentManagerComponent* Equipment = NewObject<UEquipmentManagerComponent>(Guard, TEXT("StrikeTestEquipment"));
			FEquipmentSlotDefinition OffHand;
			OffHand.SlotTag = CGFGameplayTags::Equipment_Slot_OffHand;
			Equipment->AvailableSlots.Add(OffHand);
			Equipment->RegisterComponent();
			TestTrue(TEXT("The shield equips into the off hand"), Equipment->TryEquipToSlot(Database->CreateItemInstance(ShieldDef->GetPrimaryAssetId()),
				CGFGameplayTags::Equipment_Slot_OffHand) == EEquipmentResult::Success);
			UVCCombatComponent* Combat = Guard->CombatComponent;
			UCharacterMovementComponent* Move = Guard->GetCharacterMovement();

			const auto StrikeFromFront = [&](FCGFStrikeResult& OutResult)
			{
				const float Before = Combat->GetHealth();
				Move->PendingLaunchVelocity = FVector::ZeroVector;
				OutResult = UCGFCombatStatics::StrikeActor(Guard, MakeStrike(Attacker, 50.f, StrikePush));
				return Before - Combat->GetHealth();
			};
			FCGFStrikeResult Unguarded;
			const float UnguardedHurt = StrikeFromFront(Unguarded);
			TestTrue(*FString::Printf(TEXT("Unguarded: hurt (%.2f)"), UnguardedHurt), UnguardedHurt > 0.f);
			TestTrue(TEXT("Unguarded: pushed whole"), Unguarded.bPushed && Move->PendingLaunchVelocity.Equals(StrikePush, 1.0));

			// The guard raised: the block's tag on the body with the shield in the off hand.
			Guard->GetAbilitySystemComponent()->AddLooseGameplayTag(CGFGameplayTags::State_Blocking);
			FCGFStrikeResult Guarded;
			const float GuardedHurt = StrikeFromFront(Guarded);
			TestTrue(*FString::Printf(TEXT("Guarded: less hurt (%.2f against %.2f)"), GuardedHurt, UnguardedHurt), GuardedHurt < UnguardedHurt);
			TestEqual(TEXT("Guarded: applied"), ResultName(Guarded.Damage), ResultName(ECGFDamageResult::Applied));
			TestTrue(*FString::Printf(TEXT("Guarded: the push is whole (%s)"), *Move->PendingLaunchVelocity.ToCompactString()),
				Guarded.bPushed && Move->PendingLaunchVelocity.Equals(StrikePush, 1.0));
		}
	}

	// EndPlay while the world still exists.
	TArray<AActor*> Actors;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		Actors.Add(*It);
	}
	for (AActor* Actor : Actors)
	{
		World->DestroyActor(Actor);
	}
	ShieldDef->RemoveFromRoot();
	return bOk;
}
#endif // WITH_EQUIPMENT_PLUGIN && WITH_INVENTORY_PLUGIN

#endif // WITH_AUTOMATION_TESTS
