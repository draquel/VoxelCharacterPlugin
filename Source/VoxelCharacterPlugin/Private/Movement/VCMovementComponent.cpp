// Copyright Daniel Raquel. All Rights Reserved.

#include "Movement/VCMovementComponent.h"
#include "Movement/VCReplicatedBase.h"
#include "Movement/VCTerrainQueryHelper.h"
#include "Movement/VCGravityFrame.h"
#include "AI/VCNPCCost.h"
#include "GameFramework/Character.h"
#include "Animation/AnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/PhysicsVolume.h"
#include "VoxelChunkManager.h"
#include "VoxelWaterLevels.h"
#include "VoxelCollisionManager.h"
#include "VoxelWorldConfiguration.h"
#include "VoxelMaterialRegistry.h"
#include "VoxelEditManager.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "Core/VCCharacterAttributeSet.h"
#include "AbilitySystemComponent.h"
#include "Core/VCGameplayTags.h"
#include "AbilitySystemInterface.h"
#include "Animation/VCActionAnimSet.h"
#include "Animation/VCActionMontageComponent.h"
#include "Animation/AnimMontage.h"
#include "Combat/VCCombatStatics.h"
#include "Tags/CGFGameplayTags.h"
#if WITH_WORLD_WEATHER
#include "WorldWeatherSubsystem.h"
#include "WorldWeatherMath.h"
#endif
#include "GameFramework/CharacterMovementReplication.h"

/** Whether the G338 change is on: vc.Spawn.PlaceAfterPossession, registered with the character (VCCharacterBase_Spawn.cpp). */
static bool PlacesAfterPossession()
{
	static IConsoleVariable* const Var = IConsoleManager::Get().FindConsoleVariable(TEXT("vc.Spawn.PlaceAfterPossession"));
	return Var == nullptr || Var->GetInt() != 0;
}

namespace
{
	TAutoConsoleVariable<int32> CVarTraceMoves(
		TEXT("vc.Net.TraceMoves"),
		0,
		TEXT("1 logs every networked move of a player's pawn on the client that sends it and the server that simulates it\n")
		TEXT("([VCMove] C / S, by the move's time stamp): the move's end, velocity and the inputs each machine reads for\n")
		TEXT("itself (the surface's friction scale, the wetness, the gait's values, the floor), to set beside the server's\n")
		TEXT("correction lines (p.NetShowCorrections 1, the same time stamp)."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarSplitLongFrames(
		TEXT("vc.Net.SplitLongFrames"),
		1,
		TEXT("How a networked client sends its own pawn's move for a frame longer than MaxMoveDeltaTime (0.125 s) (G337).\n")
		TEXT("1 (default): as several equal moves no longer than it, so the client covers the whole frame; a server that\n")
		TEXT("heard nothing for MAXCLIENTUPDATEINTERVAL (0.25 s) moves the pawn on by the whole silence itself, and before\n")
		TEXT("this a frame over about 0.25 s ended with a correction of the frame less 0.125 s of the walk (a meter after\n")
		TEXT("a frame of 0.3 s at a run). Every move is one the server accepts as before. 0: the engine's one move, clamped\n")
		TEXT("to 0.125 s while its time stamp advances by the whole frame. Read by the client only; for A/B runs."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarSwimSettingsOnEntry(
		TEXT("vc.Move.SwimSettingsOnEntry"),
		1,
		TEXT("1 (default): the swim's settings (MaxAcceleration from SwimmingMaxAcceleration, MaxSwimSpeed, Buoyancy,\n")
		TEXT("BrakingDecelerationSwimming) apply on every way into swimming (OnMovementModeChanged): the pawn's own water\n")
		TEXT("check, a server's correction, a simulated proxy's replicated mode. 0: only where the pawn's own water check\n")
		TEXT("switches the mode, the behaviour before G314 (a client put into swimming by a correction swam with the walk's\n")
		TEXT("acceleration and was corrected on nearly every swim move). For A/B runs; set it on every process."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarSwimSpeedAtOnce(
		TEXT("vc.Move.SwimSpeedAtOnce"),
		1,
		TEXT("How a change of the speed multiplier (the MoveSpeedMultiplier attribute: the cold, a slow) reaches a swimmer\n")
		TEXT("(G322, D206). 1 (default, D206 (b)): at once, from each move's own multiplier, as the walk's speeds take it.\n")
		TEXT("0: the swim keeps the multiplier its first move had until the pawn leaves the water, the feel of before G322.\n")
		TEXT("Under both a client and the server swim with the same one (the move's multiplier; the entry's, which a\n")
		TEXT("correction carries). For A/B runs; set it on every process."),
		ECVF_Default);

	/**
	 * Saved move carrying the sprint, swim-rise and walk keys and whether the held set's gait caps apply, so a client's
	 * predicted moves replay the same way (the gait table reads them, C4; the caps, the locomotion plan's L2); and the
	 * wind's state (G220): the air the move pushed with, sent to the server with it, and the drift and airborne time at
	 * its start (a combined move reverts to them) and at its end (a correction resumes from them).
	 */
	class FSavedMove_VC : public FSavedMove_Character
	{
	public:
		typedef FSavedMove_Character Super;

		uint8 bSavedWantsToSprint : 1;
		uint8 bSavedWantsToAscend : 1;
		uint8 bSavedWantsToWalk : 1;
		uint8 bSavedWantsClipGaitCaps : 1;

		/** The air the move pushed with (G220). */
		FVector SavedWindAir = FVector::ZeroVector;
		/** The speed multiplier the move ran with (G242). */
		float SavedSpeedMultiplier = 1.f;
		/** The wind's drift and airborne time before the move and after it. */
		FVCWindMoveState StartWind;
		FVCWindMoveState EndWind;

		virtual void Clear() override
		{
			Super::Clear();
			bSavedWantsToSprint = 0;
			bSavedWantsToAscend = 0;
			bSavedWantsToWalk = 0;
			bSavedWantsClipGaitCaps = 0;
			SavedWindAir = FVector::ZeroVector;
			SavedSpeedMultiplier = 1.f;
			StartWind = FVCWindMoveState();
			EndWind = FVCWindMoveState();
		}

		virtual uint8 GetCompressedFlags() const override
		{
			uint8 Flags = Super::GetCompressedFlags();
			if (bSavedWantsToSprint)
			{
				Flags |= FLAG_Custom_0;
			}
			if (bSavedWantsToAscend)
			{
				Flags |= FLAG_Custom_1;
			}
			if (bSavedWantsToWalk)
			{
				Flags |= FLAG_Custom_2;
			}
			if (bSavedWantsClipGaitCaps)
			{
				Flags |= FLAG_Custom_3;
			}
			return Flags;
		}

		virtual bool CanCombineWith(const FSavedMovePtr& NewMove, ACharacter* InCharacter, float MaxDelta) const override
		{
			const FSavedMove_VC* Other = static_cast<const FSavedMove_VC*>(NewMove.Get());
			if (bSavedWantsToSprint != Other->bSavedWantsToSprint || bSavedWantsToAscend != Other->bSavedWantsToAscend
				|| bSavedWantsToWalk != Other->bSavedWantsToWalk || bSavedWantsClipGaitCaps != Other->bSavedWantsClipGaitCaps
				|| SavedSpeedMultiplier != Other->SavedSpeedMultiplier)
			{
				return false;
			}
			return Super::CanCombineWith(NewMove, InCharacter, MaxDelta);
		}

		virtual void SetMoveFor(ACharacter* InCharacter, float InDeltaTime, FVector const& NewAccel, FNetworkPredictionData_Client_Character& ClientData) override
		{
			Super::SetMoveFor(InCharacter, InDeltaTime, NewAccel, ClientData);
			if (const UVCMovementComponent* Movement = Cast<UVCMovementComponent>(InCharacter->GetCharacterMovement()))
			{
				bSavedWantsToSprint = Movement->bWantsToSprint;
				bSavedWantsToAscend = Movement->bWantsToAscend;
				bSavedWantsToWalk = Movement->bWantsToWalk;
				bSavedWantsClipGaitCaps = Movement->bWantsClipGaitCaps;
				SavedWindAir = Movement->GetWindMoveState().Air;
				SavedSpeedMultiplier = Movement->GetMoveSpeedMultiplier();
			}
		}

		virtual void SetInitialPosition(ACharacter* InCharacter) override
		{
			Super::SetInitialPosition(InCharacter);
			if (const UVCMovementComponent* Movement = Cast<UVCMovementComponent>(InCharacter->GetCharacterMovement()))
			{
				StartWind = Movement->GetWindMoveState();
			}
		}

		virtual void CombineWith(const FSavedMove_Character* OldMove, ACharacter* InCharacter, APlayerController* PC, const FVector& OldStartLocation) override
		{
			Super::CombineWith(OldMove, InCharacter, PC, OldStartLocation);
			// The engine reverts the pawn to the pending move's start; the wind's drift and airborne time go back with it,
			// or the combined move would take the pending move's drift off a velocity that never had it (G220).
			if (UVCMovementComponent* Movement = Cast<UVCMovementComponent>(InCharacter->GetCharacterMovement()))
			{
				FVCWindMoveState Reverted = static_cast<const FSavedMove_VC*>(OldMove)->StartWind;
				Reverted.Air = SavedWindAir;
				Movement->SetWindMoveState(Reverted);
			}
		}

		virtual void PostUpdate(ACharacter* InCharacter, EPostUpdateMode PostUpdateMode) override
		{
			Super::PostUpdate(InCharacter, PostUpdateMode);
			if (const UVCMovementComponent* Movement = Cast<UVCMovementComponent>(InCharacter->GetCharacterMovement()))
			{
				EndWind = Movement->GetWindMoveState();
			}
		}

		virtual void PrepMoveFor(ACharacter* InCharacter) override
		{
			Super::PrepMoveFor(InCharacter);
			if (UVCMovementComponent* Movement = Cast<UVCMovementComponent>(InCharacter->GetCharacterMovement()))
			{
				Movement->bWantsToSprint = bSavedWantsToSprint;
				Movement->bWantsToAscend = bSavedWantsToAscend;
				Movement->bWantsToWalk = bSavedWantsToWalk;
				Movement->bWantsClipGaitCaps = bSavedWantsClipGaitCaps;
				// A replay pushes with the air the move was sent with, not the read at the time of the replay.
				Movement->SetMoveWindAir(SavedWindAir);
				// And with the speed multiplier it was made with, not the one replicated since (G242).
				Movement->SetMoveSpeedMultiplier(SavedSpeedMultiplier);
			}
		}
	};

	/**
	 * The move data sent to the server: the engine's, the move's air (G220), a bit when calm, three int16 when not, and
	 * the move's speed multiplier (G242), a bit when 1, a float when not.
	 */
	struct FVCNetworkMoveData : public FCharacterNetworkMoveData
	{
		typedef FCharacterNetworkMoveData Super;

		FVector WindAir = FVector::ZeroVector;
		float SpeedMultiplier = 1.f;

		virtual void ClientFillNetworkMoveData(const FSavedMove_Character& ClientMove, ENetworkMoveType MoveType) override
		{
			Super::ClientFillNetworkMoveData(ClientMove, MoveType);
			WindAir = static_cast<const FSavedMove_VC&>(ClientMove).SavedWindAir;
			SpeedMultiplier = static_cast<const FSavedMove_VC&>(ClientMove).SavedSpeedMultiplier;
		}

		virtual bool Serialize(UCharacterMovementComponent& CharacterMovement, FArchive& Ar, UPackageMap* PackageMap, ENetworkMoveType MoveType) override
		{
			Super::Serialize(CharacterMovement, Ar, PackageMap, MoveType);
			uint8 bHasAir = Ar.IsSaving() && !WindAir.IsZero() ? 1 : 0;
			Ar.SerializeBits(&bHasAir, 1);
			if (bHasAir)
			{
				// QuantizeWindAir keeps every axis a whole number within an int16, so this is lossless.
				int16 X = static_cast<int16>(WindAir.X), Y = static_cast<int16>(WindAir.Y), Z = static_cast<int16>(WindAir.Z);
				Ar << X << Y << Z;
				WindAir = FVector(X, Y, Z);
			}
			else
			{
				WindAir = FVector::ZeroVector;
			}
			uint8 bHasSpeed = Ar.IsSaving() && SpeedMultiplier != 1.f ? 1 : 0;
			Ar.SerializeBits(&bHasSpeed, 1);
			if (bHasSpeed)
			{
				Ar << SpeedMultiplier;
			}
			else
			{
				SpeedMultiplier = 1.f;
			}
			return !Ar.IsError();
		}
	};

	struct FVCNetworkMoveDataContainer : public FCharacterNetworkMoveDataContainer
	{
		FVCNetworkMoveData Moves[3];

		FVCNetworkMoveDataContainer()
		{
			NewMoveData = &Moves[0];
			PendingMoveData = &Moves[1];
			OldMoveData = &Moves[2];
		}
	};

	/**
	 * The server's move response: the engine's, with a correction's base left out when no client can resolve it (the
	 * terrain's collision, which each machine cooks for itself; G221). bHasBase stays, so the client takes the base for
	 * unresolved and stands on its own floor where the correction puts it, as it did when the reference failed to
	 * resolve; the server no longer logs the reference it could not send. A base the position is relative to is kept.
	 * A correction also carries the swim's entry multiplier at its move (G322): a bit for none (not swimming, or before
	 * the swim's first move), a bit for 1, else the float; and, first, a bit for a strike's flight (vehicle P5c).
	 */
	struct FVCMoveResponseDataContainer : public FCharacterMoveResponseDataContainer
	{
		/** The server's SwimEntrySpeedMultiplier at the corrected move (below 0: none). */
		float SwimEntrySpeedMultiplier = -1.f;
		/** Whether the server's pawn was in a strike's flight at the corrected move (UVCMovementComponent::IsInStrikeFlight). */
		bool bStrikeFlight = false;

		virtual bool Serialize(UCharacterMovementComponent& CharacterMovement, FArchive& Ar, UPackageMap* PackageMap) override
		{
			const bool bBase = FCharacterMoveResponseDataContainer::Serialize(CharacterMovement, Ar, PackageMap);
			if (IsCorrection())
			{
				uint8 bFlight = bStrikeFlight ? 1 : 0;
				Ar.SerializeBits(&bFlight, 1);
				bStrikeFlight = bFlight != 0;
				uint8 bHasSwimEntry = SwimEntrySpeedMultiplier >= 0.f ? 1 : 0;
				Ar.SerializeBits(&bHasSwimEntry, 1);
				if (bHasSwimEntry)
				{
					uint8 bOne = SwimEntrySpeedMultiplier == 1.f ? 1 : 0;
					Ar.SerializeBits(&bOne, 1);
					if (bOne)
					{
						SwimEntrySpeedMultiplier = 1.f;
					}
					else
					{
						Ar << SwimEntrySpeedMultiplier;
					}
				}
				else if (Ar.IsLoading())
				{
					SwimEntrySpeedMultiplier = -1.f;
				}
			}
			return bBase && !Ar.IsError();
		}

		virtual void ServerFillResponseData(const UCharacterMovementComponent& CharacterMovement, const FClientAdjustment& PendingAdjustment) override
		{
			FCharacterMoveResponseDataContainer::ServerFillResponseData(CharacterMovement, PendingAdjustment);
			const UVCMovementComponent* VCMovement = Cast<UVCMovementComponent>(&CharacterMovement);
			SwimEntrySpeedMultiplier = IsCorrection() && VCMovement ? VCMovement->GetCorrectionSwimEntrySpeedMultiplier() : -1.f;
			bStrikeFlight = IsCorrection() && VCMovement && VCMovement->GetCorrectionStrikeFlight();
			if (IsCorrection() && !ClientAdjustment.bBaseRelativePosition && FVCReplicatedBase::IsEnabled())
			{
				PRAGMA_DISABLE_DEPRECATION_WARNINGS
				if (!FVCReplicatedBase::IsResolvableByClients(ClientAdjustment.NewMovementBasePhysicsObjectOwner.Get())
					|| !FVCReplicatedBase::IsResolvableByClients(static_cast<const UPrimitiveComponent*>(ClientAdjustment.NewBase)))
				{
					ClientAdjustment.NewMovementBasePhysicsObjectOwner = nullptr;
					ClientAdjustment.NewBase = nullptr;
					ClientAdjustment.NewBaseBoneName = NAME_None;
				}
				PRAGMA_ENABLE_DEPRECATION_WARNINGS
			}
		}
	};

	class FNetworkPredictionData_Client_VC : public FNetworkPredictionData_Client_Character
	{
	public:
		explicit FNetworkPredictionData_Client_VC(const UCharacterMovementComponent& ClientMovement)
			: FNetworkPredictionData_Client_Character(ClientMovement)
		{
		}

		virtual FSavedMovePtr AllocateNewMove() override
		{
			return FSavedMovePtr(new FSavedMove_VC());
		}
	};
}
#include "VoxelEditTypes.h"
#include "VoxelCharacterPlugin.h"
#include "GameplayEffectTypes.h"

UVCMovementComponent::UVCMovementComponent()
{
	SetIsReplicatedByDefault(true);

	// The move data carries the wind's air to the server (G220).
	WindMoveDataContainer = MakeUnique<FVCNetworkMoveDataContainer>();
	SetNetworkMoveDataContainer(*WindMoveDataContainer);
	// A correction names no base a client cannot resolve (G221).
	BaseMoveResponseDataContainer = MakeUnique<FVCMoveResponseDataContainer>();
	SetMoveResponseDataContainer(*BaseMoveResponseDataContainer);

	// Third-person defaults: character faces movement direction
	bOrientRotationToMovement = true;
	RotationRate = FRotator(0.f, 500.f, 0.f);

	// --- Voxel terrain movement defaults ---
	// These compensate for trimesh collision characteristics:
	// - Triangle edges at voxel boundaries create small geometric lips
	// - Double-sided trimesh normals can be slightly off at seams
	// - Cubic mode has full-voxel-height steps (VoxelSize, default 100)
	// - LOD 1 collision produces coarser geometry with larger lips
	MaxStepHeight = 50.f;   // Handles trimesh edge artifacts; full voxel steps require jumping
	SetWalkableFloorAngle(55.f);
	bUseFlatBaseForFloorChecks = true;
	bMaintainHorizontalGroundVelocity = true;
	bAlwaysCheckFloor = true;  // Force floor checks every frame (no caching)
	PerchRadiusThreshold = 0.f;
	PerchAdditionalHeight = 0.f;

	// --- Braking / friction defaults for voxel terrain ---
	// Default BrakingDecelerationWalking (2048) is too low — character slides.
	// Combined with a dedicated braking friction, this gives snappy stops on terrain.
	BrakingDecelerationWalking = 4096.f;
	BrakingFrictionFactor = 3.f;
	bUseSeparateBrakingFriction = true;
	BrakingFriction = 1.f;

	// --- Crouch (QA R10): a slow, low walk; later the hook for being harder to spot ---
	NavAgentProps.bCanCrouch = true;
	MaxWalkSpeedCrouched = 150.f;
	bCanWalkOffLedgesWhenCrouching = true;

	// --- Swimming defaults ---
	BrakingDecelerationSwimming = 600.f;
	Buoyancy = 1.0f;
	NavAgentProps.bCanSwim = true;
}

void UVCMovementComponent::BeginPlay()
{
	Super::BeginPlay();
	BaseMaxWalkSpeed = MaxWalkSpeed;
	BaseMaxAcceleration = MaxAcceleration;
	ApplySessionTableOverride();

	// Subscribe to chunk edit events for terrain cache invalidation
	if (UVoxelChunkManager* ChunkMgr = UVoxelChunkManager::Find(GetWorld()))
	{
		if (UVoxelEditManager* EditMgr = ChunkMgr->GetEditManager())
		{
			EditMgr->OnChunkEdited.AddUObject(this, &UVCMovementComponent::OnVoxelChunkModified);
		}
	}
	TryBindCollisionReady();
}

// ---------------------------------------------------------------------------
// Tick
// ---------------------------------------------------------------------------

void UVCMovementComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	// The NPCs' movement cost (FVCNPCCost, G73): pawns no player controls.
	TOptional<FVCNPCCostScope> NPCCost;
	if (PawnOwner && !PawnOwner->IsPlayerControlled())
	{
		NPCCost.Emplace(FVCNPCCost::Get().MoveSeconds);
		++FVCNPCCost::Get().MoveTicks;
	}

	// Track grounded state before movement update (for floor grace logic)
	bWasGroundedLastFrame = IsMovingOnGround();

	// The voxel world can finish initialising after this pawn's BeginPlay: keep trying to bind, once a second.
	if (!bBoundCollisionReady)
	{
		CollisionBindRetryTimer -= DeltaTime;
		if (CollisionBindRetryTimer <= 0.f)
		{
			CollisionBindRetryTimer = 1.f;
			TryBindCollisionReady();
		}
	}

	// Sprint gate (every machine, from the replicated stamina): out of breath at zero until it refills a little.
	const float Stamina = GetOwnerStamina();
	if (Stamina >= 0.f)
	{
		if (Stamina <= 0.5f)
		{
			bSprintExhausted = true;
		}
		else if (Stamina >= SprintResumeStamina)
		{
			bSprintExhausted = false;
		}
	}
	if (CharacterOwner && CharacterOwner->HasAuthority())
	{
		TickStamina(DeltaTime);
		TickBreath(DeltaTime);
	}

	// Decay floor grace timer
	if (FloorGraceTimer > 0.f)
	{
		FloorGraceTimer -= DeltaTime;
	}

	// Track how long since a real floor was found (incremented each frame,
	// reset to 0 in FindFloor when actual floor detected)
	TimeSinceLastRealFloor += DeltaTime;

	// Refresh terrain cache periodically
	TerrainContextCacheTimer += DeltaTime;
	if (TerrainContextCacheTimer >= TerrainCacheDuration)
	{
		TerrainContextCacheTimer = 0.f;
		UpdateVoxelTerrainContext();
		RefreshWorldBounds();
		RefreshBlockStepHeight();
	}

	// World edge band (WM-I5): every machine, from the position, for the HUD hint.
	if (bHasWorldBounds && UpdatedComponent)
	{
		ApplyWorldEdgePushBack(CachedWorldBounds, UpdatedComponent->GetComponentLocation(), FVector::ZeroVector, 0.f,
			WorldEdgePushBackDistance, WorldEdgePushBackSpeed, WorldEdgeProximity);
	}
	else
	{
		WorldEdgeProximity = 0.f;
	}

	// The air a move pushes with (G220): from this machine's read wherever this machine moves the pawn itself
	// (standalone, a listen server's own pawn, NPCs, a simulated proxy's extrapolation). A locally controlled client
	// takes it in ReplicateMoveToServer and the server, for a client's pawn, from the move data (MoveAutonomous).
	const bool bServesClientMoves = CharacterOwner && CharacterOwner->GetLocalRole() == ROLE_Authority && CharacterOwner->IsPlayerControlled()
		&& !CharacterOwner->IsLocallyControlled();
	if (CharacterOwner && CharacterOwner->GetLocalRole() != ROLE_AutonomousProxy && !bServesClientMoves)
	{
		MoveWindAir = ReadWindAir();
	}

	// A simulated proxy runs no moves: it takes a montage's root motion only while it stands, by its speed (D106).
	if (CharacterOwner && CharacterOwner->GetLocalRole() == ROLE_SimulatedProxy)
	{
		const FVector Up = FVCGravityFrame::GetUp(this);
		ApplyMontageRootMotionMode((Velocity - Up * FVector::DotProduct(Velocity, Up)).SizeSquared() > FMath::Square(50.f));
	}

	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
}

// ---------------------------------------------------------------------------
// World edge (world modes review WM-I5, decision D9)
// ---------------------------------------------------------------------------

void UVCMovementComponent::RefreshWorldBounds()
{
	if (bHasWorldBounds)
	{
		return;
	}
	if (const UVoxelChunkManager* ChunkMgr = UVoxelChunkManager::Find(GetWorld()))
	{
		CachedWorldBounds = ChunkMgr->GetWorldBounds();
		bHasWorldBounds = true;
		bPlanetGravity = CachedWorldBounds.Shape == EVoxelWorldBoundsShape::Shell;
	}
}

// ---------------------------------------------------------------------------
// Block steps (world modes review WM-C7, decision D29)
// ---------------------------------------------------------------------------

void UVCMovementComponent::RefreshBlockStepHeight()
{
	if (bBlockStepResolved)
	{
		return;
	}
	const UVoxelChunkManager* ChunkMgr = UVoxelChunkManager::Find(GetWorld());
	const UVoxelWorldConfiguration* Config = ChunkMgr ? ChunkMgr->GetConfiguration() : nullptr;
	if (!ChunkMgr || !ChunkMgr->IsInitialized() || !Config)
	{
		return; // the voxel world is not up yet: try again at the next terrain refresh
	}
	bBlockStepResolved = true;
	// A cubic world's ground is blocks a voxel high: step one, as the surface navigation does, and leave two to be a wall.
	if (bStepUpOneBlock && ChunkMgr->IsBlockSurface())
	{
		MaxStepHeight = GetBlockStepHeight(Config->VoxelSize, BlockStepMargin);
		bSteppingBlocks = true;
		UE_LOG(LogVoxelCharacter, Log, TEXT("%s: cubic world, stepping one block (MaxStepHeight %.0f)."), *GetNameSafe(GetOwner()), MaxStepHeight);
	}
}

// ---------------------------------------------------------------------------
// Planet gravity (spherical SP-F1; WORLD_MODES_REVIEW_PLAN.md §17, WM-W1)
// ---------------------------------------------------------------------------

FVector UVCMovementComponent::ComputePlanetGravityDirection(const FVector& Location, const FVector& Centre, const FVector& Fallback)
{
	const FVector ToCentre = Centre - Location;
	return ToCentre.IsNearlyZero() ? Fallback : ToCentre.GetSafeNormal();
}

bool UVCMovementComponent::UpdatePlanetGravity()
{
	RefreshWorldBounds();
	if (!bPlanetGravity || !UpdatedComponent)
	{
		return false;
	}
	// The world mode's up is the direction from the centre (FSphericalPlanetWorldMode::GetUpVector); gravity is its
	// opposite. The engine ignores changes under about 1e-4 (25 uu of walking on a 250,000 uu planet).
	SetGravityDirection(ComputePlanetGravityDirection(UpdatedComponent->GetComponentLocation(), CachedWorldBounds.Center,
		GetGravityDirection()));
	return true;
}

void UVCMovementComponent::SnapUprightToGravity()
{
	// On a planet also where its gravity is the engine's default (exactly -Z, over the north pole): a body brought there
	// tilted (a teleport from elsewhere on the planet) is levelled too (spherical Phase 6). GetYawRotation keeps only the
	// yaw for the default gravity.
	if (!CharacterOwner || !(HasCustomGravity() || bPlanetGravity))
	{
		return;
	}
	CharacterOwner->SetActorRotation(FVCGravityFrame::GetYawRotation(this, CharacterOwner->GetActorRotation()), ETeleportType::TeleportPhysics);
}

void UVCMovementComponent::PerformMovement(float DeltaTime)
{
	// Every simulated move (the server's replay of a client move, the client's prediction and its replays, standalone,
	// NPCs) starts from the gravity at its own position, so prediction and authority agree with no new replicated state;
	// simulated proxies take the engine's replicated gravity direction.
	UpdatePlanetGravity();
	// The speed multiplier of the move (G242): this machine's own where it moves the pawn itself; a locally controlled
	// client takes it in ReplicateMoveToServer (a replay from the saved move) and the server, for a client's pawn, from
	// the move data (MoveAutonomous).
	const bool bServesClientMoves = CharacterOwner && CharacterOwner->GetLocalRole() == ROLE_Authority && CharacterOwner->IsPlayerControlled()
		&& !CharacterOwner->IsLocallyControlled();
	if (CharacterOwner && CharacterOwner->GetLocalRole() != ROLE_AutonomousProxy && !bServesClientMoves)
	{
		MoveSpeedMultiplier = GASSpeedMultiplier;
	}
	// The swim's speed from the move's multiplier or the swim's entry one, by the same rule on every machine (G322).
	if (MovementMode == MOVE_Swimming)
	{
		UpdateSwimSpeed();
	}
	// The gait table's values for this move, from the saved-move state and the rotation mode both sides hold (C4).
	ApplyGaitTable();
	// A montage's root motion only while the move has no input (D106), decided from the move itself.
	ApplyMontageRootMotionMode(!Acceleration.IsNearlyZero());
	// The time in the air, once a move by the move's own time (G220): CalcVelocity runs per substep, and twice a substep
	// in a fall with limited air control, which counted the same time more than once.
	WindAirborneSeconds = IsFalling() ? WindAirborneSeconds + FMath::Max(DeltaTime, 0.f) : 0.f;
	Super::PerformMovement(DeltaTime);
}

int32 UVCMovementComponent::PlanClientMovePieces(float FrameSeconds, float MaxMoveSeconds, bool bSplit, TArray<float, TInlineAllocator<MaxClientMovePieces>>& OutPieces)
{
	OutPieces.Reset();
	if (!bSplit || MaxMoveSeconds <= 0.f || FrameSeconds <= MaxMoveSeconds)
	{
		OutPieces.Add(FrameSeconds);
		return 1;
	}
	// Equal pieces, each under the longest move: a piece of exactly MaxMoveSeconds could come out a rounding over it
	// from the time stamps' difference (UpdateTimeStampAndDeltaTime) and be clamped.
	const int32 Count = FMath::Min(FMath::CeilToInt(FrameSeconds / MaxMoveSeconds), MaxClientMovePieces);
	const float Piece = FrameSeconds / static_cast<float>(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		OutPieces.Add(Piece);
	}
	return Count;
}

bool UVCMovementComponent::SplitsLongFrames()
{
	return CVarSplitLongFrames.GetValueOnGameThread() != 0;
}

void UVCMovementComponent::ControlledCharacterMove(const FVector& InputVector, float DeltaSeconds)
{
	// A networked client's own pawn only: the server, a listen host's own pawn and a standalone game simulate the whole
	// frame in one PerformMovement already.
	const bool bNetworkedClient = CharacterOwner && CharacterOwner->GetLocalRole() == ROLE_AutonomousProxy && IsNetMode(NM_Client);
	const FNetworkPredictionData_Client_Character* ClientData = bNetworkedClient ? GetPredictionData_Client_Character() : nullptr;
	if (!ClientData)
	{
		Super::ControlledCharacterMove(InputVector, DeltaSeconds);
		return;
	}
	const UWorld* World = GetWorld();
	const float MaxMove = ClientData->MaxMoveDeltaTime * (World ? CharacterOwner->GetActorTimeDilation(*World) : 1.f);
	TArray<float, TInlineAllocator<MaxClientMovePieces>> Pieces;
	const int32 Count = PlanClientMovePieces(DeltaSeconds, MaxMove, SplitsLongFrames(), Pieces);
	if (Count > 1 && CVarTraceMoves.GetValueOnGameThread() != 0)
	{
		UE_LOG(LogVoxelCharacter, Log, TEXT("[VCMove] %s: a frame of %.4f s sent as %d moves of %.4f s (G337)"),
			*CharacterOwner->GetName(), DeltaSeconds, Count, Pieces[0]);
	}
	// Each piece is the engine's own move (the jump input checked for it, the acceleration from the frame's input, the
	// move saved and sent), as the server simulates each move it receives and as a correction's replay does.
	for (const float Piece : Pieces)
	{
		// A move can end the pawn (out of the world's bounds): no further piece then.
		if (!HasValidData())
		{
			break;
		}
		Super::ControlledCharacterMove(InputVector, Piece);
	}
}

void UVCMovementComponent::ReplicateMoveToServer(float DeltaTime, const FVector& NewAcceleration)
{
	// This move's air from this machine's read; the saved move keeps it and the move data sends it (G220).
	MoveWindAir = ReadWindAir();
	// And the speed multiplier from the attribute as this machine has it (G242).
	MoveSpeedMultiplier = GASSpeedMultiplier;
	Super::ReplicateMoveToServer(DeltaTime, NewAcceleration);
	if (CVarTraceMoves.GetValueOnGameThread() != 0)
	{
		const FNetworkPredictionData_Client_Character* ClientData = GetPredictionData_Client_Character();
		if (ClientData && ClientData->SavedMoves.Num() > 0)
		{
			const FSavedMovePtr& Move = ClientData->SavedMoves.Last();
			TraceMove(TEXT("C"), Move->TimeStamp, Move->DeltaTime);
		}
	}
}

void UVCMovementComponent::TraceMove(const TCHAR* Side, float TimeStamp, float DeltaTime) const
{
	if (!UpdatedComponent || !CharacterOwner)
	{
		return;
	}
	const FHitResult& Floor = CurrentFloor.HitResult;
	UE_LOG(LogVoxelCharacter, Log,
		TEXT("[VCMove] %s %s t=%.4f dt=%.4f loc=(%.2f,%.2f,%.2f) vel=(%.2f,%.2f,%.2f) acc=(%.1f,%.1f) mode=%d fric=%.3f scale=%.4f wet=%.4f surf=%d maxspd=%.2f maxacc=%.1f brake=%.1f air=(%.0f,%.0f) floor=%s z=%.2f n=%.4f swim=%.4f mult=%.4f"),
		Side, *CharacterOwner->GetName(), TimeStamp, DeltaTime,
		UpdatedComponent->GetComponentLocation().X, UpdatedComponent->GetComponentLocation().Y, UpdatedComponent->GetComponentLocation().Z,
		Velocity.X, Velocity.Y, Velocity.Z, Acceleration.X, Acceleration.Y, static_cast<int32>(MovementMode.GetValue()),
		GroundFriction, GroundFrictionScale, CachedWeatherWetness, static_cast<int32>(CurrentSurfaceType), MaxWalkSpeed, MaxAcceleration,
		BrakingDecelerationWalking, MoveWindAir.X, MoveWindAir.Y, *GetNameSafe(Floor.GetComponent()), Floor.ImpactPoint.Z, Floor.ImpactNormal.Z,
		MaxSwimSpeed, MoveSpeedMultiplier);
}

void UVCMovementComponent::MoveAutonomous(float ClientTimeStamp, float DeltaTime, uint8 CompressedFlags, const FVector& NewAccel)
{
	// The server simulates a client's move with the air the client pushed with, inside the envelope of its own read
	// (G220, D-CR16). A client's replay takes the saved move's air in PrepMoveFor instead.
	if (CharacterOwner && CharacterOwner->GetLocalRole() == ROLE_Authority)
	{
		if (const FVCNetworkMoveData* MoveData = static_cast<const FVCNetworkMoveData*>(GetCurrentNetworkMoveData()))
		{
			bool bClamped = false;
			MoveWindAir = ClampClientWindAir(MoveData->WindAir, CachedWeatherMeanWind, CachedWeatherGustiness, WindClientTolerance, WindClientSlackFloor, bClamped);
			if (bClamped)
			{
				UE_LOG(LogVoxelCharacter, Verbose, TEXT("%s: the client's wind air %s is outside the server's envelope (mean %s, gustiness %.2f); clamped to %s."),
					*GetNameSafe(CharacterOwner), *MoveData->WindAir.ToCompactString(), *CachedWeatherMeanWind.ToCompactString(), CachedWeatherGustiness,
					*MoveWindAir.ToCompactString());
			}
			// The speed multiplier the client moved with, when it is the server's or the value the server replaced a
			// moment ago: a gameplay effect on the speed is applied here a trip before the client has it (G242).
			bool bRejected = false;
			const UWorld* World = GetWorld();
			const double SinceChange = World && GASSpeedMultiplierChangedSeconds >= 0.0 ? World->GetTimeSeconds() - GASSpeedMultiplierChangedSeconds : -1.0;
			MoveSpeedMultiplier = ResolveClientSpeedMultiplier(MoveData->SpeedMultiplier, GASSpeedMultiplier, PreviousGASSpeedMultiplier, SinceChange,
				SpeedMultiplierClientGrace, bRejected);
			if (bRejected)
			{
				UE_LOG(LogVoxelCharacter, Verbose, TEXT("%s: the client's speed multiplier %.3f is neither the server's %.3f nor its previous %.3f within %.2f s; the server's used."),
					*GetNameSafe(CharacterOwner), MoveData->SpeedMultiplier, GASSpeedMultiplier, PreviousGASSpeedMultiplier, SpeedMultiplierClientGrace);
			}
		}
	}
	Super::MoveAutonomous(ClientTimeStamp, DeltaTime, CompressedFlags, NewAccel);
	if (CVarTraceMoves.GetValueOnGameThread() != 0 && CharacterOwner && CharacterOwner->GetLocalRole() == ROLE_Authority)
	{
		TraceMove(TEXT("S"), ClientTimeStamp, DeltaTime);
	}
}

void UVCMovementComponent::OnClientCorrectionReceived(FNetworkPredictionData_Client_Character& ClientData, float TimeStamp, FVector NewLocation, FVector NewVelocity,
	FMovementBaseInterfaceData* NewMovementBaseInterfaceData, FName NewBaseBoneName, bool bHasBase, bool bBaseRelativePosition, uint8 ServerMovementMode,
	FVector ServerGravityDirection)
{
	Super::OnClientCorrectionReceived(ClientData, TimeStamp, NewLocation, NewVelocity, NewMovementBaseInterfaceData, NewBaseBoneName, bHasBase,
		bBaseRelativePosition, ServerMovementMode, ServerGravityDirection);
	// The response is a correction this machine takes: its swim entry multiplier follows (ClientHandleMoveResponse, G322).
	bSwimCorrectionTaken = true;
	// The server's velocity after the acknowledged move carries that move's drift: the replay takes it off from there,
	// so the drift and the airborne time resume from the move's end, not from this machine's latest tick (G220).
	if (const FSavedMove_VC* Acked = static_cast<const FSavedMove_VC*>(ClientData.LastAckedMove.Get()))
	{
		FVCWindMoveState State = Acked->EndWind;
		State.Air = MoveWindAir;
		SetWindMoveState(State);
	}
}

FVCWindMoveState UVCMovementComponent::GetWindMoveState() const
{
	FVCWindMoveState State;
	State.Air = MoveWindAir;
	State.Drift = WindDrift;
	State.AirborneSeconds = WindAirborneSeconds;
	return State;
}

void UVCMovementComponent::SetWindMoveState(const FVCWindMoveState& State)
{
	MoveWindAir = State.Air;
	WindDrift = State.Drift;
	WindAirborneSeconds = State.AirborneSeconds;
}

FVector UVCMovementComponent::ReadWindAir() const
{
	return QuantizeWindAir(CachedWeatherWind * FMath::Clamp(CachedWeatherExposure, 0.f, 1.f));
}

FVector UVCMovementComponent::QuantizeWindAir(const FVector& Air)
{
	auto Axis = [](double V)
	{
		return static_cast<double>(FMath::Clamp(FMath::RoundToInt32(V), static_cast<int32>(MIN_int16), static_cast<int32>(MAX_int16)));
	};
	return FVector(Axis(Air.X), Axis(Air.Y), Axis(Air.Z));
}

float UVCMovementComponent::ResolveClientSpeedMultiplier(float ClientMultiplier, float Current, float Previous, double SecondsSinceChange, float Grace, bool& bOutRejected)
{
	bOutRejected = false;
	if (FMath::IsNearlyEqual(ClientMultiplier, Current, 1.0e-4f))
	{
		return ClientMultiplier;
	}
	if (SecondsSinceChange >= 0.0 && SecondsSinceChange <= Grace && FMath::IsNearlyEqual(ClientMultiplier, Previous, 1.0e-4f))
	{
		return ClientMultiplier;
	}
	bOutRejected = true;
	return Current;
}

FVector UVCMovementComponent::ClampClientWindAir(const FVector& ClientAir, const FVector& MeanWind, float Gustiness, float Tolerance, float SlackFloor, bool& bOutClamped)
{
	const double Mean = MeanWind.Size();
	const double Slack = Mean * FMath::Max(Tolerance, 0.f) + FMath::Max(SlackFloor, 0.f);
	const FVector Dir = Mean > UE_KINDA_SMALL_NUMBER ? MeanWind / Mean : FVector::ZeroVector;
	const double Along = FVector::DotProduct(ClientAir, Dir);
	const FVector Across = ClientAir - Dir * Along;
	const double MaxAlong = Mean * (1.0 + FMath::Clamp(Gustiness, 0.f, 1.f)) + Slack;
	bOutClamped = Along < -Slack || Along > MaxAlong || Across.SizeSquared() > Slack * Slack;
	if (!bOutClamped)
	{
		// As sent, bit for bit: the client simulated with exactly this.
		return ClientAir;
	}
	return Dir * FMath::Clamp(Along, -Slack, MaxAlong) + Across.GetClampedToMaxSize(Slack);
}

bool UVCMovementComponent::IsPlayingCapsuleMontage() const
{
	const USkeletalMeshComponent* Body = CharacterOwner ? CharacterOwner->GetMesh() : nullptr;
	const UAnimInstance* AnimInstance = Body ? Body->GetAnimInstance() : nullptr;
	if (!AnimInstance)
	{
		return false;
	}
	for (const FAnimMontageInstance* Instance : AnimInstance->MontageInstances)
	{
		// Blending out still moves the body by its weight: it carries until it is gone, on every machine alike.
		if (Instance && Instance->IsActive() && UVCActionAnimSet::CarriesCapsule(Instance->Montage))
		{
			return true;
		}
	}
	return false;
}

bool UVCMovementComponent::SpendStamina(float Amount)
{
	const IAbilitySystemInterface* WithASC = Cast<IAbilitySystemInterface>(GetOwner());
	UAbilitySystemComponent* ASC = WithASC ? WithASC->GetAbilitySystemComponent() : nullptr;
	const FGameplayAttribute StaminaAttribute = UVCCharacterAttributeSet::GetStaminaAttribute();
	if (!ASC || !ASC->HasAttributeSetForAttribute(StaminaAttribute))
	{
		return true;
	}
	const float Current = ASC->GetNumericAttribute(StaminaAttribute) + PendingStaminaDelta;
	if (Current < Amount)
	{
		return false;
	}
	// At once, the pending sprint and regeneration folded in, so the next check on either machine sees it.
	PendingStaminaDelta = 0.f;
	ASC->ApplyModToAttribute(StaminaAttribute, EGameplayModOp::Override, FMath::Max(Current - FMath::Max(Amount, 0.f), 0.f));
	TimeSinceSprint = 0.f;
	return true;
}

void UVCMovementComponent::ApplyMontageRootMotionMode(bool bWantsToMove)
{
	USkeletalMeshComponent* Body = CharacterOwner ? CharacterOwner->GetMesh() : nullptr;
	UAnimInstance* AnimInstance = Body ? Body->GetAnimInstance() : nullptr;
	if (!AnimInstance)
	{
		return;
	}
	// A dodge or a roll carries the capsule with input too (D168); the rest only standing (D106); none in a fall, whose
	// velocity a montage's root motion would replace across local up (D169: an air attack leaves the fall as it was).
	// A launch waiting is a fall already: this move takes it before the root motion, and a montage playing (an attack)
	// would otherwise replace the launch's velocity along the ground with its own in the same move (G552).
	const bool bFalling = IsFalling() || !PendingLaunchVelocity.IsNearlyZero();
	const ERootMotionMode::Type Mode = ShouldTakeMontageRootMotion(bMontageRootMotionOnlyStanding, bWantsToMove, IsPlayingCapsuleMontage(), bFalling)
		? ERootMotionMode::RootMotionFromMontagesOnly : ERootMotionMode::IgnoreRootMotion;
	if (AnimInstance->RootMotionMode != Mode)
	{
		AnimInstance->SetRootMotionMode(Mode);
	}
}

bool UVCMovementComponent::ShouldRemainVertical() const
{
	// A swimmer and a flyer (debug flight) as well as the engine's walker and faller: nothing else re-uprights them as
	// gravity turns under them.
	return Super::ShouldRemainVertical() || (HasCustomGravity() && (IsSwimming() || IsFlying()));
}

// ---------------------------------------------------------------------------
// Debug flight (spherical Phase 6, WM-BP2, D20)
// ---------------------------------------------------------------------------

void UVCMovementComponent::SetDebugFlight(bool bEnable)
{
	if (bEnable)
	{
		RefreshWorldBounds();
		UpdatePlanetGravity();
		FlightClimb = 0.f;
		if (UpdatedComponent)
		{
			FlightHoldLevel = GetFlightLevel(UpdatedComponent->GetComponentLocation());
		}
		bDebugFlight = true;
		SetMovementMode(MOVE_Flying);
		Velocity = FVector::ZeroVector;
		SnapUprightToGravity();
	}
	else if (bDebugFlight)
	{
		bDebugFlight = false;
		FlightClimb = 0.f;
		if (MovementMode == MOVE_Flying)
		{
			SetMovementMode(MOVE_Falling);
		}
	}
}

void UVCMovementComponent::SetFlightClimb(float Climb)
{
	FlightClimb = FMath::Clamp(Climb, -1.f, 1.f);
	if (FlightClimb == 0.f && UpdatedComponent)
	{
		FlightHoldLevel = GetFlightLevel(UpdatedComponent->GetComponentLocation());
	}
}

double UVCMovementComponent::GetFlightLevel(const FVector& Location) const
{
	return bPlanetGravity ? FVector::Dist(Location, CachedWorldBounds.Center) : Location.Z;
}

void UVCMovementComponent::SetMovementMode(EMovementMode NewMovementMode, uint8 NewCustomMode)
{
	// A restart, the end of a terrain wait, a water check or a replicated mode would each put a seated character's
	// movement back on while its capsule is attached to the car.
	if (bSeated && NewMovementMode != MOVE_None)
	{
		return;
	}
	Super::SetMovementMode(NewMovementMode, NewCustomMode);
}

void UVCMovementComponent::SetSeated(bool bInSeated)
{
	if (bSeated == bInSeated)
	{
		return;
	}
	const bool bServer = CharacterOwner && CharacterOwner->HasAuthority();
	if (bInSeated)
	{
		StopMovementImmediately();
		SetMovementMode(MOVE_None);
		bSeated = true;
		if (bServer)
		{
			bSeatSavedIgnoreClientErrors = bIgnoreClientMovementErrorChecksAndCorrection;
			bIgnoreClientMovementErrorChecksAndCorrection = true;
		}
	}
	else
	{
		bSeated = false;
		if (bServer)
		{
			bIgnoreClientMovementErrorChecksAndCorrection = bSeatSavedIgnoreClientErrors;
		}
		SetDefaultMovementMode();
	}
}

void UVCMovementComponent::OnMovementModeChanged(EMovementMode PreviousMovementMode, uint8 PreviousCustomMode)
{
	Super::OnMovementModeChanged(PreviousMovementMode, PreviousCustomMode);
	// A strike's flight ends with the fall, by whatever ends it: a landing, the water, the movement off (vehicle P5c).
	if (MovementMode != MOVE_Falling)
	{
		bStrikeFlight = false;
	}
	// A fall's end (D169), on every machine (a simulated proxy by its replicated mode), not in a replay of moves after a
	// correction: an air attack or a plunge goes on to its landing, and the server's plunge slams.
	if (PreviousMovementMode == MOVE_Falling && MovementMode != MOVE_Falling && CharacterOwner != nullptr && !CharacterOwner->bClientUpdating)
	{
		if (UVCActionMontageComponent* Montages = CharacterOwner->FindComponentByClass<UVCActionMontageComponent>())
		{
			Montages->HandleFallEnded(IsMovingOnGround());
		}
	}
	// MOVE_None is a freeze or a teleport's hold; any mode but flying ends debug flight.
	if (bDebugFlight && MovementMode != MOVE_Flying && MovementMode != MOVE_None)
	{
		bDebugFlight = false;
		FlightClimb = 0.f;
	}
	// Out of the water by any path (the swim exit, the shore climb, a flight, a teleport, the embed resolve): the
	// ground's acceleration back (G154: only the first two restored it, so a pawn flown or teleported out of the sea
	// kept the swim's 256 on land). The gait table sets it again every ground tick anyway; this is for the table off.
	if (PreviousMovementMode == MOVE_Swimming && MovementMode != MOVE_Swimming && BaseMaxAcceleration > 0.f)
	{
		MaxAcceleration = BaseMaxAcceleration;
	}
	// A swim's entry multiplier is its own (G322): the swim's first move takes it, out of the water there is none.
	if ((PreviousMovementMode == MOVE_Swimming) != (MovementMode == MOVE_Swimming))
	{
		SwimEntrySpeedMultiplier = -1.f;
	}
	// Into the water by any path (G314): the pawn's own water check (UpdateVoxelTerrainContext), a server's correction
	// (ClientAdjustPosition applies the server's mode), a simulated proxy's replicated mode, a replay of moves from a
	// corrected state. Only the first applied the swim's settings, so a client the server's correction put into swimming
	// at a shore swam with the walk's acceleration against the server's swim one, and was corrected nearly every move.
	if (MovementMode == MOVE_Swimming && PreviousMovementMode != MOVE_Swimming && CVarSwimSettingsOnEntry.GetValueOnGameThread() != 0)
	{
		ApplySwimSettings();
	}
}

void UVCMovementComponent::ApplySwimSettings()
{
	// Until the swim's first move sets it from the move's multiplier (UpdateSwimSpeed): the value a simulated proxy keeps.
	MaxSwimSpeed = ComputeSwimSpeed(BaseMaxWalkSpeed, VoxelSwimmingSpeedMultiplier, GASSpeedMultiplier);
	Buoyancy = SwimmingBuoyancy;
	BrakingDecelerationSwimming = SwimmingBrakingDeceleration;
	MaxAcceleration = SwimmingMaxAcceleration;
}

void UVCMovementComponent::MarkStrikeLaunch(const FVector& LaunchVelocity)
{
	bStrikeLaunchPending = !LaunchVelocity.IsNearlyZero();
	StrikeLaunchVelocity = LaunchVelocity;
}

FVector UVCMovementComponent::ConstrainInputAcceleration(const FVector& InputAcceleration) const
{
	// Every move's acceleration passes here on every machine: the owner's own move, the server's simulation of a client's
	// move and the forced update, a correction's replay. Held, a move takes none, so the server does not walk a pawn
	// on what a client sends while it lies and the owner predicts the same (G551, D-CR16).
	if (bMoveInputLocked)
	{
		return FVector::ZeroVector;
	}
	return Super::ConstrainInputAcceleration(InputAcceleration);
}

bool UVCMovementComponent::HandlePendingLaunch()
{
	// The strike's launch is the one taken only while it is still the one waiting (a later launch replaced it otherwise).
	const bool bStrike = bStrikeLaunchPending && PendingLaunchVelocity.Equals(StrikeLaunchVelocity, 0.01);
	if (!Super::HandlePendingLaunch())
	{
		return false;
	}
	bStrikeLaunchPending = false;
	// Falling now (the engine set the mode): a strike's launch begins a strike's flight, any other ends one.
	bStrikeFlight = bStrike;
	return true;
}

void UVCMovementComponent::ApplyVelocityBraking(float DeltaTime, float Friction, float BrakingDeceleration)
{
	// A strike's push carries the pawn to where it lands: the air's braking (the braking friction times its factor, 3/s on
	// an NPC, 0 on a player's table) would shorten the same push by the kind of character it struck.
	if (bStrikeFlight && MovementMode == MOVE_Falling)
	{
		return;
	}
	Super::ApplyVelocityBraking(DeltaTime, Friction, BrakingDeceleration);
}

bool UVCMovementComponent::IsSwimSpeedAtOnce()
{
	return CVarSwimSpeedAtOnce.GetValueOnGameThread() != 0;
}

void UVCMovementComponent::UpdateSwimSpeed()
{
	// The swim's first move gives the swim its multiplier (G322). That move's multiplier is the same on both machines (the
	// client's own, sent with the move and taken by the server, G242), so a client and the server that start a swim at the
	// same move keep the same one; when they start it at different moves the server corrects the client and the
	// correction carries the server's (ClientHandleMoveResponse).
	if (SwimEntrySpeedMultiplier < 0.f)
	{
		SwimEntrySpeedMultiplier = MoveSpeedMultiplier;
	}
	MaxSwimSpeed = ComputeSwimSpeed(BaseMaxWalkSpeed, VoxelSwimmingSpeedMultiplier, IsSwimSpeedAtOnce() ? MoveSpeedMultiplier : SwimEntrySpeedMultiplier);
}

void UVCMovementComponent::ServerMoveHandleClientError(float ClientTimeStamp, float DeltaTime, const FVector& Accel, const FVector& RelativeClientLocation,
	FMovementBaseInterfaceData* ClientMovementBaseInterfaceData, FName ClientBaseBoneName, uint8 ClientMovementMode)
{
	Super::ServerMoveHandleClientError(ClientTimeStamp, DeltaTime, Accel, RelativeClientLocation, ClientMovementBaseInterfaceData, ClientBaseBoneName,
		ClientMovementMode);
	// A correction recorded for this move carries the swim's entry multiplier as the move left it (G322): the response is
	// filled at the frame's end, after the server may have simulated later moves.
	const FNetworkPredictionData_Server_Character* ServerData = GetPredictionData_Server_Character();
	if (ServerData && !ServerData->PendingAdjustment.bAckGoodMove && ServerData->PendingAdjustment.TimeStamp == ClientTimeStamp)
	{
		CorrectionSwimEntrySpeedMultiplier = MovementMode == MOVE_Swimming ? SwimEntrySpeedMultiplier : -1.f;
		bCorrectionStrikeFlight = bStrikeFlight;
	}
}

void UVCMovementComponent::ClientHandleMoveResponse(const FCharacterMoveResponseDataContainer& MoveResponse)
{
	bSwimCorrectionTaken = false;
	Super::ClientHandleMoveResponse(MoveResponse);
	// A correction taken (not one the engine ignored): the server's swim entry multiplier, the mode being the server's, so
	// the replay of the moves after it and the swim from here go at the server's speed (G322).
	if (bSwimCorrectionTaken && MoveResponse.IsCorrection())
	{
		bSwimCorrectionTaken = false;
		// A strike's launch reaches a player's own machine as this correction (the server launched it): the flight from here
		// and the replay of the moves after it go unbraked as the server's do, or the two would part by the braking.
		bStrikeFlight = MovementMode == MOVE_Falling && static_cast<const FVCMoveResponseDataContainer&>(MoveResponse).bStrikeFlight;
		SwimEntrySpeedMultiplier = MovementMode == MOVE_Swimming ? static_cast<const FVCMoveResponseDataContainer&>(MoveResponse).SwimEntrySpeedMultiplier : -1.f;
		if (MovementMode == MOVE_Swimming && SwimEntrySpeedMultiplier >= 0.f)
		{
			MaxSwimSpeed = ComputeSwimSpeed(BaseMaxWalkSpeed, VoxelSwimmingSpeedMultiplier, IsSwimSpeedAtOnce() ? MoveSpeedMultiplier : SwimEntrySpeedMultiplier);
		}
	}
}

void UVCMovementComponent::PhysFlying(float DeltaTime, int32 Iterations)
{
	if (!bDebugFlight || !UpdatedComponent)
	{
		Super::PhysFlying(DeltaTime, Iterations);
		return;
	}
	if (DeltaTime < MIN_TICK_TIME)
	{
		return;
	}
	RestorePreAdditiveRootMotionVelocity();

	// Across local up: the engine's flying velocity from the movement input; without input it stops at once, as the
	// engine's cheat flying does (QA flight hovers where it is let go).
	const FVector Up = FVCGravityFrame::GetUp(this);
	Acceleration -= Up * FVector::DotProduct(Acceleration, Up);
	if (Acceleration.IsNearlyZero())
	{
		Velocity = FVector::ZeroVector;
	}
	else
	{
		CalcVelocity(DeltaTime, 0.5f * GetPhysicsVolume()->FluidFriction, true, GetMaxBrakingDeceleration());
	}
	const FVector Across = Velocity - Up * FVector::DotProduct(Velocity, Up);

	// Along local up: the climb (hands-free, else the jump / crouch keys held), or back to the held level. Flying straight
	// across a planet rises off it (the curvature); the hold takes that back each frame.
	float Climb = FlightClimb;
	if (Climb == 0.f && CharacterOwner)
	{
		if (CharacterOwner->bPressedJump || bWantsToAscend)
		{
			Climb = 1.f;
		}
		else if (bWantsToCrouch)
		{
			Climb = -1.f;
		}
	}
	const FVector Here = UpdatedComponent->GetComponentLocation();
	const double MaxUp = static_cast<double>(MaxFlySpeed);
	double UpSpeed = 0.0;
	if (Climb != 0.f)
	{
		UpSpeed = static_cast<double>(Climb) * MaxUp;
		FlightHoldLevel = GetFlightLevel(Here + (Across + Up * UpSpeed) * DeltaTime);
	}
	else
	{
		UpSpeed = FMath::Clamp((FlightHoldLevel - GetFlightLevel(Here)) / DeltaTime, -MaxUp, MaxUp);
	}
	Velocity = Across + Up * UpSpeed;

	Iterations++;
	bJustTeleported = false;
	const FVector Adjusted = Velocity * DeltaTime;
	FHitResult Hit(1.f);
	SafeMoveUpdatedComponent(Adjusted, UpdatedComponent->GetComponentQuat(), true, Hit);
	if (Hit.Time < 1.f)
	{
		SlideAlongSurface(Adjusted, 1.f - Hit.Time, Hit.Normal, Hit, true);
	}
	if (!bJustTeleported && !HasAnimRootMotion() && !CurrentRootMotion.HasOverrideVelocity())
	{
		Velocity = (UpdatedComponent->GetComponentLocation() - Here) / DeltaTime;
	}
}

double UVCMovementComponent::GetHorizontalSpeedSquared(const FVector& InVelocity) const
{
	return HasCustomGravity() ? ProjectToGravityFloor(InVelocity).SizeSquared() : InVelocity.SizeSquared2D();
}

FVector UVCMovementComponent::GetHorizontalDirection(const FVector& InVector) const
{
	return HasCustomGravity() ? ProjectToGravityFloor(InVector).GetSafeNormal() : InVector.GetSafeNormal2D();
}

FVector UVCMovementComponent::ApplyWorldEdgePushBack(const FVoxelWorldBounds& Bounds, const FVector& Location, const FVector& Velocity,
	float MaxSpeed, float BandWidth, float PushSpeed, float& OutProximity)
{
	OutProximity = 0.f;
	// Islands only: a plane has no edge and a planet's shell holds its pawns by gravity.
	if (BandWidth <= 0.f || (Bounds.Shape != EVoxelWorldBoundsShape::Circle && Bounds.Shape != EVoxelWorldBoundsShape::Rectangle))
	{
		return Velocity;
	}
	const double Distance = Bounds.GetDistanceToEdgeXY(Location.X, Location.Y);
	if (Distance >= BandWidth)
	{
		return Velocity;
	}
	const float T = FMath::Clamp(1.f - static_cast<float>(Distance) / BandWidth, 0.f, 1.f);
	OutProximity = T;
	const FVector2D Out2D = Bounds.GetOutwardNormalXY(Location.X, Location.Y);
	const FVector Out(Out2D.X, Out2D.Y, 0.0);
	// Allowed outward speed: the full max speed at the band's inner side, -PushSpeed (moving inward) at the edge.
	const float Allowed = FMath::Lerp(FMath::Max(MaxSpeed, 0.f), -PushSpeed, T);
	const float Outward = static_cast<float>(FVector::DotProduct(Velocity, Out));
	return Outward > Allowed ? Velocity - Out * (Outward - Allowed) : Velocity;
}

void UVCMovementComponent::CalcVelocity(float DeltaTime, float Friction, bool bFluid, float BrakingDeceleration)
{
	// The last tick's wind drift comes off before the braking and the friction, which would otherwise eat it; this
	// tick's goes back on after them, below, scaled by the pawn's own motion.
	Velocity -= WindDrift;
	WindDrift = FVector::ZeroVector;
	Super::CalcVelocity(DeltaTime, Friction, bFluid, BrakingDeceleration);

	// The current before the world's edge (WM-I5). Inside the movement simulation, so the client's prediction and the
	// server agree. Flying is exempt: debug flight and the streaming benchmark cross the edge on purpose.
	if (bHasWorldBounds && UpdatedComponent && MovementMode != MOVE_Flying && MovementMode != MOVE_None)
	{
		float Proximity = 0.f;
		Velocity = ApplyWorldEdgePushBack(CachedWorldBounds, UpdatedComponent->GetComponentLocation(), Velocity, GetMaxSpeed(),
			WorldEdgePushBackDistance, WorldEdgePushBackSpeed, Proximity);
	}

	// The wind's drift (the weather plan's P4), from the move's air (the wind times the exposure, the same on the client
	// and the server for the same move, G220); flying exempt as above. On the pawn's own motion and on a sustained fall
	// only (a floor lost for a frame on rough voxel ground is not a fall; PerformMovement counts the time once a move): a
	// standing pawn idles in any wind.
	if (WindPushFactor > 0.f && MovementMode != MOVE_Flying && MovementMode != MOVE_None && !MoveWindAir.IsNearlyZero())
	{
		WindDrift = ComputeWindDrift(MoveWindAir, WindPushFactor, 1.f, static_cast<float>(Velocity.Size()), GetMaxSpeed(),
			IsFalling() && WindAirborneSeconds >= WindAirborneDelay);
		Velocity += WindDrift;
	}
}

float UVCMovementComponent::AdvanceWetLevel(float Level, float RateOnPawn, bool bSwimming, float DeltaTime, float SoakSeconds, float DrySeconds)
{
	if (bSwimming)
	{
		return 1.f;
	}
	const float Rate = FMath::Clamp(RateOnPawn, 0.f, 1.f);
	const float Dt = FMath::Max(DeltaTime, 0.f);
	if (Rate > KINDA_SMALL_NUMBER)
	{
		Level += Rate * Dt / FMath::Max(SoakSeconds, 1.f);
	}
	else
	{
		Level -= Dt / FMath::Max(DrySeconds, 1.f);
	}
	return FMath::Clamp(Level, 0.f, 1.f);
}

FVector UVCMovementComponent::ComputeWindDrift(const FVector& Wind, float Factor, float Exposure, float OwnSpeed, float MaxSpeed, bool bAirborne)
{
	const float Open = FMath::Clamp(Exposure, 0.f, 1.f);
	const float Motion = bAirborne ? 1.f : FMath::Clamp(OwnSpeed / FMath::Max(MaxSpeed, 1.f), 0.f, 1.f);
	if (Factor <= 0.f || Open <= 0.f || Motion <= 0.f || Wind.IsNearlyZero())
	{
		return FVector::ZeroVector;
	}
	return Wind * (Factor * Open * Motion);
}

// ---------------------------------------------------------------------------
// PhysSwimming — Custom 3D swimming physics (no physics water volume checks)
// ---------------------------------------------------------------------------

void UVCMovementComponent::PhysSwimming(float DeltaTime, int32 Iterations)
{
	if (DeltaTime < MIN_TICK_TIME)
	{
		return;
	}

	// --- Restore pre-additive root motion velocity ---
	RestorePreAdditiveRootMotionVelocity();

	// --- Dive controls: Jump = ascend, Crouch = descend (along local up: radial on a planet, WM-W2) ---
	// Fed in as acceleration before CalcVelocity: with no movement input CalcVelocity brakes the swimmer to a stop
	// every frame, which ate a per-frame velocity nudge (QA R10: holding LeftCtrl sank about 5 uu/s). As acceleration
	// the fluid drag sets the dive speed instead (about DiveDescendAcceleration / SwimmingDragCoefficient). The dive
	// key counts as full input: CalcVelocity caps speed by the analog input scale, which is 0 with no movement keys.
	const bool bWantsAscend = CharacterOwner && (CharacterOwner->bPressedJump || bWantsToAscend);
	// A swimmer cannot crouch (CanCrouchInCurrentState is ground / air only), so the held key arrives as
	// bWantsToCrouch alone.
	const bool bWantsDescent = CharacterOwner && !bWantsAscend && (CharacterOwner->bIsCrouched || IsCrouching() || bWantsToCrouch);
	if (bWantsAscend)
	{
		Acceleration += FVCGravityFrame::GetUp(this) * DiveAscendAcceleration;
		AnalogInputModifier = 1.f;
	}
	else if (bWantsDescent)
	{
		// Check if the ocean floor is directly below — don't descend into it
		const float HalfHeight = CharacterOwner->GetSimpleCollisionHalfHeight();
		const FVector FeetPos = CharacterOwner->GetActorLocation() + GetGravityDirection() * HalfHeight;
		FHitResult GroundHit;
		FCollisionQueryParams Params(SCENE_QUERY_STAT(DiveFloorCheck), false, CharacterOwner);
		const bool bHitFloor = GetWorld()->LineTraceSingleByChannel(
			GroundHit, FeetPos, FeetPos + GetGravityDirection() * 50.f,
			ECC_WorldStatic, Params);

		if (!bHitFloor)
		{
			Acceleration -= FVCGravityFrame::GetUp(this) * DiveDescendAcceleration;
			AnalogInputModifier = 1.f;
		}
	}

	// --- Calculate velocity with fluid drag ---
	// bFluid=true enables UE's fluid friction model (drag proportional to speed)
	CalcVelocity(DeltaTime, SwimmingDragCoefficient, true, BrakingDecelerationSwimming);

	// --- Apply root motion ---
	ApplyRootMotionToVelocity(DeltaTime);

	if (CharacterOwner)
	{

		// --- Passive buoyancy: gently push toward surface when idle ---
		// Only applies when no significant vertical input from pitch-based movement or dive keys.
		const bool bHasVerticalInput = bWantsAscend || bWantsDescent || FMath::Abs(GetGravitySpaceZ(Acceleration)) > 10.f;
		if (!bHasVerticalInput && SurfaceBuoyancyStrength > 0.f && CachedTerrainContext.bIsUnderwater)
		{
			// Scale buoyancy with depth: strongest deep, zero at surface
			const float DepthRatio = FMath::Clamp(CachedTerrainContext.WaterDepth / FMath::Max(SwimmingEntryDepth, 1.f), 0.f, 1.f);
			Velocity += FVCGravityFrame::GetUp(this) * (SurfaceBuoyancyStrength * DepthRatio * DeltaTime);
		}

		// --- Surface damping: decelerate upward motion near water surface ---
		if (CachedTerrainContext.WaterDepth < SwimmingEntryDepth && GetGravitySpaceZ(Velocity) > 0.f)
		{
			const float SurfaceRatio = FMath::Clamp(CachedTerrainContext.WaterDepth / FMath::Max(SwimmingEntryDepth, 1.f), 0.f, 1.f);
			SetGravitySpaceZ(Velocity, GetGravitySpaceZ(Velocity) * FMath::Lerp(SwimmingSurfaceDamping, 1.f, SurfaceRatio));
		}

		// --- Surface cap: hard-stop upward velocity at the water line ---
		// Prevents the character from breaching the surface and falling back in.
		// Shore exit is handled by horizontal movement into shallow water, which
		// triggers the mode transition in UpdateVoxelTerrainContext.
		const float HalfHeight = CharacterOwner->GetSimpleCollisionHalfHeight();
		if (CachedTerrainContext.WaterDepth < HalfHeight && GetGravitySpaceZ(Velocity) > 0.f)
		{
			SetGravitySpaceZ(Velocity, 0.0);
		}
	}

	// --- Clamp vertical speed ---
	SetGravitySpaceZ(Velocity, FMath::Clamp(GetGravitySpaceZ(Velocity), -MaxSwimSpeed, MaxSwimSpeed));

	// --- Move and handle collisions ---
	Iterations++;
	bJustTeleported = false;

	FVector OldLocation = UpdatedComponent->GetComponentLocation();
	// The current of a river reach (D150), read where the pawn is as the move starts: the pawn moves by its own velocity
	// and the river's together. Zero anywhere else, and the move is then the one it was.
	const FVector Current = GetSwimCurrentAt(OldLocation);
	const bool bCarried = !Current.IsZero();
	const FVector Adjusted = bCarried ? (Velocity + Current) * DeltaTime : Velocity * DeltaTime;
	FHitResult Hit(1.f);
	const FQuat Rotation = UpdatedComponent->GetComponentQuat();

	SafeMoveUpdatedComponent(Adjusted, Rotation, true, Hit);

	if (Hit.bBlockingHit && UpdatedComponent)
	{
		// A bank at the surface: climb out instead of sliding along it (the stock step-up on wall hits is gone in
		// this custom swim mode).
		if (TryClimbOutOfWater(Hit))
		{
			return;
		}
		// Slide along collision surfaces (seabed, cave walls)
		SlideAlongSurface(Adjusted, (1.f - Hit.Time), Hit.Normal, Hit, true);
	}

	if (!bJustTeleported && !HasAnimRootMotion() && !CurrentRootMotion.HasOverrideVelocity())
	{
		Velocity = (UpdatedComponent->GetComponentLocation() - OldLocation) / DeltaTime;
		if (bCarried)
		{
			// The velocity kept is the swimmer's own, through the water: the next move's braking and drag act on that,
			// and the river's part is read again where the pawn then is.
			Velocity -= Current;
		}
	}
}

FVector UVCMovementComponent::ComputeSwimCurrent(const FVoxelWaterSample& Water, float Factor, float ReachAbove)
{
	// A steep stretch of a reach (a brook down a ravine's wall, FVoxelWaterSample::bSteep, D238) carries no one.
	if (Factor <= 0.f || !Water.bWater || Water.bSteep || Water.Kind != EVoxelWaterBodyKind::Reach || Water.Depth < -static_cast<double>(FMath::Max(ReachAbove, 0.f)))
	{
		return FVector::ZeroVector;
	}
	return Water.Flow * static_cast<double>(Factor);
}

FVector UVCMovementComponent::GetSwimCurrentAt(const FVector& Location) const
{
	if (WaterCurrentFactor <= 0.f)
	{
		return FVector::ZeroVector;
	}
	// The world's own sample of the water over the position: with no lake and no river in the world there is no
	// current, and nothing is sampled.
	const UVoxelChunkManager* ChunkMgr = UVoxelChunkManager::Find(GetWorld());
	if (!ChunkMgr || !ChunkMgr->HasWaterBodies())
	{
		return FVector::ZeroVector;
	}
	FVoxelWaterSample Water;
	if (!ChunkMgr->SampleWater(Location, Water))
	{
		return FVector::ZeroVector;
	}
	const float HalfHeight = CharacterOwner ? CharacterOwner->GetSimpleCollisionHalfHeight() : 0.f;
	return ComputeSwimCurrent(Water, WaterCurrentFactor, HalfHeight);
}

// ---------------------------------------------------------------------------
// Voxel Terrain Context
// ---------------------------------------------------------------------------

void UVCMovementComponent::UpdateVoxelTerrainContext()
{
	const AActor* Owner = GetOwner();
	if (!Owner)
	{
		return;
	}

	// Query voxel terrain at the character's feet position (along local down: radial on a planet)
	const float HalfHeight = Owner->GetSimpleCollisionHalfHeight();
	const FVector FeetPos = Owner->GetActorLocation() + GetGravityDirection() * HalfHeight;
	CachedTerrainContext = FVCTerrainQueryHelper::QueryTerrainContext(GetWorld(), FeetPos, FVCGravityFrame::GetUp(this));

	// If feet-level water check missed (feet on solid ocean floor), check at body center.
	// When standing on the seabed, feet are in a solid voxel (no water flag) but the
	// character's body is submerged in water-flagged air voxels above.
	if (!CachedTerrainContext.bIsUnderwater)
	{
		float BodyWaterDepth = 0.f;
		if (FVCTerrainQueryHelper::IsPositionUnderwater(GetWorld(), Owner->GetActorLocation(), BodyWaterDepth))
		{
			CachedTerrainContext.bIsUnderwater = true;
			CachedTerrainContext.WaterDepth = BodyWaterDepth;
		}
	}

	CurrentSurfaceType = CachedTerrainContext.SurfaceType;

	// The weather at the pawn (P4): the wind for CalcVelocity's push, the exposure, the ground's wetness for the grip.
#if WITH_WORLD_WEATHER
	if (const UWorldWeatherSubsystem* Weather = UWorldWeatherSubsystem::Get(this))
	{
		const FWorldWeatherConditions Conditions = Weather->GetConditionsAt(Owner->GetActorLocation(), Owner);
		CachedWeatherWind = Conditions.WindVector;
		CachedWeatherExposure = Conditions.Exposure;
		// The wind without the gust: the server's envelope for a client's air (G220).
		CachedWeatherMeanWind = UWorldWeatherMath::WindVector(Conditions.Front.WindSpeed, Conditions.Front.WindAzimuth, Conditions.Up, 0.f, 0.0);
		CachedWeatherGustiness = Conditions.Front.Gustiness;
		CachedWeatherWetness = Conditions.Wetness;
		CachedWeatherTemperatureC = Conditions.TemperatureC;
		// The wet level (P5): what falls on the pawn, by the real time between reads (the first read is a step of nothing).
		const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
		const float Step = LastWeatherReadSeconds < 0.0 ? 0.f : static_cast<float>(FMath::Clamp(Now - LastWeatherReadSeconds, 0.0, 1.0));
		LastWeatherReadSeconds = Now;
		const float Falling = Conditions.PrecipitationType == EWorldWeatherPrecipitation::None ? 0.f
			: Conditions.PrecipitationType == EWorldWeatherPrecipitation::Snow ? 0.33f : 1.f;
		// A swim soaks (wading at the shore does not: the terrain context's underwater flag is the body's depth there).
		WeatherWetLevel = AdvanceWetLevel(WeatherWetLevel, Conditions.PrecipitationRate * Conditions.Exposure * Falling,
			IsSwimming(), Step, WetSoakSeconds, WetDrySeconds);
	}
#endif

	// The surface's friction and the grip, less what wet ground takes (the weather's wetness, P4): a scale the gait
	// table's row is multiplied by every tick (C4), and the legacy constant 8 here with the table off (NPCs).
	GroundFrictionScale = CachedTerrainContext.FrictionMultiplier * VoxelSurfaceGripMultiplier
		* (1.f - FMath::Clamp(CachedWeatherWetness * WetGripFactor, 0.f, 0.95f));
	if (!bUseGaitTable)
	{
		GroundFriction = 8.f * GroundFrictionScale;
	}

	// --- Swimming mode transition ---
	// Not while flying: debug flight (vox.Fly) and the streaming benchmark's fly pawn cross the sea on purpose. Not while
	// movement is disabled (MOVE_None: a hold, a death): switching a held pawn in water back to swimming let it sink
	// through a seabed that had streamed out under the orbit camera (spherical Phase 6, P6.5).
	if (MovementMode == MOVE_None)
	{
		return;
	}
	if (CachedTerrainContext.bIsUnderwater && CachedTerrainContext.WaterDepth >= SwimmingEntryDepth && !IsFlying())
	{
		if (!IsSwimming())
		{
			// OnMovementModeChanged applies the swim's settings on this entry as on every other (G314); here only with
			// vc.Move.SwimSettingsOnEntry 0, the behaviour before.
			SetMovementMode(MOVE_Swimming);
			if (CVarSwimSettingsOnEntry.GetValueOnGameThread() == 0)
			{
				ApplySwimSettings();
			}
		}
	}
	else if (IsSwimming() && (!CachedTerrainContext.bIsUnderwater || CachedTerrainContext.WaterDepth < SwimmingExitDepth))
	{
		// Anti-flicker guard for the seabed case: when bIsUnderwater goes false
		// (feet/body in solid voxel), verify with an upper-body water check before
		// exiting. Skip this when water IS detected but shallow (genuine shore exit).
		if (!CachedTerrainContext.bIsUnderwater)
		{
			const FVector UpperBodyPos = Owner->GetActorLocation() + FVCGravityFrame::GetUp(this) * (HalfHeight * 0.5f);
			float UpperBodyWaterDepth = 0.f;
			if (FVCTerrainQueryHelper::IsPositionUnderwater(GetWorld(), UpperBodyPos, UpperBodyWaterDepth))
			{
				// Upper body still in water — seabed contact, stay swimming
				return;
			}
		}

		// Near the water surface or at shore — check for walkable floor
		FFindFloorResult FloorResult;
		FindFloor(UpdatedComponent->GetComponentLocation(), FloorResult, false);

		if (FloorResult.bWalkableFloor)
		{
			SetMovementMode(MOVE_Walking);
		}
		else
		{
			// No floor — let gravity pull back to water or down to ground
			SetMovementMode(MOVE_Falling);
		}
		MaxAcceleration = BaseMaxAcceleration;
	}
}

// ---------------------------------------------------------------------------
// Floor Finding (async mesh rebuild tolerance)
// ---------------------------------------------------------------------------

void UVCMovementComponent::FindFloor(const FVector& CapsuleLocation, FFindFloorResult& OutFloorResult, bool bCanUseCachedLocation, const FHitResult* DownwardSweepResult) const
{
	Super::FindFloor(CapsuleLocation, OutFloorResult, bCanUseCachedLocation, DownwardSweepResult);

	// No collision, no floor (the engine's own rule, above): the grace below made a floor up for a pawn whose collision is
	// off, the terrain wait's, when it stood over ground in its first second. The walking mode that ACharacter::Restart
	// sets at a possession then lifted the server's held copy of a late player 2.15 uu (the floor adjust from a made-up
	// floor distance of 0), and the client's first move was corrected by that (G338; vc.Spawn.PlaceAfterPossession 0
	// keeps the old path).
	if (!UpdatedComponent || (!UpdatedComponent->IsQueryCollisionEnabled() && PlacesAfterPossession()))
	{
		return;
	}

	// The voxel collision trimesh used to be wound backwards, so top surfaces reported downward normals
	// and this override flipped them back. The collision manager now winds triangles the way Chaos
	// expects (VoxelCollisionManager.cpp), so a downward normal under the feet is a real underside.

	// --- Line trace fallback for trimesh edge normal artifacts ---
	// Capsule sweeps against trimesh collision can return normals perpendicular to
	// triangle edges rather than face normals. On slopes, these edge normals can be
	// nearly horizontal, causing IsWalkable() to fail. A line trace hits the triangle
	// face directly, returning the correct face normal.
	if (!OutFloorResult.bWalkableFloor && OutFloorResult.bBlockingHit)
	{
		const UPrimitiveComponent* CapsulePrimitive = Cast<UPrimitiveComponent>(UpdatedComponent);
		if (CapsulePrimitive)
		{
			const ACharacter* Owner = CharacterOwner.Get();
			const float CapsuleHalfHeight = Owner ? Owner->GetSimpleCollisionHalfHeight() : 0.f;
			const FVector TraceStart = CapsuleLocation;
			// Trace down past capsule bottom + generous margin for floor detection
			constexpr float FloorTraceMargin = 50.f;
			const FVector TraceEnd = CapsuleLocation + GetGravityDirection() * (CapsuleHalfHeight + FloorTraceMargin);

			FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(VoxelFloorLineTrace), false, Owner);
			FHitResult LineHit;

			if (GetWorld()->LineTraceSingleByChannel(LineHit, TraceStart, TraceEnd, CapsulePrimitive->GetCollisionObjectType(), QueryParams))
			{
				if (IsWalkable(LineHit))
				{
					UE_LOG(LogVoxelCharacter, Verbose, TEXT("VoxelFloorLineTrace: Edge normal corrected. Sweep=(%.2f, %.2f, %.2f) LineTrace=(%.2f, %.2f, %.2f)"),
						OutFloorResult.HitResult.ImpactNormal.X, OutFloorResult.HitResult.ImpactNormal.Y, OutFloorResult.HitResult.ImpactNormal.Z,
						LineHit.ImpactNormal.X, LineHit.ImpactNormal.Y, LineHit.ImpactNormal.Z);

					// Override the floor result with the corrected face normal
					OutFloorResult.HitResult.ImpactNormal = LineHit.ImpactNormal;
					OutFloorResult.HitResult.Normal = LineHit.Normal;
					OutFloorResult.bWalkableFloor = true;
				}
			}
		}
	}

	// Real floor found — reset the "recently grounded" timer
	if (OutFloorResult.bWalkableFloor)
	{
		TimeSinceLastRealFloor = 0.f;
		return;
	}

	// No floor found. Only grant grace for SHALLOW gaps (trimesh collision artifacts),
	// not for real ledges. Check how far below the nearest floor is — if it's a big
	// drop (e.g., a cubic voxel step-down), let the character fall naturally instead
	// of synthesizing floor and teleporting down later.
	if (TimeSinceLastRealFloor < RecentGroundedWindow && FloorGraceTimer <= 0.f)
	{
		bool bShouldGrantGrace = true;

		// Trace down to see if there's floor within the grace height threshold.
		// If the nearest floor is too far below, this is a real ledge — don't grant grace.
		const ACharacter* Owner = CharacterOwner.Get();
		if (Owner)
		{
			const float CapsuleHalfHeight = Owner->GetSimpleCollisionHalfHeight();
			const FVector TraceStart = CapsuleLocation + GetGravityDirection() * CapsuleHalfHeight;
			const FVector TraceEnd = TraceStart + GetGravityDirection() * GraceHeightThreshold;

			FCollisionQueryParams Params(SCENE_QUERY_STAT(VoxelGraceCheck), false, Owner);
			FHitResult GraceHit;
			if (!GetWorld()->LineTraceSingleByChannel(GraceHit, TraceStart, TraceEnd,
				UpdatedComponent->GetCollisionObjectType(), Params))
			{
				// No floor within threshold — real ledge, let character fall
				bShouldGrantGrace = false;
			}
		}

		if (bShouldGrantGrace)
		{
			FloorGraceTimer = FloorGraceDuration;
		}
	}

	if (FloorGraceTimer > 0.f)
	{
		// Synthesize a walkable floor result to keep the character grounded
		OutFloorResult.bWalkableFloor = true;
		OutFloorResult.bBlockingHit = true;
		OutFloorResult.FloorDist = 0.f;
	}
}

// ---------------------------------------------------------------------------
// Landing Spot Validation (edge normal fix for voxel trimesh)
// ---------------------------------------------------------------------------

bool UVCMovementComponent::IsValidLandingSpot(const FVector& CapsuleLocation, const FHitResult& Hit) const
{
	if (!Hit.bBlockingHit)
	{
		return Super::IsValidLandingSpot(CapsuleLocation, Hit);
	}

	// Fix edge normals: capsule sweep may return a nearly-horizontal edge normal
	// instead of the face normal. Line trace to get the actual surface normal.
	if (!Hit.bStartPenetrating && !IsWalkable(Hit))
	{
		const float CapsuleHalfHeight = CharacterOwner ? CharacterOwner->GetSimpleCollisionHalfHeight() : 0.f;
		const FVector TraceStart = CapsuleLocation;
		const FVector TraceEnd = CapsuleLocation + GetGravityDirection() * (CapsuleHalfHeight + 50.f);

		FCollisionQueryParams Params(SCENE_QUERY_STAT(VoxelLandingTrace), false, CharacterOwner);
		FHitResult LineHit;

		if (GetWorld()->LineTraceSingleByChannel(LineHit, TraceStart, TraceEnd,
			UpdatedComponent->GetCollisionObjectType(), Params))
		{
			if (IsWalkable(LineHit))
			{
				FHitResult FixedHit = Hit;
				FixedHit.ImpactNormal = LineHit.ImpactNormal;
				FixedHit.Normal = LineHit.Normal;
				return Super::IsValidLandingSpot(CapsuleLocation, FixedHit);
			}
		}
	}

	return Super::IsValidLandingSpot(CapsuleLocation, Hit);
}

// ---------------------------------------------------------------------------
// Immersion Depth (voxel-based water detection)
// ---------------------------------------------------------------------------

float UVCMovementComponent::ImmersionDepth() const
{
	// UE's default ImmersionDepth() uses physics water volumes, which we don't have.
	// Instead, use the voxel terrain context water depth to compute immersion ratio.
	if (!CachedTerrainContext.bIsUnderwater || !CharacterOwner)
	{
		return 0.f;
	}

	// Map water depth (world units) to 0-1 immersion ratio based on capsule height
	const float CapsuleHeight = CharacterOwner->GetSimpleCollisionHalfHeight() * 2.f;
	if (CapsuleHeight <= 0.f)
	{
		return 0.f;
	}

	return FMath::Clamp(CachedTerrainContext.WaterDepth / CapsuleHeight, 0.f, 1.f);
}

// ---------------------------------------------------------------------------
// GAS Attribute Callback
// ---------------------------------------------------------------------------

void UVCMovementComponent::OnMoveSpeedAttributeChanged(const FOnAttributeChangeData& Data)
{
	const float NewMultiplier = FMath::Max(0.f, Data.NewValue);
	if (NewMultiplier != GASSpeedMultiplier)
	{
		// The server accepts a client's move made with the value replaced, for a while (G242).
		PreviousGASSpeedMultiplier = GASSpeedMultiplier;
		GASSpeedMultiplierChangedSeconds = GetWorld() ? GetWorld()->GetTimeSeconds() : -1.0;
	}
	GASSpeedMultiplier = NewMultiplier;
	MaxWalkSpeed = BaseMaxWalkSpeed * GASSpeedMultiplier;
	// A simulated proxy runs no moves: with the change at once, its swim speed (the animation's) takes it here (G322).
	if (MovementMode == MOVE_Swimming && IsSwimSpeedAtOnce() && CharacterOwner && CharacterOwner->GetLocalRole() == ROLE_SimulatedProxy)
	{
		MaxSwimSpeed = ComputeSwimSpeed(BaseMaxWalkSpeed, VoxelSwimmingSpeedMultiplier, GASSpeedMultiplier);
	}
}

// ---------------------------------------------------------------------------
// Surface Type Mapping
// ---------------------------------------------------------------------------

EVCSurfaceType UVCMovementComponent::MaterialIDToSurfaceType(uint8 MaterialID, const FVoxelMaterialTable& Materials)
{
	// The surface is data on the material (G247; code review CR2, VCP-14): the defaults' classes are what this function's
	// table by ID held, and an atlas classes the materials it adds (the demo's road and trail, 7 and 8).
	const FVoxelMaterialDefinition* Material = Materials.GetMaterial(MaterialID);
	return Material ? SurfaceClassToSurfaceType(Material->SurfaceClass) : EVCSurfaceType::Default;
}

EVCSurfaceType UVCMovementComponent::MaterialIDToSurfaceType(uint8 MaterialID)
{
	return MaterialIDToSurfaceType(MaterialID, FVoxelMaterialTable::Defaults());
}

EVCSurfaceType UVCMovementComponent::SurfaceClassToSurfaceType(EVoxelSurfaceClass SurfaceClass)
{
	switch (SurfaceClass)
	{
	case EVoxelSurfaceClass::Stone: return EVCSurfaceType::Stone;
	case EVoxelSurfaceClass::Dirt:  return EVCSurfaceType::Dirt;
	case EVoxelSurfaceClass::Grass: return EVCSurfaceType::Grass;
	case EVoxelSurfaceClass::Sand:  return EVCSurfaceType::Sand;
	case EVoxelSurfaceClass::Snow:  return EVCSurfaceType::Snow;
	case EVoxelSurfaceClass::Ice:   return EVCSurfaceType::Ice;
	case EVoxelSurfaceClass::Mud:   return EVCSurfaceType::Mud;
	case EVoxelSurfaceClass::Wood:  return EVCSurfaceType::Wood;
	case EVoxelSurfaceClass::Metal: return EVCSurfaceType::Metal;
	case EVoxelSurfaceClass::Unset:
	default:                        return EVCSurfaceType::Default;
	}
}

float UVCMovementComponent::GetSurfaceFriction(EVCSurfaceType Surface)
{
	switch (Surface)
	{
	case EVCSurfaceType::Ice:   return 0.2f;
	case EVCSurfaceType::Mud:   return 0.6f;
	case EVCSurfaceType::Sand:  return 0.8f;
	case EVCSurfaceType::Snow:  return 0.7f;
	case EVCSurfaceType::Grass: return 1.0f;
	case EVCSurfaceType::Dirt:  return 0.9f;
	case EVCSurfaceType::Stone: return 1.0f;
	case EVCSurfaceType::Wood:  return 1.0f;
	case EVCSurfaceType::Metal: return 0.9f;
	case EVCSurfaceType::Water: return 0.5f;
	default:                       return 1.0f;
	}
}

// ---------------------------------------------------------------------------
// Chunk Modification Handler
// ---------------------------------------------------------------------------

void UVCMovementComponent::OnVoxelChunkModified(const FIntVector& ChunkCoord, EEditSource /*Source*/, const FVector& EditCenter, float EditRadius)
{
	// If the modified chunk is the one we're standing on, invalidate cache immediately
	if (ChunkCoord == CachedTerrainContext.CurrentChunkCoord)
	{
		TerrainContextCacheTimer = TerrainCacheDuration; // Force refresh next tick
	}

	// An edit that reaches the pawn may have closed terrain around it. The pawn still stands on the OLD
	// collision until the chunk re-cooks, so arm a check that runs when the new collision lands.
	const ACharacter* Character = GetCharacterOwner();
	const UWorld* World = GetWorld();
	if (!Character || !World || !Character->HasAuthority())
	{
		return;
	}
	const UCapsuleComponent* Capsule = Character->GetCapsuleComponent();
	const float Reach = (Capsule ? Capsule->GetScaledCapsuleHalfHeight() : 100.f) + 200.f;
	const FVector PawnLocation = Character->GetActorLocation();
	bool bReachesPawn = false;
	if (EditRadius > 0.f)
	{
		// A brush: its sphere.
		bReachesPawn = FVector::DistSquared(EditCenter, PawnLocation) <= FMath::Square(EditRadius + Reach);
	}
	else
	{
		// No centre: a batch of single-voxel edits (a POI's terraform, a campsite pad, a dungeon stamp), undo, a clear or
		// a load. The box of the voxels the edit changed in this chunk, which the edit manager gives while it broadcasts;
		// without it, the whole chunk. Chunks are world-aligned boxes on every world mode, a planet's too.
		const UVoxelChunkManager* ChunkMgr = UVoxelChunkManager::Find(World);
		const UVoxelWorldConfiguration* Config = ChunkMgr ? ChunkMgr->GetConfiguration() : nullptr;
		if (Config)
		{
			FIntVector LocalMin(0), LocalMax(Config->ChunkSize - 1);
			if (const UVoxelEditManager* EditMgr = ChunkMgr->GetEditManager())
			{
				EditMgr->GetBroadcastEditBounds(LocalMin, LocalMax);
			}
			const FBox Edited = GetEditedVoxelWorldBox(ChunkCoord, LocalMin, LocalMax, Config->WorldOrigin, Config->ChunkSize,
				Config->VoxelSize);
			bReachesPawn = Edited.ComputeSquaredDistanceToPoint(PawnLocation) <= FMath::Square(Reach);
		}
	}
	if (bReachesPawn)
	{
		EmbedCheckArmedUntil = World->GetTimeSeconds() + 10.0;
	}
}

FBox UVCMovementComponent::GetEditedVoxelWorldBox(const FIntVector& ChunkCoord, const FIntVector& LocalMin,
	const FIntVector& LocalMax, const FVector& WorldOrigin, int32 ChunkSize, float VoxelSize)
{
	// Voxel i of a chunk covers [i, i + 1) voxels from the chunk's minimum corner (UVoxelEditManager::WorldToLocalPos).
	const FVector ChunkMin = WorldOrigin + FVector(ChunkCoord) * (double(ChunkSize) * VoxelSize);
	return FBox(ChunkMin + FVector(LocalMin) * VoxelSize, ChunkMin + FVector(LocalMax + FIntVector(1)) * VoxelSize);
}

bool UVCMovementComponent::IsEmbedCheckArmed() const
{
	const UWorld* World = GetWorld();
	return World && EmbedCheckArmedUntil >= 0.0 && World->GetTimeSeconds() <= EmbedCheckArmedUntil;
}

void UVCMovementComponent::SetSprinting(bool bWantsSprint)
{
	bWantsToSprint = bWantsSprint;
}

void UVCMovementComponent::SetWantsToAscend(bool bWantsAscend)
{
	bWantsToAscend = bWantsAscend;
}

bool UVCMovementComponent::IsSprinting() const
{
	// Intent, not speed: acceleration is the input direction, so a sprint starts with the first step.
	return bWantsToSprint && !bSprintExhausted && IsMovingOnGround() && !IsCrouching()
		&& GetCurrentAcceleration().SizeSquared() > 1.f;
}

float UVCMovementComponent::GetMaxSpeed() const
{
	const float Speed = Super::GetMaxSpeed();
	// With the gait table the sprint row sets MaxWalkSpeed itself (C4); without it the sprint multiplies the walk.
	if (bUseGaitTable)
	{
		return Speed;
	}
	return (MovementMode == MOVE_Walking && IsSprinting()) ? Speed * SprintSpeedMultiplier : Speed;
}

void UVCMovementComponent::UpdateFromCompressedFlags(uint8 Flags)
{
	Super::UpdateFromCompressedFlags(Flags);
	bWantsToSprint = (Flags & FSavedMove_Character::FLAG_Custom_0) != 0;
	bWantsToAscend = (Flags & FSavedMove_Character::FLAG_Custom_1) != 0;
	bWantsToWalk = (Flags & FSavedMove_Character::FLAG_Custom_2) != 0;
	bWantsClipGaitCaps = (Flags & FSavedMove_Character::FLAG_Custom_3) != 0;
}

FNetworkPredictionData_Client* UVCMovementComponent::GetPredictionData_Client() const
{
	if (!ClientPredictionData)
	{
		UVCMovementComponent* MutableThis = const_cast<UVCMovementComponent*>(this);
		MutableThis->ClientPredictionData = new FNetworkPredictionData_Client_VC(*this);
	}
	return ClientPredictionData;
}

float UVCMovementComponent::GetOwnerStamina() const
{
	const IAbilitySystemInterface* WithASC = Cast<IAbilitySystemInterface>(GetOwner());
	const UAbilitySystemComponent* ASC = WithASC ? WithASC->GetAbilitySystemComponent() : nullptr;
	const FGameplayAttribute StaminaAttribute = UVCCharacterAttributeSet::GetStaminaAttribute();
	return (ASC && ASC->HasAttributeSetForAttribute(StaminaAttribute)) ? ASC->GetNumericAttribute(StaminaAttribute) : -1.f;
}

void UVCMovementComponent::TickStamina(float DeltaTime)
{
	const IAbilitySystemInterface* WithASC = Cast<IAbilitySystemInterface>(GetOwner());
	UAbilitySystemComponent* ASC = WithASC ? WithASC->GetAbilitySystemComponent() : nullptr;
	const FGameplayAttribute StaminaAttribute = UVCCharacterAttributeSet::GetStaminaAttribute();
	if (!ASC || !ASC->HasAttributeSetForAttribute(StaminaAttribute))
	{
		return;
	}

	// Spend only while the sprint actually carries the pawn: holding it against a wall or a ledge costs nothing.
	if (IsSprinting() && GetHorizontalSpeedSquared(Velocity) > FMath::Square(100.f))
	{
		TimeSinceSprint = 0.f;
		PendingStaminaDelta -= SprintStaminaPerSecond * DeltaTime;
	}
	else if (ASC->HasMatchingGameplayTag(CGFGameplayTags::State_Blocking))
	{
		// A raised guard holds the stamina where its blocks left it (D94): no regeneration until it comes down.
		TimeSinceSprint = 0.f;
	}
	else
	{
		TimeSinceSprint += DeltaTime;
		if (TimeSinceSprint >= StaminaRegenDelay)
		{
			// Soaked (State.Weather.Wet, the weather plan's P5): the regeneration slows.
			const float Regen = ASC->HasMatchingGameplayTag(VCGameplayTags::State_Weather_Wet) ? WetStaminaRegenMultiplier : 1.f;
			PendingStaminaDelta += StaminaRegenPerSecond * Regen * DeltaTime;
		}
	}

	// Write the attribute ~10 times a second rather than every frame (it replicates on change).
	StaminaWriteTimer += DeltaTime;
	if (StaminaWriteTimer < 0.1f || FMath::IsNearlyZero(PendingStaminaDelta))
	{
		return;
	}
	StaminaWriteTimer = 0.f;
	const float Current = ASC->GetNumericAttribute(StaminaAttribute);
	const float Max = ASC->GetNumericAttribute(UVCCharacterAttributeSet::GetMaxStaminaAttribute());
	const float Target = FMath::Clamp(Current + PendingStaminaDelta, 0.f, Max);
	PendingStaminaDelta = 0.f;
	if (!FMath::IsNearlyEqual(Target, Current))
	{
		ASC->ApplyModToAttribute(StaminaAttribute, EGameplayModOp::Override, Target);
	}
}

bool UVCMovementComponent::TryClimbOutOfWater(const FHitResult& Hit)
{
	ACharacter* Character = GetCharacterOwner();
	UWorld* World = GetWorld();
	if (!Character || !World || !UpdatedComponent)
	{
		return false;
	}
	const float HalfHeight = Character->GetSimpleCollisionHalfHeight();
	const float Radius = Character->GetSimpleCollisionRadius();

	// Only at the surface (head out or nearly), only into something steep, and only when trying to go that way. Heights
	// and the horizontal are in the gravity frame (local up on a planet, WM-W2).
	const FVector Up = FVCGravityFrame::GetUp(this);
	const FVector Push = GetHorizontalDirection(Acceleration);
	if (CachedTerrainContext.WaterDepth > HalfHeight * 1.5f || GetGravitySpaceZ(Hit.ImpactNormal) > 0.7f || Push.IsNearlyZero()
		|| FVector::DotProduct(Push, -GetHorizontalDirection(Hit.ImpactNormal)) < 0.3f)
	{
		return false;
	}

	// Look for a floor just past the bank edge, no higher than the reach.
	const FVector Location = UpdatedComponent->GetComponentLocation();
	const float FeetZ = GetGravitySpaceZ(Location) - HalfHeight;
	const float Reach = HalfHeight + ShoreClimbHeight;
	const FVector ProbeTop = Location + Push * (Radius + 25.f) + Up * Reach;
	const FVector ProbeBottom = ProbeTop - Up * (Reach + HalfHeight);
	FCollisionQueryParams Params(SCENE_QUERY_STAT(ShoreClimb), false, Character);
	FHitResult Floor;
	const FCollisionShape Capsule = FCollisionShape::MakeCapsule(Radius, HalfHeight);
	// The capsule stands along local up (the gravity frame's rotation; identity for the default gravity).
	const FQuat CapsuleRotation = HasCustomGravity() ? GetWorldToGravityTransform() : FQuat::Identity;
	if (!World->SweepSingleByChannel(Floor, ProbeTop, ProbeBottom, CapsuleRotation, UpdatedComponent->GetCollisionObjectType(),
		Capsule, Params) || Floor.bStartPenetrating || !IsWalkable(Floor))
	{
		return false;
	}

	// The ledge must lift the feet out of swimming depth (the water line is FeetZ + WaterDepth).
	const float LedgeFeetZ = GetGravitySpaceZ(Floor.Location) - HalfHeight;
	const float WaterLineZ = FeetZ + CachedTerrainContext.WaterDepth;
	if (LedgeFeetZ < WaterLineZ - SwimmingEntryDepth * 0.5f || LedgeFeetZ > FeetZ + Reach)
	{
		return false;
	}

	Character->SetActorLocation(Floor.Location + Up * 2.f, false, nullptr, ETeleportType::None);
	SetMovementMode(MOVE_Walking);
	MaxAcceleration = BaseMaxAcceleration;
	Velocity = Push * FMath::Min(FMath::Sqrt(GetHorizontalSpeedSquared(Velocity)), MaxWalkSpeed);
	return true;
}

void UVCMovementComponent::TickBreath(float DeltaTime)
{
	ACharacter* Character = GetCharacterOwner();
	const IAbilitySystemInterface* WithASC = Cast<IAbilitySystemInterface>(Character);
	UAbilitySystemComponent* ASC = WithASC ? WithASC->GetAbilitySystemComponent() : nullptr;
	const FGameplayAttribute BreathAttribute = UVCCharacterAttributeSet::GetBreathAttribute();
	// Players only for now: wildlife avoids water and has no way to come up for air.
	if (!Character || !Character->IsPlayerControlled() || !ASC || !ASC->HasAttributeSetForAttribute(BreathAttribute))
	{
		return;
	}

	// Sample ten times a second, like the terrain context (a voxel water query each frame is wasted work).
	BreathTimer += DeltaTime;
	if (BreathTimer < 0.1f)
	{
		return;
	}
	const float Elapsed = BreathTimer;
	BreathTimer = 0.f;

	const FVector Head = Character->GetActorLocation()
		+ FVCGravityFrame::GetUp(this) * (Character->GetSimpleCollisionHalfHeight() * HeadHeightFraction);
	float HeadDepth = 0.f;
	// The voxel holding the water line is flagged water top to bottom, so a head floating just above the line still
	// lands in a water voxel: it is under only when it is also below the water level.
	bHeadUnderwater = FVCTerrainQueryHelper::IsPositionUnderwater(GetWorld(), Head, HeadDepth) && HeadDepth > 0.f;

	const float Current = ASC->GetNumericAttribute(BreathAttribute);
	const float Max = ASC->GetNumericAttribute(UVCCharacterAttributeSet::GetMaxBreathAttribute());
	const float Target = FMath::Clamp(Current + (bHeadUnderwater ? -BreathLossPerSecond : BreathRegenPerSecond) * Elapsed, 0.f, Max);
	if (!FMath::IsNearlyEqual(Target, Current))
	{
		ASC->ApplyModToAttribute(BreathAttribute, EGameplayModOp::Override, Target);
	}

	// Out of air underwater: a Pure hit every second through the combat pipeline (respawn on death as usual).
	if (bHeadUnderwater && Target <= 0.f && DrowningDamagePerSecond > 0.f)
	{
		DrowningTimer += Elapsed;
		if (DrowningTimer >= 1.f)
		{
			DrowningTimer -= 1.f;
			const FCGFDamageContext Drowning = UVCCombatStatics::MakeDamageContext(nullptr, nullptr, DrowningDamagePerSecond,
				CGFGameplayTags::Damage_Type_Pure, /*bIgnoreFaction=*/true);
			UVCCombatStatics::ApplyDamageToActor(Character, Drowning);
		}
	}
	else
	{
		DrowningTimer = 0.f;
	}
}

void UVCMovementComponent::TryBindCollisionReady()
{
	if (bBoundCollisionReady)
	{
		return;
	}
	UVoxelChunkManager* ChunkMgr = UVoxelChunkManager::Find(GetWorld());
	UVoxelCollisionManager* ColMgr = ChunkMgr ? ChunkMgr->GetCollisionManager() : nullptr;
	if (ColMgr)
	{
		ColMgr->OnCollisionReady.AddUObject(this, &UVCMovementComponent::OnVoxelCollisionReady);
		bBoundCollisionReady = true;
	}
}

void UVCMovementComponent::OnVoxelCollisionReady(const FIntVector& ChunkCoord)
{
	const UWorld* World = GetWorld();
	const ACharacter* Character = GetCharacterOwner();
	if (!World || !Character || !Character->HasAuthority() || EmbedCheckArmedUntil < 0.0)
	{
		return;
	}
	if (World->GetTimeSeconds() > EmbedCheckArmedUntil)
	{
		EmbedCheckArmedUntil = -1.0;
		return;
	}

	// Only the chunks the capsule can touch matter.
	UVoxelChunkManager* ChunkMgr = UVoxelChunkManager::Find(World);
	if (!ChunkMgr)
	{
		return;
	}
	const FIntVector PawnChunk = ChunkMgr->WorldToChunkCoord(Character->GetActorLocation());
	const FIntVector Delta = ChunkCoord - PawnChunk;
	if (FMath::Abs(Delta.X) > 1 || FMath::Abs(Delta.Y) > 1 || FMath::Abs(Delta.Z) > 1)
	{
		return;
	}

	if (ResolveTerrainEmbedding())
	{
		EmbedCheckArmedUntil = -1.0;
	}
}

bool UVCMovementComponent::ResolveTerrainEmbedding()
{
	// A seated character is where its seat is; terrain that closes around the car is the car's to deal with.
	if (bSeated)
	{
		return false;
	}
	ACharacter* Character = GetCharacterOwner();
	UWorld* World = GetWorld();
	UVoxelChunkManager* ChunkMgr = World ? UVoxelChunkManager::Find(World) : nullptr;
	const UVoxelWorldConfiguration* Config = ChunkMgr ? ChunkMgr->GetConfiguration() : nullptr;
	const UCapsuleComponent* Capsule = Character ? Character->GetCapsuleComponent() : nullptr;
	if (!Character || !Character->HasAuthority() || !Config || !Capsule)
	{
		return false;
	}

	const float VoxelSize = Config->VoxelSize;
	const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
	const FVector Center = Character->GetActorLocation();

	// Nearest voxel sample (the lookup floors, so offset by half a voxel). Embedded means the capsule centre AND
	// its upper body sit in solid voxels: a pawn standing on a steep slope can have one sample in the slope
	// beside it, but never both.
	auto IsSolidAt = [ChunkMgr, VoxelSize](const FVector& P)
	{
		return ChunkMgr->GetVoxelAt(P + FVector(VoxelSize * 0.5f)).IsSolid();
	};
	// Along local up (radial on a planet, WM-W2).
	const FVector Up = FVCGravityFrame::GetUp(this);
	if (!IsSolidAt(Center) || !IsSolidAt(Center + Up * (HalfHeight * 0.5f)))
	{
		return false;
	}

	// Scan up for the first run of air tall enough for the capsule.
	const int32 HeadroomSamples = FMath::CeilToInt((2.f * HalfHeight) / VoxelSize) + 1;
	int32 AirRun = 0;
	int32 FirstAirStep = INDEX_NONE;
	for (int32 Step = 1; Step <= EmbedResolveMaxScanVoxels; ++Step)
	{
		if (IsSolidAt(Center + Up * (Step * VoxelSize)))
		{
			AirRun = 0;
			FirstAirStep = INDEX_NONE;
			continue;
		}
		if (AirRun++ == 0)
		{
			FirstAirStep = Step;
		}
		if (AirRun >= HeadroomSamples)
		{
			break;
		}
	}
	if (FirstAirStep == INDEX_NONE || AirRun < HeadroomSamples)
	{
		UE_LOG(LogVoxelCharacter, Warning, TEXT("%s is embedded in terrain at %s but no headroom was found within %d voxels."),
			*Character->GetName(), *Center.ToCompactString(), EmbedResolveMaxScanVoxels);
		return false;
	}

	// The surface sits between the last solid sample and the first air one; snap onto the collision there.
	FCollisionQueryParams Params(SCENE_QUERY_STAT(VoxelEmbedResolve), false, Character);
	FHitResult Hit;
	FVector Target;
	if (!HasCustomGravity())
	{
		const float SurfaceGuessZ = Center.Z + (FirstAirStep - 0.5f) * VoxelSize;
		Target = FVector(Center.X, Center.Y, SurfaceGuessZ + HalfHeight + 5.f);
		if (World->LineTraceSingleByChannel(Hit, FVector(Center.X, Center.Y, SurfaceGuessZ + 2.f * HalfHeight),
			FVector(Center.X, Center.Y, SurfaceGuessZ - 2.f * VoxelSize), Capsule->GetCollisionObjectType(), Params))
		{
			Target.Z = Hit.ImpactPoint.Z + HalfHeight + 5.f;
		}
	}
	else
	{
		// A planet: the same along local up.
		const FVector SurfaceGuess = Center + Up * ((FirstAirStep - 0.5f) * VoxelSize);
		Target = SurfaceGuess + Up * (HalfHeight + 5.f);
		if (World->LineTraceSingleByChannel(Hit, SurfaceGuess + Up * (2.f * HalfHeight), SurfaceGuess - Up * (2.f * VoxelSize),
			Capsule->GetCollisionObjectType(), Params))
		{
			Target = Hit.ImpactPoint + Up * (HalfHeight + 5.f);
		}
	}

	Character->SetActorLocation(Target, false, nullptr, ETeleportType::TeleportPhysics);
	Velocity = FVector::ZeroVector;
	SetMovementMode(MOVE_Falling);

	UE_LOG(LogVoxelCharacter, Log, TEXT("%s was embedded in terrain; lifted %.0f uu onto the new surface."),
		*Character->GetName(), FVector::DotProduct(Target - Center, Up));
	return true;
}
