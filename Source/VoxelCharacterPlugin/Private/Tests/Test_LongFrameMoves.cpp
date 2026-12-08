// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Movement/VCMovementComponent.h"

// ---------------------------------------------------------------------------
// A networked client's long frame (G337): with the project's settings (vc.Net.SplitLongFrames) a frame longer than the
// longest move the server accepts (MaxMoveDeltaTime, 0.125 s) is sent as equal moves each under it, so the client covers
// the whole frame, as the server's own forced update does after 0.25 s of silence. The engine's one move is clamped to
// 0.125 s (the time the client covers here is each move's time clamped as UpdateTimeStampAndDeltaTime clamps it).
// Red with `vc.Net.SplitLongFrames 0`, dev's behaviour before G337: a frame of 0.311 s covered 0.125 s.
// ---------------------------------------------------------------------------

namespace
{
	/** The time a client's moves cover: each piece clamped to the longest move, as the engine clamps a move. */
	float CoveredSeconds(const TArray<float, TInlineAllocator<UVCMovementComponent::MaxClientMovePieces>>& Pieces, float MaxMove)
	{
		float Covered = 0.f;
		for (const float Piece : Pieces)
		{
			Covered += FMath::Min(Piece, MaxMove);
		}
		return Covered;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCLongFrameMovesTest, "VoxelCharacter.Movement.LongFrameMoves",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVCLongFrameMovesTest::RunTest(const FString& Parameters)
{
	const float MaxMove = 0.125f;
	const bool bSplit = UVCMovementComponent::SplitsLongFrames();
	TArray<float, TInlineAllocator<UVCMovementComponent::MaxClientMovePieces>> Pieces;

	// The project's setting: a long frame covered whole (the frames G337 measured: 0.308 s gave a 94 uu correction).
	for (const float Frame : {0.15f, 0.2f, 0.25f, 0.311f, 0.4f})
	{
		UVCMovementComponent::PlanClientMovePieces(Frame, MaxMove, bSplit, Pieces);
		TestEqual(FString::Printf(TEXT("A frame of %.3f s: the client's moves cover it whole"), Frame), CoveredSeconds(Pieces, MaxMove), Frame, 1.0e-5f);
		for (const float Piece : Pieces)
		{
			TestTrue(FString::Printf(TEXT("A frame of %.3f s: each move (%.4f s) one the server accepts"), Frame, Piece), Piece <= MaxMove);
		}
	}

	// The planner itself, either way.
	TestEqual(TEXT("A short frame: one move"), UVCMovementComponent::PlanClientMovePieces(0.016f, MaxMove, true, Pieces), 1);
	TestEqual(TEXT("A short frame: the frame's time"), Pieces[0], 0.016f);
	TestEqual(TEXT("A frame of exactly the longest move: one move"), UVCMovementComponent::PlanClientMovePieces(MaxMove, MaxMove, true, Pieces), 1);
	TestEqual(TEXT("0.311 s split: three moves"), UVCMovementComponent::PlanClientMovePieces(0.311f, MaxMove, true, Pieces), 3);
	TestEqual(TEXT("0.311 s split: equal pieces"), Pieces[1], 0.311f / 3.f, 1.0e-6f);
	TestEqual(TEXT("0.4 s (the world's longest frame, MaxUndilatedFrameTime): four moves"), UVCMovementComponent::PlanClientMovePieces(0.4f, MaxMove, true, Pieces), 4);
	TestEqual(TEXT("Not split: one move (the engine clamps it)"), UVCMovementComponent::PlanClientMovePieces(0.311f, MaxMove, false, Pieces), 1);
	TestEqual(TEXT("Not split: the engine's one move covers 0.125 s"), CoveredSeconds(Pieces, MaxMove), MaxMove, 1.0e-6f);
	TestEqual(TEXT("Capped at MaxClientMovePieces"), UVCMovementComponent::PlanClientMovePieces(5.f, MaxMove, true, Pieces), UVCMovementComponent::MaxClientMovePieces);
	TestEqual(TEXT("No longest move: one move"), UVCMovementComponent::PlanClientMovePieces(0.3f, 0.f, true, Pieces), 1);
	return true;
}

#endif // WITH_AUTOMATION_TESTS
