# Character System

> State as of 2026-11-02 (code review CR5); what a dedicated server loads of a player as of 2026-12-01 (G321); NPCs' path searches as of 2026-11-24 (G281); the graph nodes' module as of 2026-11-27 (G284, D197, D200); Water as of 2026-11-13 (the water plan's W1); the current as of 2026-11-15 (the hydrology plan's H6); a dig or a place under a world's floor as of 2026-12-25 (the terrain variety plan's T5c, and its T7a: block worlds); struck, pushed and knocked down as of 2026-12-22 (the vehicle plan's P5c). Terms: `Documentation/GLOSSARY.md`.

VoxelCharacterPlugin is the player and NPC layer of the project: the character, its controller, player state and game
mode, the movement component and camera, input, combat on GAS, NPC AI, surface gameplay (dig, place, chop, rest, craft)
and the HUD and map widgets. It owns no item, interaction or equipment system; it uses ItemInventoryPlugin,
InteractionPlugin and EquipmentPlugin when they are present and compiles without them (`WITH_INVENTORY_PLUGIN`,
`WITH_INTERACTION_PLUGIN`, `WITH_EQUIPMENT_PLUGIN`, set by `VoxelCharacterPlugin.Build.cs`). It depends on
CommonGameFramework, VoxelWorlds, GameplayAbilities and EnhancedInput. A runtime module, `VoxelCharacterPlugin`, a
second runtime module, `VoxelCharacterAnimation` (motion matching), an `UncookedOnly` module, `VoxelCharacterAnimGraph`
(the anim graph's nodes, G284), and an editor module, `VoxelCharacterEditor` (scripting the animation content, Animation
below); UE 5.8. The rules for changing it are in `.claude/instructions.md`; the February design record is
`CharacterController_Design.md` (frozen).

## Class map

Paths are under `Source/VoxelCharacterPlugin/Public/` (headers) and `Private/` (the same folders).

| Area | Class | Role |
|---|---|---|
| Core | `AVCCharacterBase` | The player pawn: components, view mode, input, the primary-action chain, voxel edit targets, the terrain wait, leaving the world, surface gameplay. Implements `IAbilitySystemInterface` (a pass-through to the player state), `ICGFInventoryInterface`, `ICGFLightBearerInterface` and `IVCAnimatedCharacter` |
| Core | `AVCPlayerController` | HUD and panels, the click-to-move item state machine, the voxel edit server path, gathering, chopping, rest and crafting RPCs, rotation in the gravity frame |
| Core | `AVCPlayerState` | Hosts the ASC and both attribute sets; item snapshot across death, progression, rest point, save state; the player's appearance (replicated; the player's own choice saved) |
| Core | `AVCGameModeBase` | Respawn (`RespawnPolicy`, `RespawnDelay`), the corpse kept per player (`bKeepCorpse`), log-in / log-out events, save requests; the players' appearance on its map (`PlayerAppearance`); each player's own spawn place (`PlayerSpawnSpacing`, G244); the starting items given once per player (`StartingItems`, G406) |
| Core | `AVCNPCCharacterBase` | NPC pawn with its own ASC and attribute sets, behaviour and temperament, a floating health bar (`UVCNPCHealthBarWidget`), a skeletal body within the animation budget, the item it holds (`HeldItem`) and an animal's locomotion (`LocomotionAnimSet`); implements `IVCAnimatedCharacter` |
| Core | `UVCCharacterAttributeSet` | Health, Stamina, Breath (each with a max), MoveSpeedMultiplier, MiningSpeed, InteractionRange, IncomingDamage (meta) |
| Core | `UVCAnimInstance`, `IVCAnimatedCharacter` | The anim instance of the player and the NPCs, every value in the gravity frame (Animation, below); the interface it reads a character's view mode, action set and combat state through |
| Core | `UVCAnimLayerInstance` | The parent of a stance layer that aims or plays montages of its own (the bow's): the body's montages in the layer's slots, the body's aim and upper-body montage weight copied each update |
| Animation | `UVCActionMontageComponent`, `UVCActionAnimSet`, `UVCAnimNotify_ActionHit` | The action montages of both character classes: the owner's at input, everyone else's by multicast, hit reacts, deaths and get-ups from the combat events; a set's montages per action; the moment an action lands |
| Animation | `UVCAnimNotify_ActionTravelled`, `UVCAnimMetaData_CarriesCapsule` | Where a dodge's or a roll's travel is 90 % done (the server's immunity ends there); the flag on a montage whose root motion carries the capsule with movement input too (D168) |
| Animation | `UVCCharacterAppearance`, `UVCAppearanceComponent` | A body as data (a mesh, or a MetaHuman's Blueprint whose parts dress it) and the component that dresses both character classes in one (Appearance, below) |
| Animation | `UVCServerJoinLoads` | On a dedicated server's world, what a player's join loads, loaded ahead as the world begins play: the action sets, the named appearances and the body read from a parts class, the class let go (Appearance, below; G321) |
| Animation | `UVCLocomotionAnimInstance`, `UVCLocomotionClipSet` | The player's locomotion as a state machine of our own over the Essential Animation packs (`vc.Anim.Locomotion 2`, the default; the locomotion state machine plan): the anim instance that resolves the held set's clips and computes the rules, and a set's full-body clips (Animation, below) |
| Animation | `UVCLocomotionAnimSet` | An animal's locomotion for the creature template AnimBP: its blend space by speed, the run's own speed, its idle variant (NPCs, below) |
| Animation | `FVCAnimNode_FootBoneIK` (its graph node `UVCAnimGraphNode_FootBoneIK` in `VoxelCharacterAnimGraph`, G284) | Foot placement on the foot bones, for a body without the Mannequin's `ik_foot` bones (a MetaHuman's) |
| Animation | `UVCMotionMatchingAnimInstance`, `UVCGravityTrajectoryPredictor` (`VoxelCharacterAnimation`) | The player's motion matching: the parent of the Game Animation Sample's CMC AnimBP, which fills it from our pawn and does its world-Z arithmetic in the gravity frame; the trajectory predictor that turns about local up (Animation, below) |
| Editor | `UVCEffectsAuthoringLibrary` (`VoxelCharacterEditor`) | Niagara systems from Python, which reaches no emitter: empty a system, add copies of the engine's emitter templates, set each one's sprite material and baked module constants by name, compile (`Scripts/setup_water_material.py`) |
| Editor | `UVCAnimAuthoringLibrary` (`VoxelCharacterEditor`) | Anim layers, interfaces, graph nodes, pins and properties, a montage's sections and slot, copies of assets with their references among them, from Python, which the engine does not expose: `Scripts/setup_character_layers.py`, `setup_character_ik.py` and `setup_character_locomotion.py` build the content with it |
| Core | `UVCSettings` | Project Settings > Plugins > Voxel Character (CR4): `NPCHealthBars`, overridden by `vc.UI.NPCHealthBars` once set; the player's action sets, motion-matching AnimBP and appearances; the water's underwater material, splash and wake systems and sounds (W1) |
| Core | `VCTypes.h`, `VCGameplayTags.h` | `EVCViewMode`, `EVCSurfaceType`, `EVCVoxelModificationType`, `EVCOutOfHealthPolicy`, `EVCNPCBehavior`, `EVCNPCTemperament`, `EVCRespawnPolicy`, `FVCTerrainContext`, `FVCEquipmentSocketMapping`, `FVCItemSnapshot`, `FVCProgressionStats`, `FVCPlayerSaveState`; the native tags |
| Movement | `UVCMovementComponent` | Voxel-aware character movement (players and NPCs): terrain context, swimming, sprint, planet gravity, block steps, embed resolve, world-edge push-back, debug flight |
| Movement | `FVCGravityFrame` | Conversions between world space and the gravity frame |
| Movement | `FVCTerrainQueryHelper` | Static terrain queries: `QueryTerrainContext`, `IsPositionUnderwater`, `SampleWaterSurface` (the world's sample of the water over a position, `UVoxelChunkManager::SampleWater`: the depth under the surface of the sea, the lake or the river reach there and its up, and whether water is there: what a view or an effect at the surface needs), `FindSpawnablePosition` and the pure spawn searches, `IsSpawnGround` and `TraceSpawnGround` (the spawn's ground trace, skipping a tree and a body, G480) |
| Camera | `UVCCameraManager`, `UVCCameraModeBase`, `UVCFirstPersonCameraMode`, `UVCThirdPersonCameraMode` | The camera mode stack and its blend; third-person collision against voxel terrain; the block-step ease |
| Camera | `UVCUnderwaterPostProcess` | The local player's view under water: the waterline, a tint and a fog by scene depth from a post-process material, a vignette and bloom, a loop; on that player's pawn only (Water, below) |
| Effects | `UVCWaterEffectsComponent` | A character's splash, wake and their sounds at the water's surface, from its own movement mode on every machine but a dedicated server (Water, below) |
| Effects | `UVCWaterSurfaceBridge` | A world subsystem that gives the voxel world's water to the framework: it answers CommonGameFramework's `ICGFWaterSurfaceInterface` from `SampleWaterSurface` and registers with `UCGFWaterSubsystem`, so a dropped item rests at the surface (Water, below); it passes a change of the voxel world's lakes and river reaches (`UVoxelChunkManager::OnWaterBodiesChanged`) on as `UCGFWaterSubsystem::NotifyWaterChanged` with the bounds of the change, so what rests there settles again |
| Effects | `FVCRagdollBuoyancy`, `FVCRagdollBuoyancyState` | The floating rule for a dead body: a ragdoll in water rises to the surface and rests awash there, on each machine (Water, below) |
| Combat | `UVCCombatComponent`, `UVCCombatAttributeSet`, `UVCDamageEffect`, `UVCDamageExecution`, `UVCMeleeAttackAbility`, `UVCCombatStatics`, `UVCEquipmentStatEffect`, `IVCDamageReceiver` | Faction, damage intake, death and downed state; AttackPower and Defense; the damage pipeline; equipment stats |
| Combat | `UVCDodgeAbility` | The dodge and the roll (the sword moves plan's F, D170): the server's check and the owner's, the stamina, the capsule's facing, the immunity for most of the travel ("GAS" › The dodge and the roll, below) |
| Combat | `UVCRangedAttackAbility`, `AVCArrowProjectile`, `UVCArrowMovementComponent` | The bow: the draw timed and the shot taken on the server; the replicated arrow, its hits and sticking; its flight under local gravity (The bow, below) |
| Editing | `UVCBlockInteractionComponent` | Cubic worlds: the block outline, the placement ghost and timed breaking |
| Gathering | `UVCGatherTable` | Voxel material to item, scatter harvest entries, tool yield |
| AI | `AVCNPCAIController`, `IVCPathProvider`, `UVCVoxelPathProvider` | The NPC state machine and its path provider over VoxelWorlds' surface navigation |
| Input | `UVCInputConfig` | Data asset with every input action and the two mapping contexts |
| Map | `UVCMinimapWidget`, `UVCWorldMapWidget`, `UVCMapMarkerRegistry`, `VCMapSamplers.h` | The minimap, the world map, the marker gather; see `MAP_UI_WIDGETS.md` |
| UI | `UVCVitalsWidget`, `UVCPauseMenuWidget`, `UVCCraftingPanelWidget`, `UVCCampsiteWidget`, `UVCNPCHealthBarWidget` | Built in C++ (no designer assets) |
| Testing | `VCTestWorld.h` | Test-world helpers for the `VoxelCharacter.*` automation tests (`Private/Tests/`) |

### Where the two large classes live (CR4)

`AVCCharacterBase` and `AVCPlayerController` are split into files by area, one class each:

| File | Contents |
|---|---|
| `Core/VCCharacterBase.cpp` | Construction, lifecycle, possession and ASC binding, view mode, equipment attachment, input binding and callbacks, the primary-action chain, the debug overlay |
| `Core/VCCharacterBase_Spawn.cpp` | The terrain wait (`FreezeForTerrainWait`, `InitiateChunkBasedWait`, `PlaceOnTerrainAndResume`), world safety (`TickWorldSafety`, `IsOutOfWorld`, `FellOutOfWorld`, `RecoverFromMissingTerrain`, `GetLastSafeLocation`), `FaceRotation` |
| `Core/VCCharacterBase_Moves.cpp` | The moves the owner plays at its input and the server plays from one request (the sword moves plan, D165): `Server_RequestMove`, `ActivateMove`; the dodge and the roll (`TryStartDodge`, `IsFacingLockedToView`, `CanJumpInternal`) |
| `Core/VCCharacterBase_Surface.cpp` | Placing, the chop aim and chopping (scatter and voxel trees), radial ragdolls, mining speed, rest, sleep and crafting requests |
| `Core/VCCharacterBase_Seat.cpp` | The seated state ("Seated"): entering and leaving a seat, the replicated seat reference, a seat that arrives late or goes, the forced leaves, the place a save keeps, what a role allows (`MayDoSeated`), the seat's view and prompt |
| `Core/VCPlayerController.cpp` | Input contexts, rotation, persistent widgets, panels, toasts, objective text, the world map and pause menu |
| `Core/VCPlayerController_Items.cpp` | The click-to-move state machine, held visuals, the item cursor |
| `Core/VCPlayerController_Container.cpp` | The container screen: opened and closed by the pawn inventory's notices, Esc, the toast for a refused move |
| `UI/VCItemClicks.cpp`, `UI/VCContainerWidget.cpp` | What a click on an inventory slot does, as a function of what is held and the two inventories; the container's panel and title |
| `Core/VCPlayerController_VoxelEdit.cpp` | `Server_RequestVoxelModification`, `IsVoxelInEditReach`, `WouldPlaceTrapPawn`, `DigVoxelAt`, gathering, `ChopScatterAt`, `ChopVoxelTreeAt`, the crafting and campsite panels, the client notifications |

## GAS

The player's `UAbilitySystemComponent` and both attribute sets live on `AVCPlayerState` (owner); the character is the
avatar, destroyed on death and bound again on respawn. `InitAbilityActorInfo(PlayerState, Character)` runs in
`PossessedBy` (server) and `OnRep_PlayerState` (client). Attributes, cooldowns and lasting effects survive a respawn.
`AVCNPCCharacterBase` owns its ASC and sets; its death is final. Code that needs an ASC resolves it with
`UAbilitySystemGlobals::GetAbilitySystemComponentFromActor`, which honours `IAbilitySystemInterface`;
`FindComponentByClass` on a player pawn returns null.

### Damage pipeline

```
attacker builds FCGFDamageContext
  -> UVCCombatStatics::ApplyDamageToActor
  -> UVCCombatComponent::ApplyDamage      (authority; rejects dead, invulnerable, friendly, vetoed)
  -> UVCDamageEffect spec                 (SetByCaller.Damage, Damage.Type.* dynamic asset tag)
  -> UVCDamageExecution                   (Pure: Base; else max(0, Base + AttackPower - Defense); AttackPower 0 with
                                           Damage.Trait.NoAttackPower, P5c) -> IncomingDamage
  -> UVCCharacterAttributeSet::PostGameplayEffectExecute folds IncomingDamage into Health
  -> UVCCombatComponent: OnHealthChanged; at 0 Dead or Downed per OutOfHealthPolicy
```

- `UVCCombatComponent` implements `ICGFDamageableInterface`; attackers find it with `UCGFCombatStatics::FindDamageable`.
  Hostility is `UCGFCombatStatics::AreHostileFactions` and nowhere else (player `Faction.Player`, NPCs `Faction.Monster`
  by default, breakables `Faction.Object`, hostile to everyone).
- An actor without a combat component can take damage through `IVCDamageReceiver` (breakable props).
- `State.Dead` / `State.Downed` are replicated loose tags on the ASC and block ability activation; `bIsDead` /
  `bIsDowned` replicate on the component for client visuals. A strike's `State.KnockedDown` sits beside them, with its
  own replicated state ("Struck, pushed and knocked down" below).
- `State.Weather.Wet` / `State.Weather.Cold` (the weather plan's P5) are replicated loose tags too, set by the server
  every half second in `AVCCharacterBase::UpdateWeatherEffects` from the movement component's weather read with
  hysteresis (`WetOnLevel` 0.6 / `WetOffLevel` 0.2 on the wet level; `ColdBelowC` 0 / `ColdHysteresisC` 2 on the air
  temperature) and read back from the ASC, so a respawn clears a stale pair. Wet halves the stamina's regeneration
  (`UVCMovementComponent::WetStaminaRegenMultiplier`); cold applies `UVCWeatherColdEffect`, an infinite source-defined
  effect taking 0.15 off `MoveSpeedMultiplier`, removed by class when the cold lifts.
  **A move carries its speed multiplier** (G242, 2026-11-22): the server applies such an effect a trip before the
  client's attribute changes, and a move each machine simulated with a different multiplier (a gait speed of 500 on
  one, 425 on the other) left the two pawns apart until a correction. The move's speed comes from
  `MoveSpeedMultiplier` on the movement component (the gait table's input): a machine that moves the pawn itself
  takes the attribute's value at each move, a locally controlled client takes it in `ReplicateMoveToServer`, keeps it
  in the saved move (a replay runs with it) and sends it in the move data (a bit when 1, a float when not); the server
  takes the client's when it is its own value, or the value its own replaced within `SpeedMultiplierClientGrace` (1 s)
  of the change, and its own otherwise (`ResolveClientSpeedMultiplier`, D-CR16). Test
  `VoxelCharacter.Movement.ClientSpeedMultiplier`. A corpse or a downed character
  loses both. The vitals widget's weather line ("Soaked", "Cold", "Soaked and cold") follows the tags' events; a
  change logs once, and `vc.Weather.Log 1` logs the level and the temperature every half second.
- `UVCMeleeAttackAbility` is server-only; the client requests it by tag `Ability.Attack.Melee`. Damage is the main-hand
  `UItemFragment_Weapon`'s, else `UnarmedDamage`; the crit is rolled on the server from the weapon fragment
  (`Damage.Critical` in the context's tags); a landed hit wears the weapon (`ApplyWeaponWear`), and a weapon at zero
  durability swings at `WornOutDamageMultiplier`.
- Targets are found on the Pawn channel from `GetActorEyesViewPoint` (the engine's Pawn and CharacterMesh profiles
  ignore Visibility) with a sweep, not a ray: `AVCCharacterBase::FindMeleeTargetUnderCrosshair` sweeps a sphere of
  `AttackTargetProbeRadius` (5 uu) out to `AttackTargetRange` (250 uu), since a ray through a capsule's axis misses it
  (KC12); the ability sweeps `MeleeRadius`.
- Equipment stats go through `UVCEquipmentStatEffect` (SetByCaller keys `SetByCaller.Stat.*` in `VCGameplayTags.h`;
  configured under `EquipmentGASSettings` in `Config/DefaultGame.ini`). A new modifiable attribute is one tag and one
  `AddStatModifier` line.
- **The sword and the shield** (G174, G175, D94, D95, D96, 2026-11-11). The demo's swords (`ID_Weapon_WoodenSword`,
  `ID_Weapon_IronSword`, and `ID_Weapon_Longsword`, LowPolyRPGWeapons' `SM_Sword_03`) carry the SwordShield action set;
  the primary action swings them at a target or at the air ("The primary action" below). `Scripts/configure_melee_items.py`
  builds the longsword and `ID_Weapon_Shield` (`SM_Shield_01`, worn on the forearm: `AttachBoneOverride` `lowerarm_l`,
  upright and facing forward in the guard; +3 `Defense` while on the arm; a Shield fragment); both are in
  `CharacterTest`'s kit. You can only equip what can be sheathed together (the sheath loadout plan, D95): the shield is
  carried on the back, `Equipment.Slot.Sheath.Back`, the bow's place, so the back holds one of a bow, a two-hander or a
  shield, and equipping one from the bag sends the other to the bag (EquipmentPlugin's "Sheaths" › One item per place).
  On the back it hangs on `spine_03` (its `SheathBoneOverride`), face out and top at the shoulders; the back draws it into
  the off hand. It follows the one-handed weapon (D96, its `DrawWithSlotTag`): on the arm while a sword is drawn, onto
  the back when the sword is sheathed or another weapon comes out; a pickaxe needs both hands (`BlockedSlotTags`) and a
  torch in the off hand wins, so with either the shield stays on the back. The swap is instant, at the sword's hand-off.
  The weapon cycle and the sheathe key ignore it (`GetCarriedWeaponSlots` lists the sheaths that draw into the main
  hand). A save holding the shield in the retired `Sheath.ShieldBack` restores it onto the back (a tag redirect, and the
  snapshot falls back to the item's own sheath for a slot the character no longer has).
- **Block** (D94). Held with the secondary action while a shield is in the off hand (`UVCBlockAbility::CanStartBlock`):
  the owner raises its guard at once (`StartBlock`: the set's `Block` montage, the pack's `Guard_Begin` then `Guard_Idle`
  looping, in the `UpperBodyAction` slot so the legs keep walking) and asks for `UVCBlockAbility` (Ability.Block,
  ServerOnly, granted through `AVCPlayerState::BlockAbilityClass`), which holds `State.Blocking` while it runs and plays
  the guard for everyone else; the release lowers it (`BlockEnd`, `Guard_End`) through `ReleaseBlock`, as the bow's draw
  is released. On the server `UVCCombatComponent::ApplyDamage` hands every hit to `UVCBlockAbility::ApplyGuard` first: a
  hit from within the shield's arc (`BlockHalfAngle` either side of the facing, about the gravity frame's up) while
  `State.Blocking` is held loses the shield's `BlockDamageReduction` (0.8) and costs `StaminaPerBlockedDamage` stamina per
  point taken; the context carries `Damage.Blocked` and the body plays `BlockHit` (`Guard_Hit_01`, then the hold) instead
  of a hit react. A hit the stamina cannot pay for lands what it could not pay for and breaks the guard (`BreakGuard`):
  the block is cancelled, `State.GuardBroken` (replicated) refuses a new guard for `GuardBreakSeconds` (1.5), and everyone
  sees `GuardBreak` (`Guard_Break`). Pure damage and a hit with no source are not blocked; a body without stamina (an NPC)
  never breaks. While the guard is up the primary action does nothing and stamina does not regenerate. Not done: the
  guard does not slow the walk, NPCs do not block, and the shield's swap has no montage.
  **A guard during an attack** (G252, D172, 2026-11-20) waits for the attack's recovery, as a press during a dodge waits
  for the dodge's (D170): the owner keeps a press made before the recovery (`UVCActionMontageComponent::BufferGuard`) and
  raises the guard at the recovery (`TakeDueBufferedGuard`, the character's tick), the button still held; its release
  before then, or a dodge or a roll, drops it, and a kept guard drops a kept attack press and refuses a new one (nothing
  swings behind a guard, `IsGuardHeld`). The server refuses the activation before the attack's recovery too
  (`CanStartBlock`: `IsAttackBeforeRecovery`, less the request's allowance for a remote owner). The reason: a dedicated
  server plays no guard (only montages with root motion), so a guard over the lunge left the owner taking the guard's
  root motion and the server the attack's (37 corrections of up to 12 uu over `_01` with 100 ms of lag, 18 over `_08`).
  Both now play the attack to its recovery, and when the guard rises over the recovery both end the attack's montage
  (`StopAttackForGuard`, the recovery's blend: on the owner in `StartBlock`, on the server in the block ability's
  activation, which the owner's flushed moves precede). With the kept press alone a dedicated server still ran the
  recovery's last 3 uu of root motion that the owner's guard had replaced: 8 corrections of up to 2.3 uu. Measured on
  `CharacterTest` (`vox.PIE.Net 2 lag=100`, `vox.AttackTrace 4 0 0.5 g0.75-1.8` and its `_08` and charge forms): no
  correction, the three copies within 0.1 uu. A charge (D167) is no attack in its swing: the guard goes up over it at
  once. Test `VoxelCharacter.Combat.Block.WaitsForAttackRecovery`.
- **The dodge and the roll** (the sword moves plan's F, D165, D168, D170, 2026-11-20; `SWORD_MOVES_PLAN.md`). The
  dodge key (`IA_Dodge`, "Input" › The dodge) calls `TryStartDodge`: with movement input a roll toward it (the capsule
  turned to the input first, then the pack's `Roll_F`), with none a step back (`Dodge_01_BR`), and while the facing is
  locked to the view (a bow drawn, the first-person view: `IsFacingLockedToView`) or the set has no roll a step toward
  the input's side of the facing (`Dodge_01` FL, BR, L, R): `UVCDodgeAbility::ChooseMove`. The set holds them
  (`UVCActionAnimSet::Dodge` per side, `Roll`); only the SwordShield set has them, so with another the press does nothing.
  The owner checks `UVCDodgeAbility::CanStartMove` (alive and up, on the ground, the set's montage, no dodge or roll
  before its recovery, the stamina), sends its pending moves first (`vc.Net.MoveFlush`), plays the montage, records the
  move (`UVCActionMontageComponent::RecordMove`) and sends `Server_RequestMove` with the move's kind (`EVCMoveKind`,
  D165: the attack goes through the same request) and the facing it starts with. `UVCDodgeAbility` (Ability.Dodge,
  ServerOnly, granted through `AVCPlayerState::DodgeAbilityClass`) checks the same predicate with the request's
  allowance (0.2 s), spends 15 stamina for a step and 20 for a roll at once (`UVCMovementComponent::SpendStamina`; the
  regeneration then waits `StaminaRegenDelay`, as after the sprint), cancels a swing in progress (its hit does not land)
  and a raised guard, turns its capsule to the owner's facing, plays the montage for everyone else and holds
  `State.Invulnerable` from the start to the montage's `UVCAnimNotify_ActionTravelled`, where 90 % of the travel is done
  (the layers script measures it: 0.27-0.33 s a step, 0.44 s the roll). Until the move's recovery (measured by the
  attack's rule: 0.63-0.77 s a step, 0.68 s the roll) the character neither jumps (`CanJumpInternal`), guards
  (`CanStartBlock`) nor attacks: a press of the attack is kept and plays the combo's first at the recovery (the move
  forgets the combo; the server refuses an attack before the recovery less the allowance); past it the move breaks to
  the locomotion on the move, as an attack's recovery (D103). The root motion carries the capsule with input too (D168,
  "Movement" › Montage root motion), and the capsule keeps its facing through the move (`FaceRotation` skips meanwhile).
  Measured on `CharacterTest` with a dedicated server, two clients and 100 ms of lag on every machine (`vox.PIE.Net 2`,
  `vox.AttackTrace`): the server starts each move 0.12-0.14 s after the owner and the other client 0.25 s after it; steps
  standing, rolls from a walk to all four sides, a dodge out of a swing and an attack pressed in a step all end at the
  same place on the three machines (within 1.2 uu) with no correction, so the predicted root motion source D170 held in
  reserve was not needed. In first person the server's capsule faced where the body walked, not the view, and a step to
  the side was corrected by up to 378 uu until the request carried the facing (the strafe and the attack's lunge were
  corrected until the server applied the first-person rule too, G256: "Camera"). Tests `VoxelCharacter.Combat.Dodge.*`, `VoxelCharacter.Movement.MontageCarriesCapsule`.
- **The sword's attack flow** (the sword attack flow plan, D102-D107, G178-G180, 2026-11-12;
  `SWORD_ATTACK_FLOW_PLAN.md`, frozen). The SwordShield set's combo is the pack demo's, `SSH_Attack_01`, `_02`, `_04`
  (each begins in the last one's follow-through pose), then `_01` again. Every attack montage carries two markers the
  layers script measures from its clip: the hit at the strike (the fastest hand's fastest frame, G178: 0.48, 0.41,
  0.41 s; it was 40 % of the clip, 0.2 s late) and `UVCAnimNotify_ActionRecovery` where the follow-through ends (the
  body settles: 0.68, 0.65, 0.58 s), read with `UVCActionAnimSet::GetRecoveryTime` (the end without one). A press
  before the strike does nothing, one from the strike to the recovery is kept and plays the next attack at the
  recovery, one from the recovery to `ComboWindow` (0.2 s) past the end plays it at once, later starts a new combo
  (`UVCActionMontageComponent::ClassifyAttackPress`). The owner picks the combo index and sends it
  (`Server_RequestMove` with the kind `Attack`, the sword moves plan's D165); the ability takes it when the server's own rule allows it (`AcceptAttack`: the attack
  before at its recovery less 0.2 s, the index the first or the next), else picks its own, and a machine that is
  owner and server picks once (G179: the combo had skipped every second attack there). The clips play at the
  weapon's `AttackSpeed` as a rate (0.5 to 2: the Longsword's 1.1; D107), so the combo's cadence is the recovery time
  over it (0.59 s). Past the recovery, an attack whose character wants to move (the input's acceleration on the owner
  and the server, over 50 uu/s on a simulated proxy) blends out in the set's `RecoveryBlendOut` (0.2 s) to the
  locomotion; standing, the recovery plays out (D103, `vc.Anim.AttackBreak`). The lunge (the clips' root motion, on in
  the pack: 81, 123 and 101 uu) moves the capsule only standing (D106, "Movement" › Montage root motion). Measured on
  `CharacterTest` with a dedicated server, two clients and 100 ms of lag (`vox.PIE.Net 2`, `vox.AttackTrace`): the
  owner, the server and the other client play the same three attacks, standing all three end at the same place with no
  correction, walking all three hold 400 uu/s through each swing and break it at its recovery. Standing, the attack
  plays over the whole body with the locomotion Idle under its lunge (G181: the lunge's speed had stepped the legs into a
  stop, which snapped back after the follow-through and hid the third attack's spin). The demo's
  `AnimBP_EssentialSwordShield_UE5` is a live retarget of the UE4 ABP (a Retarget Pose From Mesh node), so its third attack is
  `UE4_SSH_Attack_04_Seq`, the same motion as the UE5 clip. The sword's Chop plays `SSH_Attack_01`, a forward cut from
  the idle (D108; `_04`, the finisher, spins), and every set's Chop hits at its clip's measured strike (G182: 0.48 s
  for the sword's). The demo's other attacks are `SWORD_MOVES_PLAN.md`'s phases: the secondary branch, the charge and
  the run attack and the air and plunge attacks below (B, C, D and E), the dodge ("The dodge and the roll").
- **The secondary branch** (the sword moves plan's B, D166, 2026-11-19). The combo is a table: each attack of a set's
  `AttackCombo` has a step (`FVCAttackComboStep` in `AttackComboSteps`) naming the attack the primary and the secondary
  attack continue with, and `SecondaryAttackStart` is the one the secondary starts a combo with
  (`UVCActionAnimSet::GetFirstAttack`, `GetNextAttack`); a set without a table walks its list and has no secondary. The
  SwordShield set's: `_01`, `_02`, `_04` on the primary; on the secondary (the middle mouse button, `IA_SecondaryAttack`,
  "Input") `_08` from rest, `_09` after `_01` or `_08`, `_10` after `_02` or `_09`; a primary press after `_08` or `_09`
  goes on with `_02` or `_04`, and `_04` and `_10` end the combo (either button starts it again). Their markers are
  measured as the others': `_08` hit 0.47 s, recovery 0.77, lunge 232 uu; `_09` 0.41, 0.65, 123 uu; `_10` 0.41, 0.88,
  101 uu. A secondary press goes by the primary's press classes, and a kept press remembers its button. The request is
  the attack's move request (`Server_RequestMove`, `EVCMoveKind::Attack`, D165) with the combo index: `AcceptAttack`
  reads the button from it (an index the secondary
  plays, `IsSecondaryAttack`) and takes a button's first, or that button's next within the window, else picks its own
  for that button. RMB stays the guard at any time. Measured on `CharacterTest` with a dedicated server, two clients and
  100 ms of lag (`vox.PIE.Net 2 lag=100`, `vox.AttackTrace 5 0 0.5 s1.1 2.2`): `_01`, the secondary and the primary
  play `_01`, `_09`, `_04` on the owner, the server (0.12-0.13 s later) and the other client, which end at the same
  place with no correction; `_08` from rest lunges 232 uu the same everywhere.
- **The charge** (the plan's C, D167, 2026-11-19). A primary press from rest (`UVCActionMontageComponent::CanChargeFrom`:
  a new combo, not sprinting, not in the air; a set with a `Charge` montage and a `ChargedAttack`) plays the charge at
  once: `AM_SwordShield_Charge`, the windup (its first section, 0.5 s), the held pose (`Loop`, looping) and the lowering
  (`End`). A release before the charge time (the windup and `ChargeHoldTime`, 1.0 s: 1.5 s from the press) plays the
  first attack from that pose; held to it, the charged strike `_15` (combo index 6: hit 0.80 s, recovery 1.27, lunge
  137 uu) fires by itself at twice the weapon's damage (its step's `DamageMultiplier`, which the melee ability applies),
  and a press in its recovery goes on with `_02`. The owner tells the server when the charge begins
  (a move request of kind `EVCMoveKind::Charge`, its index `EVCChargeChange::Begin`: the server checks the same rule,
  starts its own clock and shows everyone else the windup) and sends the charged strike as an attack request with its
  combo index; `AcceptAttack` takes it once the
  server's clock has run the charge time less 0.2 s, else plays `_01`. The guard raised over a charge stops it (`Stop`),
  a sprint or a jump begun during it lowers it (`Lower`, the `End` section), the secondary attack and a dodge or a roll
  replace it (the move's request ends the server's clock), a press during a dodge never starts one, and a
  flinch interrupts it on every machine. Within a combo a press keeps phase A's timing. `vc.Anim.AttackCharge 0` gives
  back the first attack at the press (the A/B). Measured as the branch was: a tap plays `_01` at the release, a release
  1.2 s into the charge plays `_01`, a hold plays `_15` 1.51 s after the press on the owner and the server takes it (its
  clock started 0.12 s after the owner's), then a press plays `_02`; each on the three machines, ending at the same
  place, with no correction.
- **The run attack** (the plan's D, D168, 2026-11-20). A primary press made while sprinting faster than the set's
  `RunAttackSpeed` (550 uu/s, halfway from the run's 400 to the sprint's 700; `UVCActionMontageComponent::CanRunAttackFrom`:
  the sprint gait and the speed across local up) plays the set's `RunAttack` instead of the combo: the SwordShield set's
  `_12` (combo index 7: hit 0.77 s, recovery 1.07). Only a fresh press does (`StartMeleeSwing`'s `bFreshPress`,
  `ChooseAttack`'s `bAllowRunAttack`): a press kept from an attack's swing or a dodge, and a charge's release, play the
  combo. Its montage carries the capsule on the move (`UVCAnimMetaData_CarriesCapsule`, added by the layers script), the
  one attack that does: the clip is a run-in lunge authored at the sprint's speed, about 452 uu, then it stops the body
  at the strike (by 0.9 s) and stands until its recovery, which breaks to the locomotion on the move as any attack's;
  the sprint starts again from there (kept as the clip has it, the user's choice on 2026-11-20). A press in its
  recovery, or after it within the combo's window, starts the combo again (`_01`; its step names `_01` and `_08`). The
  request is the attack's (`EVCMoveKind::Attack`, index 7); `AcceptAttack` takes it while the server's own character
  sprints faster than the set's speed less `RunAttackSpeedTolerance` (100 uu/s, an owner's request read up to a move
  late), else picks the primary's. Measured with `vox.PIE.Net 2 lag=100` and `vox.AttackTrace` (`r0.3-4` holds the
  sprint): a press at 670 uu/s plays `_12` on the owner and the server 0.13 s later, the body carried 453 uu (the
  clip's 452); a press 0.96 s into it plays `_01` at its recovery; a walking press, one 0.1 s into a sprint (448 uu/s)
  and one after `_12`'s recovery under the speed play `_01`; a dodge 0.4 s into `_12` rolls out of it; each on every
  machine, at the same place, with no correction. On `PlanetTest` at 30 N 40 E on a slope it carried the body 404 uu
  across local up, slowed by the slope as the sprint was (624 against 700).
- **The air attack and the plunge** (the plan's E, D169, 2026-11-20). A primary press while falling (a jump, a ledge, a
  long fall; not swimming, not the QA flight) plays the set's `AirAttack`, the secondary's its `PlungeAttack`: the
  SwordShield set's `_Air_02` (combo index 8) and `_Plunge_01` (9), each one montage of three sections, the swing
  (`Begin`), the fall's loop (`UVCActionAnimSet::AirLoopSection`, looping as long as the fall lasts) and the landing
  (`LandingSection`). One per fall, either one (`CanAirAttackFrom`); a press in the same fall, and one in the swing's
  wind-up, does nothing. The fall stays the fall: gravity in the gravity frame and no extra speed, and no montage's
  root motion is taken in a fall ("Movement" › Montage root motion), so the body keeps the fall's own speed across
  local up. Every machine goes on to the landing section at its own landing (`UVCMovementComponent::OnMovementModeChanged`
  calls `UVCActionMontageComponent::HandleFallEnded`, a simulated proxy by its replicated mode, not in a replay of moves;
  into the water the montage stops), and from the landing the attack's times count from it: a press is kept until the
  landing's recovery (0.73 s into it for the air attack, 0.53 for the plunge), then starts the combo (`_01`, `_08`).
  The air attack's hit is its swing's (0.37 s, swept as a ground swing's). The plunge's is the slam at the server's own
  landing: the melee ability waits for its fall to end (`OnFallEnded`) and then hits every hostile damageable within the
  set's `PlungeRadius` (200 uu) of the feet, across local up and along it (`UVCMeleeAttackAbility::IsInSlam`), at its
  step's 1.5 times the weapon's damage; into the water, or downed, no slam. The request is the attack's
  (`EVCMoveKind::Attack`, its index); `AcceptAttack` takes an air index while the server's character falls or landed
  less than 0.2 s ago (the request's allowance; then it plays at its landing and the plunge slams at once), else
  refuses it. Measured with `vox.PIE.Net 2 lag=100`: from a jump, a ledge drop (2 m) and a 30 m fall, each on the owner,
  the server (0.12-0.13 s later) and the other client, which all jump to the landing at their own touchdown and end at
  the same place with no correction; the loop held through the long fall; a second press in it did nothing; a running
  jump with the input let go kept its 341 uu/s through the swing. The plunge's slam hit the two training dummies 150 and
  176 uu from the feet for 27 (the sword's swing 18) and not the third at 260. On `PlanetTest` at 30-31 N 40 E the air
  attack and the plunge played the same, the slam hitting a dummy 184 uu across local up and missing one 617 uu away.

### The bow (ranged combat plan, 2026-11-06 to 11-07)

Hold to draw, release to shoot; the server measures the draw, uses the arrow and spawns it (D52-D57,
`RANGED_COMBAT_PLAN.md`, frozen).

- **Holding (D52).** The bow is a main-hand weapon: everything that asks what the player wields (the action set, the
  attack, the wear) reads the main hand. Its Equipment fragment's `AttachBoneOverride` (ItemInventoryPlugin) puts it on
  `hand_l`; EquipmentPlugin attaches it there and `UpdateEquipmentAttachments` keeps that bone in both views. In first
  person the body's hand items are hidden with the body (`UpdateEquipmentVisualVisibility`, `OwnerNoSee` on a visual
  whose parent is the body mesh; a torch's light stays): no arms mesh draws them (D57), so a bow floated at the hidden
  hand (the character refinement plan's C1). A hotbar swap seen from another machine rebuilds the visual (G153,
  EquipmentPlugin). **One grip** (G161, 2026-11-08, after the character refinement plan): the item's `AttachOffset`
  lays the stave (the mesh's Z) along the left fist's hole (`hand_l`'s Z), the grip 8 uu down the hand into the fist
  and the string (the mesh's -X) away from the knuckles: up while the arm hangs at rest, the bow lying through the fist
  from front to back, and toward the archer across the raised fist. The pack's clips hold their bow on a `weapon_l`
  bone that stands still against `hand_l` in every bow clip (the idle, the raise, the draw, the release: (1.2, -1.3,
  0.5) and one rotation at every key), so one fit is right at rest and drawn. C1 had read a quarter turn between the two
  poses from its rest fit (pitch 90), which stood the stave along the forearm with the grip on the wrist bone and the
  string ahead (upright from a distance; close up the stave rose behind the forearm), and added a drawn grip for the
  draw (`UVCActionAnimSet::DrawnGrip`, blended by `AVCCharacterBase::UpdateDrawnGrip`); the mechanism stays for a set
  that needs one, the Bow set has none. Close shots on both bodies at rest and drawn: the grip wrap in the fist, the
  same numbers on Kellan and the low-poly body (no `AttachCorrections`).
- **The data.** `UItemFragment_RangedWeapon` (ItemInventoryPlugin): the ammo's tag (`Item.Ammo.Arrow`), the arrow's
  class, the speed at full draw, the shortest and the full draw times and the power at the shortest (`GetDrawPower`: none
  below it, linear to full). Damage, crits and type stay on the Weapon fragment, times the draw's power.
  `Scripts/configure_ranged_items.py` builds `ID_Weapon_Bow` (LowPolyRPGWeapons' `SM_Bow_01`; 15 damage at full draw,
  6000 uu/s, 0.25 to 1 s, 150 shots of wear) and `ID_Ammo_Arrow` (stacks of 50). Arrows are items, one used a shot
  (D55).
- **The attack (D56).** `UVCRangedAttackAbility` (`Combat/VCRangedAttackAbility.h`), ServerOnly, granted with the melee
  attack (`AVCPlayerState::RangedAttackAbilityClass`), tag `Ability.Attack.Ranged`. Its activation starts the draw on
  the server's clock. The release reaches it as the ability system component's input release (`ReleaseDraw`:
  `ServerSetInputReleased` from a client, on the activation's channel so it cannot overtake it). At the release a draw
  under the shortest is no shot; otherwise one arrow leaves the bag and `SpawnArrow` launches it along the reticle's line
  (Aiming, below) at the bow's speed times the draw's power plus the archer's own velocity, and the bow wears by its
  `DegradeRate`. No ranged weapon, a dead or downed shooter or no arrow at the release: no shot, nothing used. The
  owner's check and the server's are one predicate, `CanStartDraw` (D-CR16).
- **The reload (the bow reload plan, D98-D101, 2026-11-12).** A player character draws only a nocked arrow
  (`AVCCharacterBase::IsArrowNocked`, set by the server and replicated; an NPC shooter draws as before). The server
  loads the bow on its own (`VCCharacterBase_Reload.cpp`, `UpdateBowReload` each tick through `CanReload`) once it is in
  the hand and empty, its arrows in the bag, nothing drawn or sheathed mid-way, after the unsheathe's end, the last
  shot's loose (`ReloadAfterShotSeconds`, 0.35 s) or a hit's flinch (`ReloadAfterHitSeconds`, 0.6 s): it plays
  `EVCAnimAction::Reload` to everyone, from a worn quiver (`EVCReloadFrom::Quiver`, the pack's `Reload_Back`, over the
  right shoulder) or without one from the bag at the hip (`Reload_Hip`), and nocks at the montage's action point
  (`GetHitTime`, read from the asset: a dedicated server plays nothing). The shot empties the string
  (`HandleArrowLoosed`, from the ability); the weapon leaving the hand, a fall and death empty it too, and a hit breaks a
  running reload off. Arrows stay in the bag and are spent at the shot. A press while loading waits: the draw starts at
  the nock if the press is still held (`bDrawWaitsForNock`, the owner's). The reload plays in the bow layer's
  `UpperBody` slot (walking and crouching go on). `setup_character_layers.py` reads the grab and the nock from the
  pack's arrow bones (`arrow_hand_r` settling in the hand, `arrow_bow_string` on the string: quiver 0.10 and 0.44, bag
  0.19 and 0.43 of 1 s) and marks them on the montages (`UVCAnimNotify_ItemHandOff`, `UVCAnimNotify_ActionHit`). The
  arrow is seen (D100), every machine, with `ArrowMesh` (the bag's ammo mesh, replicated since the bag is the owner's):
  in the right hand from the grab to the nock on the pack's own `arrow_hand_r` fit (`UVCActionAnimSet::HeldArrowGrip`),
  then from the nock on the drawing hand (`NockedArrowOffset`, the pack's at full draw) toward the bow hand, through the
  draw, until the release; four arrows stand in a worn quiver while the bag holds any (`QuiverArrowLayout`). Checked on
  `CharacterTest` (`Saved/QA/reload/`): the unsheathe, the reload from the quiver, nocked at rest and drawn; without the
  quiver from the hip; a press held through the reload drawing at the nock. Test
  `VoxelCharacter.Combat.Ranged.ReloadCycle`. Not done: the crouched reloads (the standing one plays over crouched legs),
  the arrows in first person, the bow's string (a static mesh) does not follow the draw.
- **The arrow (D54).** `AVCArrowProjectile` (`Combat/VCArrowProjectile.h`), replicated and spawned by the server only
  (no client prediction), carries an `FVCArrowShot` (damage at full draw, the draw's power, type, crits, the bow). A 4 uu
  sphere sweeps and ignores its shooter. On a pawn or anything with a combat component it applies the hit through the
  damage pipeline (the crit rolled at the hit, the arrow the causer, so the hit react faces it) and goes; on anything else
  it sticks with its collision off for `StuckLifetime` (30 s), riding a movable prop only when every machine knows that
  prop; unhit it goes after `FlightLifetime` (10 s). A shooter gone before the hit: the faction it had at the launch
  decides. `UVCArrowMovementComponent` is the engine's projectile movement with gravity replaced on a planet by the pull
  toward the centre from where the arrow is, read every forced 1/60 s substep; below the generated surface in a chunk with
  no cooked collision it stops at that surface. On a world with VoxelWorlds' 3D relief (`HasGeneratedRelief`) the
  column's top is not the ground (an overhang's roof has air under it, a cliff's face stands over the height), so there
  the arrow asks whether the generated voxel is solid (`IsUnderGeneratedGround`) along the tick's path, a voxel a step
  from its start, at most 16 samples a tick (a longer step on a longer path; only on a relief world or one with cave
  entrances), and stops where the path first entered the ground (`UVCArrowMovementComponent::FindEntryPoint`, a bisection between the last sample in
  air and the first in ground; the terrain variety plan's T2b), so a roof thinner than a tick's travel stops it. On a
  world with cave entrances (`GetCaveEntrances` is set) the arrow reads the generated voxel the same way, as on a world
  with the relief: a tunnel's mouth is air under the generated height, so an arrow flies into a tunnel whose cells are
  stored and stops at the rock beside it (test `VoxelCharacter.Combat.Arrow.UncookedCaveEntrance`). Tests
  `VoxelCharacter.Combat.Arrow.UncookedRelief`, `.ThinRoof`, `.UncookedPlain` and `.EntryPoint`; shots `t2b_arrow_overhang_side.png` and `t2b_arrow_hollow_close.png` in the project's
  `Documentation/TerrainVariety/`. **The wind** (D83, with WorldWeatherPlugin, `WITH_WORLD_WEATHER`): every
  `WindSampleInterval` (0.1 s) the arrow reads the weather's wind where it is times the exposure there (none under
  shelter); across its launch heading in the local horizontal its speed takes the cross wind's at `WindResponse` (0.4)
  a second, so it drifts downwind and never faster than the wind, while a head or tail wind and the vertical are left
  alone (the bow's speed and the drop stay the bow's and gravity's; `ComputeWindAcceleration`, pure). A full draw drifts
  about 28 uu at 30 m and 63 at 45 m in the weather's strong wind (600 uu/s); measured on the range, 2.8 uu at 10 m, 35 at
  33 m and 62.5 at 44 m in a 637 uu/s cross wind. Test `VoxelCharacter.Combat.Arrow.WindRule`.
- **The look.** The Bow action set and `ABP_VCLayer_Bow` (Animation, below): aiming raises the bow (Aiming, below), the
  draw and the release play over the
  upper body only, the drawn bow follows the view's pitch, and in third person the body turns toward the view while the
  bow is drawn (`SetFacesAim`). First person shows no draw (D57: the demo has no arms mesh); the crosshair, the shot and
  the arrow work the same.
- **Aiming** (the character refinement plan's C3, D73 and D74, 2026-11-08). Holding the secondary action with a ranged
  weapon in the main hand aims, and a draw aims too (`AVCCharacterBase::IsAiming`): the server decides (`bIsAiming`,
  replicated; the ASC's `State.Aiming` tag) from the owner's request (`Server_SetWantsToAim`, checked again there) and
  its own ability's draw (`SetDrawingOnServer`), and the owner counts its own input and draw at once so nothing waits a
  round trip. `ApplyAimState` runs on every change (input, draw, replication, a view toggle: G155) and does three
  things: the body faces the view and strafes (`SetFacesAim`, the movement's eased flip, third person), the motion
  matching plays GASP's aim set (`WantsToAim`), and for the local player in third person the camera moves in
  (`UVCAimCameraMode`, pushed on the stack and popped after: "Camera"). The reticle (`UVCReticleWidget`: "HUD and
  widgets") shows while aiming in both views, its ticks closing with the owner's draw (`GetOwnDrawPower`), red over a
  hostile (`IsAimOnHostile`). **The shot's ray** (G156): `UVCCombatStatics::ComputeAimRay` is one predicate on the owner
  and the server: a character aiming in third person aims from its aim camera, whose place follows from the pawn and
  the view alone (`UVCAimCameraMode::ComputeDefaultCameraLocation`, no lag), so the screen's centre is the ray;
  anyone else aims from the eyes along the view as before. The arrow flies along that ray (D83, below). Edit mode keeps the secondary action for placing (a held bow is no placing tool). Tests
  `VoxelCharacter.Combat.AimCameraLocation`.
  **Raise, draw, release** (D76, 2026-11-08, the user's flow after the character refinement plan): holding the
  secondary action raises the bow, the arm up and the string undrawn (the pack's `Aim_A_Loop`, faded in by
  `UVCAnimInstance::AimRaiseWeight` over `AimRaiseTime`, 0.3 s, from `IVCAnimatedCharacter::IsAnimAiming`); holding the
  primary action then draws from there (`UVCActionMontageComponent::PlayActionLocal` starts the Draw montage at its
  second section, the string, once the raise is past one half) and the release looses; the primary action alone still
  raises and draws in one. Measured on `CharacterTest`, aiming without a draw: the bow arm's pitch -73 degrees (hanging,
  before) to +6 (raised). Test `VoxelCharacter.Anim.AimRaise`.
  **The bow on the view** (G160): the bow layer laid the aim offsets, the draw and the release over the upper body in
  local space from `spine_01` (C2's moving stance), so over the locomotion's forward-facing pelvis. The pack's aim and
  draw turn the pelvis some 70 degrees (its heading in the clips' mesh space 103 in the idle, 144 in the raise, 173 in
  the draw's hold, the root fixed; the arm then 10 degrees right of ahead), and that turn was lost: with the view fixed
  on the 20 m post, the capsule on the view (yaw 0), the offset root at 0 and `AimYaw` 0, the bow arm (upper arm to
  hand) pointed 61 degrees left of the view. None of the suspects named (GASP's offset root, the eased flip's
  tolerance, the aim offsets' axes, the strafe databases) was it: the offset root reaches 6 degrees in a 350 uu/s
  strafe and nothing at a stand. The layer's aim branch (the raised pose, the `UpperBody` slot, the drawn aim offset) is
  now laid over the stance in mesh space from `spine_01` (the same ramp), weighted by `DrawnAimWeight` (the raise or the
  slot's montage, the larger), so the upper body keeps the clips' turn wherever the hips face; the idle's stance stays in
  local space as C2 made it. After: the bow arm 10 degrees right of the view drawn (the clip's own), 17 raised, 4 to 8
  in the strafe; from behind and above, the drawn bow points down the range at the reticle on both bodies.
  **The shot along the reticle's line** (D83, 2026-11-09, the user: a physical shot, no aim assist, an honest view so
  the player learns to hold over for range and off for wind): the arrow starts on the aim ray abreast of where it is
  nocked (`ArrowStartOffset` (75, 4, -8) from the eyes, the drawn bow's grip as measured on both bodies; the start is
  that point's projection onto the ray, `ComputeLaunchStart`) and flies along the ray (`ComputeShot`), at the bow's
  speed times the draw's power plus the archer's own velocity (`ComputeLaunchVelocity`: strafing carries the arrow).
  Nothing the ray meets changes the shot, so the reticle is the launch line at every range: gravity drops the arrow
  below it with distance (more for a weak draw: the power builds from 0.3 at the shortest draw, 0.25 s, to full at one
  second, `UItemFragment_RangedWeapon::GetDrawPower`), the wind pushes it downwind (the arrow, above), and the player
  allows for both. The start is beside the body under the aim camera's shoulder, so a wall between the eyes and it
  starts the arrow at the wall, never through it. The owner and the server compute the same ray (D74) and so the same
  shot; the server logs each one's start, direction and the shooter's velocity. The red reticle over a hostile stays: it
  names what the ray is on, it does not move the shot. In first person the ray is the eyes' and the arrow starts 75 uu
  ahead on it. The visible cost: in third person the arrow appears on the screen's centre line, some 56 uu right of the
  drawn bow, for its first frame (100 uu at 60 fps).
  **G164** (fixed by D83): G159 had the arrow leave the drawn bow's grip straight at what the ray met within 20,000 uu
  (G159's launch direction, now gone), from a grip 56 uu left of the aim camera, so the line bent by what lay behind the reticle.
  On the range, a full draw at the 45 m wall: the reticle on the wall 3.8 m up struck 0.0 uu aside of the reticle's line;
  raised 1 m, past the wall's top into open sky, it struck 43 uu left (the ray met nothing, so the arrow aimed at a point
  200 m out). That was the player's "held over, it lands left; on the deer, it hits the legs" (the legs: the drop).
  Now, in calm air: 0.0 uu aside in all four shots (the reticle on the 10 m post, on the wall at 1.5 and 3.8 m, and
  over its top), 11 uu under the line at 10 m and 264 at 45 m (gravity's 263). Strafing at 360 uu/s the arrow struck
  where the archer's motion carries it (903.8 against 897 predicted, -83 without it). Test
  `VoxelCharacter.Combat.LaunchAlongAimRay`.

### Death and respawn

1. Health reaches 0: `UVCCombatComponent::HandleOutOfHealth` sets `State.Dead` (`OnDied`, `Event.Combat.Died`) or
   `State.Downed` (`OnDowned`; `Revive` recovers, `DownedTimeout` promotes to death).
2. `AVCCharacterBase::HandleDied`: movement off, capsule passable (to pawns and, since P5c, to a vehicle's body), input
   ignored, ragdoll when there is a physics asset (started with a killing strike's push, P5c)
   (on a planet pulled toward the centre, `StartRadialRagdoll`; in water lifted to the surface, `FVCRagdollBuoyancy`:
   Water, below), items captured to the player state (`CaptureItemSnapshotToPlayerState`), then
   `AVCGameModeBase::HandlePlayerDied`.
3. After `RespawnDelay` the game mode restarts the controller at `ChooseRespawnTransform` (`AtDeathLocation`,
   `AtPlayerStart` or `AtLastRest`); the old body becomes the player's corpse (`BecomeCorpse`, one per player).
4. The new avatar's `PossessedBy` binds the ASC again, revives a dead or downed state, removes effects tagged
   `DeathCleanseTags` and applies `RespawnResetEffect` (or sets vitals to max), then restores the items by slot and
   equips them again (`RestoreItemSnapshotFromPlayerState`).

A game mode must derive from `AVCGameModeBase`, or no respawn is scheduled (a warning is logged).

**The corpse lies where the server's does (G204).** Each machine simulates the ragdoll for itself, and the copies came
to rest apart: about 1 m on flat ground, 3.4 m where the server's slid down a slope. The corpse's query collision, kept
for later item recovery, is the server's. Now, when the server's corpse settles and freezes (`CheckCorpseSettled`,
`FreezeCorpse`), it records each physics body's world transform in `CorpsePose` (replicated, the physics asset's order).
A client that receives it puts its copy there (`PlaceCorpsePose`): it teleports each body, holds it with gravity, the
planet's pull and the water's lift off, and freezes it two frames later, once the bones have taken the bodies' places.
This holds whether its own ragdoll was still moving, had frozen, or had not started. A body that becomes relevant to a
client after the death starts the ragdoll in `StartDeathRagdoll`. With the pose there, it takes the pose and simulates
nothing. Before the server has frozen, it holds the ragdoll until this machine's collision manager has cooked the spawn
wait's chunks around the body (`HasRagdollGround`: the 3 by 3 grid and the chunk half a chunk below; a body on a chunk's
border rests on both). A late client had dropped a body through the ground and the sea's bed. A corpse has no player
state to be dressed from, so the body it wears replicates with it (`CorpseAppearance`): a late client's copy wore the
class's own body (22 physics bodies against the appearance's 19), which the pose does not fit. The pose is 1.5 KB at
most and is sent once. Test `VoxelEngine.Replication.CorpseRest` (the game module) kills the player in a
dedicated server and client PIE and checks the client's copy against the server's pose, once seen dying and once
after the corpse left the client's world and came back: within 5 uu.

An NPC's body is left as it was: each machine's own ragdoll. It is presentation only. The server destroys it
`DestroyAfterDeathDelay` (10 s) after the death, and nothing reads where it lies. A
pose sent when the server's copy settles would arrive about when the body goes.

### Struck, pushed and knocked down (the vehicle plan's P5c, 2026-12-22)

A **strike** is a hit that hurts, pushes and knocks down: what a car does to a character it meets at speed
(VehicleFramework's `VEHICLE_FRAMEWORK.md`, section 24), and what a later source can do through the same call.
CommonGameFramework carries it (`FCGFStrike`, `ICGFDamageableInterface::ReceiveStrike`,
`UCGFCombatStatics::StrikeActor`; `COMMON_TYPES.md`); `UVCCombatComponent` answers it, so players, NPCs and animals
share one path. The design is the parent's `docs/superpowers/specs/2026-12-22-vehicle-p5c-weapon-design.md` (D328: the
victims only; D329: a survivor lies by animation, not as a ragdoll); its other decisions, D330 to D346 (the labels
P5c-A to P5c-Q in the design, in order), are in the parent's `Documentation/FINDINGS.md`.

**The order** (`ReceiveStrike_Implementation`, server only):

1. Knocked down already, its get-up included: `Rejected_Down`, nothing else (D334). Plain damage still lands on a
   character that is down (a sword, an arrow, a fall); only strikes are refused.
2. The checks that say the target cannot be hit at all, one function (`CanBeHit`): no authority, dead, no ability
   system, invulnerable (the tag, or the engine's damage switch off), immune (`IsImmuneToDamage`), in that order. A
   refusal ends the strike. `ApplyDamage` calls the same function first and keeps its old order of results: a
   friendly hit on an immune target still answers `Rejected_Friendly` there, while a strike on it is refused whatever
   the faction.
3. The push: a push that is not finite is none; a larger one than `MaxStrikePushSpeed` (3000 cm/s, D340) is cut to
   it. A vehicle's rules cap their push at 12 m/s, so the character's cap only catches a bad caller.
4. The hurt, when the strike has damage: through `ApplyDamage` unchanged (the guard, the defence, the events). A
   friendly refusal is not hurt and goes on to the push and the knock-down (D332); any other refusal there (a
   misconfigured effect, logged as an error) ends the strike with no push.
5. Out of health after the hurt: dead or downed as for any hit, no push and no knock-down; a body that ragdolls takes
   the push with its death (below).
6. The launch (`LaunchOwner`): `ACharacter::LaunchCharacter` with both overrides. Not for a zero push, a movement mode
   of none (seated, dead) or a movement component that is off; `bPushed` says the movement took it.
7. The knock-down, when the strike asks and `CanBeKnockedDown` allows: authority; not dead, downed or down already;
   walking or falling (not swimming, not seated, not in debug flight); and the montage component's set has a fall and
   a get-up (`UVCActionMontageComponent::CanKnockDown`). An animal's sets have neither: it is hurt and thrown and stays
   on its feet.

**No hit reaction for a pushed strike** (D342). While a strike that pushes applies its damage
(`UVCCombatComponent::IsTakingStrikePush`), `UVCActionMontageComponent::HandleDamaged` plays nothing: the push and,
from the knock-down's mark, the fall are the reaction. A dedicated server plays a montage with root motion itself, and
root motion in the air keeps the vertical velocity and replaces the velocity along the ground with its own step: a
dummy struck at 40 km/h left at 2.7 m/s straight back from its own facing instead of 8.8 m/s forward and aside (G545).
The same return comes before the guard's branch, so a raised shield that takes a pushed strike does not shake either
(its share of the hurt is taken all the same). A strike with no push plays the hit reaction as damage does.

**A montage already playing and the push** (G552, fixed by the final review). The hit reaction was not the only way:
any montage with root motion already playing on a standing character with no input (an attack) did the same, since the
movement decided to take a montage's root motion at the start of the move, while the pawn still walked, and the engine
then took the launch and replaced its velocity along the ground with the montage's in that same move. An NPC or a
player mid-attack struck between 10 and 25 km/h was thrown straight up and landed where it stood, and so was an animal
at any speed. `UVCMovementComponent::ApplyMontageRootMotionMode` now counts a launch waiting as a fall, so the move
that takes a launch ignores the montage's root motion as every move in the air does (D169).
`VoxelCharacter.Strike.PushOverRootMotion` (a montage with root motion and no travel, built in the test; the editor
only): after the move that took a push of (610, 610, 214) cm/s its velocity along the ground was 0 before the fix and
the push's after it. D342 stays as the look it gives.

**The NPC's brain and the push** (G570, fixed). A struck NPC that is not knocked down turns on whoever struck it, and at
its next thought (every `PerceptionInterval`, 0.25 s, at a random phase) one with no route and no roaming that finds its
attacker out of reach or in a seat stands guard, while it is still within twice its `AcceptanceRadius` (140 uu) of its
home; farther out it goes back there, which stops nothing. Going idle, to an attack or to a hold stops the pawn, and that
stop took the whole velocity of a pawn in the air: an NPC struck at its home lost its push when the thought came early in
the flight, and kept it when it came later. `AVCNPCAIController::Think` now stops only a pawn that is not falling; one
that stands guard has no path and brakes to a stand after the landing (`VoxelCharacter.Strike.BrainLeavesFlight`, which
makes it think right after the launch's move).

**The flight is not braked** (a ruling of the work, D343). `LaunchOwner` marks its launch on the movement
(`UVCMovementComponent::MarkStrikeLaunch`); the movement's taking of that same launch begins a strike's flight
(`IsInStrikeFlight`), and while it lasts and the pawn falls the movement's own braking is skipped
(`ApplyVelocityBraking`). An NPC brakes in the air by its braking friction times its factor (3 a second) and a
player's gait rows by nothing, so the same push threw an NPC 166 cm and a player 380 cm; unbraked, 378.6 and 379.5 cm
(`VoxelCharacter.Strike.FlightUnbraked`, a push of (600, 0, 300)). Any other launch ends the flight, and any mode but
falling ends it: a landing, the water, the movement off (a death turns it off). An ordinary fall and any other launch
are braked as before (`Strike.OrdinaryFallBraked`). The player's own machine learns of the flight from the
correction that carries the launch, a bit in the move response (`GetCorrectionStrikeFlight` on the server). Thrown by a
car's rules at 40 km/h, the gate's dummy came to rest 2.82 to 2.90 m to the side of the car's line and a player 3.57
to 3.62 m: the player slides further on the ground after landing.

**A push on a slowed movement** (G544, fixed). The NPC brain slows a resting or far pawn's movement tick (G73, G125); a
launch waited for the next of those ticks, the pawn standing where it was struck, and was then taken over a step as
long as the wait, in which the air's braking ate most of it (lane 1 of `VoxelEngine.Vehicle.Strike`: 161.8 cm/s
sideways 14 frames late, against the rules' 726). `LaunchOwner` now sets a slowed movement to tick every frame and
turns its tick off and on, so the next tick is a frame long; the brain counts a launch waiting as off the ground
(`AVCNPCAIController::IsMovementOnGround`) and decides its tick rate again at once when the pawn leaves or reaches the
ground, where it waited up to a second before. Steady rates (walking, resting, swimming) are unchanged; what the
quicker decision costs a crowd that jumps or falls often was not measured.

**Down** (`FVCKnockDown`, the flag and the side, replicated as `KnockDown`; the loose tag `State.KnockedDown` beside
it):

- `EnterKnockDown` sets the state and the tag, cancels the abilities, sends `Event.Combat.KnockedDown` with the
  instigator, broadcasts `OnKnockDownChanged` and starts the seconds' timer. The seconds are clamped to 0.1 to 30 and
  are 2.5 when not a number (`ClampDownSeconds`). The side is the one the push came from (`DirectionOfHit` with the
  source placed against the push), with no push the hit's side, else the front.
- `IsKnockedDown` is part of `AVCCharacterBase::IsIncapacitated`, so every gate that refuses the dead and downed refuses
  a character that lies: combat input, sprint, crouch, edit mode, using an item, the sheath, rest points, crafting,
  taking a seat. The two places that mean "movement off" (the weather's living check, a seat's release) ask
  `IsDeadOrDowned` instead: movement stays on while down, which is what lets the character be thrown.
- Move input is ignored (`IsMoveInputIgnored`, both character classes) and jump is refused; look input stays. In first
  person the body follows the view's yaw, so a player who looks around while down turns the lying body with it.
- The movement takes no input while down, on both machines (G551, fixed by the final review): the knock-down's
  changes set `UVCMovementComponent::SetMoveInputLocked` (`EnterKnockDown`, `EndKnockDown`, and `OnRep_KnockDown` on a
  client, before any listener), and every move's acceleration passes through `ConstrainInputAcceleration`, which gives
  none while it is set. That function runs for the owner's own move, for its replays after a correction and for the
  server's simulation of each move a client sends, so the server no longer walks a lying player on what a modified
  client's moves carry, and an honest client, which sends none, predicts the same. Until the state reaches the client
  (about half its round trip) its moves still carry input the server's simulation drops, so those few moves can be
  corrected; the strike's launch is corrected in that time anyway. Before, the input was ignored only
  where it is read, on the player's machine. The push, the fall, gravity and root motion are not input and still move
  the pawn (`VoxelCharacter.Strike.DownIgnoresMoves`: half a second of a client's moves at full acceleration gives a
  lying player 0 cm/s along the ground, against 400.7 cm/s before the fix and when it is up).
- The melee, ranged, dodge and block abilities name `State.KnockedDown` among their blocking tags and in their own
  checks (a swing's hit, the shot, the guard). The NPC brain keeps its state and target and
  does no work while its pawn is down (`FVCNPCAIDecisionInput::bPawnKnockedDown`).
- The fall ends what the character was doing: what a seat ends (`EndActionsForSeat`: a reload, a draw, the guard, the
  aim, an attack's montage, and also sprint, crouch and edit mode), the nocked arrow, a held interaction, a charge
  and the attack's buffers.
- **The end.** When the seconds are over: on the ground the server plays the get-up for everyone and waits its
  length (`PlayGetUpForEveryone`: the montage's play length, which a dedicated server waits without playing it, or
  `DefaultGetUpSeconds`, 1.5 s, with none), then `EndKnockDown`; in the air it polls every 0.1 s until it lands; in
  the water or with movement off it ends at once with no get-up. Death and the downed state end it first, and so do `Revive`, `EndPlay` and a
  respawn's `InitializeWithAbilitySystem` (a leftover tag of an earlier avatar). The lying character is still a
  standing capsule: it blocks a slow car and other pawns as if it stood (accepted by the design).

**The animation.** `UVCActionAnimSet::KnockDown` is a fall by side and `GetUp` a get-up by side
(`FVCDirectionalMontages`), with the actions `EVCAnimAction::KnockDown` and `GetUp`; `GetKnockDown` falls back to the
front, `GetGetUp` to the front and then to the set's `Revive`, and `CanKnockDown` needs both for the front. A fall holds
its last pose (its montage's auto blend-out is off) until the get-up or `StopKnockDown`; the component judges it by
the engine's "active" and not "playing", since a played-out montage with no blend-out is no longer playing and still
holds the pose. The shipped sets
(`Scripts/setup_character_layers.py`, every human set: Unarmed, SwordShield, TwoHand, Tool and Bow) play the Bow and
Arrow pack's four knock-down clips from root-locked copies the script makes under `/Game/CharacterAnimation/Sequences`
(the pack's clips carry about 5 m of travel in the root, which landed the body 5 m from its capsule), and one get-up,
the pack's second get-up clip, as `GetUp.Front` for every side: all four falls end in the same face-down pose and that
get-up starts from it. The falls last 1.4 s, the get-up 2.0 s; the throw is the push's, not the animation's. The
script's hold rule is the knock-down's alone: a death's montage does not hold its last pose today, which P5c leaves
as it was (G543, open). A creature's set has neither montage.

**What each machine sees** (D341). The fall goes to everyone as the action montages' unreliable send, played from its
start (`Multicast_PlayAction`; a dedicated server skips it), and as the replicated state: its change to down shows the
lying pose from the fall's end where no fall plays (a machine that learned late: relevancy, a join, a lost send), and
its change back to up lets the pose go everywhere. A machine that first sees a character while it is down runs the
state's RepNotify before play begins and before the body is dressed, so the montage component catches up at the end
of its own and of both characters' BeginPlay (`CatchUpKnockDown`), and the player's character ends what the fall ends.
The throw is the movement's: the server launches; the owner takes the server's correction, the others the replicated
movement. The flight's flag lives on the server and the owning client only.

**A strike that kills** throws the body. `EnterDead` keeps the strike's push as `DeathPush` (replicated, set just
before the dead flag, so a client's death handlers already read it; `GetDeathPush`) and `StartDeathRagdoll` (and the
NPC's `HandleDied`) start the ragdoll with it, the one place each machine starts a death's simulation: at the death,
at the release of a ragdoll held for its terrain's collision (from the held place), and on a late machine that has no
pose to take yet; a machine that has the server's corpse pose takes the pose and no push. Any other death leaves it
zero; `Revive` and the server's `InitializeWithAbilitySystem` clear it. Killed at 80 km/h, a body slides 7 to 38 m and
the three machines of the gate do not agree on where it rests: an NPC's ragdoll is each machine's own (G546).

**The dead and the downed do not stop a car** (D337): `AVCCharacterBase::Incapacitate` and the NPC's `HandleDied`
make the capsule ignore `ECC_PhysicsBody` (the engine's channel; no vehicle type is named), as it ignores pawns,
whatever the vehicle's rules say. The body is thrown away from its capsule, which stays where the character died.

**The attack power tag** (D336). A hit whose context carries `Damage.Trait.NoAttackPower` is hurt by its damage less
the target's defence, without the instigator's attack power (`UVCDamageExecution`); a vehicle's strike carries it, so a
driver with a sword in hand hits no harder with the car.

Tests: `VoxelCharacter.Strike.*` (`Private/Tests/Test_Strike.cpp`: the shared call's `NoTarget`, `DefaultRefuses` and
`TagsExist`; the refusals, the hurt and the push, a friend, no damage, the guard, a kill and a plain death, the edges;
down, its refusals, what it blocks and ends, input, the NPC's hold, the get-up and its wait for the ground, the
seconds, death and respawn while down, odd states, a character gone while down, a late learner after and before
BeginPlay, a pushed strike's missing flinch, the unbraked flight and the braked fall, a push on a slowed movement),
`VoxelCharacter.Combat.NoAttackPowerTag` and `.DeadCapsuleIgnoresBodies`, and `VoxelCharacter.Animation.KnockDownBySide`,
`.GetUpFallsBack` and `.KnockDownPlays`. The game module's `VoxelEngine.Vehicle.Strike` (a car into the real
characters, headless) and the in-editor `VoxelEngine.Replication.Strike` (a dedicated server and two clients, one of
which learns late) are where the vehicle meets the character.

## Movement

`UVCMovementComponent` extends the character movement component and is used by players and NPCs alike (the stock
component's `FindFloor` / `IsValidLandingSpot` reject walkable voxel slopes on trimesh edge normals; this one checks them
again with a line trace, and keeps a pawn grounded for `FloorGraceDuration` when its floor disappears during a
re-mesh).

- **Terrain context.** `FVCTerrainContext` (surface type, material, friction, water depth, chunk) is refreshed every
  `TerrainCacheDuration` (0.1 s) and at once when an edit touches the pawn's chunk. The surface type is the voxel
  material's surface class in the world's material table (`MaterialIDToSurfaceType` with
  `UVoxelChunkManager::GetMaterialTable`, `SurfaceClassToSurfaceType`; VoxelWorlds' Material System, "Surface Class";
  G247, 2026-11-19): the registry's defaults carry the classes this plugin once kept in a table by ID, and an atlas
  classes the materials it adds (the demo's road Stone, its trail Dirt), the same on a server and a client; a material
  with none is `Default`. Test `VoxelCharacter.Movement.SurfaceClass`. `EVCSurfaceType` sets ground
  friction (`GetSurfaceFriction`, times `VoxelSurfaceGripMultiplier`). The context and `IsPositionUnderwater` read the
  voxel with its edits (`UVoxelChunkManager::GetVoxelAt`; G86, 2026-11-02): a dig under the sea floods in the edit layer
  (VoxelWorlds' water propagation), and a pawn in it swims and the camera in it gets the underwater post-process. Test
  `VoxelCharacter.Terrain.FloodedDigIsWater`.
- **Swimming.** Entered at `SwimmingEntryDepth` (40 uu) of voxel water, left under `SwimmingExitDepth`; buoyancy, drag,
  surface damping, a shore climb and dive keys (jump rises, crouch dives; the held rise is a saved-move flag). Breath
  drains under water. `ImmersionDepth` uses the voxel sea, not physics volumes. The swim's settings (`ApplySwimSettings`:
  `MaxAcceleration` from `SwimmingMaxAcceleration`, 256; `MaxSwimSpeed`, the walk's base speed times
  `VoxelSwimmingSpeedMultiplier` and the speed multiplier, which every swim move sets again (below); `BrakingDecelerationSwimming`;
  `Buoyancy`) apply on every way into swimming, in `OnMovementModeChanged`: the pawn's own water check
  (`UpdateVoxelTerrainContext`), a server's correction (the engine's `ClientAdjustPosition` applies the server's mode),
  a simulated proxy's replicated mode; every way out restores the ground's acceleration there (G154), and the gait
  table leaves a swimmer's values alone. Until G314 only the water check applied them: a client whose pawn the server
  had switched first at a shore was put into swimming by the correction, swam with the walk's acceleration, 800,
  against the server's 256, and was corrected on nearly every swim move. `vc.Move.SwimSettingsOnEntry 0` is that
  behaviour, for A/B runs.
- **The swim's speed and the speed multiplier (G322, D206).** Every swim move sets `MaxSwimSpeed` by one rule both
  machines compute (`ComputeSwimSpeed`): the walk's base speed times `VoxelSwimmingSpeedMultiplier` times a multiplier,
  multiplied in the old order, so the multiplier 1 gives the old speed to the bit. The multiplier is each move's own
  (`MoveSpeedMultiplier`, G242), so a slow that starts or ends during a swim reaches it at once, as it reaches a walker
  (D206 (b), the user's choice on 2026-12-01, the default since). `vc.Move.SwimSpeedAtOnce 0` is the feel of before,
  for A/B runs: the multiplier the swim's first move had (`SwimEntrySpeedMultiplier`), kept until the pawn leaves the
  water. The move's multiplier is the one the client sends with the
  move and the server takes, so a swim that starts at the same move on both machines has the same entry multiplier;
  where the two enter the water at different moves the server corrects the client, and the correction carries the
  server's entry multiplier (the move response: a bit for none, a bit for 1, else the float), which the client takes
  (`ClientHandleMoveResponse`) before it replays its moves (under 0 the swim goes on at it; under 1 the entry
  multiplier is kept but unused). A simulated proxy runs no moves; under 1 it takes the attribute's change for its
  animation. Before G322 `ApplySwimSettings` set the speed on entry only, from each
  machine's own attribute: a slow the server set in the frame it put the pawn into the water (the client entering by
  the server's correction, G314's way in) reached the server's swim only, and the client swam at 360 uu/s against the
  server's 306 for the whole swim. The swim's own acceleration over its drag (about 171 uu/s) is under both caps, so
  the cap tells in a sprint or a fall into the water, in the wind's drift (its motion is the speed over the cap) and in
  the animation's speed fraction.

  Measured in PIE with `VoxelEngine.Replication.SwimSpeed.Dedicated` and `.Listen` (a lake laid 3,200 uu from
  `VoxelDemo`'s start, the wind at 600 uu/s, six orders of the change and the entry, 5 s swims, every move traced on
  both machines): on `dev`, with the slow starting or ending in the server's entry, 298 of 298 and 338 of 338 swim moves
  at different speeds on the dedicated server (209 of 209 and 217 of 217 on the listen server), by 54 uu/s, with 3
  corrections against the baseline's 1; walking in, falling in and a slow in the middle of the swim agreed, and that
  slow reached neither machine. With the change, under 0 twice and under 1 once, no swim move at a different speed in
  any phase on either server; the corrections were the baseline's 1 (the teleport to the start) in every phase but two
  under 1 on the dedicated server (the teleport corrected twice; one of 2.3 uu walking in); under 1 the slow in the
  middle of the swim took both machines to 306. A server process and a `-game` client walking from the start into the sea (`server_process_ab.py --heading=0.1:1:0`,
  the switch alternated over three rounds): 4, 11 and 7 corrections under 0, 11, 6 and 8 under 1, none over 10 uu, as
  before the change. When the default became 1 (D206 (b), 2026-12-02) the same walk ran six rounds before and six after:
  it carries the weather's cold (0.85) until about 16 s into the swim, so under 0 the swim stays at 306 uu/s to its end
  and under 1 it goes back to 360 as the cold ends; in all 24 runs no swim move at a different speed on the two machines
  (about 2,500 a run), and the corrections were 4 to 11 under 0 and 5 to 10 under 1 (means 7.5 and 6.8 before, 7.8 and
  6.3 after), the swim's none over 10.3 uu. Tests `VoxelCharacter.Water.SwimSpeed.Plane` and
  `.Planet` (headless: the switch's two values with a slow starting and ending during a swim, red on `dev` for the at
  once side; the speed to the bit at the multiplier 1 on every move).
- **The current.** A river reach carries a swimmer downstream at the river's own speed (the hydrology plan's H6,
  D150); a lake and the sea are still. The swim move (`PhysSwimming`) reads the current where the pawn is as the move
  starts (`GetSwimCurrentAt`: the flow of the voxel world's water sample there, a river reach's direction downstream
  along its surface times its speed, times `WaterCurrentFactor`, 1 by default) and moves the pawn by its own velocity
  and the current together; the velocity it keeps is the pawn's own, through the water, so the braking and the drag
  act on the swimmer and not on the river, and an idle swimmer drifts with the idle animation. Nothing about the
  current is kept between moves: it is a function of where the pawn is and of the world's bodies, which every machine
  builds alike, so a client's prediction, its replay after a correction and the server's simulation of the same move
  add the same current, and a swim down a river is corrected no more than one on still water (the wind's push is
  read on each machine's own schedule, which is G220). `ComputeSwimCurrent` is the rule on a sample. Only a swimmer
  is carried: a wading pawn is not, a floating item rests over the column it was dropped in, and a dead body is held
  to the column it met the water in. A copy of another player's pawn follows the positions the server sends; its
  velocity is the swimmer's own, without the river's.
- **A steep stretch** (the terrain variety plan's T4c, D238). Where a brook comes down a ravine's wall its surface
  falls as a sheet, and the voxel world's sample there is steep (`FVoxelWaterSample::bSteep`: a reach made with the
  steep mark whose surface falls more steeply than `FVoxelWaterReach::SteepSlope`; `WATER_SYSTEM.md`, "Brooks at a
  ravine"). The game layer takes it for no water: `FVCTerrainQueryHelper::IsPositionUnderwater` answers no, so a swimmer
  that comes to it stops swimming and walks or falls as on dry ground; `ComputeSwimCurrent` gives it no current; and
  `SampleWaterSurface` answers a sample with no water, so it lifts no item and no body (the water effects still play an
  exit splash at the lip). Every other
  water is as before. On the plan's T4 candidate the swimmer coming down a ravine brook stops at the lip and walks off
  under its input, and an item dropped there rests on the water above the rim or on the rock below (the plan's section
  9). Tests `VoxelCharacter.Water.Steep.Rule` (the pure rule) and `.Plane` (a streamed plane with a reach falling 0.5 a
  unit and one falling 2: under water, swimming, the current and the framework's sample in the gentle one, none of them
  in the steep one, and an item floating in the first alone).
- **Sprint and crouch.** `SetSprinting` (a saved-move flag, so clients predict it) spends stamina; regeneration waits
  `StaminaRegenDelay`. With the gait table on (players) the sprint row sets the speed; with it off (NPCs) the sprint is
  the walk times `SprintSpeedMultiplier`. Crouch is a slow walk. `SetWalking` (a third saved-move flag) asks for the walk
  gait; no input is bound to it yet (the plan's §8).
- **The gait table** (the character refinement plan's C4, D75, 2026-11-08). The player plays the Game Animation
  Sample's motion-matching graph, whose clips were made for GASP's per-frame movement tuning, and ran it on the engine's
  defaults (600 uu/s every direction, acceleration 2048, braking 4096, friction 8, a 500 degree a second yaw): the
  capsule outran the clips and the offset root bone dragged the mesh after it, which read as sliding, worst into and out
  of strafing. `FVCMovementTable GaitTable` holds a `FVCGaitSettings` row per gait (`EVCGait`: walk, run, sprint,
  crouch: the speed caps forward / strafe / back, the acceleration, the braking with input and stopping, the friction,
  the braking friction factor), the yaw rates by mode (ground orient, ground strafe, air, swim; negative = instant) and
  the sprint's ramps (acceleration 800 to 300 over 300-700 uu/s, friction 5 to 3 over 0-500). `ApplyGaitTable` runs at
  the start of every `PerformMovement`, so the server's replay and the client's prediction set the same engine values
  from the same state: the gait from the saved-move flags (`GetGait`: crouched, else sprinting and not out of breath,
  else walking, else the run), the rotation mode from the flags both sides set (`GetRotationMode`), the cap by the
  movement's angle to the facing in strafe mode (`MaxSpeedAtAngle`, GASP's `Curve_StrafeSpeedMap`: forward within 45
  degrees, the strafe speed at 90, backward from 135, linear between; the velocity's angle moving, the input's starting), the braking by whether there is input, the
  friction times the surface and wetness scale (`GroundFrictionScale`, what used to multiply the constant 8), the yaw
  rate by mode. `ComputeGaitValues` is the pure form (the tests'). The swim's and the flight's values are untouched (the
  swim rotation rate aside); out of the water by any mode change `OnMovementModeChanged` restores the ground
  acceleration (G154 closed). `bUseGaitTable` is on for players and off on `AVCNPCCharacterBase` (NPCs keep 300 uu/s,
  360 degrees a second and the engine's acceleration; `npc_bench.py` unchanged). The defaults are GASP's, read from
  `SandboxCharacter_CMC`'s class defaults (its `BrakingFrictionFactor` is 0: a stop is the deceleration alone, the same
  on every surface); `vc.Move.Preset Legacy|GASP|Tuned` swaps the table live, `vc.Move.Set` one value, `vc.Move.Print`
  logs it, and `ToggleVoxelDebug` shows the gait, the mode and the row in force (`Documentation/EDITOR_CONSOLE_GUIDE.md`
  §4). The lane's pass (`Scripts/qa/lane_pass.py`, both bodies, the bow in hand): against the engine defaults GASP's
  table halves the run's foot slide over the whole lane (262 to 150 uu/s on the low-poly body, 339 to 160 on Kellan)
  and cuts the drawn strafe's four to five times (351 to 83, 517 to 127); the stop goes from the 0.13 s, 38 uu snap to
  0.27 s and 67 uu (GASP's 2000 uu/s^2); the release leg and Kellan's second 180 pivot vary as much between identical
  runs (105-230 and 106-419 uu/s) as between any change tried, so `Tuned` is GASP's table verbatim and the preset is
  where the next pass's changes go. The numbers per leg: `CHARACTER_REFINEMENT_PLAN.md` §5, C4. Tests
  `VoxelCharacter.Movement.GaitTable`, `GaitTableApplied`.
- **The held set's caps** (the locomotion state machine plan's L2, D91, 2026-11-10). Under the state machine
  (`vc.Anim.Locomotion 2`) the packs' loops are authored at about 92 and 302 uu/s, so the walk, run and sprint rows
  scale to the held set's `UVCLocomotionClipSet` (`WalkSpeed`, `RunSpeed`, `SprintSpeed`: 120, 400, 700 on the packs'
  sets, 200, 500, 700 on the template Unarmed's), the strafe and backward caps in proportion
  (`FVCMovementTable::WithForwardCaps`), and since L3 the crouch row to the crouch set's `CrouchSpeed` (250: the set's
  own crouch, else the one it borrows, `GetCrouchSet`; FVCGaitCaps' `Crouch`), the accelerations, the braking and the
  rates as they are. **The aim's ceiling** (G173, 2026-11-11): while the character aims, a set with an `AimSpeed` (the
  bow's 150) caps every gait at every angle at it (FVCGaitCaps' `Aim`, `ResolveSpeedCeiling`, `ComputeGaitValues`'
  `SpeedCeiling`): aiming walks, crouched too, and the aim cycle plays the aim walk alone (below, "Animation"). Whether
  the character aims is `bAimingForGait`, set on every machine by `AVCCharacterBase::ApplyAimState` (the owner at its
  input, the server from its `bIsAiming`), the aim state that already turns the capsule to the view. The caps
  come from the held item, replicated state: `AVCCharacterBase::UpdateClipGaitCaps` sets them on every machine
  (`SetClipGaitCaps`, from `RefreshActionSet` and `ApplyLocomotionAnimClass`; the set whose loops play, its own or
  Unarmed's). Whether they apply is the anim class this machine plays (`bWantsClipGaitCaps`), which travels in the saved
  move (`FLAG_Custom_3`), so a server, whose graph is the Blueprint's, applies what the predicting client predicted.
  Motion matching, the Blueprint's graph and the NPCs keep the table as it is (`ResolveGaitTable`). Test
  `VoxelCharacter.Movement.GaitClipCaps`.
- **The face-aim flip, eased** (C4). `AVCCharacterBase::SetFacesAim` (a bow's draw and release, the ranged ability on the
  server) used to flip `bOrientRotationToMovement` and `bUseControllerDesiredRotation` in one frame; with the table's
  instant ground yaw that would snap the capsule up to 180 degrees under the mesh. `UVCMovementComponent::SetFacesAim`
  now starts a turn: `PhysicsRotation` turns the capsule toward the new mode's target (the view on a draw; where the body
  moves on a release, nothing when standing) at `AimTurnRate` (540 degrees a second) about local up, and the flags change
  once the body is within `AimTurnTolerance` (15 degrees) of it or `AimTurnMaxTime` (0.5 s) has passed (`AdvanceAimTurn`;
  `IsAimTurnPending` meanwhile). A flip with nothing to turn through completes at once, as before. Test
  `VoxelCharacter.Movement.AimTurnEase`.
- **Montage root motion** (the sword attack flow plan, D106, G180, 2026-11-12). The pack's attack clips carry their
  lunge as root motion with the flag on, and the anim instance takes root motion from montages, so a swing moves the
  capsule; for the whole montage it also took the velocity, so a swing on the run stopped the run (G180). With
  `bMontageRootMotionOnlyStanding` (on) `PerformMovement` sets the body's root motion mode per move from the move's
  input (`ApplyMontageRootMotionMode`: from montages without input, ignored with it), so the owner's prediction and the
  server's replay decide alike; a simulated proxy, which runs no moves, takes it from its speed over 50 uu/s and
  follows the server's replicated movement otherwise. Standing, the lunge moves the capsule; moving, the locomotion
  keeps it. A montage flagged to carry the capsule (`UVCAnimMetaData_CarriesCapsule`, the sword moves plan's D168: the
  dodge, the roll and the sword's run attack, authored to travel) takes its root motion with input too. None is taken in
  a fall (D169: the fall stays the fall; a montage's root motion would replace the fall's velocity across local up), the
  capsule's carriers included: `ApplyMontageRootMotionMode` asks
  `IsPlayingCapsuleMontage` (an active montage with root motion and the flag, `UVCActionAnimSet::CarriesCapsule`) on
  every machine from its own montages, so the owner's prediction and the server's replay still decide alike; the layers
  script adds the flag. Test `VoxelCharacter.Movement.MontageCarriesCapsule`.
  A dedicated server plays the montages that have root motion for this ("Animation" › Action montages).
  The anim instance does not read that motion as locomotion (G181, 2026-11-12): while a montage's root motion moves the
  capsule (the engine's `IsPlayingNetworkedRootMotionMontage`; on a simulated proxy the server's replicated
  `RepRootMotion`) `FVCAnimInput::bMontageRootMotion` reads the velocity as zero, so the locomotion stays Idle and the
  montage keeps the whole body (`vc.Anim.RootMotionStands`). Before, the lunge's speed (up to 196 uu/s) stepped Idle,
  Cycle, Stop under a standing swing and laid it over the upper body only (`ActionLegsWeight`): the legs snapped back
  into the attack's stance just past the follow-through, and the third attack's spin (`SSH_Attack_04` turns the pelvis
  356 degrees by 0.5 s; the TwoHand set's `2H_Attack_03` too) stayed on a Stop clip's square hips. Test
  `VoxelCharacter.Locomotion.RootMotionStands`.
- **A long frame on a client** (G337, 2026-12-03). The engine's client sends a frame as one move: its time stamp
  advances by the whole frame, its length is cut to `MaxMoveDeltaTime` (0.125 s). The server, silent for longer than
  0.25 s (`MAXCLIENTUPDATEINTERVAL`), moves the pawn itself with the last acceleration (`ForcePositionUpdate`), and
  when the move arrives it simulates whatever is left of the time stamp's advance. Its total is the whole frame; the
  client's was 0.125 s. So a walker at 500 uu/s whose frame took 0.26 s was corrected about 70 uu forward, at 0.31 s
  about 95, at 0.4 s (the world's longest frame, `MaxUndilatedFrameTime`) 120 to 150; a frame of 0.21 s or less
  brought no forced update and no correction. Since G337 a networked client's `ControlledCharacterMove` sends a frame
  over 0.125 s as equal moves each under it (`PlanClientMovePieces`, at most 4 for the world's 0.4 s and never more than
  `MaxClientMovePieces`): the client covers its whole frame as the server does, and the server accepts exactly the
  moves it accepted before, each no longer than its own time stamp's advance (`p.NetServerMaxMoveDeltaTimeScalar=1`,
  G240, unchanged). A server, a listen host's own pawn and a standalone game move as the engine does.
  `vc.Net.SplitLongFrames 0` restores the one move for an A/B. Test `VoxelCharacter.Movement.LongFrameMoves`.
- **Planet gravity.** On a planet `PerformMovement` points the engine's custom gravity at the centre before every move
  (`UpdatePlanetGravity`), so the server's replay, the client's prediction and NPCs agree with no new replicated state.
  The component's own vertical code (swim controls, buoyancy, floor and landing traces, the shore climb, the embed
  resolve, the sprint's ground speed) works in gravity space (`GetGravitySpaceZ`). After placing a pawn on a planet call
  `UpdatePlanetGravity()` then `SnapUprightToGravity()`. Heightmap worlds never set a custom gravity, and every
  expression is then the old Z arithmetic (`VoxelCharacter.Planet.GravityFrame`).
- **Terrain as the movement base.** A pawn on terrain stands on its chunk's collision component, which every machine
  cooks for itself and which is static (VoxelWorlds' `STREAMING_AND_SEAMS.md`, "Collision cooking"). The engine sends a
  position relative to the base only for a movable base, so on terrain the client's moves and the server's corrections
  carry world positions: the client applies a correction though it cannot resolve the server's component, and finds
  its own floor where it lands. The movement component has no code of its own for this, and the floor is checked every
  move (`bAlwaysCheckFloor`), so a base an edit replaced or took away is seen at once. While the terrain's components
  were Movable a client dropped every correction on terrain and a dedicated server corrected every move (G215, fixed
  in VoxelWorlds 2026-11-14). Test `VoxelEngine.Replication.TerrainBase` in the game module: a dedicated server and a
  client on `VoxelDemo`, the client walks, the server moves and teleports its pawn and the client follows.
  **No reference to the terrain goes over the network** (G221, 2026-11-19). The engine still names the component a
  character stands on in two places: the base it replicates to simulated proxies (`ACharacter::ReplicatedBasedMovement`,
  how a client draws another player or an NPC) and the server's correction of a player's move. A chunk's component has
  no network id, so the server logged `FNetGUIDCache::SupportsObject: VoxelCollisionComponent ... NOT Supported` for
  each, and a client told the server had a base it could not find skipped simulating that character between updates
  (`SimulateMovement` returns early on an unresolved base). `FVCReplicatedBase` (`Movement/VCReplicatedBase.h`) keeps
  both to what a client can resolve (the net driver's own test: a name stable for networking, or a replicated object):
  `AVCCharacterBase::PreReplication` and `AVCNPCCharacterBase::PreReplication` clear such a base after the engine's,
  with the server's word that it has one, so a client simulates the character on its own floor; `UVCMovementComponent`'s
  move response leaves the component out of a correction but keeps `bHasBase`, so the client takes the base for
  unresolved and stands on its own floor where the correction puts it, as before. A base a position is relative to
  (a movable one that replicates) is kept. `vc.Net.ClearUnresolvableBase 0` is the engine's, the comparison.
  Test `VoxelCharacter.Net.ReplicatedBase`.
- **Block steps.** In a cubic world (`UVoxelChunkManager::IsBlockSurface`) `RefreshBlockStepHeight` sets `MaxStepHeight`
  to one block (`GetBlockStepHeight`: voxel size + `BlockStepMargin`, 80 at 75 uu), so one block is walked up and two are
  a wall (D29; `bStepUpOneBlock`). Smooth worlds keep 50. Surface navigation uses the same rule.
- **Terrain closing around a pawn.** An edit near a pawn arms a check; when the new collision lands,
  `ResolveTerrainEmbedding` lifts a pawn whose centre and upper body are inside solid voxels onto the new surface
  (authority). "Near" is a brush's sphere, or for an edit with no centre (a stamp, undo, a load) the box of voxels it
  changed (`UVoxelEditManager::GetBroadcastEditBounds`, G55).
- **The world's edge.** In the band of `WorldEdgePushBackDistance` before a bounded world's edge a current carries the
  pawn back (`ApplyWorldEdgePushBack`; `IsNearWorldEdge` drives the HUD hint).
- **The weather** (the weather plan's P4, 2026-11-07; behind `WITH_WORLD_WEATHER`, so the plugin stays optional).
  `UpdateVoxelTerrainContext` reads WorldWeatherPlugin's conditions at the pawn with the terrain context (every 0.1 s)
  and keeps the wind, the exposure and the ground's wetness. `CalcVelocity` adds the wind's drift, `ComputeWindDrift`
  (a pure static beside the edge's push-back: the wind x `WindPushFactor` (0.1) x the exposure, scaled by the pawn's
  own speed over its max speed, or full in the air), after the braking and the friction, and takes the previous
  tick's off before them, which would otherwise eat it: a standing pawn idles in any wind, a pawn walking into the
  wind is slowed by it and one walking with it helped, a fall past `WindAirborneDelay` (0.35 s: a jump or a real
  drop, not a floor lost for a frame on rough ground; counted once a move in `PerformMovement`) is carried; flying is
  exempt. The ground friction loses `Wetness x WetGripFactor` (0.4) of itself. Both run inside the predicted movement.
  **The wind's push is a function of the move alone** (G220, 2026-11-18): a machine's read of the wind is its own (the
  gust's two sines have periods of 7.3 and 2.9 clock seconds, a tenth of a real second at the default 60x clock, so two
  reads 0.1 s apart are unrelated, and the exposure is each machine's own trace), so the drift reads the move's air,
  `MoveWindAir` (the wind times the exposure, rounded to whole uu/s, `QuantizeWindAir`), not the read. A machine that
  moves the pawn itself (standalone, a listen server's own pawn, NPCs) takes it from its read every tick; a locally
  controlled client takes it in `ReplicateMoveToServer`, keeps it in the saved move (a replay pushes with it) and sends
  it in the move data (`FVCNetworkMoveData`: a bit in a calm, three int16 in a wind); the server simulates the move
  with the client's air, as sent inside the gust's envelope about its own mean wind and clamped outside it
  (`ClampClientWindAir`: from minus the slack to the mean x (1 + gustiness) plus the slack along the wind, the slack
  across it; the slack is `WindClientTolerance` (0.25) of the mean plus `WindClientSlackFloor` (50 uu/s), so a forged
  air gains a tenth of that). The saved move also keeps the drift and the airborne time at the move's start and end:
  a combined move reverts to the pending move's start as the engine reverts the velocity, and a correction resumes
  from the acknowledged move's end (`OnClientCorrectionReceived`). Tests `VoxelCharacter.Movement.WindPush` and
  `.WindAir`; the net walk (`poi_roads.py walk --net`, `--wind=90,600`). The same read keeps the air temperature and a wet level (P5, `AdvanceWetLevel`):
  the rain reaching the pawn (its rate times the exposure, snow at a third) soaks it over `WetSoakSeconds` (12), a swim
  at once, and nothing falling dries it over `WetDrySeconds` (90); the character's weather states read them
  (`VoxelCharacter.Movement.WetLevel`).
- **Debug flight.** `SetDebugFlight` (QA tooling, not replicated): `MOVE_Flying` in the gravity frame, a climb along
  local up (`SetFlightClimb`), the altitude held otherwise (`GetFlightLevel`); the game module's `vox.Fly`, `vox.FlyTo`
  and `vox.TPLatLon ... hold=1` drive it.

### The gravity frame

On a planet the pawn's up is minus the movement component's gravity direction. `FVCGravityFrame` (`VCGravityFrame.h`)
converts between world space and that frame: `ToGravityRelative` / `ToWorld`, `GetYawRotation`, `VectorToWorld`,
`GetUp`, `GetHorizontalSpeed`, and the Z-up helpers `Horizontal`, `HorizontalDirection`, `HorizontalDistance`,
`UpComponent`, `FacingRotation`, `HorizontalAtAngle`, `VectorToGravity`. Each returns the old Z-up expression without
custom gravity.

- `AVCPlayerController::UpdateRotation` keeps the control rotation in world space, turns it each frame by the change
  in gravity and clamps pitch / zeroes roll in the gravity frame. Every possession levels the view on the first planet
  frame (`bLevelViewInGravity`).
- Whatever reads the control rotation's yaw (ground input, the third-person offset, `FaceRotation`) goes through
  `GetYawRotation`; eye heights and camera offsets through `VectorToWorld`; characters and NPCs override
  `GetPawnViewLocation` (the eye height along local up).
- The NPC AI (steering, waypoints, the stuck probe, the auto-jump, wander and flee goals), placing
  (`GetPlacementTrace` / `GetPlacementTransform`) and the chop aim (`GetChopAimPointFor`) use the frame's helpers.
- Only frame-independent things are done in the frame (zero a pitch or roll, take a yaw-only heading). The frame's own
  twist spins near a planet's south pole, so a gravity-relative yaw is never kept across frames.

## Animation

`UVCAnimInstance` (`VCAnimInstance.h`) is the anim instance of every character: the player, the NPCs, any `ACharacter`
with a character movement component (`UVCMovementComponent` adds the surface type and the sprint). What is not movement
it reads through `IVCAnimatedCharacter` (`VCAnimatedCharacter.h`), which both character classes implement:
`GetAnimViewMode` (the local player's mode for its own pawn, third person otherwise and for NPCs), `GetAnimActionSet`,
`GetAnimCombatComponent` (dead and downed).

The character animation plan (2026-11-05 to 11-07, D43-D51; `CHARACTER_ANIMATION_PLAN.md`, frozen) built what this
section, "Appearance" and "NPCs", "Bodies" describe: one anim instance for every character, its values in the gravity
frame (P2); anim layers, action sets and their montages (P3); foot placement, the head's look-at, the off-hand grip and
the sprint's pace (P4); the player's motion matching on the Game Animation Sample's set (P5); bodies as data, MetaHumans
among them (P6); the NPCs' skeletal bodies within an animation budget (P7). The body skeleton is the UE5 Mannequin's, and
GASP's set plays on it unconverted through skeleton compatibility (D50; `Scripts/setup_character_animation.py` marks the
skeletons compatible). The animation content is built by scripts into content packs (D46), in this order:
`setup_character_layers.py`, `setup_character_ik.py`, `setup_character_locomotion.py`,
`setup_character_appearances.py`, `setup_creature_animation.py` (`Scripts/README.md`). Open: G145
(`Documentation/FINDINGS.md`); G147 (VanillaLoop's clips) and G148 (the correctives near the camera only) closed after it. The character refinement plan (2026-11-08, D70-D75; `CHARACTER_REFINEMENT_PLAN.md`, frozen) then took what the two
plans left rough once they met in play: the bow's two grips and per-body attach corrections ("The bow", "Appearance"),
the moving stance over the upper body ("Layers" below), the aim state with its camera and reticle ("The bow" › Aiming,
"Camera", "HUD and widgets"), GASP's gait table ("Movement"), all judged on the `CharacterTest` level ("Tests"). The
locomotion state machine plan (2026-11-10 to 11-11, D86-D92; `LOCOMOTION_STATE_MACHINE_PLAN.md`, frozen) then gave the
player a locomotion of our own over the Essential Animation packs ("The state machine" below), the default since its
L4: D44 is reversed, and motion matching stays selectable for comparison.

- **Two halves.** `NativeUpdateAnimation` gathers an `FVCAnimInput` on the game thread (the character's state in world
  space, and a line trace along gravity for the ground under a falling character, on the movement's channel, up to
  `MaxGroundTraceDistance`); `NativeThreadSafeUpdateAnimation` computes the values from it with `ComputeValues`, which
  touches only the instance and is what the tests call.
- **The frame.** Each update builds local up (minus the gravity direction), the facing (the actor's forward across up)
  and right; every value is measured against them, so it is the same on a plane and anywhere on a planet, and without
  custom gravity it is the Z-up expression (`Speed` is `Size2D` bit for bit). The state kept across updates is world
  vectors (the last facing, the body heading), re-projected each update: no gravity-relative yaw is kept.
- **Values** (`BlueprintReadOnly`; the names `ABP_VoxelCharacter` reads are unchanged): `Speed`, `Direction`,
  `bIsFalling`, `bJustLanded`, `bIsCrouching`, `bIsAccelerating`, `bIsSprinting`; `LocalVelocity`, `LocalAcceleration`,
  `RelativeAcceleration` (over the maximum acceleration or the braking deceleration, Lyra's lean input), `LeanAmount`,
  `YawRate`; `SlopePitch`, `SlopeRoll` (the floor under the feet, against the facing), `GroundDistance`, `TimeToLand`;
  `RootYawOffset`; `ViewMode`, `AimPitch`, `AimYaw` (a remote character's from its base aim rotation); `ActionSet`;
  `bIsDead`, `bIsDowned`; `SurfaceType`, `bIsSwimming`, `bIsUnderwater` (the capsule under at `UnderwaterImmersion`),
  `WaterDepth`.
- **Turn in place.** While the character stands on the ground, the body keeps its heading as the facing turns:
  `RootYawOffset` is the body's angle from the facing, clamped to `TurnInPlaceMaxOffset` (the body is dragged past it),
  and it returns to zero at `TurnInPlaceRecoverySpeed` once the character moves or leaves the ground (falling,
  swimming, held in `MOVE_None` while the terrain loads, when a restored save turns the pawn). A turn past
  `TurnInPlaceMaxOffset` in one update is a rotation set by code (a teleport) and seats the body on the facing at once.
  Carried along a walk, the body heading
  is a heading in each tangent plane, so round a closed loop it turns by the solid angle the loop encloses; the
  frame's twist at the south pole does not reach it.
- **Action sets.** `Equipment.AnimSet.*` (`VCGameplayTags.h`: Unarmed, Tool, SwordShield, TwoHand, Bow) name which
  layer and montages animate a character. An item names its set in its Equipment fragment's `ActionSetTag`
  (ItemInventoryPlugin); `AVCCharacterBase::PickActionSet` makes the main hand's set the item's own, `Tool` for an item
  that names none and `Unarmed` for an empty hand (the held item: a weapon drawn from a sheath counts, a sheathed one
  does not). A set's `SheathMontages` hold its `Unsheathe` and `Sheathe` per sheath ("Items, progression and saves" ›
  Carried weapons). The character refreshes `ActiveActionSet` on the equipment's
  `OnEquipmentChanged`, which fires on every machine (on clients from the replicated slots). An NPC's set is its
  `ActionSet` property (`Unarmed` unset).
- **Layers.** `ABP_VoxelCharacter` runs the layer `UpperBodyStance` of `ALI_VCCharacter` between its state machine and
  its slot, and implements it itself (the base pose through). An item's Equipment fragment links its stance layer on
  equip (`AnimLayerClass`, EquipmentPlugin's `LinkAnimClassLayers`): `ABP_VCLayer_SwordShield`, `_TwoHand`, `_Tool` and
  `_Bow`. **The moving stance** (the character refinement plan's C2, D72, 2026-11-08; before it each layer laid the
  set's one idle clip over `spine_01` at full weight in mesh space, so the torso, arms and head froze in the idle at every
  gait while anything was held): each layer plays its set's stance blend space `BS_VCStance_<Set>` (the pack's own idle,
  walk and jog for that weapon at 0, 200 and 500 uu/s, the jog carrying the sprint) at the body's speed, and lays it over
  the base pose with a layered blend ramped over three bones from `spine_01` (a third there, two thirds at `spine_02`,
  full from `spine_03`: the lower spine keeps most of the locomotion's bounce and twist, the clavicles, arms and head
  take the stance), in local space, weighted by the body's `StanceWeight` (`UVCAnimInstance`: 1 on the ground,
  `StanceSprintWeight` at a sprint so the sprint's arms show through, 0 in the air, the water, dead or downed, eased at
  `IKBlendSpeed`). Every layer's parent is `UVCAnimLayerInstance`, which copies the body's `Speed` and `StanceWeight`
  each update (and holds the speed at 0 under `vc.Anim.Stance 1`, the static stance as before). **The bow's carry**
  (D85, 2026-11-09, the user: "the running and walking is still using the standing idle"; G171): the pack's bow walk and
  jog hold the bow as its idle does, the hands 3 to 8 cm from where they idle against the chest at a walk and 12 to 28 at
  the jog (their whole swing), so laid over the upper body the bow walked and ran in its idle; and a crouch laid the
  standing idle over the crouched legs, the torso upright. A layer's `MovingStanceWeight` (`UVCAnimLayerInstance`, a class
  default the script sets; 1 unset) is its stance's share once the body moves: between `StanceFadeSpeeds` (10 and 150
  uu/s) the layer's `StanceWeight` goes from the body's to that share of it (`ComputeStanceFade`, pure). The bow's is 0:
  at a stand it holds the pack's idle, moving it gives the body to the locomotion, both arms swinging (GASP's walk, run,
  sprint and crouch walk) and the bow riding in the left hand; aiming and drawing lay over it as before. The swords',
  the two-handed set's and the tool's are 1, unchanged. A set's `stance_crouch` (the bow's: the pack's
  `UE5_A_Crouch_Loop`, the bow low at the side) plays instead of the stance blend space while the body crouches (a blend
  by the layer's `bIsCrouching`, 0.2 s each way), so a crouch at a stand bends the torso with the legs (`LAYER_VERSION`
  `stance-v5`). `vc.Anim.Stance 0|1|2|3` is the A/B: 3 is C2's moving stance at every gait (no fade). `setup_character_layers.py` builds the blend spaces and versions the layers (`LAYER_VERSION` in the
  Blueprint's description: a wiring change rewires every layer in place on the next run). Montages play in the slot
  above, over the stance. **The upper-body action slot** (G162, 2026-11-09): between the layer and that slot both main
  graphs (`ABP_VoxelCharacter` and the motion matching copy) have a second slot, `UpperBodyAction`, laid over the body
  as the stance is (a layered blend on the same three-bone ramp from `spine_01`, local space, full weight; the layer's
  pose reaches the slot and the blend's base through the cached pose `VCStanced`, since a pose pin feeds one input).
  With no montage in it the slot passes the pose through; a montage in it moves the spine, arms and head while the
  legs keep the locomotion. The sheaths' `Unsheathe` and `Sheathe` play there (before, in the default slot, a draw on
  the move stood the legs still for the clip's second). It is not the layer's `UpperBody`: a layer plays the body's
  montages in its own slots, so a second `UpperBody` after the bow's layer would lay the bare draw over the aimed one.
  On `CharacterTest` (both graphs, the bow, the sword and the pickaxe, under `slomo 0.1`): the speed holds at 200 uu/s
  walking and 500 running through every sheathe and draw and both feet keep their stride; at the hand-off the hand
  comes as near its sheath as in the clip itself, standing or running (24 uu at the hip's draw, 30 at its sheathe, 30
  to 32 at the back's, the clips' 24, 31 and 32 to 33), since the layered blend keeps the clip's arms on the spine.
  `ABP_VCLayer_Bow`
  (ranged combat plan B4) also aims: `UVCAnimLayerInstance` plays the body's montages in the layer's own
  slots (`bUseMainInstanceMontageEvaluationData`) and copies the body's `AimPitch`, `AimYaw` and `AimRaiseWeight` and its
  montage weight in the `UpperBody` slot each update; the bow idle follows the view through the stand aim offset inside
  the stance; an aim branch over the stance, in mesh space (G160), plays the raised bow, the `UpperBody` slot (the draw
  and the release, the upper body only, so the legs keep walking) and the drawn aim offset that points the bow where the
  view looks, weighted by `DrawnAimWeight` (the raise or the montage, the larger; `LAYER_VERSION` `stance-v4`).
- **Action montages.** `UVCActionMontageComponent` (on both character classes) plays an action from the
  `UVCActionAnimSet` of what the character holds: `ChooseAttack` steps through the set's combo by the press's rule and
  plays it at the weapon's speed ("GAS" › The sword's attack flow); `PlayActionLocal` plays on this machine (a dig or a
  chop already playing keeps playing); `PlayActionForEveryone` sends one unreliable multicast, which the owning player
  skips for an action it played at input (D49) and a dedicated server skips unless the montage has root motion (an
  attack's lunge: the server plays it, undrawn, so its movement takes the lunge as the owner's does, D106). While an
  attack plays the component ticks and breaks its recovery off when the character wants to move (D103). On the server it answers the combat component: a
  hit react from the side the hit came from (`DirectionOfHit`, about local up), a death montage for a body with no
  physics asset (one with a physics asset ragdolls), a get-up on revive.
- **What plays when.** The melee attack: the owner plays its swing at once, or keeps the press for the current attack's
  recovery (`StartMeleeSwing`, from `TryStartMeleeAttack` or a swing at the air; the combo's rule the server applies
  too); the server's ability sends it to the others and lands the sweep and the damage at the montage's hit
  time, the first `UVCAnimNotify_ActionHit` (`GetHitTime`; 40% of the length without one), and at once with no montage.
  Dig, place and chop: the owner at input, the others once the server accepted the edit or the chop. Use and placing an
  item: everyone, from the server, since the server may refuse. The bow's draw and release: as the melee attack (ranged
  combat plan B3); while drawn in third person the body turns toward the view (`SetFacesAim`: the controller's desired
  rotation instead of the movement's direction, upright in the gravity frame, the flip eased by the movement since C4:
  "Movement" above), set by the owner at its draw and release and by the server's ranged attack at its start and end.
- **Where the sets come from.** The player's are `UVCSettings::PlayerActionAnimSets` (Project Settings > Voxel
  Character, `Config/DefaultGame.ini`) unless its Blueprint lists its own; an NPC lists its own (none yet: its attacks
  land at once, as before).
- **IK and pace** (the plan's P4). After its slot, so over the montages too, `ABP_VoxelCharacter` runs in component
  space: foot placement and its leg IK (`FootIKAlpha`), a look-at on the head (`LookAtLocation`, `LookAtAlpha`) and a
  two-bone IK that puts the left hand on a two-handed item's grip (`HandIKEffector`, `HandIKAlpha`); the Walk/Run blend
  space plays at `LocomotionPlayRate`. The anim instance eases each weight at `IKBlendSpeed` a second, so nothing
  snaps, and a switch only changes a value, never the graph.
  - Feet: on while the character is on the ground, alive, not downed, not swimming or flying. The node is GASP's with
    the Graph speed mode (a foot plants when its ball stops in the pose; our clips carry no contact curves) and traces
    along the mesh's own down, so it plants on a planet as on a plane; the pelvis drops at most 50 uu, so one foot on a
    75 uu block step bends that leg instead of crouching the body.
  - Feet on a body without `ik_foot` bones (a MetaHuman's; the engine's node skips there, P6): `FVCAnimNode_FootBoneIK`
    after the leg IK, weighted by `FootBoneIKAlpha` (`FootIKAlpha` on such a body, 0 on one with the bones, so no body
    is placed twice). Each foot traces the ground under it along the mesh's own down (a small sphere sweep on the
    animation worker, as the engine's node traces), the pelvis drops to the lowest foot's ground (at most
    `MaxPelvisDrop`, 50), each leg reaches its ground by two-bone IK from the animated pose (the lengths from that pose,
    so the shin never stretches) and a foot near the ground tilts to its normal (at most 30 degrees); the heights ease at
    `InterpSpeed`. On a 28-degree slope in `VoxelDemo` Kellan's feet stand 11 and 33 uu over the ground without it and
    0.6 and 1.4 with it; on `Review_Cubic`'s 75 uu block step the upper leg bends and the lower foot reaches down 52 uu,
    25 short of the lower block (his legs are short for the 50 uu pelvis drop, where the low-poly body's reach; G145).
  - All three run at LOD 0 only (P7): an NPC a room away skips the traces and the solve.
  - Pace: past `LocomotionReferenceSpeed` (600, the blend space's top) the clips play at the speed over it (1.6 at a
    sprint), so the feet keep pace with the ground. Stride warping measured nothing here (the jog's feet are near the
    legs' reach, where it clamps) and orientation warping is not needed (eight directions).
  - Look-at: a player's head turns toward the point `LookAtDistance` along its view, an NPC's toward its AI controller's
    focus, at most 50 degrees (the node's clamp); it fades for a target more than `LookAtMaxAngle` from the facing
    (about local up), in first person, dead or downed. The node's look-up axis and interpolation stay off: with them on
    the head did not turn.
  - Hands: an action set with `bOffHandIK` puts the left wrist at `OffHandGrip`, a point in `hand_r`'s space, on the
    handle 20 cm from the main hand (the TwoHand set (0, 2, 20); the Tool set's turned with the pickaxes' tilted grip,
    G147); the elbow keeps its plane. A set with `bHasDrawnGrip` re-seats the main hand's item at `DrawnGrip` while its
    Draw plays (none since G161: the bow's one fit holds at rest and drawn, "The bow" above).
  - `vc.Anim.FootIK`, `vc.Anim.SprintPace`, `vc.Anim.LookAt` and `vc.Anim.HandIK` switch each off for an A/B;
    `vc.Anim.Debug 1` draws each character's look-at target and weights and turns on the engine's foot placement draw.
    `Scripts/setup_character_ik.py` builds the chain and the play rate; a crouched character has no pose yet (G140).
- **Motion matching** (the player under `vc.Anim.Locomotion 1`: its default until the locomotion state machine plan's
  L4, kept since for comparison; the plan's P5). The player's mesh plays `ABP_VCPlayerMotionMatching`, the Game
  Animation Sample's CMC AnimBP that `Scripts/setup_character_locomotion.py` copies with its choosers
  (`UVCSettings::PlayerLocomotionAnimClass`). `AVCCharacterBase::ApplyLocomotionAnimClass` gives it to the mesh at
  BeginPlay on every machine that draws the player; a dedicated server and the automation tests keep the Blueprint's
  `ABP_VoxelCharacter`, and `vc.Anim.Locomotion 0` gives that back at once, the held items' layers linked again. It
  plays GASP's databases unconverted through skeleton compatibility (D50): starts, stops, pivots, turns in place, jumps
  and landings, walking, running and sprinting, and crouching (the state machine's Crouch state has no pose, G140).
  - Its parent, `UVCMotionMatchingAnimInstance`, lives in the module `VoxelCharacterAnimation`, which carries PoseSearch
    so the runtime module does not (D45). It is a `UVCAnimInstance`, so the layers, the montages and the IK work as on
    `ABP_VoxelCharacter`. GASP's graph reads its character through one struct, `CharacterProperties`; the parent fills
    it from our pawn by its fields' names (the velocity, the input acceleration, the maximum acceleration and the
    braking in force (`GetMaxBrakingDeceleration`, as GASP passes it; it was the constant 4096 before C4), the aim, the
    gait (`UVCMovementComponent::GetGait` since C4: the crouch counts as the walk's pace, its stance says the rest; a
    stock movement component's by the sprint and the maximum speed), the stance, the rotation mode, the landing), and the
    copy's own fill through GASP's pawn interface is emptied. The trajectory's tuning is exposed for the handling pass
    (C4): `RotateTowardsMovementSpeed` and `MaxControllerYawRate` on the instance override the graph's two
    `FPoseSearchTrajectoryData` when set (negative, the default: the graph's), and `vc.Anim.TrajectoryRotateSpeed` /
    `vc.Anim.TrajectoryYawRate` override those live (`TunedTrajectoryData`).
  - The gravity frame. GASP's arithmetic takes world Z as up (`VSizeXY`, `CalculateDirection`, rotator deltas, two Euler
    yaw sums, the engine's trajectory prediction); the script swaps each such node for the parent's function of the same
    pins, which measures in the gravity frame and is the engine's own arithmetic where up is world Z. The trajectory is
    `UVCGravityTrajectoryPredictor`'s, which turns about local up (spike S1's); the engine's collision pass already
    follows the movement's gravity. `vc.Anim.GravityTrajectory 0` is the A/B with the engine's prediction, and
    `vc.Anim.Debug 1` draws the trajectory and writes what motion matching plays (`GetMotionMatchingSelection`).
  - The copy's AnimGraph gets what `ABP_VoxelCharacter` has: a swimmer plays `AS_Swim` in place of the locomotion, the
    held item's `UpperBodyStance` layer runs before GASP's slot, the `UpperBodyAction` slot between them (G162), and
    after GASP's foot placement and leg IK (which
    `FootIKAlpha` drives) come P4's look-at and off-hand IK. GASP's member `RelativeAcceleration` is
    `RootRelativeAcceleration` in the copy (`UVCAnimInstance` has one of that name).
  - Cost for one running player (the CSV profiler): 0.50 ms of animation on the game thread and 1.39 ms on the animation
    worker, against 0.22 and 0.33 ms for `ABP_VoxelCharacter`.
  - The pack's own AnimBP comes with it (G308, measured and kept). Ten of GASP's run clips (`M_Neutral_Run_Box_*_F_*`,
    `M_Neutral_Run_Pivot_B_F_*`) carry GASP's notify state `BP_NotifyState_EarlyTransition`, whose tick function holds
    an unused local variable of the class `SandboxCharacter_CMC_ABP_C`, so loading the graph loads GASP's
    `SandboxCharacter_CMC_ABP` (and, in an uncooked process, compiles it) with the load lines of the engine plugins it
    imports and the project does not enable (`/Script/Mover`, `/Script/MovieSceneAnimMixer`). The graph reaches those
    clips four ways: through the copied state machine chooser `CHT_VCCharacterAnimations`, GASP's two pivot databases
    behind the copied pose search choosers, and GASP's transitions database `PSD_SM_CMC_Transitions`, which 313 of GASP's
    clips name in their pose search branch-in notify states (the engine's AnimNotifyState_PoseSearchBranchIn); copies
    cannot cut that last way short of copying those clips (424 MB) and every database that plays them, so the script
    copies none of it. The notify state does nothing on this
    graph's path: its cast to GASP's `BPI_SandboxCharacter_ABP` succeeds (the copy implements it) and it sets
    `NotifyTransition_ToLoop` and `NotifyTransition_Re-Transition`, which only the transitions of GASP's experimental
    state machine (the AnimGraph's `State Controller`) read, and that branch plays only when the graph's
    LocomotionSetup variable selects it (from `DDCvar.LocomotionSetupCMC`, 0 in `DefaultEngine.ini`, or the mesh tags
    `Force SM Setup` and `Force MM Setup`); at 0 the AnimGraph plays motion matching. `Scripts/qa/game_anim.py` counts the
    lines and lists the pack's Blueprint classes a `-game` process holds (`--no-pack-abp` fails on them).
- **The state machine** (the player's locomotion, `vc.Anim.Locomotion 2`, the default since 2026-11-11, D86 reversing D44;
  `LOCOMOTION_STATE_MACHINE_PLAN.md`, D86-D92, L0-L4 2026-11-10 to 11-11, frozen). `ABP_VCPlayerLocomotion`
  (`Scripts/setup_character_state_machine.py`, `UVCSettings::PlayerStateMachineAnimClass`) plays the held action set's
  full-body clips from the Essential Animation packs: each `UVCActionAnimSet` names a `UVCLocomotionClipSet`
  (`LocomotionClips`: the idle, the walk, jog and run loops by direction with their authored speeds, the fast run, the
  starts and stops by direction, the run's stop, the turns in place, the jump, fall and landings, and the set's gait
  caps, D91, which the movement scales to: "Movement"), Bow on hold `B` (D92), SwordShield on `SSH`, TwoHand and
  Tool on `2H`, Unarmed on the template Mannequin's loops. Its parent `UVCLocomotionAnimInstance` (a `UVCAnimInstance`,
  so the layers, the montages and the IK read the same values) takes each family from the held set, else from
  Unarmed's (D88, `ResolveClips`), gives the graph the idle and the Cycle (each set's loops in a 2D blend space by
  local direction and speed) in two slots that a set change flips with an inertialized blend (`ApplySetChange`),
  steps the state (`StepState`, below) and gives the cycle its pace, and gives the held stance a weight of 0 while the set plays its own locomotion
  (`ComputeStanceTarget`), so the clip's own arms show (D87); the bow's aim branch in its layer lays over them as
  before. While the character aims (raised or drawn) the Cycle plays the held set's aim cycle (`AimWalk`, `AimIdle`,
  `AimCycle`: the bow's hold `C`, side-on with the drawn shoulders, its walk under `B`'s jog; `UsesAimCycle`), so
  the hips do not twist away from the aim as the carry's strafes turn them. A set with an `AimSpeed` (the bow's 150, G173)
  plays its aim walk alone while aiming, whole at that speed (1.6 for hold `C`; `ComputeCyclePace`), and every gait's
  start and stop is the aim walk's (`ChooseStart`, `ChooseStop`; the aimed crouch's slow walk at it, `CrouchCap`): the
  movement holds the speed there. Without it the aim cycle blended `C`'s walk (92 uu/s) with `B`'s jog (302) at the
  run's strafe (266), and toward the character's back the two step differently, so a strafe left crossed the legs (the
  feet 2-6 cm apart across the travel, 25-33 with the ceiling).
  The states (L2, 2026-11-10; L3 2026-11-11): Idle, TurnInPlace, Start, Cycle, Sprint, CrouchChange, Stop, Jump, Fall,
  Land (the moving landing when it touches down on the move), Swim. The anim instance steps the state itself (`StepState`, one step an
  update along `GetStateTransitions`' list) and the graph's state machine follows it, each transition reading its
  target's bool (`bInIdle` ...), so the choices are C++ and tested. Each starts its clip as it begins and plays it by
  time (the packs have no distance curves; the graph evaluates `StartClip` at `StartTime` and so on): the start for the
  gait and the input's direction from the body (forward in orient mode, where the capsule turns to the input; by
  direction in strafe), handing over to the cycle at 90 % of the cap or its clip's end; the stop for the gait and the
  direction, entered where its root's travel left is the capsule's braking distance (`FindStopEntryTime`), so its feet
  land where the capsule stops; a turn when the body stands 60 degrees or more off the facing (the 90, or the 180 from
  135). `UVCLocomotionClipSet::ChooseStart`, `ChooseStop`, `ChooseTurn` hold §3.3's rules: the sword sets' walk starts
  and stops are their jog's at the walk's rate, the run's stop is forward only, a set without a family inertializes
  between the states, and a set without turns (Unarmed) eases the body round (the procedural turn). Each gait's loops
  play whole at its cap at the cap over their authored speed (`ComputeCyclePace`: the Cycle's blend speed and play rate,
  D91); the sprint plays the set's `Sprint` (Run_01 to Run_02 along speed, `ComputeSprintPace`) past the run's cap,
  forward of the body. The body keeps its heading off the facing (`RootYawOffset`, up to a half turn under this graph):
  standing, a turn in place unwinds it with its clip's root yaw scaled to the offset; moving, it eases out after the
  capsule's instant ground yaw (the gait table's), so a pivot swings the body round rather than snapping it; while the
  body faces the view (aiming) the legs stay within `BodyMaxOffset` (90 degrees) of the torso, dragged round past it,
  and a turn ends if the view swings back past the body; and the
  cycles step by the velocity's angle from the body (`CycleDirection`). The aim layer aims from the facing, as in the
  other graphs (`AimYaw`): its raised bow is laid in mesh space, so it starts from the capsule, and measured from the
  body it overshot the view by the legs' lag until the feet caught up (fixed in L4's pass). After
  the state machine the graph zeroes the root bone's translation and rotation (the packs carry their root motion in the
  root with the root-motion flag off, which would walk the mesh off the capsule; a turn's yaw comes back through the
  offset; the Swim state plays `AS_VCSwim`, the water pack's `AS_Swim` with its root's constant 90-degree roll folded
  into the root's children, since the zeroing stood the pack's clip upright on every body, G183), then an Inertialization node, the root turned by `RootYawOffset`, and `ABP_VoxelCharacter`'s own chain, pasted (the layer, `UpperBodyAction`, the default
  slot, foot placement, the foot-bone IK, look-at, off-hand IK), with one change: while the character moves the
  default slot's montages (attacks, digs, hit reacts) lay over the upper body on the stance's ramp
  (`ActionLegsWeight`), so a swing on the move keeps the legs running; standing they play over the whole body. An
  attack on the move breaks off to this graph once its follow-through ends (D103, "GAS" › The sword's attack flow).
  **The crouch** (L3, 2026-11-11). A clip set's crouch (`CrouchIdle`, `CrouchBegin`, `CrouchEnd`, the slow crouch walk
  and the crouch walk by direction with their starts and stops, `AimCrouchWalk` and its starts, stops and idle for the
  aim, `CrouchCycle` and `AimCrouchCycle`) is the bow's hold `B` (114 and 302 uu/s authored, the aim's hold `C` slow
  crouch walk); a set without one names the set it borrows (`BorrowedCrouch`: SwordShield, TwoHand and Unarmed borrow
  the bow's). Crouched (`bCrouchPose`), Idle plays the crouch set's crouch idle, Cycle its crouch cycle or, aiming, its
  aim crouch cycle (`CycleChoice` 0-3: the slots' cycle, the aim cycle, the crouch cycle, the aim crouch cycle, each
  inertialized), the starts and stops are its (`ChooseCrouchStart`, `ChooseCrouchStop`: the family that plays at the
  cap), and a change at a stand plays its begin or end in `CrouchChange` (a change back mid-way plays the other from the
  matching point). The pace (`ComputeCrouchPace`) has the slow crouch walk whole at `CrouchSlowSpeed` (150, 1.31) and
  the crouch walk at `CrouchSpeed` (250, 0.83), the movement's crouch cap. Crouched the body turns procedurally (the
  packs' turns stand). On a borrowed crouch the graph lays the set's own idle (`BorrowedUpperClip`) over the upper body
  on the stance's ramp at `BorrowedCrouchWeight` (§3.3), so the bow's legs crouch under the sword's or the empty
  hands' arms; `vc.Anim.SM.BorrowCrouch 0` plays the walk's loops instead. **The tunables** (L3): the anim instance's
  `TransitionBlendSeconds`, `TurnInPlaceAngle`, `TurnPlayRate`, `BodyMaxOffset`, `StartExitSpeedFraction`,
  `SprintEnterMargin`, `SprintMaxAngle`, `ReversalAngle` and the body's recovery each have a `vc.Anim.SM.*` override
  (`Documentation/EDITOR_CONSOLE_GUIDE.md` §4). `ReversalAngle` (a stop the way the body went, the body held, then a
  start the new way, on an input that far against the velocity) is off by default (the plan's L3 results). **The
  cost** (L3's lane, the CSV profiler): about `ABP_VoxelCharacter`'s, half of motion matching's game thread and a
  third of its worker on the low-poly body. **What is left** (the plan's §5): the packs the project does not own
  (Unarmed's own starts, stops, turns and crouch; a staff), the bow's holds `A` and `C` as states, pivot clips (the 180
  reversals slide most), distance matching, and hold `B`'s raised bow about 17 degrees right of the view with the head
  short of it (the base pose). The NPCs, the dedicated server and the tests play `ABP_VoxelCharacter`, and stay
  on it until an NPC carries a set the packs animate (D93, decided 2026-12-04 with (a); `Documentation/FINDINGS.md`).
- **The content.** `Scripts/setup_character_layers.py` builds the interface, the layers, the montages (from the
  template mannequin's, Sword & Shield's, Bow and Arrow's, GASP's and VanillaLoop's sequences, a hit notify at the
  strike; the bow's draw a raise, a pull and a held loop in sections, `UVCAnimAuthoringLibrary::AppendMontageSegment`;
  part of a clip, `TrimMontage`) and the five sets under `/Game/CharacterAnimation` (a content pack), puts the layer
  into `ABP_VoxelCharacter` and tags the swords, the pickaxes and the bow. A montage whose clip the tables change is
  reset to it in place (`ResetMontage`: its path and what refers to it kept; deleting it and making it again stopped on
  the editor's "Overwrite Existing Object" dialog, G150). The pickaxe digs with VanillaLoop's mining loop (`FreeSampleAnimationSet`, a content pack: one swing in
  2 s, the dig landing at the strike, 0.28 of the clip); the pickaxes sit in the hand as the pack's own does (its
  socket on `hand_r`: the handle tilted 13.6 degrees, the Equipment fragment's `AttachOffset`), so the strike lands
  at knee height before the player. Placing by hand or with the bow reaches out with the pack's right-hand pickup (its
  first second: the rest stows the item behind the back) (G147). Still
  stand-ins (D51), for want of a clip in the packs: the pickaxe holds the two-handed idle, and using by hand drinks the
  bow pack's potion.
- **The graph nodes' module** (G284, 2026-11-26). An animation Blueprint is compiled by every process that loads it
  uncooked, the editor and also a `-game` or `-server` process of `UnrealEditor.exe` (the QA tools' processes:
  `gc_trace.py --game`, `server_process.py`, `first_use_trace.py`), so the graph nodes of its graphs must load there.
  `UVCAnimGraphNode_FootBoneIK` lives in `VoxelCharacterAnimGraph`, a module of type `UncookedOnly` (as the engine's
  animation plugins have theirs), depending on `AnimGraph`, `BlueprintGraph`, `AnimGraphRuntime` and the runtime
  module and on no editor-only module; the authoring libraries stay in the `Editor` module `VoxelCharacterEditor`. A
  cooked game is unchanged: it loads the compiled class, no graph, and no target that needs cooked data builds an
  `UncookedOnly` module. The node was in `VoxelCharacterEditor` before, which only the editor loads: a `-game` process
  compiled `ABP_VCPlayerLocomotion` with 110 anim nodes instead of 119 and `ABP_VoxelCharacter` with 47 instead of 56,
  without the Foot Bone IK and the nodes before it, and the bodies stood in their reference pose (`vc.Anim.Probe`: 0.00 uu
  from it at 500 uu/s, the state machine in no state); now each compiles as in the editor and the player, the humanoid
  NPC, the MetaHuman's face and a `-game` client joined to a server process animate (`Scripts/qa/game_anim.py`). The
  assets were saved with the old path, so they loaded through the plugin's `[CoreRedirects]` (`ClassRedirects`), and
  their import of the old package logged one `VerifyImport` warning per process (a class redirect does not clear a
  package import); both were re-saved on 2026-11-26 (D197), the third, `ABP_VCPlayerMotionMatching` (played by
  `vc.Anim.Locomotion 1` only), on 2026-11-27 (D200, G306), each now importing `VoxelCharacterAnimGraph` alone, and
  `game_anim.py` fails on that warning (`--locomotion=1` plays the third). No asset in this project's content holds the
  old path any more (every project and pack asset searched); the redirect stays a while for the copies built before the
  re-saves in other checkouts and branches, and can go once those are rebuilt or re-saved (a `-game` run of
  `game_anim.py` with and without `--locomotion=1` then shows whether any asset still loads through it). The face's
  `Face_AnimBP` misses the engine's `/Script/MovieSceneAnimMixerEditor` in the same processes (its Sequencer mixer
  extension); measured, it costs the face nothing (the face moves as in PIE).

## Appearance

A character's body is data (the plan's P6): `UVCCharacterAppearance` (`Animation/VCCharacterAppearance.h`, a primary
data asset) names the mesh the character animates (`BodyMesh`), an actor whose skeletal meshes dress it
(`PartsActorClass`, a MetaHuman's Blueprint) and its component that lends the body (`PartsBodyComponent`), the parts
that animate themselves (`PartsWithOwnAnimation`), an anim class (`AnimClass`, else
`UVCSettings::PlayerLocomotionAnimClass`), whether the body has the Mannequin's `ik_foot` bones (`bHasIKFootBones`)
and where its post-process AnimBP runs (`bBodyPostProcess`, `BodyPostProcessMaxLOD`). Nothing links to the MetaHuman
modules: a MetaHuman arrives as content.

- **Dressing.** `UVCAppearanceComponent` ("Appearance", on both character classes) applies one. The character's `Mesh`
  stays the animated mesh and takes the body's mesh and materials. The parts actor is spawned (transient, without
  collision, owned by the character), its body component hidden and its other skeletal meshes attached to the `Mesh`:
  they follow it by leader pose, except the parts in `PartsWithOwnAnimation`, which run their own AnimBP on the new
  parent (Kellan's face copies the head and runs RigLogic, his grooms on it; his hoodie's post-process AnimBP copies the
  body's pose and simulates the drawstrings). A null appearance gives the class's own body and materials back. In first
  person the parts are hidden with the mesh.
- **Which body.** The project's choice, never the plugin's (D43): `UVCSettings::DefaultPlayerAppearance` and
  `PlayerAppearanceByMeshing` (one per world meshing mode), a game mode's `PlayerAppearance` for its map, and the
  player's own choice. `UVCAppearanceComponent::PickAppearance` takes the player's choice, then the game mode's, then
  the world meshing mode's, then the default; none at all is the Blueprint's own body. This project: Kellan in smooth
  worlds (Marching Cubes and Dual Contouring), the low-poly body in cubic ones (`Config/DefaultGame.ini`). An NPC names
  its own (`AVCNPCCharacterBase::Appearance`).
- **The player's.** The server resolves it (`AVCPlayerState::ResolveAppearance`: when the pawn is possessed, at
  BeginPlay for a pawn possessed before play began, since the world's meshing mode is known only then, and when the
  save loads) and replicates it from the player state (`Appearance`, `OnAppearanceChanged`); every machine dresses the
  pawn, swaps the anim class and links the held items' layers again. `SetChosenAppearance` (server) sets the player's
  choice, saved in `FVCPlayerSaveState::ChosenAppearance`; a save without one takes the rule.
- **A dedicated server** spawns no parts and draws nothing: the body is the appearance's `BodyMesh`, else the mesh of
  the parts class's own body component, so the server animates the skeleton its clients do (the same mesh, its physics
  asset, so a corpse's replicated pose fits the clients' copies).
- **What a dedicated server loads of a player, and when** (G321, 2026-12-01). A join spawns the pawn, whose BeginPlay
  loads the player's action sets (`UVCSettings::PlayerActionAnimSets`: the montages the server times and plays for
  their root motion), and dresses it. Every one of those loads was synchronous, inside the frame that answered the
  join, while every player already on the server stood frozen: on `VoxelDemo`'s server process (`UnrealEditor.exe
  -server`, uncooked) the first join's frame was 7,856 to 8,090 ms (9,973 in the machine's first session, cold),
  3.9 s of it the five action sets (Unarmed 2.2 s) and 4.2 s `BP_Kellan`, Kellan's parts class, loaded to read its `Body` component's mesh: the face, its control
  rigs and RigLogic, the grooms, the hoodie, none of which a server draws or reads. The collector freed the class
  again, so a later join loaded it again (2,667 ms with the same appearance). Now `UVCServerJoinLoads`, a world
  subsystem, loads them ahead on a dedicated server's world as it begins play, in the background: the action sets and
  the appearances a player is given there without a choice of their own (the game mode's, the settings' for the world's
  meshing mode, so a block world loads no MetaHuman, and their default), and for one with no `BodyMesh` its parts class,
  whose `Body` component's mesh it keeps (the class is let go and collected). The world's loading priority is raised
  until it ends (`bHighPriorityLoadingLocal`: 20 ms of async loading a frame instead of 5). A join then loads nothing:
  the action sets are in memory, and `UVCAppearanceComponent::ApplyAppearance` takes the body read ahead
  (`FindServerBody`) and asks for no parts class. What the server computes is the same: the body is the same mesh;
  the sword's and the bow's traces start at the eyes (`GetActorEyesViewPoint`), not at a socket; montages, their
  notifies' times, root motion and the hit reactions come from the action sets, loaded as before; nothing on a server
  ever read the parts (they were never spawned there). A listen server, a client, a standalone game and PIE's clients
  dress as before and load ahead on their own (the next paragraph; PIE's dedicated server world is a dedicated server's
  by its net mode and loads ahead as a server);
  a join in the server's first 23 s, before the loads ahead end, waits for them inside its frame as before.
  `vc.Server.LoadAhead 0` gives the old path. **Results** (`server_process.py`, the two sides alternated in one
  arrangement, four sessions a side, each with a late joiner, and two a side with a low-poly first player): the first
  join's frame 7,761 to 8,708 ms on the old path (984 packages loaded in it) against 120 to 140 ms (none); a late join
  in the same appearance 110 to 2,602 ms (110 when the collector had not yet freed the parts class) against 128 to 182;
  a low-poly first player, then a late Kellan, 3,876 to 4,089 and 5,546 to 6,166 ms against under 100 to 108 and 125
  to 135. What is left in a join's frame (a trace) is about 80 to 95 ms of work with nothing loaded: the body mesh set
  and its animation initialized, the pawn's spawn, and at the first join the GAS cue library's scan; the rest of the
  frame is the server's 30 Hz pacing. The client's wait from its map to its pawn: 12.8 to 14.7 s against 5.2 to 5.3 s,
  the rest the client's own first loads (it draws: G330). The cost moved to the start: the loads ahead end 22.6 to
  23.8 s after the server's first log line (its ready mark 15.8 to 16.9 s, as before); while they run its longest
  frame is 785 to 1,036 ms against 172 to 254 (the body mesh's own post-process AnimBP, `m_med_nrw_animbp`, made in
  one piece; nobody is on the server then); and it holds about 900 MB more before its first player (3,003 to 3,040 MB
  private against 2,106 to 2,125), which the old path loads at that join: 10 s after it both hold 3.2 GB. Tests
  `VoxelCharacter.ServerJoinLoads.*`.
- **What a machine that draws loads of a player, and when** (G330, 2026-12-02). A client, a listen host and a standalone
  game dress every character they draw in its parts too, so they must load them: the player's action sets at a pawn's
  BeginPlay, and at its dressing the appearance's body, its parts class (a MetaHuman's face, its rigs, grooms and outfit,
  `BP_Kellan`) and its anim class. On the old path each loaded synchronously in the frame that first needed it: on
  `VoxelDemo` (`UnrealEditor.exe -game`, uncooked) a client's first sight of a Kellan, when its own player wears another
  body, was a frame of 4,335 to 5,215 ms (309 packages loaded in it). Now `UVCServerJoinLoads` loads them ahead where a
  world draws too: the action sets, the appearances a player is given there (as on a server; on a client from the map's
  default game mode) with their bodies, their parts classes, kept whole, and their anim classes, and the locomotion
  AnimBP `vc.Anim.Locomotion` names, held until the world ends, the world's loading priority raised until they end. A
  client starts them the tick after its first character is dressed (`NotifyDressed`, from `ApplyAppearance`), not as
  its world begins play: its own pawn arrives 0.3 s after that, in a frame that loads the same synchronously, and loads
  already in flight were then finished inside that frame and lengthened it (9,233 to 9,988 ms against 9,003 to 9,378 in
  a first measurement that started them at begin play). A standalone game and a listen host start them as the world
  begins play, inside the map's load, 4.6 s before the player's pawn is dressed there. `vc.Spawn.LoadAhead 0` gives the
  old path. **Results** (`server_process.py` and `spawn_frames.py`, the two sides alternated in one arrangement, fresh
  worlds, the cvar on every command line): a late Kellan's first sight on a low-poly client 196 to 304 ms with no
  package loaded (eight sessions a side; the old path's 4,335 to 5,215 ms, 309 packages); what is left in it is the
  face's and the body's anim instances made (a trace: `ABP_Kellan_Face_PostProcess` twice, 150 ms). The cost moved to
  the start: on that client the loads ahead take 5.0 to 5.7 s from the tick after its own pawn, and while they run one
  frame of 923 to 1,014 ms (no package finished in it; the old path's longest there 278 to 350 ms): the async loader
  making Kellan's body post-process AnimBP (`m_med_nrw_animbp`, 684 ms in the trace) and his face's (301 ms) each in
  one piece, as on a server (G321); the old path paid it inside the first sight. When the client's own player wears
  Kellan its pawn's frame has loaded nearly all of it: the loads ahead take 0.8 to 1.4 s and the longest other frame is
  320 to 342 ms against 301 to 346 (one session of four had an 891 ms frame of the terrain's components as they end).
  What the loads ahead cannot reach is a process's own first spawn (G330, D207): a joining client's own pawn's frame is
  9,304 to 9,724 ms (1,150 packages) against 9,003 to 9,804 on the old path, its wait from the map to its pawn 5.1 to
  5.4 s against 5.0 to 5.5; a standalone game's and a listen host's map load 8.6 to 9.1 s and 8.6 to 9.2 s either way,
  the pawn dressed inside it. A client's private bytes 10 s after its pawn: 7.1 to 8.0 GB on both sides; the memory is
  what the first Kellan in sight loads anyway, held from the start. The server's joins as before (111 to 180 ms, nothing
  loaded). Tests `VoxelCharacter.ServerJoinLoads.GatherSpawnAssets`, `.DrawnSpawnLoadsNothing`, `.DrawnOffIsDev`,
  `.ClientLoadsAfterDressing`.
- **Outfit physics** falls along the movement's gravity: each tick while there are any, the component points the
  gravity of every rigid-body node in the worn meshes' anim and post-process instances, and of their cloth, along the
  movement's. The engine's take world Z, so at a planet's equator the hoodie's drawstrings stood out sideways; now they
  hang toward the planet's centre.
- **Sockets.** None: equipment attaches to the `hand_r`, `hand_l`, `head` and `spine_03` bones, which the MetaHuman
  skeleton has and orients as the Mannequin does. **Per-body corrections** (the character refinement plan's C1, D71,
  2026-11-08): an item is fitted once to the Mannequin's hand (its Equipment fragment's `AttachOffset`, in the pose it
  is held in: the bow in the draw) and a body whose hand differs corrects every item on a bone in `AttachCorrections`
  (by bone, in the bone's space, after the fit; `GetAttachCorrection`). `AVCCharacterBase::UpdateEquipmentAttachments`
  composes fit, correction and a QA nudge (`ComposeAttachTransform`: fit, then correction, then nudge) whenever a visual
  attaches, the view changes or the appearance is applied (`ApplyPlayerAppearance` re-attaches, so a body swap corrects
  at once). `vc.Equip.Nudge` moves a held item live and `vc.Equip.PrintFit` prints the item's line and the body's entry
  (`Core/VCEquipFitConsole.cpp`, dev builds). Tests `VoxelCharacter.Appearance.AttachCorrection`.
- **Cost** (one player, in-editor PIE). Standing, the CSV profiler: Kellan adds 3.0 to 3.7 ms of game thread a frame
  (11.5 against 8.5 ms at `PlanetTest`'s equator, 17.4 against 13.7 in `VoxelDemo`) and 0.2 to 0.7 ms of GPU. Most of
  it is animation-worker time the game thread waits for at the frame's end: the body's post-process AnimBP (the
  MetaHuman's corrective pose drivers, 2.3 ms), the face's RigLogic (0.9 ms), the hoodie's simulation (0.6 ms).
  `voxel.Bench.Run`'s `VoxelDemo` chord, three runs each, gives the frame's median 1 to 3 ms above the low-poly
  body's.
- **The correctives near the camera only** (G148). The body's post-process AnimBP is the one large item, so the
  appearance says where it runs: `bBodyPostProcess` false never, `BodyPostProcessMaxLOD` up to that LOD (the
  component's `PostProcessAnimBPLODThreshold`, -1 every LOD), and never while the body is hidden from its own player's
  view (first person: `UVCAppearanceComponent::SetBodyHiddenFromView`, from the character's mesh visibility). A null
  appearance gives the class's own settings back. Kellan's run at LOD 0: the local player in third person keeps them
  (the body is at LOD 0 at the camera's distance); in first person the animation worker's total falls from 5.2 to 3.2
  ms a frame; a body past LOD 0 (another player farther off) saves 0.85 ms (with the LOD forced to 1: 2.6 to 3.1 ms
  with them, 1.8 to 2.2 without). The CSV profiler, one player standing in `VoxelDemo`, with two other editors open:
  the game thread's numbers were noise, the worker's held across repeated runs.
- **The parts' LOD** (G278, 2026-11-24). A MetaHuman's Blueprint carries a LOD sync (`ULODSyncComponent`) that forces
  every part to one LOD, the one its face wants while the face is drawn (Kellan's: four LODs, `Body` and `Face`
  driving, the face winning); the character's own animated mesh is not in it and takes its own LOD by its size on
  screen. A part's LOD change rebuilds its required bones, and every node of its graphs caches its bones again on the
  next evaluation: the face's RigLogic 4.9 ms, the body post-process's pose drivers and its control rig's construction
  event. Kellan's face steps from LOD 0 to 1 between 2.5 and 3 m from the camera, with the third-person camera at 3 m
  and the aim camera at 1.5 m on either side, so every draw of the bow and every camera pull-in against the terrain
  flipped it, and the sync flipped the trousers and the shoes with it. Those two follow the body by leader pose, and
  the engine counts a follower's LOD change as its leader's: the body's AnimBP and its post-process rebuilt too, 12 ms
  more on the worker, and the game thread waited for both in that frame (six draws, twelve flips, in each of two runs: 30 to 42 ms
  against 15 to 21 around them). The appearance now takes the LOD out of the face's hands (`vc.Appearance.PartsOnBodyLOD`,
  2 by default): the leader-pose parts leave the parts actor's sync (`UVCAppearanceComponent::SetPartsOnBodyLOD`) and
  take the body's LOD, and the sync, with the face, the hoodie and the grooms still in it, is forced each tick to the
  body's own LOD (`PickBodySyncLOD`), so the sync's own LOD mapping keeps the grooms on the face's LOD and every part
  changes LOD only when the body does (6, 13 and 30 m). A draw of the bow changes no LOD and rebuilds nothing
  (six draws a mode, the modes alternated in one editor: the slowest frame at a draw's start or
  end 20 to 31 ms, median 22, 2.8 ms over its neighbours, against 21 to 29, median 24.5, +5.7 with the face still
  flipping, mode 1). The parts are one LOD finer from 3 to 30 m than the face-driven sync gave them, and the hair draws as
  strands out to 6 m instead of cards from 3 m: 1.15 ms of GPU a frame for the local player at the 3 m camera, more
  for each other MetaHuman within 6 m, and 0.1 ms of worker for the face's rig at LOD 0 (D195, the user's choice).
  At a body step the body rebuilds in one frame and the face and hoodie in the next (the sync is forced after the
  body has taken its LOD). Mode 1 takes out only the trousers and shoes (a face flip then costs about 5 ms, its
  RigLogic caching its bones again), mode 0 gives the sync back as the MetaHuman ships; `vc.Appearance.TraceLOD 1`
  logs every change of a worn mesh's LOD, drawn state, update rate and required bones, and of the sync's forced LOD,
  with a named scope in an Insights trace (`play_trace.py --scopes=G278*`); `vc.Appearance.PartsForcedLOD` (dev)
  forces every sync to one LOD to compare a part's cost and look at one distance.
- `vc.Appearance [name|path|rule]` sets every player's choice on the server (an appearance the settings name, by its
  name, or a path; `rule` clears it; no argument lists them). `Scripts/setup_character_appearances.py` builds
  `DA_VCAppearance_LowPoly` and `DA_VCAppearance_Kellan` (`/Game/CharacterAnimation/Appearances`).

## Camera

`UVCCameraManager` keeps a stack of `UVCCameraModeBase` instances and blends the top two over `ModeTransitionBlendTime`.
First person sits at the head socket with a wider field of view; third person is an over-shoulder offset whose pivot
follows at `LagSpeed`, never farther than `MaxLagDistance` behind the character (0 = no cap; the character refinement
plan's C4: at a steady speed the pivot settles speed / `LagSpeed` behind and swings past on a direction change, which
read as the body sliding) and snaps across a teleport (`ComputeLaggedPivot`, G41), with a trace against voxel terrain when
`bUseVoxelCameraCollision` is set (`ResolveVoxelCameraCollision`). **The aim camera** (C3): `UVCAimCameraMode`, a
third-person mode closer in (arm 150, offset (0, 60, 55), 70 degrees) with no lag, so its place is a function of the pawn
and the control rotation alone (`ComputeCameraLocation`, pure), which is what lets the server compute the shot's ray
from the same origin (D74). The character pushes it while aiming (`AimModeClass`) and `PopCameraMode` brings the mode
under it back as a fresh instance on top (the stack had a push and no pop); the blend is the stack's as for a view
change. For a walker that
`IsSteppingBlocks()` the view eases through each block step (`bEaseBlockSteps`, `BlockStepEaseSpeed`, pure
`ComputeStepEaseOffset`). `UVCUnderwaterPostProcess` follows the camera, not the feet, so a third-person view above the
surface stays clear while the pawn swims. It is the local player's view and nothing else's (G133, 2026-11-06): its
post-process volume is unbound, so it tints every view in its world, and the character creates the component only on
the pawn a local player controller views through (`UpdateUnderwaterPostProcess`, at `BeginPlay` and again on every
controller change through `NotifyControllerChanged`: possession, unpossession, the owning client's `OnRep_Controller`)
and destroys it, volume included, when that controller goes. A pawn with no local player controller (another player's
character on a client, an NPC, every pawn on a dedicated server) has no view to tint and gets none; it used to get one
that read the pawn's own terrain context, so a swimming remote player or NPC blended the local view blue, several of
them stacking. Test `VoxelCharacter.Underwater.LocalPlayerOnly`; the dedicated-server PIE check (one client swims, the
other's view stays clear) is in the G133 row of `Documentation/FINDINGS.md`. What the view shows is in Water, below.

`AVCCharacterBase::SetViewMode` pushes the camera mode, switches rotation (first person: yaw follows the controller;
third person: orient to movement), hides the body for the local first-person view after the blend, attaches the
equipment visuals to the arms or the body (`FVCEquipmentSocketMapping`; an item that names its own bone, the bow on
`hand_l`, keeps it in both views), updates the interaction range and broadcasts
`OnViewModeChanged`; the anim instance reads `CurrentViewMode`. The view mode is the local player's and is not
replicated (G87, 2026-11-02): `SetViewMode` runs on the machine that calls it (the owning client's toggle), and every
other machine draws the pawn in third person, its equipment on the body sockets. The rotation rule alone reaches the
server (G256, 2026-11-20): `SetViewMode` sends it (`Server_SetFacesView`, reliable, after the owner's pending moves), and
the server applies the same flags to the owner's pawn (`ApplyViewFacing`: `bUseControllerRotationYaw`, not
`bOrientRotationToMovement`; the face-aim flip leaves the first-person rule alone on both, `bFacesView`), so the body
turns with the view there as on the owner and whatever reads the facing agrees: the gait table's rotation mode (the
strafe's speed) and an attack's lunge (D106). Before, a first-person strafe was corrected 10-18 times in 0.6 s and a
lunge after turning the view 90 degrees 25 times; on `CharacterTest` with `vox.PIE.Net 2 lag=100` both now give none
(`vox.View fp 90`, then `vox.AttackTrace 2.5 r u1.5` or `vox.AttackTrace 2.5 0 0.3`: the same strafe speed, 311, and the
same lunge on the three machines). The move data was the other route (a rule each saved move carries, as
the wind's air, G220); the request was chosen: the rule changes at a toggle, not per move, and the flush before it puts
the moves made under the old rule ahead of it. Test `VoxelCharacter.Movement.FacesViewOnServer`. Nothing else on the
server reads the view mode (the server's interaction range check keeps the third-person range). It used to replicate from the server, which never
received a client's change; a listen-server host in first person sent its mode to the clients, which attached its
weapon to arms they do not draw. Test `VoxelCharacter.ViewMode.NotReplicated`. A system that cares about the view mode
joins this sequence, on the local machine.

**The near clip plane across the blend** (G192, 2026-11-13). The camera passes through the body on its way into first
person, so for the blend the local pawn holds the near plane at `FirstPersonBlendNearPlane` (1 uu) or nearer. The
engine has one near plane for the process (`GNearClippingPlane`, set at start from the project's `NearClipPlane`; this
project's is 1 uu), not one per view, so the hold goes through `FVCNearClipOverride`: the first holder remembers the
plane it finds and lowers it only if it is farther, and the last holder puts that plane back, unless something else set
the plane meanwhile (`r.SetNearClipPlane`), which is then kept. The character ends its hold on every way out of the
blend: the body hidden (`Tick`, at a blend weight of 0.9), the switch reversed before that (`SetViewMode`), and
`EndPlay` (the pawn destroyed, a PIE stopped), so the plane is the same before and after a switch and nothing of it
passes from one PIE session to the next. In this project the hold changes nothing (the plane is already 1 uu); a
project at the engine's 10 uu gets 1 uu for the blend and its 10 back. Before the fix the blend wrote 1 and then the
engine's default of 10 "back", so a session that had entered first person rendered with a 10 uu near plane from then
on: the sea's surface clipped at a swimmer's eye, and the underwater view's waterline band (Water, below) was sized for
another plane than in a session that never switched. Tests `VoxelCharacter.NearClip.OverrideRestoresWhatItFound`,
`VoxelCharacter.ViewMode.NearClipRestored`.

## Water

The water's look is the parent project's material (`Documentation/WATER_EPIC_PLAN.md`, W1, 2026-11-13); this plugin
owns the view under it and a character's effects at its surface. Both read the sea through one function,
`FVCTerrainQueryHelper::SampleWaterSurface`: the sea's depth at a position (positive under), the surface's up there
(radial on a planet), and whether water is there. Under the sea's level that is the position's own voxel (a dry cave
is not water; a flooded dig is, G86); up to a reach above the surface it is the voxel just under the surface below, so
a camera or a splash a little over the water still knows it is over water. "Submerged" is both: in water and below the
level. The voxel that holds the water line is flagged top to bottom, and the flag alone (`IsPositionUnderwater`, what
the view tested before W1) called a camera just above the line under water.

**The view under water** (`UVCUnderwaterPostProcess`, the local player's pawn only: Camera, above). Two unbound
volumes, both driven by the camera's position:

- The view volume: a vignette and bloom, eased in while the camera is submerged. The depth of field it used to set is
  gone: the fog is the distance cue, and the blur reached across the waterline and hid the surface's ripples from below.
- The water volume, when `UVCSettings::UnderwaterMaterial` names a material (the parent's `M_VoxelUnderwater`): a
  post-process material before depth of field. The component gives it the camera's depth under the surface and the
  surface's up, and the material works camera-relative from those: per pixel, the depth of the near plane's point under
  the surface, so the screen splits at the waterline as the camera crosses (with a thin dark meniscus), on a planet's
  sea 5 x 10^6 uu from the origin as cleanly as on a plane's. Under the line the scene is tinted
  (`UnderwaterShallowTint` to `UnderwaterTint` over `TintFullDepth`) and fogged by scene depth (`UnderwaterFogDensity`
  per uu, complete at `UnderwaterFogMaxDistance`): the view ends in fog, where the seabed used to show to the horizon
  (G185; the three fog fields were declared and read nowhere). The fog's colour is `UnderwaterFogColor` under the sun's
  and the moon's light reaching the ground at the view (the view's atmosphere lights, so it darkens at dusk and by the
  sun's height on a planet), dimming with the camera's depth (`UnderwaterLightFalloffDepth`), over a floor at
  `UnderwaterNightFloor` of what the eye is adapted to (a night dive is a dim murk, not a black screen). The volume is
  on while the camera is in water or within reach of it above (`WaterlineReach`, and never less than 1.6 near-plane
  distances: the near plane's lower edge dips under before the camera does), with no easing: the line itself is the transition.
- Without the material (the plugin alone) the view volume carries the tint for the whole screen, as before W1.
- A loop plays while the camera is submerged (`UVCSettings::WaterUnderLoopSound`, not spatialized).

**The crossings** (`UVCWaterEffectsComponent`, D114). A splash and its sound when a character starts to swim (its
strength, the system's scale and the sound's volume, by the speed into the water: `SplashStrength`) and a smaller one
when it leaves onto the shore or into the air; a wake and a swim loop while it moves at the surface (`LeavesWake`: at
least `WakeMinSpeed` along the surface, the head no deeper than `WakeMaxHeadDepth`). Out of a hold (`MOVE_None`: the
spawn's terrain wait, a teleport's settle) there is no splash, and two splashes are at least `SplashMinInterval` apart
(the swim's entry and exit depths are close). The effects are cosmetic and made on each machine from the character's
own movement mode, which replicates with its movement: no RPC and no state of their own, so a client sees and hears
another player's splash because it sees that player start to swim. `AVCCharacterBase` creates the component at
`BeginPlay` on every machine but a dedicated server (`PlaysIn`); it binds `MovementModeChangedDelegate` and ticks only
while the character swims (the wake follows the surface over it). The sounds share one attenuation
(`SoundFalloffDistance`): a sound played at a location with none is heard everywhere at full volume. The systems and
sounds are the project's (`UVCSettings`: `WaterSplashSystem`, `WaterWakeSystem`, `WaterSplashInSound`,
`WaterSplashOutSound`, `WaterSwimLoopSound`); one that is missing is that effect absent. NPCs avoid water and have no
such component (`AVCNPCCharacterBase` is not an `AVCCharacterBase`).

**A swimmer's body and the foam.** While a character swims, the component turns custom depth on for its visible meshes
(its own and its attached actors': a MetaHuman's parts, a held item) and back off for exactly those when it leaves the
water. The water material reads it: where the depth behind the water is a body's custom depth it draws no shore foam.
Any shading by the water's depth takes a body just under the surface for a shallow bed: the material every world drew
before W1 tinted a swimmer's submerged half bright cyan that way (the earlier evaluation's "cyan swimmer"), and W1's
foam turned it white until this test. It needs `r.CustomDepth` on (the engine's default); with it off the foam draws
over a swimmer again.

**Floating: dropped items** (the water plan's W2B, D129). The framework plugins know no voxel plugin, so the item
(InteractionPlugin's `AWorldItem`) asks CommonGameFramework's `UCGFWaterSubsystem` for the water over its position when
it settles, and this plugin registers the answer: `UVCWaterSurfaceBridge`, a world subsystem on every machine, implements
`ICGFWaterSurfaceInterface` with `FVCTerrainQueryHelper::SampleWaterSurface` (the water levels' sample and the voxel's
water flag) and registers itself when the world begins play. An item dropped in the water, or from within 5 m over it,
then rests at the surface straight over the drop instead of on the bed, in every kind of world: the level is a world Z
on a plane, an island and a block world, and a radius on a planet, where the up is the radial. Nothing floats where
the sample says there is no water: in rock, and in a dry cave or a dug hole below the sea's level that the water has
not reached. The bridge holds no level: it reads the water at each call, so a world with several bodies, or a body
whose level changes, needs nothing here (whoever changes a body calls `UCGFWaterSubsystem::NotifyWaterChanged` and the
items there settle again). One sample through the subsystem and the bridge measures 0.5 microseconds (the tests'
`[Buoyancy]` line); an item takes one or two per drop and none per frame. The settle, the replicated resting place and
the bob are the item's (`Plugins/InteractionPlugin/Documentation/INTERACTION_SYSTEM.md`, "In Water").

**Floating: bodies** (D130). A dead character's ragdoll is simulated by each machine for itself (until the player's
corpse freezes on the server and its pose replicates, G204), so the rule runs on each: `FVCRagdollBuoyancy::Apply`, from `AVCCharacterBase::Tick` and
`AVCNPCCharacterBase::Tick` while the body simulates. It samples the water once at the body's root; every part under the
surface gets an upward acceleration that grows with its depth to `Buoyancy` (1.6) gravities over `SubmergeDepth`
(40 uu), the water's drag (`LinearDrag` 2 per second, `AngularDrag` 1.5) and a pull toward the column where the body
first met the water (`AnchorPull`, capped), so the copies on different machines come to rest within a body's length
of each other. The body rises at about 3 m/s and rests awash, its parts about `GetRestDepth()` (25 uu) under the
surface. Where the sample says the place is dry the body falls as before; a root lying on the bed reads one voxel up
before the place is called dry. The player's corpse freezes when it is calm, as on land; while it is still rising it
is given `CorpseFreezeAfterSecondsInWater` (40 s) instead of `CorpseFreezeAfterSeconds` (10 s), so a body that died
deep is not frozen halfway up. An NPC's body floats until it is destroyed (`DestroyAfterDeathDelay`), and its tick
stays on while it simulates. While the body is in the water its visible meshes (and its attached actors') draw custom
depth, as a swimmer's do, and stay so when the corpse freezes at the surface: the water material then draws no shore
foam over it (a body awash was painted white without it). A client that puts its copy in the server's frozen pose
(G204) gives it the same custom depth when the pose's root is in the water (`FVCRagdollBuoyancy::ApplyPlaced`), so a
corpse that came to a client already floating looks like one that floated there. `vc.Buoyancy.Bodies 0` turns the rule off on the machine it is set on. Not covered: a
body with no physics asset (it plays its death or topples where it stood), a frozen corpse when the water's level
later changes, and a body whose chunk is not loaded on a machine (the sample has no voxel to read there).

Tests: `VoxelCharacter.Water.SurfaceSample` (the sample under, at and above the line, in the seabed, with no sea) and
`VoxelCharacter.Water.EffectsRules` (where the effects play, the splash's strength, the wake's rule, the tint by
depth, the component on a character); `VoxelCharacter.Underwater.LocalPlayerOnly` counts the water volume too;
`VoxelCharacter.Water.ItemFloats.Plane`, `.Island`, `.Blocks` and `.Planet` (the bridge's answer and a dropped item in
each kind of world: in the water, over it, out of reach, in the bed's rock, in a dry cave dug under the sea, with the sea
off) and `VoxelCharacter.Water.BodyFloats.Rule` (the rule's acceleration, and a part followed through time from deep and
from a fall into the water); `VoxelCharacter.Water.Current.Rule` (the current from a sample: a river reach's flow, none
for a lake, the sea or dry ground) and `VoxelCharacter.Water.Current.Plane` and `.Planet` (a streamed world with a
river and a lake over its ground: a swimmer with no input moves downstream at the reach's speed and stays in the lake,
a dropped item and a dead body's part stay in their column). The game module's `VoxelEngine.Replication.RiverSwim`
(the in-editor gate) swims a client down a river against a dedicated server and counts the server's corrections
against the same swim in a lake.

## Seated

A character can sit in a seat: anything that implements CommonGameFramework's `ICGFSeatInterface` (the vehicle
framework's seats; `Plugins/VehicleFramework/Documentation/VEHICLE_FRAMEWORK.md`). The character is the occupant,
`ICGFSeatOccupantInterface`, and names no vehicle class. The seat decides who sits and when they leave; the character
does the sitting (the vehicle plan's P3b; D295, D298, D299). The code is `Private/Core/VCCharacterBase_Seat.cpp`.

**A seated character is the real character, attached** (D298). On every machine its root, the capsule, is attached to
what the seat names at the seat's place; its movement is off (`UVCMovementComponent::SetSeated`: mode none, and no
other mode can be set while seated; on the server no movement correction is sent), its own collision is off (the
actor's switch, so the capsule keeps its profile), and it holds `State.Seated` with its role's tag. Its velocity is
the seat's (`GetVelocity`), and it does not turn with the view. The player still possesses it (D278): the vehicle is
never possessed.

**Which seat** replicates on the character as `FCGFSeatRef` (the seat's owner, the seat's name, the role). The role
is in the reference, so the rules below hold on a machine before the vehicle has arrived there.

- **A seat that is not there yet** (a late joiner, a vehicle that comes into range after its occupant): the character
  is held (movement and collision off) and hidden, never shown standing where the server last had it on foot, and is
  attached and shown the frame the seat resolves (`TickSeat`).
- **Leaving** is the seat's call into `LeaveSeat` with the place to stand. The server clears the reference, detaches,
  puts the character at the place and turns movement and collision back on. The owning client hears the place by
  name (`Client_StandAt`, reliable) and not from a movement correction; the cleared reference and that call reach it
  in either order, and it stays held in its seat until it has both (1 s at most, then it stands where it is). Other
  machines detach and let movement replication place it.
- **A seat that goes without a word** (its owner destroyed, the seat removed): the server forces the leave at its
  next tick; a client stands the character when the reference clears.

**What a seated player may do** is one table, `VCSeatRules::Allows(role, action)`, asked through
`AVCCharacterBase::MayDoSeated` by every input handler, every server request of the character and the controller's
panels:

| Action (`EVCSeatAction`) | Driver | Passenger |
|---|---|---|
| `Consume` (eat or drink from the hotbar) | no | yes |
| `InventoryPanel`, `Map` | no | yes |
| `Combat`, `Weapons` (draw, sheathe, equip), `Edit` (dig, build, place), `UseOther`, `Drop`, `Craft`, `Interact`, `Move`, `ViewToggle` | no | no |

A passenger's hands are free for its own things and the driver's are on the wheel (D295). On sitting down, what the
hands and legs were doing ends (a swing, a draw, a block, a channel, edit mode), the weapons in hand are shown put
away, the panels the role refuses shut, and the body is shown to its own player whatever the view mode. The seated
tags block the abilities on the owning client as the dead and downed tags do. The server refuses a seated player's
own requests of the character (combat, edits, drops, crafting, rest points) and, through
`ICGFInteractionSourceInterface::IsInteractionRefused`, every interaction; the inventory's and the equipment's own
requests are refused on the client only (G525).

**Input while seated.** The look input goes to the seat (`AddSeatLook`: a vehicle's chase camera). The interact key
asks to leave: `CanLeaveSeatNow` on the client first, then `Server_RequestLeaveSeat`, where the seat's rule decides
again whatever the client saw; a refusal comes back as the seat's line in a toast. The prompt shows the seat's line
("Get out", or the seat's reason why not), asked again twice a second as the car speeds up and slows down
(`AVCPlayerController::ShowSeatPrompt`). The player's view is the seat's view target, blended to and from over 0.3 s.

**The pose.** `UVCAnimInstance::bIsSeated` and `SeatedPose` (the seat's pose, `GetAnimSeatedPose`): the graphs play
the pose in place of everything before the output, blended in over 0.2 s, and the instance zeroes locomotion, the
slots and the IK while seated. `Scripts/setup_character_seated.py` makes the stand-in pose
(`/Game/CharacterAnimation/Seated/AS_VCSeated`) and puts the branch before the output of each of the three graphs.

**Leaves nobody asked for** (`ForceLeaveSeat`, server): dying and going down (before the corpse is made, so the body
lies beside the car), the controller going (a disconnect, an unpossess), falling out of the world, a save applied to
the character, the body's destruction. An NPC gives up a target that sits down and finds none that is seated (a
seated character has no collision to hit; `VoxelCharacter.Seat.NPCForgets`). A save never stores a place in a seat: `GetSaveTransform` is where
the character would stand if it got out now, and the player state records that.

Tests: `VoxelCharacter.Seat.*` with a test seat (`UVCTestSeat`), no vehicle: `EnterAttaches`, `EnterRefused`,
`LeaveRestores`, `LeaveOrder`, `LateSeat`, `SeatGone`, `DiesSeated`, `ControllerGoes`, `SavePlace`, `Tags`,
`Velocity`, `FaceRotationHeld`, `Rules`, `AbilitiesBlocked`, `ServerRefusals`, `KeysRefused`, `InteractKeyLeaves`,
`LookGoesToSeat`, `CancelsOnEnter`, `DrawHeldOnEntering`, `HeldVisualsHidden`, `BodyShown`, `CanInteractNow`,
`NPCForgets`, `PoseInput`, `PoseOnGraphs`. With the vehicle: the game module's `VoxelEngine.Replication.Seats` and
`Scripts/qa/vehicle_seats.py`.

## Input

Enhanced Input only. `UVCInputConfig` holds the actions (`IA_Move`, `IA_Look`, `IA_Jump`, `IA_Interact`,
`IA_PrimaryAction`, `IA_SecondaryAction`, `IA_ToggleView`, `IA_OpenInventory`, `IA_OpenMap`, `IA_HotbarSlot`,
`IA_ScrollHotbar`, `IA_Drop`, `IA_Use` (F), `IA_Sheathe` (R), `IA_CycleWeapon` (X), `IA_ToggleEditMode` (B), `IA_Craft` (C), `IA_Sprint` (Shift), `IA_Crouch`
(Ctrl), `IA_Pause` (P), `IA_SecondaryAttack` (the middle mouse button, the gamepad's right shoulder)) and two mapping contexts: `IMC_Gameplay` at priority 0, always on, and `IMC_UI` at 1 while an
inventory or menu is open (cursor shown). The asset is the controller's `InputConfig`; the character binds the actions,
the controller adds the contexts: the gameplay context on the machine that owns the player, in `OnPossess` for a
server's own player and in `AcknowledgePossession` for a player joined to a server (G532: until the vehicle plan's P4
only the server added it, so a joined player had none of the game's keys). The interact keys are two (P4, D305):
`IA_Interact` (E) and `IA_InteractAlt` (G), each bound on its press and its release and passed to the interaction
component's `PressInteract` and `ReleaseInteract`, which pick the option the targeted point offers on that key, start
and end its hold, and repeat a repeating hold while the key is down. Taking a seat ends a running hold. The secondary action is bound on its release too (C3): held with a ranged weapon in
hand it aims ("The bow" › Aiming), held with a shield in the off hand it guards ("GAS" › Damage pipeline, Block), in edit
mode it places. `PressSecondaryAction` / `ReleaseSecondaryAction` run it for scripts. The secondary attack
(`IA_SecondaryAttack`, D166) swings the sword's other branch of the combo ("GAS" › The sword's attack flow): with a melee
weapon whose set has a secondary branch, the branch's attack by the combo's rule, at a target or at the air; nothing
behind a raised guard, in edit mode or while a weapon comes out. In the air it plays the set's plunge (D169).
`PressSecondaryAttack` runs it for scripts.

The gamepad's triggers drive the primary action (`Gamepad_RightTriggerAxis`) and the secondary action
(`Gamepad_LeftTriggerAxis`) through a `Down` trigger at half travel (an actuation threshold of 0.5) on their mappings in
`IMC_Gameplay` (G269). A mapping with no trigger counts as held at any value above zero, and a connected controller whose
trigger rests above zero (one read 44/255) held the primary action down for the whole session: a held action never starts
again, so no click attacked, unarmed, with a sword or with a bow. The mouse buttons' mappings have no trigger. The sticks
(`Gamepad_Left2D` to `IA_Move`, `Gamepad_Right2D` to `IA_Look`) start with a radial dead zone from 0.25 to 1, so a stick
resting off centre neither walks the pawn nor turns the view: Enhanced Input reads a key's raw value, and the legacy
dead zones in `Config/DefaultInput.ini` (0.25 on each stick axis) never reach these mappings.

### The primary action

Primary and secondary actions (LMB / RMB) go through one chain; new action types insert into it, they do not replace
it. Dead or downed characters ignore both; the primary action waits while a weapon is being unsheathed or sheathed, and
does nothing while the guard is up or kept for an attack's recovery (D94, D172).
"The main hand" below is the held item: the hand slot's own or a weapon drawn from a sheath.

1. A ranged weapon in the main hand (the code's step 0): `TryStartRangedAttack` on the press, arrows or not ("No
   arrows" as a toast and no draw without one), and `ReleaseRangedAttack` when the input ends (`Input_StopPrimaryAction`,
   completed or cancelled).
2. A hostile damageable under the crosshair within `AttackTargetRange`: `TryStartMeleeAttack`.
3. Chop: a harvestable scatter tree near `GetChopAimPoint()` (`TryChopScatter`), then, in a cubic world outside edit
   mode, a trunk block of a standing voxel tree (`TryChopVoxelTree`).
4. Outside edit mode with no digging tool, a melee weapon in the main hand (`UVCMeleeAttackAbility::HoldsMeleeWeapon`: a
   Weapon fragment and no Ranged Weapon fragment) swings at the air (`StartMeleeSwing`, G174): the same swing as step 2,
   and the server's sweep at the hit time lands on whatever is in reach then. Bare hands do nothing here. In steps 2 and
   4, with a set that charges, a press from rest begins the charge and the swing comes at the release or by itself
   after the hold (D167); `ReleasePrimaryAction` releases it. Sprinting faster than the set's `RunAttackSpeed`, a press
   plays the set's run attack instead (D168); falling, its air attack (D169).
5. Dig or place: with edit mode on, or a digging tool in the main hand for a dig (`HasDiggingTool`: `GetMiningSpeed() >
   1`). Unarmed digging and placing need edit mode.

The input handlers call `PressPrimaryAction` and `ReleasePrimaryAction` (BlueprintCallable), which a script can call on
the local player's pawn too: Enhanced Input injected from the editor's Python does not reach a PIE player.

Edit mode (`bEditModeEnabled`, off by default) is local input state: B, `SetEditModeEnabled`, or the game module's
`vox.EditMode`. It drives the `EDIT` cue on the vitals widget and mirrors into VoxelWorlds' `voxel.Edit.PlayerInputs`
(looked up by name, no dependency): 1 lets the demo's `AVoxelDemoActor` brush follow the same key, 2 in a cubic world
keeps only its keys. The server validates every request whatever the flag says.

### The dodge

`IA_Dodge` (Left Alt; the gamepad's `Gamepad_FaceButton_Right`), the sword moves plan's D170 (the pack's demo has it on
Left Ctrl, our crouch), calls `TryStartDodge` on its press: a roll toward the movement input, a step back without it, a
step to the input's side while the facing is locked to the view ("GAS" › The dodge and the roll). `TryStartDodge` is
BlueprintCallable for scripts, as `PressPrimaryAction`.

## Voxel editing

Every edit action takes its voxels from `AVCCharacterBase::FindEditTarget` (the crosshair trace, then
`GetEditVoxelCoord`): a place fills the voxel half a voxel in front of the hit face; in a cubic world a dig takes the
block half a voxel behind it (KC5), in a smooth world the voxel containing the impact point. Clients send
`Server_RequestVoxelModification`; the server checks reach (`IsVoxelInEditReach`, `EditReach` 800 uu to the voxel's
corner), refuses a place whose voxel cube overlaps any pawn (`WouldPlaceTrapPawn`; the player gets "Too close to place a
block") and edits: a cubic world one full-strength cube brush per block, a smooth world the density brushes. A dig that
removed voxels pays the gather table (`GatherFromVoxel`).

**Under a world's floor** (the terrain variety plan's T5c and T7a, D228, D435; VoxelWorlds' `EDIT_LAYER.md`, "A
player's edit under the floor"). On a world with an underground depth, smooth or block, a dig or a place whose voxel's
centre is under the floor is refused. The floor is the chunk manager's edit manager's, which both sides set from the
configuration they load; `AVCPlayerController::IsVoxelUnderWorldFloor` is the static predicate over it that both sides
call (D-CR16).

- **A dig on a smooth world, and a place on either kind.** The client asks the predicate before it sends (the dig in
  `AVCCharacterBase::PressPrimaryAction`, the place in `PressSecondaryAction`): a target under the floor is not sent,
  plays no animation and raises the blocked notice at once (`NotifyVoxelEditBlocked`). The server asks it after the
  reach check and refuses the whole request with `Client_NotifyVoxelEditBlocked(1)`.
- **A dig on a block world** is a timed break (below), and the client does not ask: the press plays the dig and starts
  the hold. The server refuses the break at its start, after the reach and a solid voxel, by the edit manager's
  `CanEditAt`, which holds the floor as it holds a protected claim: the same notice, and the client's break ends.
  `Server_RequestVoxelModification` digs nothing on a block world: under the floor it is refused with the notice, over
  it because breaks are timed.
- **A brush across the floor.** On a smooth world a brush whose target is over the floor and whose lower part is under
  it is applied, and the edit manager trims the voxels under the floor and reports their count through the same notice.
  A block world's brush is one block. `DigVoxelAt` called directly (`vox.Dig`) gets no whole-request check: the edit
  manager refuses its voxels one by one.

The notice broadcasts `OnVoxelEditBlocked` and, with `bShowEditBlockedMessage`, shows "This area is protected." as an
on-screen debug message, which a shipping build does not draw and nothing in the project binds (G402). On a world at a
depth of 0, and on a planet, there is no floor and the predicate is false everywhere. Test `VoxelCharacter.Edit.Floor`
(headless, where the server's call runs on the same machine, so the client's refusal and the server's look the same;
seen apart on a dedicated server on a smooth world in the plan's T5c; on a block world its T7a saw the server's refusal
of a timed break and of a direct request, and not the client's refusal of a place: section 9).

**Block feedback and timed breaking** (cubic worlds; D31-D34). `UVCBlockInteractionComponent`
(`AVCCharacterBase::BlockInteraction`) on the locally controlled player outlines the block a dig would break and draws
a ghost of the block a place would add, red where the block would overlap a pawn (`WouldPlaceTrapPawn`, one of the
server's refusals; a place under a world's floor, which the server also refuses and the client does not send, is not
drawn red: G584), with its own `ULineBatchComponent`.
A dig is a hold: the press starts `StartHold`, the release `StopHold`; the owning client sends
`Server_BeginBlockBreak(voxel)` for each target and `Server_StopBlockBreak` on release, and draws cracks from its own
prediction (`BuildCrackLines`). The server keeps one break per player, checks it as a dig (reach, a solid voxel,
`UVoxelEditManager::CanEditAt`), advances it by elapsed time over the material's hardness
(`FVoxelMaterialRegistry::GetHardness`) divided by `MiningSpeed`, and digs through `DigVoxelAt` when it completes
(`Client_BlockBreakFinished`, `OnBlockBroken`). `Server_RequestVoxelModification(Destroy)` is refused while breaks are
timed. Smooth worlds dig at once. The server sends every edit's voxels to every client (G273: the controller's
`UVoxelEditReplicationComponent`, VoxelWorlds' `EDIT_LAYER.md`, "Edits on network clients"), so a remote client sees the
dug block one round trip after the break ends, as every other player does; it does not predict the dig.

**The ghost after a dig** (G75, closed 2026-11-02). Once a dig empties a block, the trace through its cell lands on the
block behind it, whose place cell is the dug one, so the ghost used to move into the hole at once: a pale block where
the dug one was, and a one-block dig read as not having happened. Now `NoteDug` (from `DigVoxelAt` for this machine's
own player, from `Client_BlockBreakFinished` for a remote one) holds the ghost off the dug cell until the aim moves:
the camera turns more than `vc.Dig.GhostRearmDegrees` (2) or moves more than a quarter of a block from where it was at
the dig (`HasAimMoved`), or the cell is solid again. The ghost is also held off while the trace still hits the dug
block's collision, for the frames until it is rebuilt (`FVCBlockTargets::HitVoxel`), where it would hang in front of
the hole. The outline moves to the block behind as before, and the place is not held back: the secondary action fills
the hole whether the ghost shows or not. A held dig goes on to the next block with the ghost hidden by the break and
then by the hold-off. Smooth worlds draw no ghost (D32), so nothing changes there. In first person the dug cell can
still sit under the held tool's head; that is the view model's framing, left as it is (judge a dig from above, or turn
the camera a little).

## Spawn and the terrain wait

A pawn spawns frozen (`FreezeForTerrainWait`: no movement, no collision) until the ground under it has collision.

1. `InitiateChunkBasedWait` corrects the position first with `FVCTerrainQueryHelper::FindSpawnablePosition`: the
   generated surface (`UVoxelChunkManager::GetGeneratedSurfacePoint`, conditioning zones included, no chunk needed); if
   it is under the sea, rings a chunk apart in eight directions out to `MaxSearchRadius` (50,000 uu)
   (`FindPlaneSpawnPoint`), only inside the world's bounds; with `bSearchWholeWorld` it goes on past the ring
   (`FindPlaneSpawnPointAtScale`, WM-MP10). On a planet the search is by direction (`FindPlanetSpawnPoint`, then
   `FindPlanetSpawnPointAtScale` over the whole planet, G36).
2. It requests collision for the chunks around the pawn and waits for them (`OnChunkCollisionReady`), at most
   `TerrainWaitTimeout` (60 s). The chunks are `FVCTerrainQueryHelper::GetTerrainWaitChunks`: a grid of
   `TerrainWaitChunkRadius` chunks either way in the tangent plane at the pawn's chunk layer (the X/Y grid on a heightmap
   world), and the chunk half a chunk under it along local down, in every kind of world (G84, 2026-11-02: a heightmap
   pawn in the lower half of its chunk stands on the layer below and was released before that chunk had collision).
   Test `VoxelCharacter.Terrain.WaitChunkUnderFeet`.
3. `PlaceOnTerrainAndResume` traces along local up for the surface (`FVCTerrainQueryHelper::TraceSpawnGround`: a sphere
   sweep, then a line, on the world-static channel with pawns ignored), stands the pawn upright and restores movement.
   The trace stops on the ground, not on what stands on it (G480, 2026-12-22): a hit that is not `IsSpawnGround` is
   skipped (logged by name) and the trace goes on from the same start, at most eight times, then it counts as a miss. Not
   ground: a component with the scatter's tag (`UVoxelScatterRenderer::GetScatterComponentTag`, set on every component
   the scatter makes: a tree's HISM and its capsules), a skeletal mesh component (a corpse, which a respawn at the
   death location lands on) and any component a pawn owns. A structure's floor is ground, instanced or not: a dungeon's
   tiles are instanced, and a player who dies on a POI's platform comes back on it. Before this a respawn stood the pawn
   on a spruce 8 m over the terrain, or on its own corpse. The exact-location resume (a load from a saved position)
   keeps its own probe, which must find dungeon floors, and `vox.TP`'s settle takes the same trace. Test
   `VoxelCharacter.Terrain.SpawnGround`.

**Each machine waits for its own ground (G205).** Every machine that has the pawn runs the wait in its own world, since
each cooks its own collision: the server, the owning client and the other clients. Two rules keep the frozen pawn from
falling through ground that machine has not cooked:

- **The wait outlives the restart.** The engine restarts a possessed pawn after `BeginPlay` began the wait (the server's
  possession, the owning client's `PawnClientRestart`), and `ACharacter::Restart` sets the default movement mode.
  `AVCCharacterBase::Restart` freezes the pawn again while the wait holds it. Before this, every waiting pawn fell with
  its collision off from the first second. Once a wait ran past the placement trace's reach (50,000 uu, some 13 s of
  falling) the pawn was not put back and fell out of the world. Test
  `VoxelCharacter.Terrain.WaitHoldsThroughRestart`.
- **The server releases a remote player's pawn after its client.** The owning client reports the end of its own wait
  (`Server_ReportTerrainReady`). Until that report, or the wait's `TerrainWaitTimeout`, the server keeps its own copy
  frozen even with its chunks ready (`IsWaitingForOwningClientTerrain`). A server copy released first sends the
  client a correction into walking, and the client's pawn, still waiting with its collision off, moves over ground the
  client has not cooked. A local player (standalone, a listen server's host) and an AI do not wait for this report.
  On `VoxelDemo` the server's own wait takes 2 to 4 s, and the clients report 4 to 8 s in with a dedicated server and
  two clients. `Scripts/qa/net_spawn.py` runs networked first spawns and fails a start on any pawn that moves while its
  wait holds it.
- **A pawn whose ground is ready before possession waits for its controller (G338).** The game mode spawns a player's
  pawn (its `BeginPlay` begins the wait inside the spawn) and possesses it after. Where the server already has the
  ground (a player who joins a session in play, a respawn) the wait found all its chunks ready and placed the pawn at
  once, before any controller held it, so the rule above never saw a remote player: the server's copy walked from the
  join while the client still held its own, and the client's first move was corrected (99.5 uu in height on
  `VoxelDemo`), then its own placement, made from the server's placed spot, once or twice more (about 14 uu: the
  placement sweep's impact point lies off its axis on a slope). `PlaceOnTerrainAndResume` now puts the placement off
  while the pawn has no controller (`ShouldAwaitController`); `PossessedBy` makes it (`PlaceAfterAwaitingController`),
  and with it the hold above, or the pawn's next tick with no controller (an AI's pawn spawned by hand). Both machines
  then place the pawn from the same held spot, and the late player's client released its copy where the server did,
  (250, -13.2, -266.15) in 8 of 8 sessions (`Scripts/qa/server_process.py --late-client=20`). A pawn with its
  collision off also has no floor: the movement component's floor grace (gaps in the trimesh) made one up at a
  distance of 0 in a pawn's first second when its trace found ground, and the walking mode `ACharacter::Restart` sets
  at the server's possession lifted the held copy 2.15 uu off the client's (`UVCMovementComponent::FindFloor`). And
  the client reports its wait done only once the pawn's play has begun (`CanReportTerrainReady`): a client can take
  its pawn (`Restart`) before its world begins play, and so before `BeginPlay` begins the wait; `Restart` saw no wait
  and reported at once, and a listen host released its held copy 0.3 s after the join, 7 s before the client's wait
  began. Other players see the late pawn as before: their own copy's wait places it where the server will, at once.
  While the server holds its copy, as it holds the first player's, that copy has no collision and the other clients'
  copies stand solid, so a player who walks into the newcomer in those 15 to 17 s is corrected (7 to 9 corrections of
  up to 42 uu where a walk crossed it), and a swing at it misses on the server: D210 (decided on 2026-12-03 with (a):
  the hold as G205 made it stays as built). cvar `vc.Spawn.PlaceAfterPossession` (0 the old path); tests
  `VoxelCharacter.Terrain.PlaceAfterPossession`, `VoxelCharacter.Terrain.RestartKeepsHeldPlace`,
  `VoxelCharacter.Terrain.ReportAfterBeginPlay`.

**Each player spawns at a place of its own (G244).** Players who start together can share a start: a map with
one player start, every player at a "Play from Here" start, and `VoxelDemo`, which has none (the engine falls back to the
world settings actor at the origin). The engine's `ChoosePlayerStart` judges a start free by its collision test, and a
pawn the wait holds has its collision off, so with several starts too it could hand every player the same one. The pawns
spawned inside each other, and the second one's placement trace, which hit any pawn, stood it on the first one's head.
It fell off down the slope, 600 to 1,000 uu, sometimes into the lake. `AVCGameModeBase` now gives each player a place of
its own. `ChoosePlayerStart` takes another start that no player's pawn stands at, when there is one. Otherwise
`SpawnDefaultPawnFor` spawns the player at the first free place at the start (`FindFreeSpawnPlace`): the start itself,
then rings of 6, 12 and 18 places `PlayerSpawnSpacing` (250 uu) apart around it, across local up (the radius on a
planet). A place is taken when another player's pawn stands within half the spacing of it across up and within
5,000 uu along it (`IsSpawnPlaceTaken`). A player alone, the first player and a save's transform spawn where they did.
The placement traces (`PlaceOnTerrainAndResume`, the exact-location floor probe) ignore pawns, so a pawn is placed on
the ground, never on another pawn. Test `VoxelCharacter.Spawn.PlayerPlaces`; `Scripts/qa/net_spawn.py` fails a start
when a pawn ends more than 600 uu from the start, or two players' pawns end within 100 uu of each other.

`AVCPlayerState::PendingSpawnTransform` (a loaded save) puts a player back where they stood; the wait then settles the
height. `AVCGameModeBase` parks the world-item pool at the planet centre once the voxel world is up.

**Starting items (G406).** `AVCGameModeBase::StartingItems` (`FVCStartingItem`: an item definition's asset name, matched
whole, and a count; empty by default) goes into a new player's bag, none equipped, once per player: the server's
`AVCCharacterBase::ApplyPossessionItemsAndVitals` calls `AVCGameModeBase::GiveStartingItems` after
`RestoreItemSnapshotFromPlayerState` and before the saved vitals, and the player state records the gift
(`AVCPlayerState::bStartingItemsGiven`, server only, not replicated). `PossessedBy` runs it when the pawn has begun play;
a pawn possessed before play began (the first spawn of a PIE session, a listen host's, a standalone game's) has a bag
with no slots yet (`UInventoryComponent` makes them in its `BeginPlay`), so the pawn's own `BeginPlay` runs it, after
its components began play. A line the bag has no room for is owed: the gift is not recorded, the lines given are
(`AVCPlayerState::StartingItemsGivenLines`, saved as `FVCPlayerSaveState::StartingItemsGivenLines`), and a later
possession gives only the lines still missing. A respawned avatar keeps the
same player state, so it gets none; the record is saved with the player (`FVCPlayerSaveState::bStartingItemsGiven`, in
the document by reflection), so a loaded player who was given them gets none. The world save loads on its tick, after
the first spawn, so the first avatar has had its gift when the player's entry is imported: once an avatar has done its
possession item work (`AVCPlayerState::bPossessionItemWorkDone`, server only, not saved), the save wins. Its record of
the gift is taken whole, its bag replaces the avatar's (an empty one too), and `ApplyPendingSaveState` then gives what
the save still owes: nothing, the whole list for a save from before the record, the missing lines of a partial gift. An
import before any possession (a login) keeps a gift the session already made (the records are OR-ed). A load command
during a session is such an import too: the save wins and its bag replaces the avatar's, even when the saved bag is
empty. A line of the list is identified by its item and its count, so for a player still owed a line a changed count
is a new line and is given again. A player who reconnects before any save was written gets the list again: the
login imports only from the save, and the departed entry kept for the next save is dropped (G472). An empty list is a gift too (of nothing). A name the item database lacks gives nothing for its line,
with a Warning; without the inventory plugin nothing is given. A save from before the record gives the player the list
once. The engine's `CopyProperties` is not overridden (no saved field of the player state is), so a seamless travel
carries the record only through the save. Outside Shipping, `vc.StartingItems` (`Name:Count+Name:Count`, for example
`ID_Tool_Torch:3`; `AVCGameModeBase::ParseStartingItems`) replaces the list when it is not empty. VoxelDemo's game mode
(`BP_VoxelDemoGameMode`, a Blueprint child of the ThirdPerson pack's `BP_ThirdPersonGameMode`, which derives from
`AVCGameModeBase`; made by the parent project's `Scripts/setup_demo_gamemode.py`, the terrain variety plan's T6c) lists
three `ID_Tool_Torch`: on its saved world each player gets three once, alone, with a dedicated server and with a listen
server, and none after a respawn.

**The start trace (G110).** `log LogVoxelCharacter Verbose` traces each player's start in `AVCGameModeBase`: before and
after `HandleStartingNewPlayer`, at `RestartPlayer` and at the player start `SpawnDefaultPawnFor` spawns at, one line
of `DescribeSpawnState` (the controller's class, local flag and state, the player state's spectator flags,
`CanRestartPlayer` and `HasClientLoadedCurrentWorld`, `MustSpectate`, `bStartPlayersAsSpectators`, the pawn or
spectator it holds, its start spot, the pawn and controller classes). Whatever the verbosity, a Warning with that line
marks a starting player left without a pawn although it should have one, a failed restart (`FailedToRestartPlayer`)
and any player controller still without a pawn 5 s into play (`CheckPlayersHavePawns`, not counting a pending
respawn). G110, a PIE start on a planet that once came up with a spectator and no pawn, is open until one of these
lines catches it (`Documentation/FINDINGS.md`).

**Leaving the world.** `TickWorldSafety` records the last safe ground (`GetLastSafeLocation`). Falling out of the world
(KillZ, `OutOfWorldDepth` below the terrain, on a planet that depth inside the shell's inner radius: `IsOutOfWorld`)
runs `FellOutOfWorld`; `RecoverFromMissingTerrain` puts a pawn whose terrain never came at a recovery location
(`ResolveRecoveryLocation`).

## Surface gameplay

- **Gathering.** `UVCGatherTable` (`AVCPlayerController::GatherTable`) maps a voxel material to an item, with a base and
  a tool yield (`ToolMiningSpeedThreshold` 1.5). A dig that removed voxels creates the item, adds it or drops it at the
  feet, and toasts "+N Wood" (`Client_NotifyGathered`).
- **Chopping.** A scatter tree: `TryChopScatter` asks the local `UVoxelScatterManager::HarvestScatterNear` within
  `ChopSearchRadius` of the aim point; `Server_ChopScatter` -> `ChopScatterAt` checks again, pays the table's
  `HarvestEntries` per hit (tools double it) and after `HitsToRemove` hits `Multicast_ScatterHarvested` removes the
  instance on every machine (scatter is local). A voxel tree in a cubic world (D30): `Server_ChopVoxelTree` ->
  `ChopVoxelTreeAt` checks reach and the tree (`IsVoxelTreeStanding`), pays the `VoxelTreeHarvestCategory` entry and at
  `HitsToRemove` fells it (`UVoxelChunkManager::FellVoxelTree`: one player edit outside the undo history, saved with the
  edit layer). No edit mode or tool needed for either.
- **Placing.** `UseItemInSlot` handles `UItemFragment_Placeable` before consumables: `TryPlaceItem` traces the ground
  `PlaceDistance` ahead, rejects steep ground in the gravity frame, spawns the actor on the authority (tagged `Placed`
  for the save) and consumes the item.
- **Consumables.** `IA_Use` -> `RequestUseActiveItem` -> `Server_UseItemInSlot`: a Consumable fragment, a per-definition
  cooldown, `AttributeChanges` as an instant effect, `ConsumeEffect` / `ConsumeAbility`, one removed when
  `bConsumeOnUse`.
- **Rest and crafting.** `RequestRest` / `RequestSleep` / `RequestCraft` route to `Server_RestAt` / `Server_SleepAt` /
  `Server_CraftRecipe`; the server checks `IsRestPointInRange` (an `ICGFRestPointInterface` actor within interaction
  range + 100 uu) and calls the interface, which owns healing, the respawn point and the clock. Results return as
  `Client_CraftResult` toasts. `UVCCraftingPanelWidget` lists a station's recipes (`UCraftingSubsystem`);
  `UVCCampsiteWidget` adds Rest and Sleep. C opens hand crafting (`ToggleCraftingUI`); a campsite interaction opens its
  panel (`Client_OpenCampsite`).
- **Carried light.** The character implements `ICGFLightBearerInterface` over the equipment manager's carried-light API
  (`GetCarriedLightLevel`, `ConsumeCarriedLightFuel`, `OnCarriedLightChanged`); the vitals widget shows "Torch M:SS",
  and a burnt-out light toasts through `Client_LightBurntOut`.

## Items, progression and saves

- **Items across death.** Inventory and equipment are components of the pawn (`InventoryComponent`,
  `EquipmentManager`) and die with it; `HandleDied` captures them to the player state as `FVCItemSnapshot` (the storage
  subsystem's item JSON), and the next avatar's `PossessedBy` restores them by slot and equips them again
  (`TryEquipFromInventory`). Server only.
- **Callables.** `EquipHotbarItem(slot)`, `UnequipSlotToInventory(tag)`, `RequestUseActiveItem()`.
- **Carried weapons** (the equipment sheathing plan, 2026-11-08, D77-D82; EquipmentPlugin's "Sheaths"). The character
  has three sheaths beside its four slots, in the cycle's order: `Equipment.Slot.Sheath.Belt` (`pelvis`, the
  pickaxes), `.HipLeft` (`pelvis`, the swords), `.Back` (`spine_05`, the bow, or the shield), each drawn into the main
  hand (a shield on the back into the off hand) and each one place holding one item (D95). The quiver
  (`Equipment.Slot.Quiver`, on `spine_05`, D97; `ID_Quiver`, LowPolyRPGWeapons' `SM_Accessories_Quiver_01`,
  `configure_ranged_items.py`) is worn on the back with its opening over the right shoulder blade, where the bow pack's
  reload from the back (`UE5_Reload_Back_Seq`) reaches; it shares the back with a bow only, so a shield or a two-hander
  sends it to the bag and it sends them (EquipmentPlugin's "Sheaths" › A shared place). The arrows stay in the bag; the
  reload is not wired yet. A weapon
  lives in its sheath and is drawn by the slot's replicated state; everything that asks what the player wields asks
  the hand (`GetHeldItem(MainHand)`): the action set (all sheathed is `Unarmed`), the primary chain, digging (a belted
  pickaxe grants no mining speed: a sheath's GAS applies while drawn), the drawn grip.
  - **Asking.** R (`IA_Sheathe`): sheathe the drawn weapon, or draw the last one drawn (else the first carried). X
    (`IA_CycleWeapon`): sheathe it and draw the next carried one. F on a weapon in the bag (`UseItemInSlot`, on the
    server): into its sheath (the sheath's weapon to the bag), then drawn with its montage, the weapon drawn before
    back to its own sheath. `RequestDrawWeapon(sheath)`, `RequestSheatheWeapon()`, `RequestToggleSheathe()`,
    `RequestCycleWeapon()`, one predicate on the owner and the server (`CanSheathAction`, D-CR16). No auto-sheathe.
  - **The sequence** (`VCCharacterBase_Sheath.cpp`). `RunSheathSequence`: the drawn weapon's `Sheathe`, then after it
    the wanted one's `Unsheathe`. The owner plays both at input; the server plays them to everyone else
    (`PlaySheathActionForEveryone`, the owner skipping, D49), sheathes at once (the weapon leaves the hand's use) and
    draws at the unsheathe's hand-off, timed from the montage asset (`UVCActionAnimSet::GetHandOffTime`, its
    `UVCAnimNotify_ItemHandOff`, else 40% of it; a dedicated server plays nothing). Dead or downed before the hand-off:
    still sheathed. The owner ignores the primary action while either montage plays. Both montages play in the main
    graphs' `UpperBodyAction` slot ("Animation" › Layers; G162), so a draw or a sheathe on the move keeps the legs
    walking or running.
  - **The visual's hand-off.** On every machine `UpdateEquipmentAttachments` seats a sheath's weapon where its montage
    has it until the hand-off (at the sheath while an unsheathe reaches for it, in the hand while a sheathe carries it
    back), else where the state says (`GetVisualAttachSocketForState` / `GetVisualAttachOffsetForState`); in the hand
    it takes the main hand's view mapping, and the bow's drawn grip as before. `UpdateSheathHandOff` re-seats each tick
    while a hand-off is pending and once after; `OnDrawnChanged` re-seats on a replicated change.
  - **Saves.** `FVCSnapshotEquipmentEntry::bDrawn`: a drawn weapon comes back drawn (no montage); an old save's
    main-hand weapon lands in its sheath, drawn (EquipmentPlugin maps it).
  - **NPCs** keep `HeldItem` in the hand (no sheaths); drawing on aggro is not built.
- **Progression.** `FVCProgressionStats { DungeonsCleared, BossesKilled }` replicated on `AVCPlayerState`
  (`AddDungeonCleared(bBossKilled)` on the authority, `OnProgressionChanged`). Layers above (VoxelWorldPOI's dungeon
  objective) push objective text to the controller; this plugin knows nothing of dungeons.
- **Saves.** `AVCPlayerState::ExportSaveState` / `ImportSaveState(FVCPlayerSaveState)`: items, progression, rest point,
  last transform, vitals, the player's map exploration (G271: a local player's from its world's map, a remote
  player's from what its client sent, `UVCMapExplorationComponent` on the controller, which also sends a saved mask back
  to the client, and the server map's edit overlays when they change and the client's edits are in step, G273's D193:
  a client's map draws overlays from its loaded chunks only, so the edits far from it show through the server's). `GetSaveKey()` strips the Null subsystem's per-session GUID, so a PIE player keeps one key; in the
  editor a PIE instance after the first adds `-PIE<n>` (`UVCLocalPlayer`'s login option, `AVCGameModeBase::InitNewPlayer`),
  so two PIE players do not share one entry.
  The engine drops the pawn before `Logout`, so the controller calls `CaptureAvatarState()` on unpossess and
  `PawnLeavingGame`; `AVCGameModeBase` broadcasts `OnPlayerLoggingIn` (before the first pawn) and `OnPlayerLoggingOut`.

## NPCs

`AVCNPCCharacterBase` defaults to `AVCNPCAIController` (`AutoPossessAI = PlacedInWorldOrSpawned`), walks at 300 uu/s on
`UVCMovementComponent`, and topples when it dies without a physics asset (`ToppleSeconds`). `bAIEnabled` false makes a
training dummy (`vox.SpawnDummy`).

The controller is a server-only state machine (`EVCNPCAIState`: idle, patrol, wander, chase, attack, return, flee, and
hold, keeping its distance from a lit torch it fears), no Behavior Tree and no navmesh. Perception is a Pawn-channel sphere overlap within `SightRadius` plus a Visibility line of sight; a lit
`ICGFLightBearerInterface` target is seen out to `SightRadius * LitTargetSightMultiplier` (1.5). Attacks activate
`Ability.Attack.Melee` on `AttackCooldown`. `DecideState` is a pure function over `FVCNPCAIDecisionInput` (tested).
Behaviour (`EVCNPCBehavior`: Hostile or Prey) and temperament (`EVCNPCTemperament`: Aggressive or Wary) live on the
pawn with `WanderRadius`, `PackRadius` and `Faction`; a hostile entering Chase alerts its pack. Movement follows waypoints
from an `IVCPathProvider`: `UVCVoxelPathProvider` over `UVoxelSurfaceNavigationSubsystem` by default
(`bUseVoxelNavigation`), a dungeon's grid provider in dungeons, straight lines without one; over the voxels a search
may take a few frames (below, "A path search over frames"). A stuck walker blocks the cells ahead for 8 s and plans again. `SetPatrolRoute` gives a loop; without one an NPC guards `SetLeashOrigin`.
`vc.AI.Enabled 0` freezes every NPC; `SetAIEnabled(false)` one. `SetWeatherHold(true)` (the weather plan's P5; the
surface spawner sets it in a storm for the entries that hide in them) turns a prey's roaming and patrolling into Idle
until it is lifted, a threat still making it flee; hostiles ignore it (`FVCNPCAIDecisionInput::bHoldsForWeather`,
`VoxelCharacter.AI.WeatherHold`).

### Bodies (the plan's P7)

Every NPC animates a skeletal body on its own `Mesh`. The static placeholders are gone; each run of
`Scripts/configure_surface_npcs.py` had stacked another on the creatures (G146).

- **The dungeon foe** wears the CR pack's Grian04 (on the Mannequin skeleton) and plays `ABP_VoxelCharacter` with the
  player's layers and action sets (its `ActionMontages` lists Unarmed and SwordShield). `HeldItem` names the item an NPC
  holds as the player would: its Equipment fragment's mesh on the hand (the fragment's bone, else `hand_r`, at its
  attach offset), its stance layer linked and its action set the NPC's unless `ActionSet` names one. The foe holds the
  iron sword in the sword-and-shield stance. `Scripts/configure_dungeon_enemies.py` builds it.
- **The animals** (the Animal Variety Pack, a content pack: the wolf and the doe) share `ABP_VCCreature`, a template
  AnimBP bound to no skeleton, on `UVCAnimInstance`. It plays the body's locomotion blend space by speed at
  `LocomotionPlayRate` (quicker past the run clip's own speed), an idle variant while the body stands (`bIdleVariant`:
  after the set's `IdleVariantAfter` seconds, for its `IdleVariantFor`, again after the same wait; the doe grazes, the
  wolf looks round), then the montage slot. The NPC's `UVCLocomotionAnimSet` names those assets, through
  `IVCAnimatedCharacter::GetAnimLocomotionSet`. The animal's `UVCActionAnimSet`, its Unarmed set, holds the bite (it
  lands at the montage's hit time), the hit reacts and the death. `Scripts/setup_creature_animation.py` builds the
  template, the blend spaces (idle, walk and run at the clips' own speeds: the wolf's 93 and 445 uu/s, the doe's 108 and
  574), the montages and the sets; `configure_surface_npcs.py` puts them on `BP_Wolf` and `BP_Deer`. A new animal is one
  entry in the first script and its creature Blueprint. The capsules fit the bodies (half-heights: the wolf 52, the doe
  78, the foe 94).
- **The budget.** An NPC's mesh is `USkeletalMeshComponentBudgeted`: the engine's Animation Budget Allocator ticks the
  NPCs' animation within `a.Budget.BudgetMs` of game thread (0.5, `Config/DefaultEngine.ini`). The less significant
  meshes (by distance to the view) tick less often and are interpolated between; one off screen does not tick. A world's
  allocator starts disabled, so the first NPC to play turns it on (`a.Budget.Enabled` is only a gate over every world's).
  A living NPC's mesh has no collision (the capsule is its collision; arrows and the melee sweep meet the capsule) and
  takes its bounds from the mesh's own: the physics asset's bodies would otherwise follow the pose every frame. A death
  that ragdolls gives back both.
- **Cost**, 48 wolves standing in view about 15 m away (the CSV profiler): with mesh collision 7.1 ms of game-thread
  animation; with none 3.0; with fixed bounds too 2.5; with the allocator at work, the NPCs' budgeted animation 1.1 ms at
  a 1 ms budget (every mesh ticked) and 0.52 ms at 0.5 (23 of the 48 a frame). `npc_bench.py` (wolves chasing a moving
  player, the game thread's median): at 48 NPCs 20.9 ms on `VoxelDemo` and 18.9 on the cubic world, against 29.6 and 24.1
  with the static placeholders; at 96, 24.1 and 19.2 against 43.0 and 27.3.

### NPCs at scale (G73, 2026-11-04)

What an NPC costs the game thread, and the three things that keep it down (three more for a player on the move: G125
below):

- **Perception at a random phase.** An NPC's first think falls at a random point of `PerceptionInterval` (0.25 s), so a
  group spawned together does not run its overlaps, line-of-sight traces and decisions in one frame every interval (96
  spawned at once: AI P99 7.8 → 4.4 ms).
- **No search again right after a partial route.** When the surface provider's route ends short of its goal
  (`UVCVoxelPathProvider::WasLastPathPartial`: out of reach, the search's budget or its sampling cap), the walker follows
  it and searches again after `PartialRepathSeconds` (1 s) at the earliest. A wolf that could not reach the player used
  to search again every time it reached the end of a partial route, each search the full budget.
- **Distant movement at a lower rate.** Once a second the controller sets its pawn's movement tick interval from the
  nearest player: every frame within `vc.AI.FarTickDistance` (4,000 uu), every `vc.AI.FarTickInterval` (0.05 s) beyond
  it, twice that past twice the distance; every frame while not on the ground. The movement integrates the longer step,
  so routes and speeds are unchanged; only how often a distant NPC's position updates.

`FVCNPCCost` counts the AI ticks, the path requests inside them and the movement ticks of pawns no player controls; the
game module's `vox.NPCBench` reads it per frame (`Scripts/qa/npc_bench.py`, `npc_bench_table.py`). Two scenarios at the
bench site (25000, 12000), each count in its own 20 s run after 3 s of warm-up, the before and after in one build
(temporary switches, adjacent runs), the means of two rounds, editor PIE at 2,874 × 1,358:

| NPCs (ambient: 36-84 m out, mostly wandering) | VoxelDemo: NPC ms / frame | Movement | Review_Cubic: NPC ms / frame |
|---|---|---|---|
| 12 | 1.12 → 0.78 | 0.98 → 0.64 | 1.01 → 0.68 |
| 24 | 1.85 → 1.32 | 1.62 → 1.11 | 1.56 → 1.13 |
| 48 | 3.47 → 2.40 | 3.05 → 2.01 | 2.86 → 2.26 |
| 96 | 6.75 → 4.51 | 5.79 → 3.60 | 5.98 → 4.21 |

Movement is about 85% of an NPC's cost (`UVCMovementComponent` sweeping against the voxel collision, 60-80 µs a pawn a
frame at every-frame rate), the AI about 10-15%, path searches 1-3% on average. The searches owned the hitches: in the
chase scenario (N wolves 4-21 m out chasing a player driven round a 12 m circle) the longest path request at 96 wolves
on the block world was 197-206 ms before (a full-budget search over cold block columns to a player the wolves could not
reach) and 1-5 ms after; the game thread's P99 there went from 51-73 ms to 32-35 ms. Navigation's own numbers:
VoxelWorlds `SURFACE_NAVIGATION.md`, "The search (G73)" and "Costs".

**On the move (G125, 2026-11-05).** A player crossing the land fast (the streaming bench's planet flight, 1,500 uu/s)
keeps a fresh population about it: at the demo table's density (VoxelWorldPOI `POI_SYSTEM.md` §12) about 9 creatures
alive, most 40-80 m out in the 20 Hz band. A movement tick there cost 120-190 µs: the engine's capsule sweeps against the
voxel trimesh (the floor sweep alone about 40 µs a call), our own pre-tick work 10-30 µs. Three changes:

- **One step a slow tick.** The movement cuts a tick longer than `MaxSimulationTimeStep` (0.05 s) into steps, each
  moving the capsule and sweeping for the floor, so a pawn ticked every 0.1 s did the work of two or three every-frame
  ticks and the far rate saved little. While a pawn ticks slowly its step spans the tick (the interval and a frame, at
  most 0.15 s); every frame its own step is back. Floor sweeps a tick: 1.3-1.7 → 1.0.
- **Resting at a slow rate.** A pawn on the ground with no route, idle or between wander legs (`WanderWaitMin`-`Max`),
  with no velocity, acceleration or launch pending, ticks its movement every `vc.AI.RestTickInterval` (0.5 s) wherever the
  players are: its tick only held it on its floor. The controller decides after its state's work, so a route, a threat or
  a hit found in a frame wakes the movement in the same frame (`SetComponentTickIntervalAndCooldown`). Resting ticks:
  21-37% of all movement ticks → 4-9%. `AVCNPCAIController::MovementTickInterval` is the decision (a pure function).
- **Chase searches at most every `ChaseRepathSeconds` (0.5 s).** A chaser searched again whenever its target was
  `RepathDistance` from the route's goal: a wolf after a player sprinting or flying past searched several times a second.
  Now one whose target moved waits `ChaseRepathSeconds` since its last such search (its route still leads where the
  target was); one whose route ran out searches at once. Chase searches on the flight: 125-299 a run → 35.

The flight (`Scripts/qa/npc_flight.py`: `PlanetTest`'s great circle with `vox.NPCBench observe` beside it, the clock at
noon), the change behind temporary switches in one build, three interleaved rounds; the NPCs' cost (movement, AI, path
requests, the spawner) in milliseconds per second of play, which compares runs the machine slowed with quick ones:

| Density (the table's) | NPCs alive | NPC ms / s | Movement ms / s | Movement ticks / NPC / s | Game thread P50 (ms) |
|---|---|---|---|---|---|
| 1x (0.333) | 4.1 | 14.4 → 11.8 | 7.7 → 6.1 | 12.4 → 9.9 | 23.6 → 21.3 |
| 3x (1, the demo's) | 9.2 | 37.0 → 32.7 | 21.7 → 18.0 | 20.8 → 15.9 | 22.7 → 23.0 |

The game thread's P50 at 3x is within the runs' noise of 1x's (19-26 ms either way); what is left of 3x's cost is per
creature (2.25 times as many alive), not the spawner's churn. The next lever is `vc.AI.FarTickInterval`: at 0.1 the flight's
movement at 3x is 19.0 → 14.4 ms/s (NPCs 34.7 → 29.0), at the price of a distant creature's position updating 10 times a
second (5 past 80 m), so it stays 0.05.

### A path search over frames (G281, 2026-11-24)

An NPC's search over the voxels runs within the surface navigation's search budget a frame (`voxel.Nav.SearchBudgetMs`,
2 ms for every search of the frame; VoxelWorlds `SURFACE_NAVIGATION.md`, "A search over frames"): `SetPathTo` begins it
through `UVCVoxelPathProvider::StartPath`, and one that ends within the budget is taken as before, in the same frame. A
search that goes on is the controller's `PendingPathHandle`; each tick, before its state's work, `PollPendingPath` asks
for it, and when it lands `ApplyPathResult` takes its route exactly as the search in one frame did (the partial route's
wait, the failure's 0.75 s, the straight line of a provider with no voxels). Meanwhile:

- the NPC keeps the route it has: a chaser repathing after its target walks the route toward where the target was, as it
  does between two searches (`ChaseRepathSeconds`); an NPC with no route (a chase's or a wander leg's start, a flight)
  stands where it is, as it stood in the frame its search ran;
- it begins no other search: `SetPathTo` asks for the one running, and the wander and flee states pick no new goal;
- the route starts where the pawn stood when the search began, a few frames back (at most three frames in the
  measurements below, a chaser's 300 uu/s about 30 uu);
- a new target, a new state, a new patrol route, the pawn's unpossession or a stuck walker's block drop the search
  (`ResetPath`, `UVCVoxelPathProvider::CancelPath`): its route would be for a plan the NPC no longer has.

The NPCs run on the server (a dedicated or a listen server alike); the budget is the server world's. On `VoxelDemo`'s
walk (two five-minute runs a side, the budget 0 and 2 by turns in one editor) 18 of 1,096 searches waited, 21 frames in
all, none longer than three frames, and the longest frame of a search went from 6.17 and 3.23 ms to 2.07 and 2.04.
`FVCNPCCost::PathSeconds` counts a search's first frame; the frames after it are the navigation subsystem's tick
(`FVoxelSurfaceNavCounters::SearchSeconds` counts them all). Test: `VoxelCharacter.AI.PathOverFrames` (the provider's
search at one node a frame gives `FindPath`'s route and partial flag).

## HUD and widgets

`AVCPlayerController` owns every player-facing widget; the widget classes come from the gameplay plugins
(`UHotbarWidget` in ItemInventoryPlugin) or this one, each a `TSubclassOf<UUserWidget>` property defaulting to the C++
class.

- Persistent (`CreatePersistentWidgets`): the hotbar, the interaction prompt (InteractionPlugin's
  `UInteractionPromptWidget`: the character's found and lost handlers pass the interaction point to
  `AVCPlayerController::ShowInteractionPrompt`, and the widget places itself just above that point on screen, or at
  50% / 70% of the viewport when the point is behind the camera; the controller sets no anchors for it), `UVCVitalsWidget` (health, stamina,
  breath, the `EDIT` cue, the torch, an objective line and a timed toast), the minimap, the aim reticle
  (`UVCReticleWidget`, centre-anchored: a dot and four ticks, shown while the pawn aims (`IsAiming`), the ticks closing
  with the owner's draw and the colour red over a hostile; C3), `UVCCarriedWeaponsWidget` just above the hotbar (one
  icon per carried weapon in the sheaths' order, the drawn one lit blue, the R / X hint; display only, rebound with the
  vitals to each possessed character; the equipment sheathing plan), and an optional clock
  (`ClockWidgetClass`; the demo uses WorldClockPlugin's widget, this plugin never reads the time).
- On demand: the inventory and equipment panels, the container screen, the item cursor, the world map
  (`ToggleWorldMapUI`), the pause menu
  (`IA_Pause`), the crafting panel and the campsite panel.
- Place widgets with anchors, alignment and padding; never `SetPositionInViewport` on a bottom-anchored widget. Check the
  HUD with `Shot showui` (plain `Shot` and Claudius' `pie_screenshot` omit UMG).

**Click-to-move** (`VCPlayerController_Items.cpp`). The held source (`EVCHeldSource`: None, Inventory, Equipment)
decides the operation: inventory to inventory `TrySwapSlots`; inventory to equipment `TryEquipFromInventory`;
equipment to inventory `TryUnequipToInventory`, then a swap to the clicked slot; equipment to equipment, the same
slot or a right click cancel. Slots under 9 are the hotbar, the rest the panel. `BindSlotClickDelegates` runs once,
after both panels exist (`bSlotDelegatesBound`). `CancelHeldState` clears the right visual and hides the cursor.

**The container screen** (`VCPlayerController_Container.cpp`, `UVCContainerWidget`; the vehicle system plan's P5a,
2026-12-21). The controller follows its pawn's inventory (from `SetPawn`). When that inventory says the server opened
a container to the player (`OnContainerOpened`), `OpenContainerUI` shows the container's panel on the left
(`UVCContainerWidget`: an `UInventoryPanelWidget` over the container's inventory, under a title of the container's
`DisplayName` and its filled and total slots, "Trunk  2 / 12") and the player's inventory panel on the right, with the
mouse free. The equipment panel is not shown; the plain inventory screen, the crafting panel and the campsite panel
close, and whatever was on the cursor goes back first. Esc and the inventory key close it (`CloseContainerUI(true)`:
the screen hides at once and the server is asked through the inventory's `RequestCloseContainer`); the inventory key
with a container open does not open the inventory screen on top. One screen is up at a time the other way round
too: opening the crafting panel, the campsite panel or the world map closes the container screen and asks the server
to close the container. A close by the server (`OnContainerClosed`: the
player walked away, the car moved) hides the screen and puts a held item back.

A click is decided by `VCItemClicks::Decide` (`UI/VCItemClicks.h`): a function of what is held, the slot clicked and
the two inventories that reads no world state, so it is tested without a screen; `ClickInventorySlot` carries the
decision out. Inside the player's own inventory the swap is as above. Across the two panels, and inside the container,
the held stack goes by the inventory's `TryTransferItem`: an empty slot takes it, an occupied one exchanges
(`ITEM_INVENTORY_SYSTEM.md`, "Containers"). Shift-click sends the clicked stack to the other side, wherever it fits;
the hotbar is the player's side. A double click uses an item of the player's own inventory only. Worn equipment goes
through the inventory first: held equipment clicked onto a container's slot is refused ("That cannot go in there"). A
move the server refuses says so in a toast (`VCItemClicks::RefusalText`: "No room", or "It is closed" for a request
that arrived after the container closed), only while the screen is open or within 2 seconds of its closing. Moves are
not predicted: the panels change when the server's slots arrive. Tests: `VoxelCharacter.ItemClicks.*` (the decisions,
the clicks carried out against two inventories, the screen opened and closed by the inventory's notices, the other
panels giving way to it and it to them). Esc and the screen's look are a hand pass: no headless test draws them.
**Maps.** The minimap and world map, the planet's tangent-plane minimap and globe, the marker registry and the
minimap's refill rule (G64): `MAP_UI_WIDGETS.md`.

## Multiplayer

| Data | Authority | Replication |
|---|---|---|
| Movement | Server (character movement) | Built-in prediction; sprint and swim-rise as saved-move flags; planet gravity recomputed on both sides; the server simulates a move no longer than the client did (the project's `p.NetServerMaxMoveDeltaTimeScalar=1`: at the engine's 1.75 a frame over 0.125 s walked the server's pawn further and was corrected, G240); a client's frame over 0.125 s is sent as several moves each under it, so the server's forced update after 0.25 s of silence and the move behind it no longer walk the server's pawn further than the client's (G337, `vc.Net.SplitLongFrames`); `vc.Net.TraceMoves` logs each move's inputs on both machines beside the corrections; no base a client cannot resolve (the terrain's collision) is replicated or named in a correction (G221, `vc.Net.ClearUnresolvableBase`) |
| Voxel edits, block breaks | Server (`Server_RequestVoxelModification`, `Server_BeginBlockBreak`) | Each edit's voxels to every client (G273): `UVoxelEditReplicationComponent` on the controller, a reliable client RPC per edit and the chunks a client lacks (a late join, a restart) nearest it first; the client writes the server's voxels (VoxelWorlds' `EDIT_LAYER.md`) and predicts only the cracks |
| Inventory, equipment | Server (the gameplay plugins' components on the pawn) | Their own replication |
| Attributes, effects, abilities | Server (ASC on the player state; an NPC's on the NPC) | GAS replication; prediction keys for activation |
| Progression | Server | `Progression` on the player state |
| View mode | The local player's machine; its rotation rule also the server's (`Server_SetFacesView`, G256) | Not replicated (G87); other machines draw third person |
| Action set | Server (the equipment) | Derived on every machine from the replicated equipment slots |
| Appearance | Server (`AVCPlayerState::ResolveAppearance`: the player's choice, the game mode's, the settings') | `Appearance` on the player state; every machine dresses the pawn; a dedicated server sets the body mesh only, read ahead (G321) |
| Action montages | The owner at input; the server for what it accepted | One unreliable multicast, skipped by the owner for its own actions (D49); the melee damage on the server at the montage's hit time; a draw let go too early stopped by a reliable multicast |
| The bow's draw and shot | Server (`UVCRangedAttackAbility`: the draw's time, the arrow used, the spawn) | The activation and the input release over the ability system component, in order; the owner's montages at input, the others' from the server |
| Arrows | Server (spawned there, no client prediction, D54) | A replicated actor: its flight, mesh and stuck state; hits and damage on the server |
| Facing while drawn | The owner and the server alike (`SetFacesAim`) | Through the movement: the server simulates the same turn from the client's moves |
| Water effects (splash, wake, sounds), the view under water | Each machine, from the pawn's replicated movement mode; the view on the local player's alone | Not replicated; nothing on a dedicated server |
| A dropped item's place at the water's surface | Server (`AWorldItem::SnapToGround`, the water through `UVCWaterSurfaceBridge`) | The item's `Rest` (location, rotation, up, floating); each machine with a view draws the bob about it |
| A dead body's float | Each machine, on its own ragdoll (`FVCRagdollBuoyancy`), the dedicated server included | Not replicated: the water is the same on every machine, and the pull toward the column the body met the water in keeps the copies together; a player's corpse then takes the server's frozen pose (next row) |
| A player's corpse's resting place | Server (its ragdoll, frozen when it settles) | `CorpsePose` on the body: each physics body's world transform, sent once; a client puts its copy there and freezes it (G204). A client's ragdoll before then waits for its terrain's collision under the body. An NPC's ten-second body is each machine's own |
| A strike: the hurt, the push, the knock-down and its seconds | Server (`UVCCombatComponent::ReceiveStrike`) | The hurt as any damage; the push through the movement (the server's launch, the owner's correction with the flight's bit, the others' replicated movement); `KnockDown` (the flag and the side) and `State.KnockedDown`; the fall and the get-up as unreliable action montages, the lying pose from the state where no fall played (D341) |
| A killing strike's throw | Server (`DeathPush`, set before the dead flag) | Replicated; each machine starts its own ragdoll with it, so a body killed at 80 km/h rests in a different place on each (G546) |
| Camera, input, edit mode, debug flight | Local | Not replicated |

## Console variables

`vc.*` groups: `vc.AI.*` (NPC AI), `vc.Buoyancy.Bodies` (dead bodies float), `vc.Anim.*` (the IK, pace and motion-matching switches, the trajectory tuning, the debug draw), `vc.Dig.*` (the cubic break times' scale, the highlight), `vc.Minimap.*` (the
minimap's refill stats), `vc.Move.*` (the player's movement table: the preset, one value, the print; `vc.Move.SwimSettingsOnEntry`, G314's A/B; `vc.Move.SwimSpeedAtOnce`, how a change of the speed multiplier reaches a swimmer, G322, D206), `vc.Net.TraceMoves` (every networked move's inputs on the client and the server, beside the corrections), `vc.Net.SplitLongFrames` (a client's frame over 0.125 s sent as several moves, G337), `vc.Net.MoveFlush` (the owner's pending moves sent before a dodge's request, D170), `vc.Net.ClearUnresolvableBase` (G221: 0 replicates the terrain's collision as the base, the engine's), `vc.UI.*` (NPC health bars). The Exec functions `GiveItem`, `SpawnWorldItem`
and `ToggleVoxelDebug` are on the controller and the character. Every name, default and meaning:
`Documentation/EDITOR_CONSOLE_GUIDE.md` §4 at the project root. The `vox.*` QA commands that drive this plugin's pawn
(`vox.TP`, `vox.AutoRun`, `vox.Fly`, `vox.Mine`, `vox.Chop`, `vox.EditMode`, `vox.Shoot`, ...) live in the game module.

## Tests

`VoxelCharacter.*` in `Private/Tests/` (and `VoxelCharacterAnimGraph`'s `Config.AnimGraphNodeModule`, G284: the module's
type, the node's class path and its redirect, the two Blueprints holding and compiling the node): AI, Anim, Camera,
Combat, Config, Cubic, Edit, EditMode, EquipmentLoop, Gather, Island, Map, NearClip, Plane, Planet, Progression, Respawn, Save, Spawn, StartingItems, Terrain, ViewMode, Water, WorldEdge; the weather's `Movement.WindPush`,
`Movement.WetLevel` and `AI.WeatherHold`; a search over frames' `AI.PathOverFrames` (G281); the bodies' `Appearance.*` (P6), `Anim.CreatureLocomotion` and
`NPC.BodyBudgetAndHeldItem` (P7); the gait table's `Movement.GaitTable`, `Movement.GaitTableApplied` and
`Movement.AimTurnEase` (the character refinement plan's C4), a dedicated server's join loads' `ServerJoinLoads.GatherJoinAssets`,
`.OnlyWhereNothingDraws` and `.DressesWithoutLoading` (G321), the swim's entry's `Movement.SwimSettingsOnAnyEntry` (G314), the swim's speed's `Water.SwimSpeed.Plane` and `.Planet` (G322), `Appearance.AttachCorrection` (C1), `Anim.StanceWeight` (C2)
and `Combat.AimCameraLocation` (C3); the bow's `Combat.LaunchAlongAimRay` and `Combat.Arrow.WindRule` (D83), the swing at the air's `Combat.Melee.HoldsMeleeWeapon` (G174), the guard's `Combat.Block.Rules` and
`Combat.Block.GuardTakesFrontHits` (D94), `Combat.Block.WaitsForAttackRecovery` (D172), `Movement.FacesViewOnServer` (G256), `Anim.AimRaise` (D76) and `Anim.StanceFade` (D85); the attack flow's
`Anim.RecoveryTime`, `Anim.AttackPressRule`, `Anim.AttackCombo` and `Combat.Melee.AcceptAttack` (D102-D107, G179); the sword moves'
`Anim.Sword.ComboTable`, `Anim.Sword.SecondaryPress` and `Combat.Melee.AcceptSecondary` (D166), `Anim.Sword.ChargeRule` and
`Combat.Melee.ChargedStrike` (D167), `Anim.Sword.RunAttackRule` and `Combat.Melee.RunAttack` (D168), `Anim.Sword.AirAttackRule` and `Combat.Melee.Plunge` (D169); the sheaths'
`EquipmentLoop.SheathSlots` (the three sheaths, a shield on the back drawn into the off hand with the sword, D95-D96), `SheathActionSet` (the set follows the drawn weapon, R and X, the snapshot's drawn state),
`SheathSaveEntry`, `SheathHandOffTime` and `SheathCarriedStrip` (the equipment sheathing plan's S2-S4); the state
machine's `Locomotion.ClipChoice`, `StanceWeight`, `SetChange` (L1), `States`, `Pace`, `Transitions`, `Instance` and
`Movement.GaitClipCaps` (L2). The feel is judged by hand on `/Game/PluginTesting/Tests/Character/CharacterTest`
(the plan's C0; `Scripts/setup_character_test.py` builds it: a flat floor with a measured lane, block steps and a ramp,
a shooting range and a kit that hands out every held item): the game module's `vox.Lane` runs the lane hands-free with
the foot slide per leg, `vox.Stop` measures a stop, `vox.FootSlide` the planted feet's drift; the QA rows are area F13.
The dodge and the roll (the sword moves plan's F): `Combat.Dodge.ChooseMove`, `.Cost`, `.Immunity`, `.CancelsSwing`,
`.AttackAfter` and `Movement.MontageCarriesCapsule`. The seated state's `Seat.*` (the vehicle plan's P3b; "Seated").
A strike's `Strike.*`, `Combat.NoAttackPowerTag`, `Combat.DeadCapsuleIgnoresBodies`, `Animation.KnockDownBySide`,
`Animation.GetUpFallsBack` and `Animation.KnockDownPlays` (the vehicle plan's P5c; "Struck, pushed and knocked down").
