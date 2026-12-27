// Copyright Daniel Raquel. All Rights Reserved.

#include "AI/VCNPCAIController.h"
#include "AI/VCNPCCost.h"
#include "AI/VCPathProvider.h"
#include "AI/VCVoxelPathProvider.h"
#include "Core/VCNPCCharacterBase.h"
#include "Movement/VCGravityFrame.h"
#include "Combat/VCCombatComponent.h"
#include "Tags/CGFGameplayTags.h"
#include "Interfaces/CGFLightBearerInterface.h"
#include "Interfaces/CGFSeatOccupantInterface.h"
#include "Utilities/CGFCombatStatics.h"
#include "VoxelCharacterPlugin.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "CollisionQueryParams.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"

namespace
{
	TAutoConsoleVariable<int32> CVarAIEnabled(
		TEXT("vc.AI.Enabled"), 1,
		TEXT("0 freezes every AVCNPCAIController (NPCs stand still, no attacks); 1 resumes. QA switch."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarAIFarTickDistance(
		TEXT("vc.AI.FarTickDistance"), 4000.f,
		TEXT("An NPC on the ground farther than this (uu) from every player ticks its movement every vc.AI.FarTickInterval seconds, twice that past twice the distance (G73)."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarAIFarTickInterval(
		TEXT("vc.AI.FarTickInterval"), 0.05f,
		TEXT("Seconds between movement ticks of an NPC past vc.AI.FarTickDistance from every player (0 = every frame; G73)."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarAIRestTickInterval(
		TEXT("vc.AI.RestTickInterval"), 0.5f,
		TEXT("Seconds between movement ticks of an NPC resting on the ground (no route, idle or between wander legs), wherever the players are (0 = no slower; G125)."),
		ECVF_Default);

	FVector2D Flat(const FVector& V) { return FVector2D(V.X, V.Y); }

	/** The longest movement step a slowly ticked pawn takes (G125): a walker covers 45-90 uu in it. */
	constexpr float MaxSlowStepSeconds = 0.15f;
}

AVCNPCAIController::AVCNPCAIController()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	bAttachToPawn = false;
}

// ---------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------

void AVCNPCAIController::SetPatrolRoute(const TArray<FVector>& Points)
{
	PatrolRoute = Points;
	PatrolIndex = 0;
	ResetPath();
	if (PatrolRoute.Num() > 0)
	{
		LeashOrigin = PatrolRoute[0];
	}
}

void AVCNPCAIController::SetPathProvider(TScriptInterface<IVCPathProvider> Provider)
{
	PathProvider = Provider;
}

void AVCNPCAIController::SetLeashOrigin(const FVector& Origin)
{
	LeashOrigin = Origin;
}

void AVCNPCAIController::SetAIEnabled(bool bEnabled)
{
	bAIEnabledLocal = bEnabled;
}

void AVCNPCAIController::SetBehavior(EVCNPCBehavior InBehavior)
{
	Behavior = InBehavior;
}

void AVCNPCAIController::AlertToTarget(AActor* NewTarget)
{
	APawn* MyPawn = GetPawn();
	if (!NewTarget || !MyPawn || Target.IsValid() || !IsAIEnabled())
	{
		return;
	}
	Provoke(NewTarget);
	UE_LOG(LogVoxelCharacter, Verbose, TEXT("%s AI: alerted to %s by the pack."), *MyPawn->GetName(), *NewTarget->GetName());
}

void AVCNPCAIController::SetTemperament(EVCNPCTemperament InTemperament)
{
	Temperament = InTemperament;
}

bool AVCNPCAIController::IsTargetFeared(const AActor* Other) const
{
	return bFearsLight && Behavior == EVCNPCBehavior::Hostile && Other
		&& Other->Implements<UCGFLightBearerInterface>()
		&& ICGFLightBearerInterface::Execute_GetCarriedLightLevel(Other) > 0.f;
}

void AVCNPCAIController::Provoke(AActor* Attacker)
{
	APawn* MyPawn = GetPawn();
	UWorld* World = GetWorld();
	if (!Attacker || !MyPawn || !World || Attacker == MyPawn || UCGFCombatStatics::IsActorDead(Attacker))
	{
		return;
	}
	Target = Attacker;
	LastSeenTime = World->GetTimeSeconds();
	LastThreatLocation = Attacker->GetActorLocation();
	ResetPath();
	// Prey runs from it; a hostile turns on it, whatever its temperament (a light it fears still keeps it off:
	// the next Think holds or backs off).
	State = Behavior == EVCNPCBehavior::Prey ? EVCNPCAIState::Flee : EVCNPCAIState::Chase;
}

void AVCNPCAIController::HandlePawnDamaged(const FCGFDamageContext& Context)
{
	APawn* MyPawn = GetPawn();
	AActor* Attacker = Context.InstigatorActor.Get();
	if (!MyPawn || !Attacker || Attacker == MyPawn || !IsAIEnabled())
	{
		return;
	}
	const AVCNPCCharacterBase* NPC = Cast<AVCNPCCharacterBase>(MyPawn);
	if ((NPC && NPC->IsDead()) || UCGFCombatStatics::IsActorDead(Attacker))
	{
		return;
	}
	UE_LOG(LogVoxelCharacter, Verbose, TEXT("%s AI: hit by %s, %s."), *MyPawn->GetName(), *Attacker->GetName(),
		Behavior == EVCNPCBehavior::Prey ? TEXT("fleeing") : TEXT("retaliating"));
	Provoke(Attacker);
	AlertPackmates(Attacker);
}

void AVCNPCAIController::AlertPackmates(AActor* Threat)
{
	APawn* MyPawn = GetPawn();
	UWorld* World = GetWorld();
	if (!MyPawn || !World || !Threat || RetaliationAlertRadius <= 0.f)
	{
		return;
	}
	TArray<FOverlapResult> Overlaps;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(VCNPCPackAlert), false, MyPawn);
	World->OverlapMultiByObjectType(Overlaps, MyPawn->GetActorLocation(), FQuat::Identity,
		FCollisionObjectQueryParams(ECC_Pawn), FCollisionShape::MakeSphere(RetaliationAlertRadius), Params);
	int32 Alerted = 0;
	for (const FOverlapResult& Overlap : Overlaps)
	{
		APawn* Other = Cast<APawn>(Overlap.GetActor());
		if (!Other || Other == MyPawn)
		{
			continue;
		}
		const AVCNPCCharacterBase* OtherNPC = Cast<AVCNPCCharacterBase>(Other);
		const bool bSamePack = PackId != 0 ? (OtherNPC && OtherNPC->PackId == PackId) : Other->GetClass() == MyPawn->GetClass();
		AVCNPCAIController* Mate = bSamePack ? Cast<AVCNPCAIController>(Other->GetController()) : nullptr;
		if (Mate && !Mate->GetTarget())
		{
			Mate->AlertToTarget(Threat);
			++Alerted;
		}
	}
	if (Alerted > 0)
	{
		UE_LOG(LogVoxelCharacter, Verbose, TEXT("%s AI: %d pack mate(s) alerted to %s."), *MyPawn->GetName(), Alerted, *Threat->GetName());
	}
}

UVCVoxelPathProvider* AVCNPCAIController::GetVoxelProvider() const
{
	return Cast<UVCVoxelPathProvider>(PathProvider.GetObject());
}

const UCharacterMovementComponent* AVCNPCAIController::GetPawnMovement() const
{
	const ACharacter* PawnCharacter = Cast<ACharacter>(GetPawn());
	return PawnCharacter ? PawnCharacter->GetCharacterMovement() : nullptr;
}

FVector AVCNPCAIController::SteerDirection(const UCharacterMovementComponent* Movement, const FVector& ToWaypoint)
{
	if (Movement && Movement->HasCustomGravity())
	{
		return FVCGravityFrame::HorizontalDirection(Movement, ToWaypoint);
	}
	return FVector(ToWaypoint.X, ToWaypoint.Y, 0.f).GetSafeNormal();
}

FVector AVCNPCAIController::WanderGoalAt(const UCharacterMovementComponent* Movement, const FVector& Origin, float AngleRadians, float Distance)
{
	if (Movement && Movement->HasCustomGravity())
	{
		return Origin + FVCGravityFrame::HorizontalAtAngle(Movement, AngleRadians) * Distance;
	}
	return Origin + FVector(FMath::Cos(AngleRadians) * Distance, FMath::Sin(AngleRadians) * Distance, 0.f);
}

FVector AVCNPCAIController::FleeDirection(const UCharacterMovementComponent* Movement, const FVector& Away, float Degrees)
{
	return Away.RotateAngleAxis(Degrees, (Movement && Movement->HasCustomGravity()) ? FVCGravityFrame::GetUp(Movement) : FVector::UpVector);
}

bool AVCNPCAIController::IsAIEnabled() const
{
	return bAIEnabledLocal && CVarAIEnabled.GetValueOnGameThread() != 0;
}

// ---------------------------------------------------------------------------
// Decision (pure)
// ---------------------------------------------------------------------------

EVCNPCAIState AVCNPCAIController::DecideState(const FVCNPCAIDecisionInput& In, EVCNPCAIState Current,
	float InMeleeRange, float InLoseSightSeconds, float InLeashDistance)
{
	if (!In.bAIEnabled || In.bPawnDead)
	{
		return EVCNPCAIState::Idle;
	}
	// Knocked down: it decides nothing new and keeps the state (and so the target) it had; it acts again once up.
	if (In.bPawnKnockedDown)
	{
		return Current;
	}

	// A target we can see, or saw recently, keeps us engaged.
	const bool bEngaged = In.bHasTarget && (In.bTargetVisible || In.SecondsSinceSeen <= InLoseSightSeconds);

	// Prey (feature 10): the target is a threat. Run once it is within FleeRadius, keep running while it is
	// engaged, and settle wherever the run ended (no leash, no return home).
	if (In.bPrey)
	{
		if (bEngaged && (In.bThreatInFleeRange || Current == EVCNPCAIState::Flee))
		{
			return EVCNPCAIState::Flee;
		}
		// A storm (the weather plan's P5): it holds where it is, under whatever it found, until the hold is lifted.
		if (In.bHoldsForWeather)
		{
			return EVCNPCAIState::Idle;
		}
		if (In.bHasRoute)
		{
			return EVCNPCAIState::Patrol;
		}
		return In.bCanWander ? EVCNPCAIState::Wander : EVCNPCAIState::Idle;
	}

	if (bEngaged)
	{
		if (In.DistanceFromRoute > InLeashDistance)
		{
			return EVCNPCAIState::Return;
		}
		// A target carrying a light it fears: never attack it. Back out of the light, hold at its edge, close in
		// only from farther out (QA R16). Fleeing keeps going until it is a little past the edge.
		if (In.bTargetFeared)
		{
			const float BackOffTo = Current == EVCNPCAIState::Flee ? In.FearRadius + In.FearHoldBand * 0.5f : In.FearRadius;
			if (In.DistanceToTarget < BackOffTo)
			{
				return EVCNPCAIState::Flee;
			}
			return In.DistanceToTarget <= In.FearRadius + In.FearHoldBand ? EVCNPCAIState::Hold : EVCNPCAIState::Chase;
		}
		return In.DistanceToTarget <= InMeleeRange ? EVCNPCAIState::Attack : EVCNPCAIState::Chase;
	}

	// Nothing to fight: get back to the route, then patrol it, roam around home, or stand guard.
	if (!In.bAtRoute && (Current == EVCNPCAIState::Chase || Current == EVCNPCAIState::Attack || Current == EVCNPCAIState::Return))
	{
		return EVCNPCAIState::Return;
	}
	if (In.bHasRoute)
	{
		return EVCNPCAIState::Patrol;
	}
	return In.bCanWander ? EVCNPCAIState::Wander : EVCNPCAIState::Idle;
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

void AVCNPCAIController::OnPossess(APawn* InPawn)
{
	Super::OnPossess(InPawn);
	if (InPawn && PatrolRoute.Num() == 0)
	{
		LeashOrigin = InPawn->GetActorLocation();
	}
	if (const AVCNPCCharacterBase* NPC = Cast<AVCNPCCharacterBase>(InPawn))
	{
		Behavior = NPC->Behavior;
		WanderRadius = NPC->WanderRadius;
		PackRadius = NPC->PackRadius;
		if (NPC->SightRadius > 0.f)
		{
			SightRadius = NPC->SightRadius;
		}
		Temperament = NPC->Temperament;
		WaryEngageRadius = NPC->WaryEngageRadius;
		bFearsLight = NPC->bFearsLight;
		bWeatherHold = NPC->bHoldsForWeather;
		LightFearRadius = NPC->LightFearRadius;
		PackId = NPC->PackId;
	}
	// Retaliation: a hit turns the NPC (and its pack) on the attacker (server: AI controllers live there).
	if (UVCCombatComponent* Combat = InPawn ? InPawn->FindComponentByClass<UVCCombatComponent>() : nullptr)
	{
		Combat->OnDamaged.AddUniqueDynamic(this, &AVCNPCAIController::HandlePawnDamaged);
		BoundCombat = Combat;
	}
	// A creature that roams must be allowed to chase what it sees from the edge of its roaming area,
	// otherwise it starts beyond the leash, turns back, re-enters range and flips Chase / Return forever.
	if (WanderRadius > 0.f)
	{
		LeashDistance = FMath::Max(LeashDistance, WanderRadius + SightRadius);
	}
	// Surface NPCs path over the voxels; structures that set their own provider (dungeon grids) do so after
	// spawning and simply replace this one.
	if (bUseVoxelNavigation && !PathProvider.GetObject() && UVCVoxelPathProvider::IsAvailable(this))
	{
		UVCVoxelPathProvider* Provider = NewObject<UVCVoxelPathProvider>(this);
		PathProvider = Provider;
	}
	if (PatrolRoute.Num() > 0)
	{
		State = EVCNPCAIState::Patrol;
	}
	else
	{
		State = WanderRadius > 0.f ? EVCNPCAIState::Wander : EVCNPCAIState::Idle;
	}
	WanderWaitUntil = 0.0;
	LastThinkTime = -1.0;
}

void AVCNPCAIController::OnUnPossess()
{
	if (UVCCombatComponent* Combat = BoundCombat.Get())
	{
		Combat->OnDamaged.RemoveDynamic(this, &AVCNPCAIController::HandlePawnDamaged);
	}
	BoundCombat.Reset();
	Target.Reset();
	ResetPath();
	State = EVCNPCAIState::Idle;
	// The pawn's movement back to every frame (UpdateMovementTickRate may have slowed it).
	if (UCharacterMovementComponent* Movement = GetPawn() ? GetPawn()->FindComponentByClass<UCharacterMovementComponent>() : nullptr)
	{
		Movement->SetComponentTickInterval(0.f);
	}
	Super::OnUnPossess();
}

void AVCNPCAIController::Tick(float DeltaSeconds)
{
	// The AI's cost (FVCNPCCost, G73): the whole tick, its path requests included.
	FVCNPCCostScope Cost(FVCNPCCost::Get().AISeconds);
	++FVCNPCCost::Get().AITicks;
	Super::Tick(DeltaSeconds);
	APawn* MyPawn = GetPawn();
	UWorld* World = GetWorld();
	if (!MyPawn || !World || !HasAuthority())
	{
		return;
	}

	const double Now = World->GetTimeSeconds();
	if (LastThinkTime < 0.0 || Now - LastThinkTime >= PerceptionInterval)
	{
		// The first think at a random phase of the interval: a group spawned together would otherwise think (overlap,
		// line of sight, decisions, the searches they start) in the same frame every interval (G73).
		LastThinkTime = LastThinkTime < 0.0 ? Now - FMath::FRand() * PerceptionInterval : Now;
		Think();
	}

	if (PendingPathHandle != 0)
	{
		PollPendingPath();
	}

	// Knocked down: no move and no attack until it is up (its state and its path wait for it).
	if (const UVCCombatComponent* PawnCombat = MyPawn->FindComponentByClass<UVCCombatComponent>(); PawnCombat && PawnCombat->IsKnockedDown())
	{
		return;
	}

	switch (State)
	{
	case EVCNPCAIState::Patrol:
		if (Now >= PatrolWaitUntil && !FollowPath(DeltaSeconds))
		{
			// Reached a point (or have no path yet): wait, then head for the next one.
			if (CurrentPath.Num() > 0)
			{
				PatrolWaitUntil = Now + PatrolWaitSeconds;
				PatrolIndex = (PatrolIndex + 1) % FMath::Max(PatrolRoute.Num(), 1);
				CurrentPath.Reset();
			}
			else if (PatrolRoute.Num() > 0)
			{
				SetPathTo(PatrolRoute[PatrolIndex]);
			}
		}
		break;
	case EVCNPCAIState::Chase:
		if (AActor* T = Target.Get())
		{
			if (CurrentPath.Num() == 0)
			{
				SetPathTo(T->GetActorLocation());
			}
			else if (FVCGravityFrame::HorizontalDistance(GetPawnMovement(), T->GetActorLocation(), LastPathGoal) > RepathDistance
				&& (LastChaseRepathTime < 0.0 || Now - LastChaseRepathTime >= ChaseRepathSeconds))
			{
				LastChaseRepathTime = Now;
				SetPathTo(T->GetActorLocation());
			}
			FollowPath(DeltaSeconds);
		}
		break;
	case EVCNPCAIState::Attack:
		TryAttack();
		break;
	case EVCNPCAIState::Wander:
		TickWander(DeltaSeconds, Now);
		break;
	case EVCNPCAIState::Flee:
		TickFlee(DeltaSeconds, Now);
		break;
	case EVCNPCAIState::Hold:
		// At the edge of a light it fears: stand and watch the target.
		if (const AActor* T = Target.Get())
		{
			const FRotator Face = FVCGravityFrame::FacingRotation(GetPawnMovement(), T->GetActorLocation() - MyPawn->GetActorLocation());
			SetControlRotation(Face);
			MyPawn->SetActorRotation(Face);
		}
		break;
	case EVCNPCAIState::Return:
		if (CurrentPath.Num() == 0)
		{
			const int32 Nearest = NearestRoutePoint();
			SetPathTo(Nearest != INDEX_NONE ? PatrolRoute[Nearest] : LeashOrigin);
			if (Nearest != INDEX_NONE)
			{
				PatrolIndex = Nearest;
			}
		}
		FollowPath(DeltaSeconds);
		break;
	default:
		break;
	}

	// After the state's work, so a route or a threat found this frame wakes the movement in the same frame (G125).
	if (Now >= NextTickRateTime || IsMovementResting() != bMovementResting || IsMovementOnGround() != bMovementOnGround)
	{
		NextTickRateTime = Now + 1.0;
		UpdateMovementTickRate();
	}
}

// ---------------------------------------------------------------------------
// Perception + decision
// ---------------------------------------------------------------------------

void AVCNPCAIController::Think()
{
	APawn* MyPawn = GetPawn();
	UWorld* World = GetWorld();
	if (!MyPawn || !World)
	{
		return;
	}
	const double Now = World->GetTimeSeconds();

	// Keep a remembered target while it is alive and not too far; otherwise look for a fresh one.
	AActor* T = Target.Get();
	// Somebody who took a seat is given up (D298): its own collision is off, and a car is no target yet.
	const bool bSeated = T && T->Implements<UCGFSeatOccupantInterface>() && ICGFSeatOccupantInterface::Execute_IsSeated(T);
	if (T && (bSeated || UCGFCombatStatics::IsActorDead(T) || FVector::Dist(T->GetActorLocation(), MyPawn->GetActorLocation()) > SightRadius * 1.5f))
	{
		T = nullptr;
		Target.Reset();
	}
	bool bVisible = false;
	if (T)
	{
		bVisible = HasLineOfSight(T);
	}
	if (!T || (!bVisible && Now - LastSeenTime > LoseSightSeconds))
	{
		T = FindTarget();
		Target = T;
		bVisible = T != nullptr;
		if (T)
		{
			ResetPath();
		}
	}
	if (bVisible)
	{
		LastSeenTime = Now;
	}

	FVCNPCAIDecisionInput In;
	In.bAIEnabled = IsAIEnabled();
	const AVCNPCCharacterBase* NPC = Cast<AVCNPCCharacterBase>(MyPawn);
	In.bPawnDead = NPC ? NPC->IsDead() : UCGFCombatStatics::IsActorDead(MyPawn);
	const UVCCombatComponent* PawnCombat = MyPawn->FindComponentByClass<UVCCombatComponent>();
	In.bPawnKnockedDown = PawnCombat && PawnCombat->IsKnockedDown();
	In.bHasRoute = PatrolRoute.Num() > 0;
	In.bHasTarget = T != nullptr;
	In.bTargetVisible = bVisible;
	In.DistanceToTarget = T ? FVector::Dist(T->GetActorLocation(), MyPawn->GetActorLocation()) : 0.f;
	In.SecondsSinceSeen = (T && LastSeenTime >= 0.0) ? static_cast<float>(Now - LastSeenTime) : 0.f;
	In.DistanceFromRoute = DistanceFromRoute();
	In.bAtRoute = In.DistanceFromRoute <= AcceptanceRadius * 2.f;
	In.bPrey = Behavior == EVCNPCBehavior::Prey;
	In.bCanWander = WanderRadius > 0.f;
	In.bHoldsForWeather = bWeatherHold;
	In.bThreatInFleeRange = T != nullptr && In.DistanceToTarget <= FleeRadius;
	In.bTargetFeared = T != nullptr && IsTargetFeared(T);
	In.FearRadius = LightFearRadius;
	In.FearHoldBand = FearHoldBand;

	const EVCNPCAIState Next = DecideState(In, State, MeleeRange, LoseSightSeconds, LeashDistance);
	if (Next != State)
	{
		UE_LOG(LogVoxelCharacter, Verbose, TEXT("%s AI: %s -> %s (target %s, dist %.0f)"), *MyPawn->GetName(),
			*UEnum::GetValueAsString(State), *UEnum::GetValueAsString(Next), *GetNameSafe(T), In.DistanceToTarget);
		if (Next == EVCNPCAIState::Return || Next == EVCNPCAIState::Idle || Next == EVCNPCAIState::Wander)
		{
			Target.Reset();
		}
		if (State == EVCNPCAIState::Flee)
		{
			// Prey settles where the run ended: home moves with it.
			LeashOrigin = MyPawn->GetActorLocation();
			WanderWaitUntil = Now + WanderWaitMax;
		}
		if (Next == EVCNPCAIState::Chase && T)
		{
			AlertPack(T);
		}
		ResetPath();
		State = Next;
		if (State == EVCNPCAIState::Idle || State == EVCNPCAIState::Attack || State == EVCNPCAIState::Hold)
		{
			// Not in the air: the brain steers a pawn's walk, and a fall keeps the velocity it has. A struck NPC turns on its
			// attacker and, finding nobody in reach, stands guard at its next thought; the stop took the strike's push in
			// mid-flight (G570). Its path is gone, so once it lands it asks for no move and brakes to a stand.
			if (UCharacterMovementComponent* Move = MyPawn->FindComponentByClass<UCharacterMovementComponent>(); Move && !Move->IsFalling())
			{
				Move->StopMovementKeepPathing();
			}
		}
	}
}

bool AVCNPCAIController::IsWithinSight(float Distance, float InSightRadius, bool bTargetLit, float InLitMultiplier)
{
	const float Reach = bTargetLit ? InSightRadius * FMath::Max(InLitMultiplier, 1.f) : InSightRadius;
	return Distance <= Reach;
}

AActor* AVCNPCAIController::FindTarget() const
{
	APawn* MyPawn = GetPawn();
	UWorld* World = GetWorld();
	if (!MyPawn || !World)
	{
		return nullptr;
	}
	TArray<FOverlapResult> Overlaps;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(VCNPCSight), false, MyPawn);
	// A wary NPC only engages what comes close (attackers reach it through HandlePawnDamaged instead), and a
	// light-fearing one gets no sight bonus from a torch (a torch should repel it, not draw it in; QA R16).
	const float Sight = Temperament == EVCNPCTemperament::Wary ? FMath::Min(SightRadius, WaryEngageRadius) : SightRadius;
	const float LitMultiplier = bFearsLight ? 1.f : LitTargetSightMultiplier;
	// Gather out to the lit-target reach; unlit candidates are filtered back to Sight below.
	const float GatherRadius = Sight * FMath::Max(LitMultiplier, 1.f);
	World->OverlapMultiByObjectType(Overlaps, MyPawn->GetActorLocation(), FQuat::Identity,
		FCollisionObjectQueryParams(ECC_Pawn), FCollisionShape::MakeSphere(GatherRadius), Params);

	AActor* Best = nullptr;
	float BestDist = TNumericLimits<float>::Max();
	for (const FOverlapResult& Overlap : Overlaps)
	{
		AActor* Other = Overlap.GetActor();
		if (!Other || Other == MyPawn || !Other->IsA<APawn>())
		{
			continue;
		}
		if (!UCGFCombatStatics::AreHostile(MyPawn, Other) || UCGFCombatStatics::IsActorDead(Other))
		{
			continue;
		}
		if (Other->Implements<UCGFSeatOccupantInterface>() && ICGFSeatOccupantInterface::Execute_IsSeated(Other))
		{
			continue; // seated: no target (Think)
		}
		const float Dist = FVector::Dist(Other->GetActorLocation(), MyPawn->GetActorLocation());
		const bool bLit = Other->Implements<UCGFLightBearerInterface>()
			&& ICGFLightBearerInterface::Execute_GetCarriedLightLevel(Other) > 0.f;
		if (!IsWithinSight(Dist, Sight, bLit, LitMultiplier))
		{
			continue;
		}
		if (Dist < BestDist && HasLineOfSight(Other))
		{
			Best = Other;
			BestDist = Dist;
		}
	}
	return Best;
}

bool AVCNPCAIController::HasLineOfSight(const AActor* Other) const
{
	const APawn* MyPawn = GetPawn();
	UWorld* World = GetWorld();
	if (!MyPawn || !Other || !World)
	{
		return false;
	}
	FVector Eyes;
	FRotator EyesRot;
	MyPawn->GetActorEyesViewPoint(Eyes, EyesRot);
	FVector TargetEyes;
	FRotator TargetRot;
	Other->GetActorEyesViewPoint(TargetEyes, TargetRot);
	// Pawn collision profiles ignore Visibility, so only world geometry (walls, doors) blocks this.
	FCollisionQueryParams Params(SCENE_QUERY_STAT(VCNPCLineOfSight), false, MyPawn);
	Params.AddIgnoredActor(Other);
	FHitResult Hit;
	return !World->LineTraceSingleByChannel(Hit, Eyes, TargetEyes, ECC_Visibility, Params);
}

// ---------------------------------------------------------------------------
// Movement
// ---------------------------------------------------------------------------

void AVCNPCAIController::SetPathTo(const FVector& Goal)
{
	const UWorld* PathWorld = GetWorld();
	const double PathNow = PathWorld ? PathWorld->GetTimeSeconds() : 0.0;
	// A search carried from an earlier frame (G281) is still running: no other until it lands (its goal stays the one the
	// repath tests compare against).
	if (PendingPathHandle != 0)
	{
		PollPendingPath();
		return;
	}
	UVCVoxelPathProvider* Voxel = GetVoxelProvider();
	// Over the voxels a failed search leaves no path to walk; callers retry while CurrentPath is empty, so
	// throttle instead of running A* every frame.
	if (Voxel && PathNow < NextPathRetryTime)
	{
		return;
	}
	APawn* MyPawn = GetPawn();
	LastPathGoal = Goal;
	if (!MyPawn)
	{
		ApplyPathResult(false, TArray<FVector>(), PathNow);
		return;
	}
	TArray<FVector> Points;
	bool bFound = false;
	if (Voxel)
	{
		// The surface search may go on over the next frames, within the navigation's search budget: until its route lands
		// the pawn keeps the route it has (a chaser the one toward where its target was; none: it stands), and the route
		// it gets is the one a search in one frame gives.
		FVCNPCCostScope Cost(FVCNPCCost::Get().PathSeconds);
		++FVCNPCCost::Get().PathRequests;
		const int32 Handle = Voxel->StartPath(MyPawn->GetActorLocation(), Goal);
		if (!Voxel->PollPath(Handle, Points, bFound))
		{
			PendingPathHandle = Handle;
			return;
		}
	}
	else if (PathProvider.GetObject())
	{
		FVCNPCCostScope Cost(FVCNPCCost::Get().PathSeconds);
		++FVCNPCCost::Get().PathRequests;
		bFound = IVCPathProvider::Execute_FindPath(PathProvider.GetObject(), MyPawn->GetActorLocation(), Goal, Points);
	}
	ApplyPathResult(bFound, MoveTemp(Points), PathNow);
}

void AVCNPCAIController::ApplyPathResult(bool bFound, TArray<FVector>&& Points, double Now)
{
	CurrentPath = MoveTemp(Points);
	PathIndex = 0;
	BestWaypointDistance = TNumericLimits<float>::Max();
	LastProgressTime = -1.0;
	UVCVoxelPathProvider* Voxel = GetVoxelProvider();
	if (bFound && CurrentPath.Num() > 0 && Voxel && Voxel->WasLastPathPartial())
	{
		// Short of the goal: walk what there is, and search again only after a while (G73).
		NextPathRetryTime = Now + PartialRepathSeconds;
	}
	if (!bFound || CurrentPath.Num() == 0)
	{
		CurrentPath.Reset();
		// Over the voxels a failed search means the goal is unreachable (water, cliffs): walking a straight
		// line there would march the animal into the sea. Other providers (dungeon grids) keep the old
		// straight-line fallback for the rare miss inside a room.
		if (!Voxel)
		{
			CurrentPath.Add(LastPathGoal);
		}
		else
		{
			NextPathRetryTime = Now + 0.75;
		}
	}
}

bool AVCNPCAIController::PollPendingPath()
{
	if (PendingPathHandle == 0)
	{
		return false;
	}
	UVCVoxelPathProvider* Voxel = GetVoxelProvider();
	if (!Voxel)
	{
		PendingPathHandle = 0;
		return false;
	}
	TArray<FVector> Points;
	bool bFound = false;
	if (!Voxel->PollPath(PendingPathHandle, Points, bFound))
	{
		return true;
	}
	PendingPathHandle = 0;
	const UWorld* World = GetWorld();
	ApplyPathResult(bFound, MoveTemp(Points), World ? World->GetTimeSeconds() : 0.0);
	return false;
}

void AVCNPCAIController::ResetPath()
{
	CurrentPath.Reset();
	if (PendingPathHandle != 0)
	{
		if (const UVCVoxelPathProvider* Voxel = GetVoxelProvider())
		{
			Voxel->CancelPath(PendingPathHandle);
		}
		PendingPathHandle = 0;
	}
}

void AVCNPCAIController::UpdateMovementTickRate()
{
	UCharacterMovementComponent* Movement = GetPawn() ? GetPawn()->FindComponentByClass<UCharacterMovementComponent>() : nullptr;
	const APawn* MyPawn = GetPawn();
	const UWorld* World = GetWorld();
	if (!Movement || !MyPawn || !World)
	{
		return;
	}
	// The nearest player decides: within FarTickDistance every frame, past it every FarTickInterval, past twice it every
	// twice that. The movement integrates the longer step (substepped by MaxSimulationTimeStep), so routes and speeds stay;
	// only how often the pawn's position updates changes. A pawn off the ground (falling, swimming) ticks every frame; the
	// rate is decided once a second, and at once when the pawn starts or stops resting (MovementTickInterval).
	const float FarDistance = CVarAIFarTickDistance.GetValueOnGameThread();
	const float FarInterval = FMath::Max(0.f, CVarAIFarTickInterval.GetValueOnGameThread());
	double NearestSq = TNumericLimits<double>::Max();
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		if (const APawn* Player = It->Get() ? It->Get()->GetPawn() : nullptr)
		{
			NearestSq = FMath::Min(NearestSq, FVector::DistSquared(Player->GetActorLocation(), MyPawn->GetActorLocation()));
		}
	}
	// A resting pawn's movement only holds it on its floor: a sweep down every tick that finds what the last one found. Most
	// of a wandering herd's time is rest between legs (WanderWaitMin-Max), so this is most of a crowd's movement (G125).
	bMovementResting = IsMovementResting();
	bMovementOnGround = IsMovementOnGround();
	const float Interval = MovementTickInterval(FMath::Sqrt(NearestSq), bMovementOnGround, bMovementResting, FarDistance,
		FarInterval, CVarAIRestTickInterval.GetValueOnGameThread());
	// A slower rate saves the floor's sweeps only when a tick is one step: the movement cuts a tick longer than
	// MaxSimulationTimeStep (0.05 s by default) into steps, each moving the capsule and sweeping for the floor, so a pawn
	// ticked every 0.1 s did the work of two or three every-frame ticks (G125). While it ticks slowly a step spans the tick
	// (the interval and a frame, at most MaxSlowStepSeconds); every frame the pawn's own step is back.
	if (DefaultMaxSimulationTimeStep < 0.f)
	{
		DefaultMaxSimulationTimeStep = Movement->MaxSimulationTimeStep;
	}
	Movement->MaxSimulationTimeStep = Interval > 0.f
		? FMath::Clamp(Interval + 0.05f, DefaultMaxSimulationTimeStep, FMath::Max(DefaultMaxSimulationTimeStep, MaxSlowStepSeconds))
		: DefaultMaxSimulationTimeStep;
	const float Previous = Movement->GetComponentTickInterval();
	if (!FMath::IsNearlyEqual(Previous, Interval))
	{
		// A shorter interval takes effect now (the pawn woke: its route starts this frame, not at the end of a rest); a
		// longer one from the next tick.
		if (Interval < Previous)
		{
			Movement->SetComponentTickIntervalAndCooldown(Interval);
		}
		else
		{
			Movement->SetComponentTickInterval(Interval);
		}
	}
}

float AVCNPCAIController::MovementTickInterval(double NearestPlayerDistance, bool bOnGround, bool bResting, float FarDistance,
	float FarInterval, float RestInterval)
{
	if (!bOnGround)
	{
		return 0.f;
	}
	float Interval = 0.f;
	if (FarInterval > 0.f && FarDistance > 0.f)
	{
		if (NearestPlayerDistance > 2.0 * FarDistance)
		{
			Interval = 2.f * FarInterval;
		}
		else if (NearestPlayerDistance > FarDistance)
		{
			Interval = FarInterval;
		}
	}
	return bResting ? FMath::Max(Interval, RestInterval) : Interval;
}

bool AVCNPCAIController::IsMovementOnGround() const
{
	// A launch waiting for the movement's next tick (a strike's push) takes the pawn off the ground in that tick.
	const UCharacterMovementComponent* Movement = GetPawnMovement();
	return Movement && Movement->IsMovingOnGround() && Movement->PendingLaunchVelocity.IsNearlyZero();
}

bool AVCNPCAIController::IsMovementResting() const
{
	const UCharacterMovementComponent* Movement = GetPawnMovement();
	if (!Movement || !Movement->IsMovingOnGround() || CurrentPath.Num() > 0)
	{
		return false;
	}
	if (State != EVCNPCAIState::Idle && State != EVCNPCAIState::Wander)
	{
		return false;
	}
	// Still braking from the last leg, or a push it has not integrated yet (a knock-back launch).
	return Movement->Velocity.SizeSquared() < 1.f && Movement->GetCurrentAcceleration().IsNearlyZero()
		&& Movement->PendingLaunchVelocity.IsNearlyZero();
}

bool AVCNPCAIController::FollowPath(float DeltaSeconds)
{
	APawn* MyPawn = GetPawn();
	if (!MyPawn || CurrentPath.Num() == 0)
	{
		return false;
	}
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	const UCharacterMovementComponent* PawnMovement = GetPawnMovement();
	while (PathIndex < CurrentPath.Num() && FVCGravityFrame::HorizontalDistance(PawnMovement, MyPawn->GetActorLocation(), CurrentPath[PathIndex]) <= AcceptanceRadius)
	{
		++PathIndex;
		BestWaypointDistance = TNumericLimits<float>::Max();
		LastProgressTime = Now;
	}
	if (PathIndex >= CurrentPath.Num())
	{
		return false; // arrived
	}
	// Stuck on a prop or a corner: give up on this waypoint rather than pushing forever.
	const float Distance = FVCGravityFrame::HorizontalDistance(PawnMovement, MyPawn->GetActorLocation(), CurrentPath[PathIndex]);
	// Release the jump key shortly after a hop (an AI holding it would bounce again on landing).
	if (LastAutoJumpTime >= 0.0 && Now - LastAutoJumpTime > 0.15)
	{
		if (ACharacter* NPC = Cast<ACharacter>(MyPawn))
		{
			NPC->StopJumping();
		}
	}
	if (Distance < BestWaypointDistance - 5.f)
	{
		BestWaypointDistance = Distance;
		LastProgressTime = Now;
		AutoJumpsSinceProgress = 0;
	}
	else if (AutoJumpAfterSeconds > 0.f && AutoJumpsSinceProgress < 2 && LastProgressTime >= 0.0
		&& Now - LastProgressTime > AutoJumpAfterSeconds && (LastAutoJumpTime < 0.0 || Now - LastAutoJumpTime > 1.0)
		&& TryAutoJump(MyPawn, CurrentPath[PathIndex]))
	{
		// Low obstacle across the path (a one-voxel edit): hop it, and give the hop its own time before re-routing.
		LastAutoJumpTime = Now;
		LastProgressTime = Now;
		++AutoJumpsSinceProgress;
	}
	else if (LastProgressTime >= 0.0 && Now - LastProgressTime > StuckSeconds)
	{
		// Over the voxels: remember where it failed so the next search goes around, and ask for a new route.
		if (UVCVoxelPathProvider* Voxel = GetVoxelProvider())
		{
			// One cell ahead with a small radius: blocking the walker's own cell would strand it (and make
			// spawners that test walkability think it stands somewhere impossible).
			const FVector Ahead = MyPawn->GetActorLocation() + FVCGravityFrame::HorizontalDirection(PawnMovement, CurrentPath[PathIndex] - MyPawn->GetActorLocation()) * 160.f;
			UE_LOG(LogVoxelCharacter, Verbose, TEXT("%s AI: stuck %.1fs short of waypoint %d — blocking ahead and repathing."), *MyPawn->GetName(), Distance, PathIndex);
			Voxel->ReportBlocked(Ahead, 60.f, 8.f);
			// A search still running began before the block: the next one routes round it.
			ResetPath();
			PathIndex = 0;
			BestWaypointDistance = TNumericLimits<float>::Max();
			LastProgressTime = -1.0;
			return false;
		}
		UE_LOG(LogVoxelCharacter, Verbose, TEXT("%s AI: stuck %.1fs short of waypoint %d — skipping."), *MyPawn->GetName(), Distance, PathIndex);
		++PathIndex;
		BestWaypointDistance = TNumericLimits<float>::Max();
		LastProgressTime = Now;
		return PathIndex < CurrentPath.Num();
	}
	if (LastProgressTime < 0.0)
	{
		LastProgressTime = Now;
	}
	const FVector To = CurrentPath[PathIndex] - MyPawn->GetActorLocation();
	const FVector Dir = SteerDirection(PawnMovement, To);
	if (!Dir.IsNearlyZero())
	{
		MyPawn->AddMovementInput(Dir, 1.f);
	}
	return true;
}

bool AVCNPCAIController::TryAutoJump(APawn* MyPawn, const FVector& Waypoint)
{
	ACharacter* NPC = Cast<ACharacter>(MyPawn);
	const UCharacterMovementComponent* Movement = NPC ? NPC->GetCharacterMovement() : nullptr;
	UWorld* World = GetWorld();
	if (!NPC || !Movement || !World || !Movement->IsMovingOnGround())
	{
		return false;
	}
	const FVector Location = NPC->GetActorLocation();
	const FVector Dir = FVCGravityFrame::HorizontalDirection(Movement, Waypoint - Location);
	if (Dir.IsNearlyZero())
	{
		return false;
	}
	const float HalfHeight = NPC->GetSimpleCollisionHalfHeight();
	const float Radius = NPC->GetSimpleCollisionRadius();
	FCollisionQueryParams Params(SCENE_QUERY_STAT(NPCAutoJump), false, NPC);
	if (Movement->HasCustomGravity())
	{
		// On a planet: the same probes along local up (feet, knee, the top probe and the rise).
		const FVector Up = FVCGravityFrame::GetUp(Movement);
		const FVector Feet = Location - Up * HalfHeight;
		FHitResult PlanetWall;
		const FVector Knee = Feet + Up * 30.f;
		if (!World->LineTraceSingleByChannel(PlanetWall, Knee, Knee + Dir * (Radius + 60.f), ECC_WorldStatic, Params))
		{
			return false;
		}
		FHitResult PlanetTop;
		const FVector WallBase = PlanetWall.ImpactPoint - Up * FVector::DotProduct(PlanetWall.ImpactPoint - Feet, Up);
		const FVector PlanetTopStart = WallBase + Up * (MaxAutoJumpHeight + 10.f) + Dir * 15.f;
		if (!World->LineTraceSingleByChannel(PlanetTop, PlanetTopStart, PlanetTopStart - Up * (MaxAutoJumpHeight + 40.f), ECC_WorldStatic, Params)
			|| PlanetTop.bStartPenetrating)
		{
			return false;
		}
		const float PlanetRise = FVector::DotProduct(PlanetTop.ImpactPoint - Feet, Up);
		if (PlanetRise <= Movement->MaxStepHeight * 0.8f || PlanetRise > MaxAutoJumpHeight)
		{
			return false;
		}
		UE_LOG(LogVoxelCharacter, Verbose, TEXT("%s AI: jumping a %.0f uu obstacle."), *MyPawn->GetName(), PlanetRise);
		NPC->Jump();
		return true;
	}
	const float FeetZ = Location.Z - HalfHeight;

	// Something blocks at knee height just ahead...
	FHitResult Wall;
	const FVector KneeStart(Location.X, Location.Y, FeetZ + 30.f);
	if (!World->LineTraceSingleByChannel(Wall, KneeStart, KneeStart + Dir * (Radius + 60.f), ECC_WorldStatic, Params))
	{
		return false;
	}
	// ...and its top is reachable: above a step, within a jump (no top in reach = a wall, left to the stuck handler).
	FHitResult Top;
	const FVector TopStart = FVector(Wall.ImpactPoint.X, Wall.ImpactPoint.Y, FeetZ + MaxAutoJumpHeight + 10.f) + Dir * 15.f;
	if (!World->LineTraceSingleByChannel(Top, TopStart, TopStart - FVector(0.f, 0.f, MaxAutoJumpHeight + 40.f), ECC_WorldStatic, Params)
		|| Top.bStartPenetrating)
	{
		return false;
	}
	const float Rise = Top.ImpactPoint.Z - FeetZ;
	if (Rise <= Movement->MaxStepHeight * 0.8f || Rise > MaxAutoJumpHeight)
	{
		return false;
	}
	UE_LOG(LogVoxelCharacter, Verbose, TEXT("%s AI: jumping a %.0f uu obstacle."), *MyPawn->GetName(), Rise);
	NPC->Jump();
	return true;
}

// ---------------------------------------------------------------------------
// Surface behaviours (feature 10)
// ---------------------------------------------------------------------------

bool AVCNPCAIController::PickWanderGoal(FVector& OutGoal) const
{
	const APawn* MyPawn = GetPawn();
	if (!MyPawn || WanderRadius <= 0.f)
	{
		return false;
	}
	const UVCVoxelPathProvider* Voxel = GetVoxelProvider();
	const UCharacterMovementComponent* PawnMovement = GetPawnMovement();
	for (int32 Try = 0; Try < 4; ++Try)
	{
		const float Angle = FMath::FRandRange(0.f, 2.f * UE_PI);
		const float Dist = FMath::FRandRange(WanderRadius * 0.3f, WanderRadius);
		// In the tangent plane at home on a planet (the surface projection below puts it on the ground).
		FVector Goal = WanderGoalAt(PawnMovement, LeashOrigin, Angle, Dist);
		if (Voxel)
		{
			FVector OnSurface;
			if (!Voxel->ProjectToSurface(Goal, OnSurface) || !Voxel->IsWalkable(OnSurface))
			{
				continue;
			}
			Goal = OnSurface;
		}
		OutGoal = Goal;
		return true;
	}
	return false;
}

void AVCNPCAIController::TickWander(float DeltaSeconds, double Now)
{
	if (CurrentPath.Num() == 0)
	{
		if (Now >= WanderWaitUntil && !IsPathPending())
		{
			FVector Goal;
			if (PickWanderGoal(Goal))
			{
				SetPathTo(Goal);
			}
			else
			{
				WanderWaitUntil = Now + 1.0;
			}
		}
		return;
	}
	if (!FollowPath(DeltaSeconds))
	{
		// Arrived (or gave up): rest a while before the next leg.
		CurrentPath.Reset();
		WanderWaitUntil = Now + FMath::FRandRange(WanderWaitMin, FMath::Max(WanderWaitMin, WanderWaitMax));
	}
}

bool AVCNPCAIController::PickFleeGoal(const FVector& ThreatLocation, FVector& OutGoal) const
{
	const APawn* MyPawn = GetPawn();
	if (!MyPawn)
	{
		return false;
	}
	const UCharacterMovementComponent* PawnMovement = GetPawnMovement();
	FVector Away = FVCGravityFrame::HorizontalDirection(PawnMovement, MyPawn->GetActorLocation() - ThreatLocation);
	if (Away.IsNearlyZero())
	{
		const float Angle = FMath::FRandRange(0.f, 2.f * UE_PI);
		Away = (PawnMovement && PawnMovement->HasCustomGravity()) ? FVCGravityFrame::HorizontalAtAngle(PawnMovement, Angle)
			: FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.f);
	}
	const UVCVoxelPathProvider* Voxel = GetVoxelProvider();
	// Straight away first, then increasingly sideways, so a cliff or lake behind the animal does not trap it.
	static const float Angles[] = { 0.f, 40.f, -40.f, 80.f, -80.f, 120.f, -120.f };
	FVector Fallback = MyPawn->GetActorLocation() + Away * FleeDistance;
	for (const float Deg : Angles)
	{
		const FVector Dir = FleeDirection(PawnMovement, Away, Deg);
		FVector Goal = MyPawn->GetActorLocation() + Dir * FleeDistance;
		if (Voxel)
		{
			FVector OnSurface;
			if (!Voxel->ProjectToSurface(Goal, OnSurface) || !Voxel->IsWalkable(OnSurface))
			{
				continue;
			}
			Goal = OnSurface;
		}
		OutGoal = Goal;
		return true;
	}
	OutGoal = Fallback;
	return true;
}

void AVCNPCAIController::TickFlee(float DeltaSeconds, double Now)
{
	const APawn* MyPawn = GetPawn();
	if (!MyPawn)
	{
		return;
	}
	if (const AActor* T = Target.Get())
	{
		LastThreatLocation = T->GetActorLocation();
	}
	const bool bArrived = CurrentPath.Num() > 0 && !FollowPath(DeltaSeconds);
	if ((CurrentPath.Num() == 0 || bArrived) && !IsPathPending() && (LastFleePathTime < 0.0 || Now - LastFleePathTime > 0.5))
	{
		FVector Goal;
		if (PickFleeGoal(LastThreatLocation, Goal))
		{
			SetPathTo(Goal);
			LastFleePathTime = Now;
		}
	}
}

void AVCNPCAIController::AlertPack(AActor* NewTarget)
{
	APawn* MyPawn = GetPawn();
	UWorld* World = GetWorld();
	if (!MyPawn || !World || !NewTarget || PackRadius <= 0.f || Behavior == EVCNPCBehavior::Prey)
	{
		return;
	}
	TArray<FOverlapResult> Overlaps;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(VCNPCPack), false, MyPawn);
	World->OverlapMultiByObjectType(Overlaps, MyPawn->GetActorLocation(), FQuat::Identity,
		FCollisionObjectQueryParams(ECC_Pawn), FCollisionShape::MakeSphere(PackRadius), Params);
	int32 Alerted = 0;
	for (const FOverlapResult& Overlap : Overlaps)
	{
		APawn* Other = Cast<APawn>(Overlap.GetActor());
		if (!Other || Other == MyPawn || Other->GetClass() != MyPawn->GetClass())
		{
			continue;
		}
		AVCNPCAIController* Mate = Cast<AVCNPCAIController>(Other->GetController());
		if (Mate && !Mate->GetTarget() && (Mate->GetAIState() == EVCNPCAIState::Wander || Mate->GetAIState() == EVCNPCAIState::Idle || Mate->GetAIState() == EVCNPCAIState::Patrol))
		{
			Mate->AlertToTarget(NewTarget);
			++Alerted;
		}
	}
	if (Alerted > 0)
	{
		UE_LOG(LogVoxelCharacter, Verbose, TEXT("%s AI: alerted %d pack mate(s) to %s."), *MyPawn->GetName(), Alerted, *NewTarget->GetName());
	}
}

// ---------------------------------------------------------------------------
// Combat
// ---------------------------------------------------------------------------

void AVCNPCAIController::TryAttack()
{
	APawn* MyPawn = GetPawn();
	AActor* T = Target.Get();
	UWorld* World = GetWorld();
	if (!MyPawn || !T || !World)
	{
		return;
	}
	// Face the target: the melee ability sweeps from the eyes along the view rotation.
	const FVector To = T->GetActorLocation() - MyPawn->GetActorLocation();
	const FRotator Face = FVCGravityFrame::FacingRotation(GetPawnMovement(), To);
	SetControlRotation(Face);
	MyPawn->SetActorRotation(Face);

	const double Now = World->GetTimeSeconds();
	if (LastAttackTime >= 0.0 && Now - LastAttackTime < AttackCooldown)
	{
		return;
	}
	if (UAbilitySystemComponent* ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(MyPawn))
	{
		if (ASC->TryActivateAbilitiesByTag(FGameplayTagContainer(CGFGameplayTags::Ability_Attack_Melee)))
		{
			LastAttackTime = Now;
		}
	}
}

// ---------------------------------------------------------------------------
// Route helpers
// ---------------------------------------------------------------------------

int32 AVCNPCAIController::NearestRoutePoint() const
{
	const APawn* MyPawn = GetPawn();
	if (!MyPawn || PatrolRoute.Num() == 0)
	{
		return INDEX_NONE;
	}
	int32 Best = 0;
	float BestDist = TNumericLimits<float>::Max();
	for (int32 i = 0; i < PatrolRoute.Num(); ++i)
	{
		const float D = FVCGravityFrame::HorizontalDistance(GetPawnMovement(), PatrolRoute[i], MyPawn->GetActorLocation());
		if (D < BestDist)
		{
			BestDist = D;
			Best = i;
		}
	}
	return Best;
}

float AVCNPCAIController::DistanceFromRoute() const
{
	const APawn* MyPawn = GetPawn();
	if (!MyPawn)
	{
		return 0.f;
	}
	const int32 Nearest = NearestRoutePoint();
	const FVector Anchor = Nearest != INDEX_NONE ? PatrolRoute[Nearest] : LeashOrigin;
	return FVCGravityFrame::HorizontalDistance(GetPawnMovement(), Anchor, MyPawn->GetActorLocation());
}
