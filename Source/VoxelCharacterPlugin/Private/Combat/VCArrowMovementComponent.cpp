// Copyright Daniel Raquel. All Rights Reserved.

#include "Combat/VCArrowMovementComponent.h"
#include "Movement/VCMovementComponent.h"
#include "VoxelCharacterPlugin.h"
#include "VoxelChunkManager.h"
#include "VoxelCollisionManager.h"
#include "VoxelWorldConfiguration.h"
#include "Components/SceneComponent.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#if WITH_WORLD_WEATHER
#include "WorldWeatherSubsystem.h"
#endif

UVCArrowMovementComponent::UVCArrowMovementComponent()
{
	bRotationFollowsVelocity = true;
	bShouldBounce = false;
	bInitialVelocityInLocalSpace = false;
	InitialSpeed = 0.f;
	MaxSpeed = 0.f; // no cap: the launch sets the speed
	ProjectileGravityScale = 1.f;
	// The gravity direction is read once a substep: 1/60 s keeps it fresh and an arrow at the bow's 6000 uu/s within
	// about one voxel a step.
	bForceSubStepping = true;
	MaxSimulationTimeStep = 1.f / 60.f;
	MaxSimulationIterations = 8;
}

void UVCArrowMovementComponent::InitializeComponent()
{
	Super::InitializeComponent();
	RefreshWorldBounds();
}

void UVCArrowMovementComponent::SetWorldBounds(const FVoxelWorldBounds& Bounds)
{
	CachedWorldBounds = Bounds;
	bHasWorldBounds = true;
}

void UVCArrowMovementComponent::RefreshWorldBounds()
{
	if (bHasWorldBounds)
	{
		return;
	}
	if (const UVoxelChunkManager* ChunkManager = UVoxelChunkManager::Find(GetWorld()))
	{
		SetWorldBounds(ChunkManager->GetWorldBounds());
	}
}

FVector UVCArrowMovementComponent::ComputeGravityAcceleration(const FVoxelWorldBounds& Bounds, const FVector& Location, float GravityZ)
{
	if (Bounds.Shape != EVoxelWorldBoundsShape::Shell)
	{
		return FVector(0.0, 0.0, GravityZ);
	}
	// The pawns' gravity function (one rule for bodies and arrows); GravityZ is negative for a pull, so its negation is
	// the pull's size toward the centre.
	const FVector Down = UVCMovementComponent::ComputePlanetGravityDirection(Location, Bounds.Center, FVector::DownVector);
	return Down * -GravityZ;
}

FVector UVCArrowMovementComponent::GetGravityAcceleration(const FVector& Location) const
{
	return ComputeGravityAcceleration(bHasWorldBounds ? CachedWorldBounds : FVoxelWorldBounds(), Location, GetGravityZ());
}

FVector UVCArrowMovementComponent::ComputeAcceleration(const FVector& InVelocity, float DeltaTime) const
{
	FVector Acceleration = Super::ComputeAcceleration(InVelocity, DeltaTime);
	if (HasPlanetGravity() && UpdatedComponent)
	{
		// The engine adds GetGravityZ along Z; on a planet that pull points at the centre from where the arrow is.
		Acceleration.Z -= GetGravityZ();
		Acceleration += GetGravityAcceleration(UpdatedComponent->GetComponentLocation());
	}
	if (!CachedWind.IsZero() && UpdatedComponent)
	{
		const FVector Up = -GetGravityAcceleration(UpdatedComponent->GetComponentLocation()).GetSafeNormal();
		Acceleration += ComputeWindAcceleration(InVelocity, CachedWind, WindHeading, Up.IsZero() ? FVector::UpVector : Up, WindResponse);
	}
	return Acceleration;
}

bool UVCArrowMovementComponent::IsBelowSurface(const FVector& Location, const FVector& SurfacePoint, const FVector& Up)
{
	return FVector::DotProduct(Location - SurfacePoint, Up) < 0.0;
}

FVector UVCArrowMovementComponent::ComputeWindAcceleration(const FVector& Velocity, const FVector& Wind, const FVector& Heading,
	const FVector& Up, float Response)
{
	// Across the heading in the local horizontal: the one direction the wind pushes an arrow aside (its speed along the
	// heading is the bow's, along up the drop is gravity's). Measured against the launch heading, not the arrow's own line,
	// across which it never moves.
	const FVector Across = FVector::CrossProduct(Up, Heading).GetSafeNormal();
	if (Response <= 0.f || Across.IsZero())
	{
		return FVector::ZeroVector;
	}
	return Across * (FVector::DotProduct(Wind - Velocity, Across) * Response);
}

void UVCArrowMovementComponent::RefreshWind(float DeltaTime)
{
	WindSampleRemaining -= DeltaTime;
	if (WindSampleRemaining > 0.f || !UpdatedComponent)
	{
		return;
	}
	WindSampleRemaining = WindSampleInterval;
#if WITH_WORLD_WEATHER
	if (const UWorldWeatherSubsystem* Weather = WindResponse > 0.f ? UWorldWeatherSubsystem::Get(this) : nullptr)
	{
		// The owner asks, so its exposure is cached between the weather's shelter reads and the trace ignores the arrow.
		const FWorldWeatherConditions Conditions = Weather->GetConditionsAt(UpdatedComponent->GetComponentLocation(), GetOwner());
		CachedWind = Conditions.WindVector * Conditions.Exposure;
		return;
	}
#endif
	CachedWind = FVector::ZeroVector;
}

void UVCArrowMovementComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	RefreshWorldBounds();
	if (WindHeading.IsZero() && !Velocity.IsNearlyZero())
	{
		WindHeading = Velocity.GetSafeNormal();
	}
	RefreshWind(DeltaTime);
	// The zero vector when there is no UpdatedComponent before the tick: harmless, as it is read only when there is one after
	const FVector StartLocation = UpdatedComponent ? UpdatedComponent->GetComponentLocation() : FVector::ZeroVector;
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	// A stop (a hit, the arrow sticking) clears UpdatedComponent.
	if (UpdatedComponent)
	{
		if (const UVoxelChunkManager* ChunkManager = UVoxelChunkManager::Find(GetWorld()))
		{
			StopInUncookedGround(*ChunkManager, StartLocation);
		}
	}
}

FVector UVCArrowMovementComponent::FindEntryPoint(TFunctionRef<bool(const FVector&)> IsGround, const FVector& Start, const FVector& End, int32 Bisections)
{
	FVector Air = Start;
	FVector Ground = End;
	for (int32 Step = 0; Step < Bisections; ++Step)
	{
		const FVector Middle = (Air + Ground) * 0.5;
		(IsGround(Middle) ? Ground : Air) = Middle;
	}
	return Air;
}

bool UVCArrowMovementComponent::StopInUncookedGround(const UVoxelChunkManager& ChunkManager, const FVector& StartLocation)
{
	const UVoxelCollisionManager* Collision = ChunkManager.GetCollisionManager();
	const FVector Location = UpdatedComponent->GetComponentLocation();
	if (!Collision || Collision->HasCollision(ChunkManager.WorldToChunkCoord(Location)))
	{
		return false; // cooked (solid, air or a body): the arrow's own sweep meets what is there
	}
	if (ChunkManager.HasGeneratedRelief() || ChunkManager.GetCaveEntrances().IsValid())
	{
		// The relief's ground is not the column's top: an overhang's roof has air under it and a cliff's face stands over
		// the height. Nor is it on a world with cave entrances: a tunnel's mouth is air under the generated height, as an
		// overhang's hollow is (IsUnderGeneratedGround reads the tunnels whose cells are stored). On either world the
		// generated voxel answers along the tick's path, sampled from its start a voxel at a time (at most
		// MaxPathSamples samples, the last the end; a longer step on a longer path), so a roof or a lip thinner than the
		// tick's travel is not flown through; the stop is where the path entered the ground (D233).
		const UVoxelWorldConfiguration* Configuration = ChunkManager.GetConfiguration();
		const double VoxelSize = Configuration ? FMath::Max(static_cast<double>(Configuration->VoxelSize), 1.0) : 100.0;
		const double Travel = FVector::Dist(StartLocation, Location);
		const double Step = FMath::Max(VoxelSize, Travel / MaxPathSamples);
		const int32 Samples = FMath::Clamp(FMath::CeilToInt32(Travel / Step), 1, MaxPathSamples);
		// The tick's start is taken to be in air (sampling begins a step after it): an arrow whose tick starts inside
		// generated ground stops within its first step
		FVector Air = StartLocation;
		FVector Ground = FVector::ZeroVector;
		bool bInGround = false;
		for (int32 Sample = 1; Sample <= Samples && !bInGround; ++Sample)
		{
			const FVector Point = Sample == Samples ? Location : StartLocation + (Location - StartLocation) * (Step * Sample / Travel);
			if (ChunkManager.IsUnderGeneratedGround(Point))
			{
				Ground = Point;
				bInGround = true;
			}
			else
			{
				Air = Point;
			}
		}
		if (!bInGround)
		{
			return false;
		}
		// The entry between the last sample in air and the first in ground
		const FVector Entry = FindEntryPoint([&ChunkManager](const FVector& Point) { return ChunkManager.IsUnderGeneratedGround(Point); },
			Air, Ground);
		const FVector EntryUp = ChunkManager.GetUpVectorAt(Entry);
		UE_LOG(LogVoxelCharacter, Verbose, TEXT("%s: past the cooked collision and in generated ground at (%.0f, %.0f, %.0f): stops at its entry (%.0f, %.0f, %.0f)"),
			*GetNameSafe(GetOwner()), Location.X, Location.Y, Location.Z, Entry.X, Entry.Y, Entry.Z);
		UpdatedComponent->SetWorldLocation(Entry, /*bSweep*/ false, nullptr, ETeleportType::TeleportPhysics);
		FHitResult EntryHit;
		EntryHit.bBlockingHit = true;
		EntryHit.Time = 1.f;
		EntryHit.TraceStart = StartLocation;
		EntryHit.TraceEnd = Location;
		EntryHit.Location = Entry;
		EntryHit.ImpactPoint = Entry;
		EntryHit.Normal = EntryUp;
		EntryHit.ImpactNormal = EntryUp;
		StopSimulating(EntryHit);
		return true;
	}
	const FVector Surface = ChunkManager.GetGeneratedSurfacePoint(Location);
	const FVector Up = ChunkManager.GetUpVectorAt(Location);
	if (!IsBelowSurface(Location, Surface, Up))
	{
		return false;
	}

	// Into ground with no collision cooked: it ends at the surface, as a hit on the terrain would.
	UE_LOG(LogVoxelCharacter, Verbose, TEXT("%s: past the cooked collision and below the surface at (%.0f, %.0f, %.0f): stops there"),
		*GetNameSafe(GetOwner()), Surface.X, Surface.Y, Surface.Z);
	UpdatedComponent->SetWorldLocation(Surface, /*bSweep*/ false, nullptr, ETeleportType::TeleportPhysics);
	FHitResult Hit;
	Hit.bBlockingHit = true;
	Hit.Time = 1.f;
	Hit.TraceStart = Location;
	Hit.TraceEnd = Surface;
	Hit.Location = Surface;
	Hit.ImpactPoint = Surface;
	Hit.Normal = Up;
	Hit.ImpactNormal = Up;
	StopSimulating(Hit);
	return true;
}
