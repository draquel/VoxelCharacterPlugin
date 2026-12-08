// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/SoftObjectPath.h"
#include "VoxelCoreTypes.h"
#include "VCServerJoinLoads.generated.h"

class AGameModeBase;
class UAnimInstance;
class UVCActionAnimSet;
class UVCCharacterAppearance;
class USkeletalMesh;
struct FStreamableHandle;

/**
 * What a player's join loads on a dedicated server, loaded ahead while the server starts (G321). A join spawns the
 * player's pawn, whose BeginPlay loads the player's action sets (the montages the server times and plays for root
 * motion), and dresses it: on a dedicated server only the body mesh changes, and when the appearance names no BodyMesh
 * that mesh is the parts actor's body component's, which the server read by loading the parts class (a MetaHuman's
 * Blueprint, with its face, grooms and outfit, none of which a server draws or reads). Every load was synchronous, inside
 * the frame that answered the join: 9.1 to 9.6 s on VoxelDemo's server process, every player on the server frozen.
 *
 * On a dedicated server's game world, at its BeginPlay, this loads in the background the action sets the settings name
 * and the appearances a player is given there without a choice of their own (NamedAppearances); for an appearance with no BodyMesh it loads the parts class,
 * reads its body component's mesh and keeps the mesh alone (the class is let go: the collector frees the parts).
 * UVCAppearanceComponent asks it for the body (FindServerBody) and loads no parts class when it has one.
 * `vc.Server.LoadAhead 0` gives the old path (nothing loaded ahead, the join loads it all).
 *
 * A world that draws (a client's, a listen server's, a standalone game's, PIE's) loads ahead too, as it begins play (G330):
 * the same action sets and appearances, and for each appearance what its dressing loads there (its body mesh, its parts
 * class, kept whole, since that machine spawns the parts, and its anim class), with the locomotion AnimBP the player's
 * mesh is given (vc.Anim.Locomotion's class). A player's pawn that spawns or comes into sight after the loads end loads
 * none of it; one that comes before waits inside its frame for what is still loading, as before. A client starts them
 * the tick after its first character is dressed (NotifyDressed), not at its begin play: its own pawn comes a few frames
 * after its world begins play and loads the same assets synchronously, and loads already in flight then made that frame
 * longer (0.1 to 0.9 s on VoxelDemo). A standalone game's and a listen host's world begins play inside the map's load,
 * about 4.6 s before the player's pawn is dressed there; the load is as long either way. Held until the world ends. `vc.Spawn.LoadAhead 0` gives the old path there (each first spawn or
 * first sight loads it inside its frame).
 */
UCLASS()
class VOXELCHARACTERPLUGIN_API UVCServerJoinLoads : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	/**
	 * Whether a world draws nothing, so a character in it needs only what the server computes from: a dedicated server's.
	 * @param World The world (null: false)
	 * @return True for a dedicated server's world
	 */
	static bool IsDrawlessWorld(const UWorld* World);

	/**
	 * The body mesh a dedicated server animates for an appearance that names no BodyMesh, read ahead from its parts class.
	 * @param Appearance The appearance
	 * @return The mesh, loaded; null when it was not read ahead (the old path, an appearance no one named, or still loading)
	 */
	USkeletalMesh* FindServerBody(const UVCCharacterAppearance* Appearance) const;

	/**
	 * Starts the loads ahead (OnWorldBeginPlay does it on a dedicated server; a test calls it on any world).
	 * @return True when a load was requested (false: the switch is off, nothing to load, or it already ran)
	 */
	bool StartLoadsAhead();

	/** @return True once every load ahead has finished (or none was requested) */
	bool AreLoadsDone() const;

	/**
	 * Pure: the assets a player's join loads on a dedicated server, from the project's settings and the game mode.
	 * @param ActionSets   The settings' player action sets
	 * @param Appearances  The appearances a player is given there (NamedAppearances; nulls are skipped)
	 * @return Their paths, each once
	 */
	static TArray<FSoftObjectPath> GatherJoinAssets(TConstArrayView<TSoftObjectPtr<UVCActionAnimSet>> ActionSets,
		TConstArrayView<TSoftObjectPtr<UVCCharacterAppearance>> Appearances);

	/**
	 * The appearances a player can be given on a world without a choice of their own, as AVCPlayerState::ResolveAppearance
	 * picks them: the game mode's, the settings' for the world's meshing mode (every mode's when the world's is not known),
	 * and the settings' default.
	 * @param GameMode  The world's game mode (null: the settings' alone)
	 * @param bHasWorld Whether the voxel world's meshing mode is known
	 * @param Meshing   The voxel world's meshing mode
	 * @return The appearances, each once, no null
	 */
	static TArray<TSoftObjectPtr<UVCCharacterAppearance>> NamedAppearances(const AGameModeBase* GameMode, bool bHasWorld, EMeshingMode Meshing);

	/**
	 * Marks this subsystem's world as one that draws nothing, for a test in a standalone world (a dedicated server's world
	 * is one by its net mode).
	 * @param bDrawless True to treat the world as a dedicated server's
	 */
	void SetDrawlessForTesting(bool bDrawless) { bDrawlessForTesting = bDrawless; }

	/** @return How many bodies were read ahead from parts classes */
	int32 GetServerBodyCount() const { return ServerBodies.Num(); }

	/**
	 * Pure: what dressing a character in an appearance loads on a machine (G330). On a world that draws nothing the body
	 * alone: the named BodyMesh, else the parts class to read it from (G321). On a world that draws: the BodyMesh, the parts
	 * class (its parts are spawned there) and, when the locomotion plays a named class, the appearance's AnimClass.
	 * @param Appearance       The appearance
	 * @param bDraws           Whether the world draws (false: a dedicated server's)
	 * @param bLocomotionClass Whether the player's locomotion plays a named class (vc.Anim.Locomotion 1 or 2)
	 * @return The paths, each once, no null
	 */
	static TArray<FSoftObjectPath> AppearanceAssets(const UVCCharacterAppearance& Appearance, bool bDraws, bool bLocomotionClass);

	/**
	 * The locomotion AnimBP a player's mesh is given on a machine that draws, as AVCCharacterBase::ApplyLocomotionAnimClass
	 * picks it before an appearance's own: the settings' class for vc.Anim.Locomotion's mode.
	 * @param Mode vc.Anim.Locomotion's value (0: the Blueprint's own class, nothing to load)
	 * @return The class's path, or a null one
	 */
	static TSoftClassPtr<UAnimInstance> LocomotionAnimClass(int32 Mode);

	/**
	 * @param Path An asset's path
	 * @return Whether the loads ahead hold it (loaded, kept for the world's life)
	 */
	bool IsHeld(const FSoftObjectPath& Path) const;

	/**
	 * Tells the loads a character was dressed in this world (UVCAppearanceComponent::ApplyAppearance). On a client that
	 * waits for its first dressing (G330) the loads ahead start on the next tick, once that frame's own loads are done.
	 */
	void NotifyDressed();

	/** @return Whether the loads ahead were started (or found nothing to start), for the tests */
	bool HasStarted() const { return bStarted; }

	/** @return Whether this client waits for its first dressing to start its loads ahead (G330) */
	bool IsWaitingForDressing() const { return bWaitsForDressing; }

	/**
	 * Treats this subsystem's world as a client's, for a test in a standalone world (a client's world is one by its net mode).
	 * @param bClient True to treat the world as a client's
	 */
	void SetClientForTesting(bool bClient) { bClientForTesting = bClient; }

	/**
	 * Lets OnWorldBeginPlay load ahead on a world that draws while automation tests run (it does not otherwise: a test's
	 * world would start loading a MetaHuman it never dresses, as the locomotion AnimBP is not loaded under tests either).
	 * @param bAllow True to load ahead at the world's begin play as a game would
	 */
	void SetDrawnLoadsInTestsForTesting(bool bAllow) { bDrawnLoadsInTestsForTesting = bAllow; }

private:
	/** Starts the loads ahead of a world that draws (G330): StartLoadsAhead's other branch. */
	bool StartDrawnLoadsAhead();
	void HandleFirstStage();
	void HandleSecondStage();
	/** HandleSecondStage on a world that draws: everything loaded is held, nothing is let go (G330). */
	void HandleDrawnSecondStage();
	void Release();
	/** Gives the world's settings back the loading priority StartLoadsAhead raised. */
	void LowerLoadingPriority();

	TSharedPtr<FStreamableHandle> FirstStage;
	TSharedPtr<FStreamableHandle> SecondStage;
	bool bStarted = false;
	bool bFirstHandled = false;
	bool bSecondHandled = false;
	bool bRaisedLoadingPriority = false;
	bool bDrawlessForTesting = false;
	bool bDrawnLoadsInTestsForTesting = false;
	bool bClientForTesting = false;
	/** A client's loads ahead wait for its first dressing (G330): set at begin play, cleared when they are scheduled. */
	bool bWaitsForDressing = false;
	/** Whether these loads are a world that draws (G330): its parts classes are kept, no body is read from them. */
	bool bDrawnLoads = false;
	double StartedSeconds = 0.0;

	/** The appearances loaded ahead and the action sets, and on a world that draws all its dressing loads (held for the world's life). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UObject>> Held;

	/** Per appearance path, the body read from its parts class (held: the parts class is let go). */
	UPROPERTY(Transient)
	TMap<FSoftObjectPath, TObjectPtr<USkeletalMesh>> ServerBodies;
};
