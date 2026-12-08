// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Core/VCCharacterBase.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "GameplayEffectTypes.h"
#include "HAL/IConsoleManager.h"
#include "Movement/VCMovementComponent.h"
#include "Testing/VoxelTestChunkWorld.h"
#include "VoxelChunkManager.h"
#include "VoxelData.h"
#include "VoxelWaterLevels.h"
#include "VoxelWorldConfiguration.h"

// ---------------------------------------------------------------------------
// A swimmer's speed and the GAS speed multiplier (G322; CHARACTER_SYSTEM.md, "Swimming"): the swim's speed is the
// walk's base speed times VoxelSwimmingSpeedMultiplier times a speed multiplier. vc.Move.SwimSpeedAtOnce chooses which
// (D206): 1 the move's own (MoveSpeedMultiplier, as the gait table's speeds take it: a change reaches a swimmer at
// once), 0 the one the swim's first move had (a change waits for the next entry, as before G322).
//
// - VoxelCharacter.Water.SwimSpeed.Plane, .Planet: a streamed world with a lake laid over its ground. A pawn swims in
//   it with input. At the multiplier 1 its swim speed is the walk's base speed times VoxelSwimmingSpeedMultiplier, the
//   same float the swim had before G322, on every move under both values of the switch; a slow (0.85) during the swim
//   takes the swim's speed down at once with the switch at 1 and leaves it with the switch at 0; the next entry takes
//   it under both; the slow ending during the swim likewise.
// ---------------------------------------------------------------------------

#define VC_SWIM_SPEED_FLAGS (EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

namespace VCSwimSpeedTest
{
	constexpr float Slow = 0.85f;

	AVCCharacterBase* SpawnSwimmer(UWorld* World, const FVector& Location)
	{
		const FTransform Transform(Location);
		AVCCharacterBase* Character = World->SpawnActorDeferred<AVCCharacterBase>(AVCCharacterBase::StaticClass(), Transform,
			nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (Character)
		{
			Character->bWaitForTerrain = false;
			Character->FinishSpawning(Transform);
		}
		return Character;
	}

	/** The attribute's change as the ability system reports it to the movement (UVCCharacterAttributeSet::MoveSpeedMultiplier). */
	void SetMultiplier(UVCMovementComponent& Move, float Value)
	{
		FOnAttributeChangeData Data;
		Data.NewValue = Value;
		Move.OnMoveSpeedAttributeChanged(Data);
	}

	void Run(FAutomationTestBase& Test, bool bPlanet)
	{
		const FString Name = bPlanet ? TEXT("Planet") : TEXT("Plane");
		auto Say = [&Name](const FString& What) { return FString::Printf(TEXT("%s: %s"), *Name, *What); };
		IConsoleVariable* AtOnce = IConsoleManager::Get().FindConsoleVariable(TEXT("vc.Move.SwimSpeedAtOnce"));
		if (!Test.TestNotNull(*Say(TEXT("the switch vc.Move.SwimSpeedAtOnce exists")), AtOnce))
		{
			// Before G322 there is no switch: the swim keeps its entry's speed, which the checks under 0 below still read.
		}

		VoxelTesting::FTestChunkWorld W;
		W.Create(bPlanet ? TEXT("VCSwimSpeedPlanet") : TEXT("VCSwimSpeedPlane"), /*bInitializeActorsForPlay=*/true);
		if (AWorldSettings* WorldSettings = W.World->GetWorldSettings())
		{
			WorldSettings->NotifyBeginPlay();
		}
		if (bPlanet)
		{
			W.ConfigureSmallPlanet();
			W.Config->WaterRadius = W.Config->WorldRadius - 3000.0f; // the sea under every piece of land
		}
		else
		{
			W.ConfigureSmallPlane();
			W.Config->WaterLevel = -3000.0f;
		}
		W.Config->bEnableWaterLevel = true;
		W.StartManager();
		UVoxelChunkManager* Manager = W.Manager;
		const FVoxelWaterFrame Frame = Manager->GetWaterLevels().GetFrame();

		// The lake: 12 x 12 cells of 200 uu over a point of the ground, 300 over its highest ground, so every column of it
		// holds water; the swim crosses it along Way.
		const FVector SiteDirection = FVector(0.35, -0.3, 0.88).GetSafeNormal();
		const FVector Site = bPlanet ? Manager->GetGeneratedSurfacePoint(Frame.Center + SiteDirection * Frame.DatumRadius)
			: Manager->GetGeneratedSurfacePoint(FVector(-2100.0, 1900.0, 0.0));
		const FVector Up = Manager->GetUpVectorAt(Site);
		const FVector Way = bPlanet ? FVector::CrossProduct(FVector::UpVector, Up).GetSafeNormal() : FVector::ForwardVector;
		const FVector Across = FVector::CrossProduct(Up, Way);
		auto ColumnAt = [&](double Along, double AcrossDistance)
		{
			if (!bPlanet)
			{
				return FVector(Site.X, Site.Y, 0.0) + Way * Along + Across * AcrossDistance;
			}
			return Frame.Center + (Up * Frame.DatumRadius + Way * Along + Across * AcrossDistance).GetSafeNormal() * Frame.DatumRadius;
		};
		auto AtLevel = [&](double Along, double AcrossDistance, double Level)
		{
			const FVector Column = ColumnAt(Along, AcrossDistance);
			return bPlanet ? Frame.Center + (Column - Frame.Center).GetSafeNormal() * Level : FVector(Column.X, Column.Y, Level);
		};
		const double Half = 1200.0;
		double Highest = -TNumericLimits<double>::Max();
		for (double Along = -Half; Along <= Half; Along += 200.0)
		{
			for (double AcrossDistance = -Half; AcrossDistance <= Half; AcrossDistance += 200.0)
			{
				Highest = FMath::Max(Highest, Frame.HeightOf(Manager->GetGeneratedSurfacePoint(ColumnAt(Along, AcrossDistance))));
			}
		}
		const double Level = Highest + 300.0;
		const FVector Corner = ColumnAt(-Half, -Half);
		const TSharedRef<const FVoxelWaterLake> Cells = bPlanet
			? FVoxelWaterLake::MakeOnSphere((ColumnAt(0.0, 0.0) - Frame.Center).GetSafeNormal(), Frame.DatumRadius, 200.0, FIntPoint(12, 12), TBitArray<>(true, 144))
			: FVoxelWaterLake::Make(FVector2D(FMath::Min(Corner.X, ColumnAt(Half, Half).X), FMath::Min(Corner.Y, ColumnAt(Half, Half).Y)), 200.0, FIntPoint(12, 12),
				TBitArray<>(true, 144));
		Manager->AddWaterBody(FVoxelWaterBody::MakeLake(31, Level, Cells, Frame, 2000.0));
		W.SetViewer(AtLevel(0.0, 0.0, Level + 300.0));
		Test.TestTrue(*Say(TEXT("the world settles")), W.Settle());

		const FVector Start = AtLevel(-900.0, 0.0, Level - 120.0);
		if (!Test.TestTrue(*Say(TEXT("the lake's columns hold flagged water (non-vacuous)")), Manager->GetVoxelAt(Start).HasWaterFlag()
			&& Manager->GetVoxelAt(AtLevel(900.0, 0.0, Level - 120.0)).HasWaterFlag()))
		{
			W.World->EndPlay(EEndPlayReason::Quit); // the world began play (NotifyBeginPlay)
			W.Stop();
			return;
		}
		AVCCharacterBase* Character = SpawnSwimmer(W.World, Start);
		UVCMovementComponent* Move = Character ? Cast<UVCMovementComponent>(Character->GetCharacterMovement()) : nullptr;
		if (!Test.TestNotNull(*Say(TEXT("a pawn spawns in the lake")), Move))
		{
			W.World->EndPlay(EEndPlayReason::Quit); // the world began play (NotifyBeginPlay)
			W.Stop();
			return;
		}
		Move->bRunPhysicsWithNoController = true;
		Move->WindPushFactor = 0.f; // the world's weather is not this test's
		// The swim's own acceleration over its drag (256 / 1.5, about 171 uu/s) is under the speed cap, which a swimmer then
		// never reaches; with this one it does, so the swimmer's speed shows the cap it swims under.
		Move->SwimmingMaxAcceleration = 2000.f;
		// The walk's base speed as BeginPlay took it, and the swim's speed at the multiplier 1 as it was before G322: the
		// same float operations in the same order (ApplySwimSettings' expression).
		const float BaseWalk = Move->MaxWalkSpeed;
		const float SwimAtOne = BaseWalk * Move->VoxelSwimmingSpeedMultiplier * 1.f;
		const float SwimSlowed = BaseWalk * Move->VoxelSwimmingSpeedMultiplier * Slow;

		int32 Moves = 0;
		int32 MovesNotBitEqual = 0;
		// Ticks of a 60th with full input along the lake; each tick is one move.
		auto Tick = [&](int32 Frames)
		{
			for (int32 F = 0; F < Frames; ++F)
			{
				Character->AddMovementInput(Way, 1.f);
				Move->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
			}
		};
		auto Enter = [&](const FVector& From)
		{
			Character->SetActorLocation(From, false, nullptr, ETeleportType::TeleportPhysics);
			Move->Velocity = FVector::ZeroVector;
			Move->SetMovementMode(MOVE_Falling);
			Move->SetMovementMode(MOVE_Swimming);
		};
		auto Along = [&]() { return FVector::DotProduct(Move->Velocity, Way); };

		const int32 Before = AtOnce ? AtOnce->GetInt() : -1;
		for (const int32 Value : { 0, 1 })
		{
			const FString Mode = FString::Printf(TEXT("vc.Move.SwimSpeedAtOnce %d"), Value);
			if (AtOnce)
			{
				// Both values in every run, whatever the default (1 since D206 (b)); a value set at the console outranks
				// this one, so the side is checked rather than assumed.
				AtOnce->Set(Value, ECVF_SetByCode);
				Test.TestEqual(*Say(FString::Printf(TEXT("%s: the switch reads the value the side sets"), *Mode)), AtOnce->GetInt(), Value);
			}
			auto Check = [&](const TCHAR* What, float Expected)
			{
				Test.TestTrue(*Say(FString::Printf(TEXT("%s: %s: the swim speed %.4f, expected %.4f"), *Mode, What, Move->MaxSwimSpeed, Expected)),
					Move->IsSwimming() && Move->MaxSwimSpeed == Expected);
			};

			// The multiplier at 1: the swim's speed is the old one to the bit, every move.
			SetMultiplier(*Move, 1.f);
			Enter(Start);
			for (int32 F = 0; F < 90; ++F)
			{
				Tick(1);
				++Moves;
				MovesNotBitEqual += Move->MaxSwimSpeed == SwimAtOne ? 0 : 1;
			}
			Check(TEXT("1.5 s at the multiplier 1"), SwimAtOne);
			const double SpeedAtOne = Along();

			// A slow during the swim: at once with the switch at 1, not until the next entry with it at 0.
			SetMultiplier(*Move, Slow);
			Tick(60);
			const float AfterSlow = Value == 1 ? SwimSlowed : SwimAtOne;
			Check(TEXT("a slow during the swim"), AfterSlow);
			Test.AddInfo(Say(FString::Printf(TEXT("%s: swimming at %.1f uu/s at the multiplier 1, %.1f a second after a slow of %.2f began (the cap %.2f)"),
				*Mode, SpeedAtOne, Along(), Slow, Move->MaxSwimSpeed)));
			Test.TestTrue(*Say(FString::Printf(TEXT("%s: the swimmer goes no faster than its swim speed (%.2f uu/s)"), *Mode, Along())), Along() <= Move->MaxSwimSpeed + 0.5);
			Test.TestTrue(*Say(FString::Printf(TEXT("%s: ... and at it, nearly: the swim speed is what the moves take (%.2f uu/s)"), *Mode, Along())),
				Along() >= 0.95 * Move->MaxSwimSpeed);

			// Out of the water and in again: the slow under both values.
			Enter(Start);
			Tick(30);
			Check(TEXT("swimming again with the slow on"), SwimSlowed);

			// The slow ends during the swim.
			SetMultiplier(*Move, 1.f);
			Tick(30);
			Check(TEXT("the slow ending during the swim"), Value == 1 ? SwimAtOne : SwimSlowed);
			Enter(Start);
			Tick(30);
			Check(TEXT("swimming again with the slow over"), SwimAtOne);
		}
		if (AtOnce)
		{
			AtOnce->Set(Before, ECVF_SetByCode);
		}
		Test.TestEqual(*Say(FString::Printf(TEXT("of %d moves at the multiplier 1, those whose swim speed is not %.4f to the bit"), Moves, SwimAtOne)), MovesNotBitEqual, 0);
		Character->Destroy();
		W.World->EndPlay(EEndPlayReason::Quit); // the world began play (NotifyBeginPlay)
		W.Stop();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSwimSpeed_Plane, "VoxelCharacter.Water.SwimSpeed.Plane", VC_SWIM_SPEED_FLAGS)
bool FVCSwimSpeed_Plane::RunTest(const FString& Parameters)
{
	VCSwimSpeedTest::Run(*this, /*bPlanet=*/false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSwimSpeed_Planet, "VoxelCharacter.Water.SwimSpeed.Planet", VC_SWIM_SPEED_FLAGS)
bool FVCSwimSpeed_Planet::RunTest(const FString& Parameters)
{
	VCSwimSpeedTest::Run(*this, /*bPlanet=*/true);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
