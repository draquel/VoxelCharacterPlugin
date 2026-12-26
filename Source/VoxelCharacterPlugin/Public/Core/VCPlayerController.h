// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "GameplayTagContainer.h"
#include "Core/VCTypes.h"
#include "Types/CGFCommonEnums.h"
#include "VCPlayerController.generated.h"

class UVCInputConfig;
enum class EVCSeatAction : uint8;
class UInputMappingContext;
class UUserWidget;
class UInventoryComponent;
class UContainerComponent;
class UItemCursorWidget;
class UEquipmentManagerComponent;
class UVCMinimapWidget;
class UVCMapExplorationComponent;
class UVoxelEditReplicationComponent;
class UVCWorldMapWidget;
class UVoxelChunkManager;
class UVoxelWorldConfiguration;
struct FVoxelBrushParams;
struct FVoxelTreeInstance;

/** A voxel modification was (partially) blocked — RejectedVoxelCount voxels refused the edit. */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnVCVoxelEditBlocked, int32, RejectedVoxelCount);

/** Authority: a dug voxel paid the gather table (its material, the item, how many). */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnVCVoxelGathered, uint8, MaterialId, FPrimaryAssetId, ItemId, int32, Count);

/**
 * Player controller for the voxel character system.
 *
 * Manages Enhanced Input mapping contexts, input mode switching
 * (gameplay vs UI), and server-authoritative voxel modification RPCs.
 */
UCLASS()
class VOXELCHARACTERPLUGIN_API AVCPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	AVCPlayerController();

	/** Input configuration DataAsset (assign in Blueprint or GameMode defaults). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input")
	TObjectPtr<UVCInputConfig> InputConfig;

	/** Accessor for the InputConfig (used by character for input binding). */
	const UVCInputConfig* GetInputConfig() const { return InputConfig; }

	// --- Input Mode ---

	/** Switch to game input (hide cursor, capture mouse). */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|Input")
	void SetGameInputMode();

	/** Switch to UI input (show cursor, release mouse). */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|Input")
	void SetUIInputMode(UUserWidget* FocusWidget = nullptr);

	/** @return True while a UI has the input (inventory, crafting, map, pause menu): the block feedback hides. */
	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|Input")
	bool IsInUIMode() const { return bIsInUIMode; }

	// --- UI ---

	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|UI")
	void ToggleInventoryUI();

	/**
	 * Open or close the pause menu (Resume, Save, Quit; QA R20). Pauses the game only when nobody else is playing:
	 * standalone, or a listen server with one player. A client in a multiplayer game gets the menu, unpaused.
	 */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|UI")
	void TogglePauseMenu();

	/** Close the pause menu and unpause if it paused. */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|UI")
	void ResumeFromPauseMenu();

	/** Ask the server to save the world now (the pause menu's Save); the save system toasts "Game saved". */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|UI")
	void RequestSaveGame();

	/** Leave the game (ends PIE in the editor); the world saves itself on the way out. */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|UI")
	void QuitFromPauseMenu();

	/** The pause menu is on screen. */
	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|UI")
	bool IsPauseMenuOpen() const;

	/** Override class for the pause menu (None = UVCPauseMenuWidget). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VoxelCharacter|UI")
	TSubclassOf<UUserWidget> PauseMenuWidgetClass;

	/** Open / close the hand-crafting panel (C key; feature 8). */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|UI")
	void ToggleCraftingUI();

	/** Open the campsite panel for a rest point (the server confirms the interaction first). */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|UI")
	void OpenCampsiteUI(AActor* RestPoint);

	/** Close the campsite panel. */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|UI")
	void CloseCampsiteUI();

	/** Every machine's change of pawn: the controller follows the new pawn's inventory and lets go of the old one's. */
	virtual void SetPawn(APawn* InPawn) override;

	/**
	 * Shows the container screen: the container's slots on the left, the player's own inventory on the right, the mouse
	 * free. Called when the player's inventory is told a container opened to it. The crafting and campsite panels close,
	 * the plain inventory screen gives way, an item on the cursor is put back. A driver's screen does not open, and the
	 * server is asked to close the container (D295).
	 * @param Container the container the server opened to this player
	 */
	void OpenContainerUI(UContainerComponent* Container);

	/**
	 * Hides the container screen and clears an item on the cursor (a mark on the screen, not a moved item).
	 * @param bTellServer true when the player closes it (the inventory key, Esc): the server is asked to close the
	 *        container. False when the server already closed it.
	 */
	void CloseContainerUI(bool bTellServer);

	/**
	 * A left click on an inventory slot, as the panels and the hotbar report it: what it does is decided by
	 * VCItemClicks::Decide and carried out here.
	 * @param SlotIndex the slot clicked
	 * @param Inventory the inventory the slot is in: the player's own or the open container's
	 * @param bShift shift was down (the item goes to the other panel)
	 */
	void ClickInventorySlot(int32 SlotIndex, UInventoryComponent* Inventory, bool bShift);

	/** Server -> owning client: show the campsite panel for a rest point the player just used. */
	UFUNCTION(Client, Reliable)
	void Client_OpenCampsite(AActor* RestPoint);

	/** Server -> owning client: a dig yielded items (Count 0 = plain message). Toast "+N Name". */
	UFUNCTION(Client, Reliable)
	void Client_NotifyGathered(const FText& ItemName, int32 Count);

	/**
	 * Server -> owning client: flash a HUD toast. For server-side outcomes the player should see (a refused
	 * block placement, a failed interaction, a save).
	 * @param Text     Message to show
	 * @param Duration Seconds on screen
	 */
	UFUNCTION(Client, Reliable)
	void Client_ShowToast(const FText& Text, float Duration = 3.0f);

	/** @return True while the campsite panel is open. */
	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|UI")
	bool IsCampsiteUIOpen() const { return bCampsiteOpen; }

	/** @return True while the hand-crafting panel is open. */
	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|UI")
	bool IsCraftingUIOpen() const { return bCraftingOpen; }

	/** @return True while the inventory panels are open. */
	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|UI")
	bool IsInventoryUIOpen() const { return bInventoryOpen; }

	/** @return Whether the container screen is open */
	bool IsContainerUIOpen() const { return bContainerOpen; }

	/** @return The container screen's widget (null before the first container was opened) */
	UUserWidget* GetContainerWidget() const { return ContainerWidget; }

	/** @return Whether an item is on the cursor */
	bool IsItemHeld() const { return HeldSourceType != EVCHeldSource::None; }

	/** @return True while the world map is open. */
	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|UI")
	bool IsWorldMapUIOpen() const { return bWorldMapOpen; }

	/**
	 * Show a seated player its seat's line where the interaction prompt falls back to ("Get out", or why not yet).
	 * @param Text The line; empty hides the prompt
	 */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|UI")
	void ShowSeatPrompt(const FText& Text);

	/** Shut the panels the pawn's seat does not allow (D295): crafting for anyone seated, the inventory and the map for a driver. */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|UI")
	void CloseSeatRefusedPanels();

	/**
	 * @param Action A kind of action
	 * @return Whether the pawn's seat allows it now (AVCCharacterBase::MayDoSeated); true with no pawn of ours
	 */
	bool PawnMayDoSeated(EVCSeatAction Action) const;

	/** What digging yields (feature 8). None = digging gives nothing. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Gather")
	TObjectPtr<class UVCGatherTable> GatherTable;

	/** Authority: fired when a dug voxel pays the gather table (an instant dig or a cubic world's timed break). */
	UPROPERTY(BlueprintAssignable, Category = "VoxelCharacter|Gather")
	FOnVCVoxelGathered OnVoxelGathered;

	/** Override class for the hand-crafting panel (None = UVCCraftingPanelWidget). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|UI")
	TSubclassOf<UUserWidget> CraftingPanelWidgetClass;

	/** Override class for the campsite panel (None = UVCCampsiteWidget). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|UI")
	TSubclassOf<UUserWidget> CampsiteWidgetClass;

	/** Toggle the full-screen world map overlay. */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|UI")
	void ToggleWorldMapUI();

	/**
	 * Show the interaction prompt for an interaction point.
	 * @param InteractionPoint The point: an interactable component of InteractionPlugin (a plain component here, for the
	 *                         plugin is optional); anything else hides the prompt
	 */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|UI")
	void ShowInteractionPrompt(UActorComponent* InteractionPoint);

	/** Hide the interaction prompt. */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|UI")
	void HideInteractionPrompt();

	/** Update the hotbar selection highlight. */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|UI")
	void UpdateHotbarSelection(int32 SlotIndex);

	// --- Widget Class Overrides (set in Blueprint defaults for skinning) ---

	UPROPERTY(EditDefaultsOnly, Category = "VoxelCharacter|UI")
	TSubclassOf<UUserWidget> HotbarWidgetClass;

	UPROPERTY(EditDefaultsOnly, Category = "VoxelCharacter|UI")
	TSubclassOf<UUserWidget> InteractionPromptWidgetClass;

	UPROPERTY(EditDefaultsOnly, Category = "VoxelCharacter|UI")
	TSubclassOf<UUserWidget> InventoryPanelWidgetClass;

	UPROPERTY(EditDefaultsOnly, Category = "VoxelCharacter|UI")
	TSubclassOf<UUserWidget> EquipmentPanelWidgetClass;

	UPROPERTY(EditDefaultsOnly, Category = "VoxelCharacter|UI")
	TSubclassOf<UUserWidget> ItemCursorWidgetClass;

	/** Override class for the container screen's left panel (None = UVCContainerWidget). */
	UPROPERTY(EditDefaultsOnly, Category = "VoxelCharacter|UI")
	TSubclassOf<UUserWidget> ContainerWidgetClass;

	UPROPERTY(EditDefaultsOnly, Category = "VoxelCharacter|UI")
	TSubclassOf<UUserWidget> MinimapWidgetClass;

	UPROPERTY(EditDefaultsOnly, Category = "VoxelCharacter|UI")
	TSubclassOf<UUserWidget> WorldMapWidgetClass;

	/** Health/stamina bars (bottom-left). Defaults to UVCVitalsWidget. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|UI")
	TSubclassOf<UUserWidget> VitalsWidgetClass;

	/** The aim reticle (centre; the character refinement plan's C3). Defaults to UVCReticleWidget. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|UI")
	TSubclassOf<UUserWidget> ReticleWidgetClass;

	/**
	 * Optional HUD clock (top-centre), any UUserWidget — the world-clock plugin's widget in the demo.
	 * None = no clock. This plugin never reads the time itself.
	 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|UI")
	TSubclassOf<UUserWidget> ClockWidgetClass;

	// --- Objective / toast HUD (feature 4) ---

	/** Show an objective line on the HUD (local; gameplay systems call this on the owning client's controller). */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|UI")
	void SetObjectiveText(const FText& Text);

	/** Hide the objective line. */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|UI")
	void ClearObjectiveText();

	/** Flash a short HUD message for Duration seconds (local). */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|UI")
	void ShowToast(const FText& Text, float Duration = 3.0f);

	/** @return The HUD's current objective text (empty when none). */
	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|UI")
	FText GetObjectiveText() const;

	// --- Debug Commands ---

	/** Give an item to the possessed character's inventory by asset name substring. */
	UFUNCTION(Exec)
	void GiveItem(FString AssetName, int32 Count = 1);

	/** Spawn a WorldItem in front of the player by asset name substring. */
	UFUNCTION(Exec)
	void SpawnWorldItem(FString AssetName, int32 Count = 1);

	// --- Server RPCs ---

	/** Request a server-authoritative voxel modification. BlueprintCallable so BP tools/UI can
	 *  request edits through the same validated path as input-driven digging. */
	UFUNCTION(Server, Reliable, BlueprintCallable, Category = "VoxelCharacter|Voxel")
	void Server_RequestVoxelModification(const FIntVector& VoxelCoord, EVCVoxelModificationType ModType, uint8 MaterialID);

	/** How far a player edits: from the pawn to the voxel's corner (Server_RequestVoxelModification's rule since feature 8). */
	static constexpr float EditReach = 800.f;

	/** The world position of a voxel's min corner, VoxelCoord * VoxelSize + WorldOrigin (the edit reach's rule; CR2, VCP-13). */
	static FVector VoxelCornerWorld(const UVoxelWorldConfiguration* Config, const FIntVector& VoxelCoord);

	/** The centre of a cubic voxel's block, half a voxel past its corner: where the one-block brushes aim. */
	static FVector BlockCentreWorld(const UVoxelWorldConfiguration* Config, const FIntVector& VoxelCoord);

	/**
	 * The one-block brush of a cubic world (world modes review WM-C2, KC5): a full-strength cube around one voxel, under half
	 * a voxel wide so it reaches no neighbour, density all the way (to 0 on a dig, 255 on a place); one click is one block.
	 */
	static FVoxelBrushParams MakeBlockBrush(const UVoxelWorldConfiguration* Config);

	/**
	 * Whether a voxel is within a player's edit reach (world modes review WM-C12): the server's rule for digs, places and
	 * timed breaks, and the block feedback's for what it shows.
	 * @param PawnLocation The editing pawn's location
	 * @param VoxelCoord   Global voxel coordinate
	 * @param Config       The world's configuration
	 * @return True within EditReach of the voxel's corner
	 */
	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|Voxel")
	static bool IsVoxelInEditReach(const FVector& PawnLocation, const FIntVector& VoxelCoord, const UVoxelWorldConfiguration* Config);

	/**
	 * Whether a voxel is under the world's floor (D228): the edit manager's predicate (UVoxelEditManager::IsUnderWorldFloor)
	 * at the voxel's centre. The server refuses a request to dig or place there, and a client does not send one (it raises
	 * the blocked notice itself); both ask this. A block world's dig is a timed break: the client sends it without asking,
	 * and the server refuses it at its start (UVCBlockInteractionComponent::BeginBreakOnServer, by the edit manager's
	 * CanEditAt). False on a world without a floor (an underground depth of 0, or a planet).
	 * @param ChunkManager The world's chunk manager
	 * @param VoxelCoord   Global voxel coordinate
	 * @return True when the voxel's centre is under the floor; false without a chunk manager, its configuration or its
	 *         edit manager
	 */
	static bool IsVoxelUnderWorldFloor(const UVoxelChunkManager* ChunkManager, const FIntVector& VoxelCoord);

	/**
	 * Whether placing a block in a voxel would close terrain around a pawn (this player, another, an NPC): the server
	 * refuses such a place, and the placement preview turns red. Cubic: the block's own cell, less a 2 uu margin, so a
	 * pawn only touching a face is not inside it. Smooth: a cube centred on the voxel's sample, half a voxel and 10 uu.
	 * @param World      The world
	 * @param Config     The world's configuration
	 * @param VoxelCoord Global voxel coordinate a place would fill
	 * @return True when a pawn overlaps it
	 */
	static bool WouldPlaceTrapPawn(const UWorld* World, const UVoxelWorldConfiguration* Config, const FIntVector& VoxelCoord);

	/**
	 * Authority: dig one voxel now, as a player (feature 8, WM-C2): in a cubic world the whole block, in a smooth one a
	 * density dent, and the gather table pays once for a voxel the dig emptied (G3). Checks the pawn and the reach; not
	 * the break time, which a cubic world's timed break (UVCBlockInteractionComponent) has already waited, and which
	 * vox.Dig skips (QA).
	 * @param VoxelCoord Global voxel coordinate
	 * @return True when a solid voxel was emptied
	 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "VoxelCharacter|Voxel")
	bool DigVoxelAt(const FIntVector& VoxelCoord);

	/** Server->owning-client notification that a modification request was blocked (edit protection). */
	UFUNCTION(Client, Reliable)
	void Client_NotifyVoxelEditBlocked(int32 RejectedVoxelCount);

	/**
	 * Raise the blocked notice on this machine: broadcast OnVoxelEditBlocked and show the built-in message. What
	 * Client_NotifyVoxelEditBlocked runs on the owning client, and what a client calls itself for an edit it does not
	 * send (a dig or a place under the world's floor).
	 * @param RejectedVoxelCount The voxels refused
	 */
	void NotifyVoxelEditBlocked(int32 RejectedVoxelCount);

	// --- Edit feedback ---

	/**
	 * Fired on the OWNING CLIENT when a requested voxel modification was blocked (e.g. an edit
	 * validator vetoed a protected area — see VoxelWorlds IVoxelEditValidator). The controller
	 * stays policy-free: it reports "blocked", not why. Bind UI here for real messaging.
	 */
	UPROPERTY(BlueprintAssignable, Category = "VoxelCharacter|Voxel")
	FOnVCVoxelEditBlocked OnVoxelEditBlocked;

	/** Show the built-in minimal on-screen "protected" message when an edit is blocked. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "VoxelCharacter|Voxel")
	bool bShowEditBlockedMessage = true;

protected:
	virtual void BeginPlay() override;
	virtual void SetupInputComponent() override;
	virtual void OnPossess(APawn* InPawn) override;
	/**
	 * The owning machine's side of a possession: the view is levelled as in OnPossess, and the gameplay mapping context is
	 * added, which OnPossess (the server only) cannot do for a player joined to a server.
	 */
	virtual void AcknowledgePossession(APawn* P) override;
	virtual void OnUnPossess() override;
	/** Remote players: the engine destroys the pawn here before Logout; the player state keeps its items / transform / vitals first (feature 9). */
	virtual void PawnLeavingGame() override;
	virtual void InitPlayerState() override;
	virtual void OnRep_PlayerState() override;

	/**
	 * Planets (spherical SP-F3): the view in the pawn's gravity frame. The control rotation stays in world space, turned
	 * each frame by the change in gravity (so the view stays put relative to the ground as the pawn walks over the curve),
	 * the camera manager adds the input and clamps the pitch relative to local up, and the roll about it is zero. Without
	 * custom gravity (every heightmap world) the engine's version runs.
	 */
	virtual void UpdateRotation(float DeltaTime) override;

	/** The pawn's gravity direction the view was last carried with (zero before the first planet frame). */
	FVector LastGravityDirection = FVector::ZeroVector;

	/**
	 * Set by every possession: the first frame in a planet's gravity after it levels the view (pitch 0 relative to local
	 * up, its heading kept). The engine's restart leaves the start spot's world-level rotation, which away from the north
	 * pole points into the ground or the sky; a pawn that is still in the default gravity on its first frames needs none
	 * (the carry from world down levels a world-level view), so the default branch clears it.
	 */
	bool bLevelViewInGravity = false;

	/** Bind the player state's progression delegate (server via InitPlayerState, clients via OnRep_PlayerState). */
	void BindProgression();

	UFUNCTION()
	void HandleProgressionChanged(const FVCProgressionStats& Stats);

	/** Last counters seen, so the toast says what changed. */
	FVCProgressionStats LastProgression;

	/** Add a mapping context with the given priority. */
	void AddInputMappingContext(const UInputMappingContext* Context, int32 Priority);

	/** Remove a mapping context. */
	void RemoveInputMappingContext(const UInputMappingContext* Context);

	/** Current input mode state. */
	bool bIsInUIMode = false;

private:
	/** Create always-visible widgets (hotbar, interaction prompt). Called from BeginPlay on local controller. */
	void CreatePersistentWidgets();

	/** Show inventory + equipment panels (lazy-created). */
	void ShowInventoryPanels();

	/** Hide inventory + equipment panels. */
	void HideInventoryPanels();

	// --- Widget instances ---
	UPROPERTY()
	TObjectPtr<UUserWidget> HotbarWidget;

	UPROPERTY()
	TObjectPtr<UUserWidget> InteractionPromptWidget;

	UPROPERTY()
	TObjectPtr<UUserWidget> ClockWidget;

	UPROPERTY()
	TObjectPtr<UUserWidget> ReticleWidget;

	UPROPERTY()
	TObjectPtr<UUserWidget> InventoryPanelWidget;

	UPROPERTY()
	TObjectPtr<UUserWidget> EquipmentPanelWidget;

	UPROPERTY()
	TObjectPtr<UItemCursorWidget> ItemCursorWidget;

	UPROPERTY()
	TObjectPtr<UUserWidget> MinimapWidget;

	UPROPERTY()
	TObjectPtr<UUserWidget> WorldMapWidget;

	UPROPERTY()
	TObjectPtr<UUserWidget> VitalsWidget;

	/** The weapons carried on the body, above the hotbar (UVCCarriedWeaponsWidget; the equipment sheathing plan). */
	UPROPERTY()
	TObjectPtr<UUserWidget> CarriedWeaponsWidget;

	/** Point the vitals widget at a (re)possessed character. */
	void BindVitalsToPawn(APawn* InPawn);

	bool bInventoryOpen = false;
	bool bWorldMapOpen = false;
	bool bCraftingOpen = false;
	bool bCampsiteOpen = false;
	bool bContainerOpen = false;

	/** The container screen's left panel (UVCContainerWidget). */
	UPROPERTY()
	TObjectPtr<UUserWidget> ContainerWidget;

	/** The container the screen shows. */
	TWeakObjectPtr<UContainerComponent> ShownContainer;

	/** The pawn's own inventory whose events this controller follows (a container opened or closed, a refused request). */
	TWeakObjectPtr<UInventoryComponent> FollowedInventory;

	/** The held slot is in the container's panel. */
	bool bHeldInContainer = false;

	/** When the container screen last closed (world seconds): a refusal that arrives just after says "It is closed". */
	double ContainerClosedAtSeconds = -1.0e9;

	/** Follows the pawn's own inventory, and closes what the pawn before it had open. */
	void FollowPawnInventory(APawn* InPawn);

	/** The open container's inventory (null: none open). */
	UInventoryComponent* GetShownContainerInventory() const;

	/** Shows why a move was refused, when there is something to say. */
	void ShowItemRefusal(EInventoryOperationResult Result);

	/** Esc: closes the container screen. */
	void HandleEscapePressed();

	UFUNCTION()
	void HandleContainerOpened(UContainerComponent* Container);

	UFUNCTION()
	void HandleContainerClosed(UContainerComponent* Container);

	UFUNCTION()
	void HandleItemOperationFailed(EInventoryOperationResult Result);

	UPROPERTY()
	TObjectPtr<UUserWidget> CraftingPanelWidget;

	UPROPERTY()
	TObjectPtr<UUserWidget> CampsiteWidget;

	UPROPERTY()
	TObjectPtr<UUserWidget> PauseMenuWidget;

	/** The pause menu paused the game (and must unpause it). */
	bool bPausedByMenu = false;

	UFUNCTION(Server, Reliable)
	void Server_RequestSaveGame();

	/** Authority: turn a dug voxel material into items for the pawn (feature 8). */
	void GatherFromVoxel(uint8 MaterialId);

	/** Authority: give the pawn Count of an item (drops it at the feet when full) and toast "+N Name". */
	void GiveGatheredItem(FPrimaryAssetId ItemId, int32 Count);

public:
	/**
	 * Authority: a chop hit on the scatter instance nearest AimPoint (feature 8). Yields the harvest
	 * entry's items per hit and removes the instance on every machine after HitsToRemove hits.
	 * @return True when a harvestable instance was in range.
	 */
	bool ChopScatterAt(const FVector& AimPoint);

	/** Search radius around the aim point for a harvestable scatter instance (world units). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Gather", meta = (ClampMin = "50.0"))
	float ChopSearchRadius = 220.0f;

	/** Every machine: remove the harvested instance nearest Location from the local scatter. */
	UFUNCTION(NetMulticast, Reliable)
	void Multicast_ScatterHarvested(const FVector& Location);

	/**
	 * Authority: a chop hit on the voxel tree whose trunk holds a voxel (cubic worlds, world modes review WM-C8, KC9, D30).
	 * As a scatter tree: yields the gather table's harvest entry for VoxelTreeHarvestCategory per hit (a tool doubles it),
	 * and after its HitsToRemove hits fells the tree (UVoxelChunkManager::FellVoxelTree: its trunk above the stump and its
	 * leaves, one player edit outside the undo history).
	 *
	 * @param VoxelCoord Global voxel coordinate of the trunk block hit
	 * @return True when the voxel is a trunk block of a standing tree within reach
	 */
	bool ChopVoxelTreeAt(const FIntVector& VoxelCoord);

	/** The harvest category voxel trees yield under (the same entry as the smooth world's scatter trees). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Gather")
	FName VoxelTreeHarvestCategory = TEXT("Tree");

	/**
	 * Whether a voxel tree still stands: it has a trunk block above its stump (FellVoxelTree keeps the ground-level layer).
	 *
	 * @param ChunkMgr The voxel world
	 * @param Tree The tree
	 * @return True while there is something to fell
	 */
	static bool IsVoxelTreeStanding(const UVoxelChunkManager* ChunkMgr, const FVoxelTreeInstance& Tree);

private:
	/** Chop hits per instance (keyed by the instance base, rounded), authority. */
	TMap<FIntVector, int32> ChopHits;

	/** Chop hits per voxel tree (keyed by its base voxel), authority. */
	TMap<FIntVector, int32> VoxelTreeChopHits;

	// --- Click-to-move item management ---

	/** Whether the held slot is an inventory's or an equipment slot (EVCHeldSource, VCTypes.h). */
	EVCHeldSource HeldSourceType = EVCHeldSource::None;

	/** The slot index currently held/grabbed (-1 = nothing held). Inventory source only. */
	int32 HeldSlotIndex = INDEX_NONE;

	/** The inventory component the held slot belongs to. Inventory source only. */
	UPROPERTY()
	TObjectPtr<UInventoryComponent> HeldInventory;

	/** The equipment slot tag currently held. Equipment source only. */
	FGameplayTag HeldEquipmentSlotTag;

	/** The equipment manager the held slot belongs to. Equipment source only. */
	UPROPERTY()
	TObjectPtr<UEquipmentManagerComponent> HeldEquipmentManager;

	/** The player's map exploration between its client and the server's save (G271). */
	UPROPERTY(VisibleAnywhere, Category = "VoxelCharacter|Map")
	TObjectPtr<UVCMapExplorationComponent> MapExploration;

	/** Sends the server's voxel edits to this player's client and writes them into its terrain (G273, VoxelWorlds). */
	UPROPERTY(VisibleAnywhere, Category = "VoxelCharacter|Voxel")
	TObjectPtr<UVoxelEditReplicationComponent> EditReplication;

	/** Whether we've bound slot click delegates (guard against double-bind). */
	bool bSlotDelegatesBound = false;

	/** Bind click delegates from hotbar + panel + equipment widgets. */
	void BindSlotClickDelegates();

	/** Handle an inventory slot left-click (state machine). */
	UFUNCTION()
	void OnSlotClickedFromUI(int32 ClickedSlotIndex, UInventoryComponent* Inventory);

	/** Handle an inventory slot right-click (cancel). */
	UFUNCTION()
	void OnSlotRightClickedFromUI(int32 ClickedSlotIndex, UInventoryComponent* Inventory);

	/** Handle an equipment slot left-click (state machine). */
	UFUNCTION()
	void OnEquipmentSlotClickedFromUI(FGameplayTag SlotTag, UEquipmentManagerComponent* EquipmentManager);

	/** Handle an equipment slot right-click (cancel). */
	UFUNCTION()
	void OnEquipmentSlotRightClickedFromUI(FGameplayTag SlotTag, UEquipmentManagerComponent* EquipmentManager);

	/** Inventory / hotbar slot double-click: equip gear, use consumables (QA R18). */
	UFUNCTION()
	void OnSlotDoubleClickedFromUI(int32 ClickedSlotIndex, UInventoryComponent* Inventory);

	/** Equipment slot double-click: unequip back into the inventory (QA R18). */
	UFUNCTION()
	void OnEquipmentSlotDoubleClickedFromUI(FGameplayTag SlotTag, UEquipmentManagerComponent* EquipmentManager);

	/** Enter the held state from an inventory slot. */
	void EnterHeldState(int32 InSlotIndex, UInventoryComponent* Inventory);

	/** Enter the held state from an equipment slot. */
	void EnterHeldStateFromEquipment(FGameplayTag InSlotTag, UEquipmentManagerComponent* EquipMgr);

	/** Swap held slot with target, clear held state. */
	void ExecuteSwapAndClearHeld(int32 TargetSlotIndex);

	/** Cancel held state: clear highlight, hide cursor. */
	void CancelHeldState();

	/** Set or clear the held visual on an inventory slot widget. */
	void SetSlotHeldVisual(int32 InSlotIndex, bool bHeld);

	/** Set or clear the held visual on an equipment slot widget. */
	void SetEquipmentSlotHeldVisual(FGameplayTag InSlotTag, bool bHeld);

	/** Show the item cursor with the icon for the given inventory slot. */
	void ShowItemCursor(int32 InSlotIndex, UInventoryComponent* Inventory);

	/** Show the item cursor with the icon for the given equipment slot. */
	void ShowItemCursorForEquipment(FGameplayTag InSlotTag, UEquipmentManagerComponent* EquipMgr);

	/** Hide the item cursor widget. */
	void HideItemCursor();
};
