// Copyright Daniel Raquel. All Rights Reserved.

// AVCCharacterBase's terrain-ready spawn and leaving the world (the world-safety recovery) (a file of the class, code review CR4).

#include "Core/VCCharacterBase.h"
#include "VoxelWorldModeTypes.h"
#include "HAL/IConsoleManager.h"
#include "Core/VCPlayerState.h"
#include "Core/VCCharacterAttributeSet.h"
#include "Core/VCPlayerController.h"
#include "Core/VCGameModeBase.h"
#include "Combat/VCCombatComponent.h"
#include "Editing/VCBlockInteractionComponent.h"
#include "Utilities/CGFCombatStatics.h"
#include "Tags/CGFGameplayTags.h"
#include "Interfaces/CGFRestPointInterface.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Camera/VCCameraManager.h"
#include "Camera/VCFirstPersonCameraMode.h"
#include "Camera/VCThirdPersonCameraMode.h"
#include "Movement/VCMovementComponent.h"
#include "Movement/VCTerrainQueryHelper.h"
#include "Movement/VCGravityFrame.h"
#include "Camera/VCUnderwaterPostProcess.h"
#include "Input/VCInputConfig.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "TimerManager.h"
#include "AbilitySystemComponent.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "Net/UnrealNetwork.h"
#include "VoxelCoordinates.h"
#include "VoxelWorldConfiguration.h"
#include "VoxelChunkManager.h"
#include "VoxelWaterLevels.h"
#include "VoxelScatterManager.h"
#include "VoxelCollisionManager.h"
#include "VoxelCharacterPlugin.h"
#include "Engine/Engine.h"
#include "GameFramework/DamageType.h"
#include "GameFramework/GameModeBase.h"
#include "Combat/VCCombatStatics.h"

#if WITH_INTERACTION_PLUGIN
#include "Components/InteractionComponent.h"
#include "Components/InteractableComponent.h"
#include "Detection/SphereOverlapDetection.h"
#include "Subsystems/WorldItemPoolSubsystem.h"
#include "Actors/WorldItem.h"
#endif

// ---------------------------------------------------------------------------
// Terrain Ready Spawn
// ---------------------------------------------------------------------------

static TAutoConsoleVariable<int32> CVarSpawnPlaceAfterPossession(
	TEXT("vc.Spawn.PlaceAfterPossession"), 1,
	TEXT("A/B (G338): 1 the server places a pawn whose terrain wait found its ground before the pawn had a controller (the game "
		 "mode possesses a player's pawn after spawning it: a player who joins where the server has the ground, a respawn) once "
		 "a controller takes it, so a remote player's pawn is held for its own client's wait (G205) as the first player's is, "
		 "and both machines place it from the same spot; a pawn with its collision off has no floor (the floor grace made "
		 "one up, and the walking mode the server's restart sets at possession lifted the held copy 2.15 uu); and a client "
		 "reports its pawn's wait done only once the pawn's play has begun (a pawn taken before reported at once, and the "
		 "server released its held copy before the client's wait began). 0 the old path: "
		 "placed at once, walking, while its client still holds its copy: the client's first move was corrected (99.5 uu in "
		 "height on VoxelDemo) and its own placement, from the server's placed spot, twice more (about 14 uu). Read at each "
		 "placement, floor check and report."),
	ECVF_Default);

void AVCCharacterBase::FreezeForTerrainWait()
{
	GetCharacterMovement()->DisableMovement();
	SetActorEnableCollision(false);
	bIsWaitingForTerrain = true;
	TerrainWaitElapsed = 0.f;
	bLoggedOwningClientWait = false;
	bPlacementAwaitsController = false;
	bAwaitedController = false;
	UE_LOG(LogVoxelCharacter, Log, TEXT("Waiting for terrain collision before placing character..."));
}

void AVCCharacterBase::Restart()
{
	Super::Restart();
	// ACharacter::Restart sets the default movement mode (walking, falling where no floor is found): on the server at
	// possession, on the owning client at PawnClientRestart, both after BeginPlay began the wait. A pawn with its
	// collision off then fell through the ground it was waiting for, and once the wait ran longer than its trace reach
	// (50,000 uu, some 13 s of falling) it was never put back (G205). The wait holds it until it places it.
	if (bIsWaitingForTerrain)
	{
		if (UCharacterMovementComponent* Move = GetCharacterMovement())
		{
			Move->StopMovementImmediately();
			Move->DisableMovement();
		}
	}
	else
	{
		// A client whose wait placed the pawn before it became the client's own.
		ReportTerrainReadyToServer();
	}
}

bool AVCCharacterBase::IsWaitingForOwningClientTerrain() const
{
	if (!HasAuthority() || bOwningClientTerrainReady || TerrainWaitElapsed >= TerrainWaitTimeout)
	{
		return false;
	}
	// A remote player's pawn only: a local player (standalone, a listen server's host) and an AI have no other machine.
	const APlayerController* PC = Cast<APlayerController>(GetController());
	return PC && !PC->IsLocalController();
}

bool AVCCharacterBase::ShouldAwaitController() const
{
	// Once a wait: the placement made after it (at possession, or the next tick) goes ahead whoever holds the pawn.
	return HasAuthority() && !bAwaitedController && !GetController() && TerrainWaitElapsed < TerrainWaitTimeout
		&& CVarSpawnPlaceAfterPossession.GetValueOnGameThread() != 0;
}

void AVCCharacterBase::PlaceAfterAwaitingController()
{
	if (!bPlacementAwaitsController)
	{
		return;
	}
	bPlacementAwaitsController = false;
	if (bIsWaitingForTerrain)
	{
		UE_LOG(LogVoxelCharacter, Log, TEXT("%s: placing it now that %s holds it."), *GetName(),
			GetController() ? *GetController()->GetName() : TEXT("no controller"));
		PlaceOnTerrainAndResume();
	}
}

void AVCCharacterBase::Server_ReportTerrainReady_Implementation()
{
	bOwningClientTerrainReady = true;
	UE_LOG(LogVoxelCharacter, Log, TEXT("%s: the owning client's terrain wait is done (%.1fs into the server's)%s"),
		*GetName(), TerrainWaitElapsed, bIsWaitingForTerrain ? TEXT("") : TEXT(", the server's had placed it"));
	// The server's own wait done and holding only for the client: release now (an exact-location resume keeps its
	// floor probe, which the tick polls every second).
	if (bIsWaitingForTerrain && PendingTerrainChunks.Num() == 0 && !bResumeAtExactLocation)
	{
		PlaceOnTerrainAndResume();
	}
}

void AVCCharacterBase::InitiateChunkBasedWait()
{
	// Find the collision manager via the chunk manager
	UVoxelChunkManager* ChunkMgr = UVoxelChunkManager::Find(GetWorld());
	if (!ChunkMgr)
	{
		UE_LOG(LogVoxelCharacter, Warning, TEXT("InitiateChunkBasedWait: No VoxelChunkManager found — placing immediately."));
		PlaceOnTerrainAndResume();
		return;
	}

	UVoxelCollisionManager* ColMgr = ChunkMgr->GetCollisionManager();
	if (!ColMgr)
	{
		UE_LOG(LogVoxelCharacter, Warning, TEXT("InitiateChunkBasedWait: No CollisionManager — placing immediately."));
		PlaceOnTerrainAndResume();
		return;
	}

	const UVoxelWorldConfiguration* Config = ChunkMgr->GetConfiguration();
	if (!Config)
	{
		UE_LOG(LogVoxelCharacter, Warning, TEXT("InitiateChunkBasedWait: No VoxelWorldConfiguration — placing immediately."));
		PlaceOnTerrainAndResume();
		return;
	}

	CachedCollisionManager = ColMgr;

	// Relocate to valid terrain if current position is over water or invalid.
	// Place at terrain surface height so chunk Z calculation is correct.
	// Movement/collision are disabled during wait, so the character won't fall.
	// PlaceOnTerrainAndResume() raycast (±50000u) handles precise final placement.
	// (Not for an exact-location resume: a saved spot inside a dungeon must stay under the surface.)
	// On a planet the search covers the whole planet (spherical Phase 6, WM-BP11, G36): a big planet's pole can be open
	// sea far past the near search (4.7 km of arc on the 1,000 km test planet), and a spawn there waited in the planet's
	// core for land that never streamed. A planet with no land at all spawns at the sea's surface, swimming.
	FVector ValidSpawn;
	bSpawnAtSea = false;
	if (!bResumeAtExactLocation && FVCTerrainQueryHelper::FindSpawnablePosition(GetWorld(), GetActorLocation(), ValidSpawn, 50000.f, /*bSearchWholeWorld=*/true))
	{
		SetActorLocation(ValidSpawn);
	}
	else if (!bResumeAtExactLocation && ChunkMgr->GetWorldBounds().Shape == EVoxelWorldBoundsShape::Shell)
	{
		// The water over the pawn (the water levels' sample: on a planet its level is the distance from the centre).
		const FVoxelWaterLevels Water = ChunkMgr->GetWaterLevels();
		FVoxelWaterSample Over;
		const bool bWater = ChunkMgr->SampleWater(GetActorLocation(), Over);
		const FVector Centre = ChunkMgr->GetWorldBounds().Center;
		const FVector Direction = (GetActorLocation() - Centre).GetSafeNormal();
		if (bWater && Water.IsRadial() && !Direction.IsNearlyZero())
		{
			const float HalfHeight = GetCapsuleComponent() ? GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.f;
			SetActorLocation(Centre + Direction * (Over.SurfaceLevel + HalfHeight));
			bSpawnAtSea = true;
			UE_LOG(LogVoxelCharacter, Warning, TEXT("InitiateChunkBasedWait: no land on the planet; spawning at the sea's surface."));
		}
	}
	// A planet: gravity at the new spot and the body upright in it before anything moves (spherical SP-F1, SP-F4).
	if (UVCMovementComponent* VCMove = Cast<UVCMovementComponent>(GetCharacterMovement()); VCMove && VCMove->UpdatePlanetGravity())
	{
		VCMove->SnapUprightToGravity();
	}

	UE_LOG(LogVoxelCharacter, Log,
		TEXT("InitiateChunkBasedWait: %s (role %d) at %s bound to CollisionManager %p in world '%s' (PIE=%d)"),
		*GetName(), static_cast<int32>(GetLocalRole()), *GetActorLocation().ToCompactString(), ColMgr, *GetWorld()->GetName(),
		GetWorld()->IsPlayInEditor());

	// Convert character world position to chunk coordinate
	const FVector CharPos = GetActorLocation();
	const FVector RelPos = CharPos - Config->WorldOrigin;
	const FIntVector CenterChunk = FVoxelCoordinates::WorldToChunk(RelPos, Config->ChunkSize, Config->VoxelSize);

	// The chunks to wait for: the grid across local up at the pawn's chunk layer and the chunk under its feet, in every kind
	// of world (G84).
	const FVoxelWorldBounds Bounds = ChunkMgr->GetWorldBounds();
	const TArray<FIntVector> WaitChunks = FVCTerrainQueryHelper::GetTerrainWaitChunks(*ChunkMgr, CharPos, TerrainWaitChunkRadius);
	TerrainWaitTotalChunks = WaitChunks.Num();
	PendingTerrainChunks.Empty();
	for (const FIntVector& ChunkCoord : WaitChunks)
	{
		if (ColMgr->HasCollision(ChunkCoord))
		{
			// Already ready — skip
			continue;
		}

		PendingTerrainChunks.Add(ChunkCoord);

		// Request collision with high priority so it's processed ASAP
		ColMgr->RequestCollision(ChunkCoord, 2000.f);
	}

	UE_LOG(LogVoxelCharacter, Log,
		TEXT("InitiateChunkBasedWait: Center chunk (%d,%d,%d), waiting for %d of %d chunks (a %dx%d grid and the chunk under the feet)%s"),
		CenterChunk.X, CenterChunk.Y, CenterChunk.Z,
		PendingTerrainChunks.Num(), TerrainWaitTotalChunks,
		2 * TerrainWaitChunkRadius + 1, 2 * TerrainWaitChunkRadius + 1,
		Bounds.Shape == EVoxelWorldBoundsShape::Shell ? TEXT(" (tangent plane)") : TEXT(""));

	if (PendingTerrainChunks.Num() == 0)
	{
		// All chunks already have collision — place immediately
		PlaceOnTerrainAndResume();
		return;
	}

	// Bind to the collision ready delegate
	CollisionReadyDelegateHandle = ColMgr->OnCollisionReady.AddUObject(
		this, &AVCCharacterBase::OnChunkCollisionReady);
}

void AVCCharacterBase::OnChunkCollisionReady(const FIntVector& ChunkCoord)
{
	if (!bIsWaitingForTerrain)
	{
		return;
	}

	const int32 Removed = PendingTerrainChunks.Remove(ChunkCoord);
	if (Removed > 0)
	{
		UE_LOG(LogVoxelCharacter, Log,
			TEXT("OnChunkCollisionReady: Chunk (%d,%d,%d) ready — %d remaining"),
			ChunkCoord.X, ChunkCoord.Y, ChunkCoord.Z, PendingTerrainChunks.Num());
	}

	if (PendingTerrainChunks.Num() == 0)
	{
		// All required chunks are ready — place character
		UE_LOG(LogVoxelCharacter, Log, TEXT("All terrain chunks ready — placing character."));

		// Unbind delegate now that we're done waiting
		if (UVoxelCollisionManager* ColMgr = CachedCollisionManager.Get())
		{
			ColMgr->OnCollisionReady.Remove(CollisionReadyDelegateHandle);
			CollisionReadyDelegateHandle.Reset();
		}

		PlaceOnTerrainAndResume();
	}
}

/** Seconds an exact-location resume waits for a floor close under the feet before taking a deeper one. */
static constexpr float ExactFloorGraceSeconds = 15.f;

/** The placement traces' responses: the WorldStatic channel's, with every pawn ignored (G244). */
static FCollisionResponseParams MakeGroundTraceResponse()
{
	FCollisionResponseParams Response;
	Response.CollisionResponse.SetResponse(ECC_Pawn, ECR_Ignore);
	return Response;
}

void AVCCharacterBase::PlaceOnTerrainAndResume()
{
	// The server's copy with no controller yet (G338): the game mode possesses a player's pawn after the spawn that began
	// its wait. Placed here, where the server has the ground already (a late player, a respawn), it walked at once while
	// its client still held its copy, and the hold below never saw a remote player. PossessedBy places it.
	if (ShouldAwaitController())
	{
		bIsWaitingForTerrain = true;
		bPlacementAwaitsController = true;
		bAwaitedController = true;
		UE_LOG(LogVoxelCharacter, Log, TEXT("%s: terrain ready on the server after %.1fs, before a controller holds the pawn; placing it once one does."),
			*GetName(), TerrainWaitElapsed);
		return;
	}

	// A remote player's pawn waits on the server for its client's own wait too: released before, the server's correction
	// moves the client's pawn, still frozen with its collision off, into walking over ground the client has not cooked
	// (G205). The tick keeps the wait (and its timeout); Server_ReportTerrainReady releases it.
	if (IsWaitingForOwningClientTerrain())
	{
		bIsWaitingForTerrain = true;
		if (!bLoggedOwningClientWait)
		{
			bLoggedOwningClientWait = true;
			UE_LOG(LogVoxelCharacter, Log, TEXT("%s: terrain ready on the server after %.1fs; waiting for the owning client's."),
				*GetName(), TerrainWaitElapsed);
		}
		return;
	}

	// Local up: +Z, or the radius on a planet (the movement component's gravity, set when the wait began).
	const FVector Up = FVCGravityFrame::GetUp(GetCharacterMovement());
	if (bResumeAtExactLocation)
	{
		// Look for a floor just below the feet; a surface trace from above would put a player saved
		// inside a dungeon on the terrain over it.
		const float CapsuleHalfHeight = GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		const FVector Feet = GetActorLocation() - Up * CapsuleHalfHeight;
		FCollisionQueryParams Params;
		Params.AddIgnoredActor(this);
		FHitResult Hit;
		const bool bFloor = GetWorld()->SweepSingleByChannel(Hit, Feet + Up * 20.f, Feet - Up * FloorProbeDistance,
			FQuat::Identity, ECC_WorldStatic, FCollisionShape::MakeSphere(20.f), Params, MakeGroundTraceResponse());
		// The saved spot stood ON a floor, so the real one is within a few units of the feet. A hit far
		// below is the voxel void under a dungeon whose tile floor has not streamed in yet: give the
		// tiles a grace period before accepting it.
		const float Drop = bFloor ? FVector::DotProduct(Feet - Hit.ImpactPoint, Up) : 0.f;
		const bool bFloorIsClose = bFloor && Drop <= 50.f;
		if (!bFloorIsClose && TerrainWaitElapsed < (bFloor ? ExactFloorGraceSeconds : TerrainWaitTimeout))
		{
			// Keep waiting (frozen, no collision); the tick polls again every second.
			bIsWaitingForTerrain = true;
			return;
		}
		bResumeAtExactLocation = false;
		PendingTerrainChunks.Empty();
		// No floor at all under the saved spot by the timeout: nothing will come (the spot is outside the world, or its
		// terrain never generates). Go to the respawn point instead of dropping into the void (WM-I4).
		if (!bFloor && RecoverFromMissingTerrain())
		{
			return;
		}
		SetActorEnableCollision(true);
		if (UCapsuleComponent* Capsule = GetCapsuleComponent())
		{
			Capsule->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		}
		if (bFloor)
		{
			SetActorLocation(Hit.ImpactPoint + Up * (CapsuleHalfHeight + 2.f));
			UE_LOG(LogVoxelCharacter, Log, TEXT("PlaceOnTerrainAndResume: resumed at the saved spot, floor %.0f below (%s)."),
				Drop, Hit.GetComponent() ? *Hit.GetComponent()->GetName() : TEXT("null"));
		}
		else
		{
			UE_LOG(LogVoxelCharacter, Warning, TEXT("PlaceOnTerrainAndResume: no floor under the saved spot after %.1fs — resuming anyway."), TerrainWaitElapsed);
		}
		GetCharacterMovement()->SetMovementMode(MOVE_Walking);
		bIsWaitingForTerrain = false;
		return;
	}

	// Re-enable collision on the actor and explicitly on the capsule
	SetActorEnableCollision(true);
	if (UCapsuleComponent* Capsule = GetCapsuleComponent())
	{
		Capsule->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	}

	// Sphere sweep downward (along local down: the radius on a planet) to find terrain surface (more robust than line
	// trace at a single point)
	const FVector SpawnPos = GetActorLocation();
	const FVector TraceStart = SpawnPos + Up * 50000.f;
	const FVector TraceEnd = SpawnPos - Up * 50000.f;
	const float SweepRadius = 50.f; // Small sphere to avoid exact-point misses on trimesh seams

	FCollisionQueryParams Params;
	Params.AddIgnoredActor(this);
	// The ground, never another pawn: a player released first at a shared spawn blocks the WorldStatic channel, and the
	// trace stood this one on its head, from where it fell off down the slope (G244).
	const FCollisionResponseParams IgnorePawns = MakeGroundTraceResponse();

	FHitResult Hit;
	const FCollisionShape SweepShape = FCollisionShape::MakeSphere(SweepRadius);
	bool bTraceHit = GetWorld()->SweepSingleByChannel(Hit, TraceStart, TraceEnd, FQuat::Identity, ECC_WorldStatic, SweepShape, Params, IgnorePawns);

	// Fallback: line trace without sweep
	if (!bTraceHit)
	{
		bTraceHit = GetWorld()->LineTraceSingleByChannel(Hit, TraceStart, TraceEnd, ECC_WorldStatic, Params, IgnorePawns);
	}

	if (bTraceHit)
	{
		const float CapsuleHalfHeight = GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		SetActorLocation(Hit.ImpactPoint + Up * CapsuleHalfHeight);

		UE_LOG(LogVoxelCharacter, Log,
			TEXT("PlaceOnTerrainAndResume: Trace HIT at (%.0f, %.0f, %.0f) — Component=%s — placed at Z=%.0f"),
			Hit.ImpactPoint.X, Hit.ImpactPoint.Y, Hit.ImpactPoint.Z,
			Hit.GetComponent() ? *Hit.GetComponent()->GetName() : TEXT("null"),
			GetActorLocation().Z);
	}
	else
	{
		UE_LOG(LogVoxelCharacter, Warning,
			TEXT("PlaceOnTerrainAndResume: Trace MISSED — character at (%.0f, %.0f, %.0f), World=%s%s"),
			SpawnPos.X, SpawnPos.Y, SpawnPos.Z,
			*GetWorld()->GetName(), bSpawnAtSea ? TEXT(" (at the sea's surface: swimming)") : TEXT(""));
		// Nothing under the pawn after the wait: go to the respawn point and wait there (WM-I4). Without one (or after
		// two tries) it falls, and falling out of the world respawns it. A spawn at the sea's surface (a planet without
		// land, G36) drops into the sea instead and swims.
		if (!bSpawnAtSea && RecoverFromMissingTerrain())
		{
			return;
		}
	}

	// Resume normal movement (upright in the gravity at the landing spot on a planet)
	if (UVCMovementComponent* VCMove = Cast<UVCMovementComponent>(GetCharacterMovement()); VCMove && VCMove->UpdatePlanetGravity())
	{
		VCMove->SnapUprightToGravity();
	}
	// At the sea's surface the pawn drops in and swims; on ground it walks.
	GetCharacterMovement()->SetMovementMode((bSpawnAtSea && !bTraceHit) ? MOVE_Falling : MOVE_Walking);
	bIsWaitingForTerrain = false;
	bSpawnAtSea = false;
	TerrainRecoveryAttempts = 0;

	UE_LOG(LogVoxelCharacter, Log,
		TEXT("Terrain ready — %s (role %d) at %s, ActorCollision=%s, CapsuleCollision=%s, MovementMode=%d"),
		*GetName(), static_cast<int32>(GetLocalRole()), *GetActorLocation().ToCompactString(),
		GetActorEnableCollision() ? TEXT("Enabled") : TEXT("DISABLED"),
		GetCapsuleComponent() ? (*StaticEnum<ECollisionEnabled::Type>()->GetNameStringByValue(static_cast<int64>(GetCapsuleComponent()->GetCollisionEnabled()))) : TEXT("?"),
		static_cast<int32>(GetCharacterMovement()->MovementMode.GetValue()));

	// The owning client tells the server its pawn has ground here (G205).
	ReportTerrainReadyToServer();
}

bool AVCCharacterBase::CanReportTerrainReady() const
{
	// The owning client's own pawn only, once a pawn; a pawn that became the client's after its wait (PawnClientRestart
	// after the placement) reports from Restart. One whose play has not begun has not waited yet (G338): its BeginPlay
	// begins the wait, whose placement reports.
	return !bReportedTerrainReady && !HasAuthority() && GetLocalRole() == ROLE_AutonomousProxy && !bIsWaitingForTerrain
		&& (HasActorBegunPlay() || CVarSpawnPlaceAfterPossession.GetValueOnGameThread() == 0);
}

void AVCCharacterBase::ReportTerrainReadyToServer()
{
	if (!CanReportTerrainReady())
	{
		return;
	}
	bReportedTerrainReady = true;
	Server_ReportTerrainReady();
}

// ---------------------------------------------------------------------------
// Leaving the world (world modes review WM-I4, KI14; WM-I5)
// ---------------------------------------------------------------------------

bool AVCCharacterBase::GetLastSafeLocation(FVector& OutLocation) const
{
	OutLocation = LastSafeLocation;
	return bHasLastSafeLocation;
}

bool AVCCharacterBase::ResolveRecoveryLocation(bool bAllowLastSafe, FVector& OutLocation) const
{
	if (bAllowLastSafe && bHasLastSafeLocation)
	{
		OutLocation = LastSafeLocation;
		return true;
	}
	const UVoxelChunkManager* ChunkMgr = UVoxelChunkManager::Find(GetWorld());
	const FVoxelWorldBounds Bounds = ChunkMgr ? ChunkMgr->GetWorldBounds() : FVoxelWorldBounds();
	const FVector Here = GetActorLocation();
	// A candidate must be inside the world and away from here: the point is to leave a spot with no terrain. (On a planet
	// distances are 3D: two points over each other in X and Y are on different sides of it.)
	const bool bShell = Bounds.Shape == EVoxelWorldBoundsShape::Shell;
	auto Usable = [&Bounds, &Here, ChunkMgr, bShell](const FVector& Candidate)
	{
		const float MinMove = ChunkMgr && ChunkMgr->GetConfiguration() ? ChunkMgr->GetConfiguration()->GetChunkWorldSize() : 4800.f;
		return Bounds.ContainsXY(Candidate.X, Candidate.Y)
			&& (bShell ? FVector::Dist(Candidate, Here) : FVector::Dist2D(Candidate, Here)) > MinMove;
	};

	FTransform RestPoint;
	if (const AVCPlayerState* PS = GetPlayerState<AVCPlayerState>(); PS && PS->GetRespawnPoint(RestPoint) && Usable(RestPoint.GetLocation()))
	{
		OutLocation = RestPoint.GetLocation();
		return true;
	}
	if (AGameModeBase* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode() : nullptr)
	{
		if (const AActor* Start = GetController() ? GameMode->FindPlayerStart(GetController()) : nullptr; Start && Usable(Start->GetActorLocation()))
		{
			OutLocation = Start->GetActorLocation();
			return true;
		}
	}
	if (ChunkMgr && ChunkMgr->GetConfiguration())
	{
		// The world's centre: an island's middle, a plane's origin; a planet's spawn point over its terrain (its centre is
		// inside it, SP-F4).
		OutLocation = bShell ? ChunkMgr->GetSpawnPosition()
			: (Bounds.IsBounded() ? Bounds.Center : ChunkMgr->GetConfiguration()->WorldOrigin);
		return true;
	}
	return false;
}

bool AVCCharacterBase::RecoverFromMissingTerrain()
{
	static constexpr int32 MaxRecoveries = 2;
	if (!HasAuthority() || TerrainRecoveryAttempts >= MaxRecoveries)
	{
		return false;
	}
	FVector Target;
	if (!ResolveRecoveryLocation(/*bAllowLastSafe=*/false, Target))
	{
		return false;
	}
	++TerrainRecoveryAttempts;
	UE_LOG(LogVoxelCharacter, Warning,
		TEXT("%s: no terrain under (%.0f, %.0f, %.0f) after %.1fs; moving to the respawn point (%.0f, %.0f, %.0f), try %d."),
		*GetName(), GetActorLocation().X, GetActorLocation().Y, GetActorLocation().Z, TerrainWaitElapsed,
		Target.X, Target.Y, Target.Z, TerrainRecoveryAttempts);
	if (AVCPlayerController* PC = Cast<AVCPlayerController>(GetController()))
	{
		PC->Client_ShowToast(NSLOCTEXT("VCCharacter", "NoGroundHere", "No ground here: moved to your respawn point"));
	}
	bResumeAtExactLocation = false;
	SetActorLocation(Target, false, nullptr, ETeleportType::TeleportPhysics);
	FreezeForTerrainWait();
	InitiateChunkBasedWait();
	return true;
}

void AVCCharacterBase::FellOutOfWorld(const UDamageType& DamageType)
{
	if (!HasAuthority())
	{
		return; // the server decides; the replicated pawn follows
	}
	// Out of the world in a seat (the car fell out): out of the seat first, then the path below as on foot (D298).
	ForceLeaveSeat();
	const bool bDead = CombatComponent && ICGFDamageableInterface::Execute_IsDead(CombatComponent);
	if (bIsCorpse || bDead || !GetController())
	{
		// A corpse, a body already dying, or no player: the engine default (destroy).
		Super::FellOutOfWorld(DamageType);
		return;
	}
	if (bFellOutOfWorld)
	{
		return;
	}
	bFellOutOfWorld = true;

	// Stop the fall and put the body back on the last ground it stood on inside the world, so the death, the corpse
	// and an at-death-location respawn all happen there.
	FVector Back;
	const bool bHasBack = ResolveRecoveryLocation(/*bAllowLastSafe=*/true, Back);
	if (UCharacterMovementComponent* Move = GetCharacterMovement())
	{
		Move->StopMovementImmediately();
	}
	if (bHasBack)
	{
		SetActorLocation(Back, false, nullptr, ETeleportType::TeleportPhysics);
	}
	UE_LOG(LogVoxelCharacter, Warning, TEXT("%s fell out of the world; dying and respawning (body back at %s)."),
		*GetName(), bHasBack ? *Back.ToCompactString() : TEXT("(nowhere known)"));
	if (AVCPlayerController* PC = Cast<AVCPlayerController>(GetController()))
	{
		PC->Client_ShowToast(NSLOCTEXT("VCCharacter", "FellOutOfWorld", "You fell out of the world"));
	}

	// Death through the combat pipeline, so the respawn, the item snapshot and the corpse follow as for any death.
	if (CombatComponent)
	{
		const FCGFDamageContext Fall = UVCCombatStatics::MakeDamageContext(nullptr, nullptr, 1.0e6f,
			CGFGameplayTags::Damage_Type_Pure, /*bIgnoreFaction=*/true);
		UVCCombatStatics::ApplyDamageToActor(this, Fall);
	}
	if (!(CombatComponent && ICGFDamageableInterface::Execute_IsDead(CombatComponent)))
	{
		// Could not die (no combat component, or immune): it is back on safe ground; let it carry on from there.
		bFellOutOfWorld = false;
		if (UCharacterMovementComponent* Move = GetCharacterMovement())
		{
			Move->SetMovementMode(MOVE_Falling);
		}
	}
}

void AVCCharacterBase::TickWorldSafety(float DeltaSeconds)
{
	// The world edge hint (every machine; the HUD only exists where the player is local).
	const UVCMovementComponent* Move = Cast<UVCMovementComponent>(GetCharacterMovement());
	const bool bNear = Move && Move->IsNearWorldEdge() && !bIsCorpse;
	if (bNear != bNearWorldEdge)
	{
		bNearWorldEdge = bNear;
		OnWorldEdgeChanged.Broadcast(bNear);
	}

	if (!HasAuthority() || bIsWaitingForTerrain || bIsCorpse || bFellOutOfWorld || !Move)
	{
		return;
	}

	SafeLocationTimer -= DeltaSeconds;
	if (SafeLocationTimer > 0.f)
	{
		return;
	}
	SafeLocationTimer = 0.25f;

	const UVoxelChunkManager* ChunkMgr = UVoxelChunkManager::Find(GetWorld());
	if (!ChunkMgr)
	{
		return;
	}
	const FVector Here = GetActorLocation();
	const FVoxelWorldBounds WorldBounds = ChunkMgr->GetWorldBounds();
	if (IsOutOfWorld(WorldBounds, Here, OutOfWorldDepth) && !(CombatComponent && ICGFDamageableInterface::Execute_IsDead(CombatComponent)))
	{
		// A planet: below its lowest terrain is toward the centre, and past its orbit ceiling is out too (SP-F5); a heightmap
		// world: below its lowest terrain (IsOutOfWorld, from a real terrain range only).
		if (WorldBounds.Shape == EVoxelWorldBoundsShape::Shell)
		{
			UE_LOG(LogVoxelCharacter, Warning, TEXT("%s is %.0f inside the planet's lowest terrain or past its orbit ceiling (%.0f from the centre): out of the world."),
				*GetName(), OutOfWorldDepth, FVector::Dist(Here, WorldBounds.Center));
		}
		else
		{
			UE_LOG(LogVoxelCharacter, Warning, TEXT("%s is %.0f below the world's lowest terrain: out of the world."), *GetName(), OutOfWorldDepth);
		}
		FellOutOfWorld(*GetDefault<UDamageType>());
		return;
	}
	if (Move->IsMovingOnGround() && ChunkMgr->IsInsideWorld(Here.X, Here.Y))
	{
		LastSafeLocation = Here;
		bHasLastSafeLocation = true;
	}
}

bool AVCCharacterBase::IsOutOfWorld(const FVoxelWorldBounds& Bounds, const FVector& Location, float Depth)
{
	if (Depth <= 0.f)
	{
		return false;
	}
	if (Bounds.Shape == EVoxelWorldBoundsShape::Shell)
	{
		const double Dist = FVector::Dist(Location, Bounds.Center);
		// Outside the orbit ceiling is out too (spherical Phase 6): flight and the orbit camera stay inside it.
		return Dist < static_cast<double>(Bounds.InnerRadius) - Depth || (Bounds.OrbitRadius > 0.0 && Dist > Bounds.OrbitRadius);
	}
	// Only from a real terrain range (a mode without one reports about +-1e9).
	return Bounds.MinZ > -1.0e6f && Location.Z < Bounds.MinZ - Depth;
}

void AVCCharacterBase::FaceRotation(FRotator NewControlRotation, float DeltaTime)
{
	// A seated body faces as its seat does; the view turns without it (D298).
	if (SeatRef.IsSet() || bSeatHeld)
	{
		return;
	}
	const UCharacterMovementComponent* Move = GetCharacterMovement();
	// A dodge or a roll holds the facing it started with (the sword moves plan, D170): its root motion runs along it, and
	// the server replays it that way, the view turned meanwhile or not (in first person both turn the body with it, G256).
	if (const UVCMovementComponent* VoxelMove = Cast<UVCMovementComponent>(Move); VoxelMove && VoxelMove->IsPlayingCapsuleMontage())
	{
		return;
	}
	if (!Move || !Move->HasCustomGravity())
	{
		Super::FaceRotation(NewControlRotation, DeltaTime);
		return;
	}
	if (!(bUseControllerRotationPitch || bUseControllerRotationYaw || bUseControllerRotationRoll))
	{
		return;
	}
	// In the gravity frame: take the components the flags ask for from the control rotation, keep the body upright
	// otherwise (APawn::FaceRotation does this in world space, which tilts the body on a planet).
	const FRotator Control = FVCGravityFrame::ToGravityRelative(Move, NewControlRotation);
	const FRotator Current = FVCGravityFrame::ToGravityRelative(Move, GetActorRotation());
	const FRotator Facing(
		bUseControllerRotationPitch ? Control.Pitch : 0.0,
		bUseControllerRotationYaw ? Control.Yaw : Current.Yaw,
		bUseControllerRotationRoll ? Control.Roll : 0.0);
	SetActorRotation(FVCGravityFrame::ToWorld(Move, Facing));
}
