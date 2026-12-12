"""The level data format (romfs level files), defined once here: generates include/level_format.h and packs
records for tools/pack_level.py. Every field is 4 bytes or a multiple, so the C structs have no padding.

Field types:
  f        float                 i       int32                   b        bool (int32)
  f2/f3    float[2]/[3]          imp     Impulse {speed, decel}  rng      Range {min, max}
  dif      float[3] (easy, normal, hard: DifficultyFloat)        rect     int32[4] (x, y, w, h)
  s32/s48/s64  NUL-padded string  attack  int32 index into the attack list (-1 none)
  enum:<Name>  int32 from the named enum's member list
"""
import struct

ENUMS = {
    "ChallengeType": ["DefeatEnemies", "DefeatEnemiesUsingAttack", "PerformActions", "LevelUnharmed", "LevelNoSpecial",
                      "LevelNoFallingInPit", "TossEnemiesInPit", "PlayerGrabbed", "HurtFrom", "TossBreak", "Count", "Invalid"],
    "PowerLevelUnlockType": ["None", "ExtraNP", "ExtraHP", "ExtraLife", "CharacterUnlock"],
    "BonusPowerLevelUnlockType": ["None", "SpecialAttackAir", "SpecialAttackDodge", "RadicalMode"],
    "DamageType": ["Normal", "Burn", "Freeze", "Electric", "Squished", "Spinning", "Hole", "RatKingGrab", "Dizzy", "Slip",
                   "PokeTrigger", "PokeDamage", "Stomach", "NoKO", "NoKOGrabAntic", "ParadoxCrystalFreeze"],
    "HitDirectionReaction": ["FacingDir", "InvFacingDir", "RelativeToPivot", "DisplacementDirection", "VictimBackwards",
                             "AlwaysLeft", "AlwaysRight"],
    "AttackerEffectType": ["None", "IsArmor", "IsArmorNoKO", "IsInvincible"],
    "SpawnStrategy": ["None", "Wait", "Fall", "FallInPlace", "FallInPlaceBlimp", "KnockdownInPlace", "RunIn", "RunInJumpKick",
                      "GroundPound", "KatanaDownStab", "MouserHooked", "RunInDynamite", "RunInCharge", "Jump", "RunInAttack",
                      "RunInShoot", "RunInWait", "WaitAndWalkInDownwards", "JumpToPosition", "JumpToPositionAndAttack",
                      "JumpThroughToPosition", "WaitAndAttack", "WaitAndWalkInDownwardsAndAttack", "RunInUpward",
                      "RunInBlockAndWait", "Appear", "MouserHopIn", "KunaiJumpThrow", "KunaiJumpToPositionThrow", "Billboard",
                      "KiteIn", "StoneWarriorJumpFromPit", "SpawnAnimWithCoordinator", "ChargeImmediateFromSpawn"],
    "SpawnShape": ["Sphere", "Rectangle"],
    "SpawnTrigger": ["CameraView", "PlayedAnimationInView", "CamBlockTrigger", "Custom"],
    "SpecificBehaviorType": ["None", "Retreat", "Jumper"],
    "TriggeredAt": ["Third", "Mid", "IgnoreWaypoints"],
    "AttackClass": ["AttackStats", "MeleeAttackStats", "EnemyAttackStats", "PlayerAttackStats", "ProjectileAttackStats"],
    "VehicleType": ["None", "CheapskateFoot", "CheapskatePlayer", "HoverCheapskateFoot", "HoverCheapskatePlayer"],
    "AutoScrollTypes": ["None", "AirHazard", "GroundHazard"],
    "RoomExitAction": ["Walk", "Run", "Jump"],
    "AutoScrollTransitionAxis": ["Horizontal", "Vertical"],
    "SurvivalWaveType": ["ModerateBattle", "HardBattle", "BossBattle", "FinalBossBattle"],
    "EasingDirection": ["InOut", "In", "Out"],
    "EasingType": ["Linear", "Sine", "Quadratic", "Cubic", "Quartic", "Quintic", "Elastic", "Bounce", "Back", "Step"],
    "EnemyKind": ["FootSoldier", "FootShortMelee", "FootKatana", "FootThrower", "FootBlocking", "Bebop", "FootAxe",
                  "FootBoomerang", "RoadkillRodney", "FootMotorcycle", "FootMotorcycleRider", "Rocksteady", "BuzzerLaser",
                  "BuzzerDynamite", "Tenderizer", "FootJetpack", "FootBow", "FootWhip", "RoadkillRodneyTurbo",
                  "Dirtbag", "Groundchuck", "FootKunai", "Mouser", "MotherMouser", "Rat", "RatKing",
                  "FootBallAndChain", "Knucklehead", "Tokka", "Rahzar", "Tempestra", "FootSpear", "FootLieutenant", "FootBlimp", "Wingnut",
                  "FootGuandao", "FootArbalest", "FootElite", "Leatherhead",
                  "MouserModel3", "Metalhead", "Triceraton", "TriceratonEnforcer", "Zorax",
                  "Servibot", "Baxter", "FootDynamite", "StoneWarrior", "StoneWarriorGrenadier", "GeneralTraag",
                  "ChromeDome", "PizzaMonster", "Slash", "Krang", "KrangTorso", "Shredder", "StatueOfTyranny", "SuperShredder",
                  "FootBaton", "FootTorch", "FootHammer", "RoadkillRodneySurvival", "ParadoxShredder"],
    # (XNA's CurveContinuity and CurveLoopType: a ParisCurve's)
    "CurveContinuity": ["Smooth", "Step"],
    "CurveLoopType": ["Constant", "Cycle", "CycleOffset", "Oscillate", "Linear"],
    "UTurnMovementTypes": ["None", "Upward", "Downward"],
    "PickupKind": ["Pizza", "PartyPizza", "ScorePickup", "CameoPickup", "SideMissionCollectible", "StatusEffectPizza",
                   "BoxPickup", "Pickup", "FlyingPizza", "CrystalShardPickup"],
    "AttackTargetType": ["PlayersAndEnemies", "Enemies", "Players", "NotSet"],
    "BreakableDeathState": ["None", "PreDeath", "Death", "PostDeath"],
    "ShadowTypes": ["LevelDefault", "Silhouette", "Blob", "Reticle", "None"],
    "HowToPlayEventType": ["PlayerInput", "PlayerMovement", "Wait", "MagnetizeEnemies", "PlayerAttackAlwaysHitEnable"],
}

# Flags and difficulties are packed as bit masks.
DAMAGE_FLAGS = {"None": 0, "AlwaysHurt": 1, "CustomHurt": 2, "NoImmediateDamage": 4}
WAVE_DIFFICULTY = {"None": 0, "One": 1, "TwoOrThree": 2, "FourOrMore": 4, "All": 7}

ATTACK_FIELDS = [
    ("name", "Name", "s48"),
    ("anim", "Anim", "s48"), ("animLoop", "AnimLoop", "s48"), ("animRecovery", "AnimRecovery", "s48"),
    ("cls", "@class", "enum:AttackClass"),
    ("attackerEffect", "AttackerEffect", "enum:AttackerEffectType"),
    ("damageType", "DamageType", "enum:DamageType"),
    ("hitDirectionType", "HitDirectionType", "enum:HitDirectionReaction"),
    ("damageProperties", "DamageProperties", "flags:DAMAGE_FLAGS"),
    ("nextMovingAttack", "NextMovingAttackName", "attack"),
    ("nextStationaryAttack", "NextStationaryAttackName", "attack"),
    ("projectileAttack", "ProjectileAttackName", "attack"),
    ("attackerVerticalImpulseOnHit", "AttackerVerticalImpulseOnHit", "f"),
    ("attackerHorizontalSpeedFactorOnHit", "AttackerHorizontalSpeedFactorOnHit", "f"),
    ("damage", "Damage", "f"), ("damagePlayer", "DamagePlayer", "f"), ("damageMutationFallback", "DamageMutationFallback", "f"),
    ("hurtDuration", "HurtDuration", "f"),
    ("pushbackImpulse", "PushbackImpulse", "imp"),
    ("freezeDuration", "FreezeDuration", "f"),
    ("multiHitCount", "MultiHitCount", "i"), ("multiHitDelay", "MultiHitDelay", "f"),
    ("knockdownHorizontalImpulse", "KnockdownHorizontalImpulse", "imp"),
    ("knockdownVerticalImpulse", "KnockdownVerticalImpulse", "imp"),
    ("knockdownGroundBounceFactor", "KnockdownGroundBounceFactor", "f"),
    ("knockdownGroundHorizontalBounceOverride", "KnockdownGroundHorizontalBounceOverride", "imp"),
    ("knockdownGroundVerticalBounceOverride", "KnockdownGroundVerticalBounceOverride", "imp"),
    ("knockdownVerticalRepositionHeight", "KnockdownVerticalRepositionHeight", "f"),
    ("depth", "Depth", "rng"),
    ("cameraShakeIntensity", "CameraShakeIntensity", "f2"), ("cameraShakeDuration", "CameraShakeDuration", "f"),
    ("multiHitInfinite", "MultiHitInfinite", "b"), ("multiHitBossOnly", "MultiHitBossOnly", "b"),
    ("isShieldBreaker", "IsShieldBreaker", "b"), ("isKnockdown", "IsKnockdown", "b"),
    ("isKnockdownThrown", "IsKnockdownThrown", "b"), ("isLauncher", "IsLauncher", "b"),
    ("canBeBlocked", "CanBeBlocked", "b"), ("isHeavyHit", "IsHeavyHit", "b"),
    ("homingRadius", "HomingRadius", "f"), ("homingLength", "HomingLength", "f"),
    ("displacement", "Displacement", "imp"),
    ("keepCurrentSpeedDuringAntic", "KeepCurrentSpeedDuringAntic", "b"),
    ("displacementStopOnImpact", "DisplacementStopOnImpact", "b"),
    ("shouldChangeTargetOnStart", "ShouldChangeTargetOnStart", "b"), ("shouldFaceTarget", "ShouldFaceTarget", "b"),
    ("dizzyDuration", "DizzyDuration", "f"), ("canInitiateGrab", "CanInitiateGrab", "b"),
    ("isCancelable", "IsCancelable", "b"), ("isUsingNinjaPower", "IsUsingNinjaPower", "b"),
    ("vacuumRadius", "VacuumRadius", "f"), ("vacuumForce", "VacuumForce", "f"),
    ("isJumpCancellable", "IsJumpCancellable", "b"),
    ("projectilePath", "ProjectilePath", "s64"),
    ("projAcceleration", "Acceleration", "f3"), ("projSpeed", "Speed", "f3"), ("projMaxSpeed", "MaxSpeed", "f3"),
    ("applyGameGravityAndMaxSpeed", "ApplyGameGravityAndMaxSpeed", "b"),
    ("isProjectileDirFromMaxSpeed", "IsProjectileDirFromMaxSpeed", "b"),
    ("canFriendlyFire", "CanFriendlyFire", "b"), ("canHurtOwner", "CanHurtOwner", "b"),
]

# A ParisCurve's key (XNA's CurveKey)
CURVE_KEY_FIELDS = [
    ("position", "Position", "f"), ("value", "Value", "f"), ("tangentIn", "TangentIn", "f"),
    ("tangentOut", "TangentOut", "f"), ("continuity", "Continuity", "enum:CurveContinuity"),
]
CURVE_MAX_KEYS = 4
# FootBlimp.BlimpSpawnerAction: a rider (its pool) and its drop delay
BLIMP_SPAWN_FIELDS = [("pool", "@pool", "i"), ("delayRange", "DelayRange", "rng")]
BLIMP_MAX_SPAWNS = 8
# LeatherheadFrogCoasterDrop: what a frog coaster throws (its pool), after so many loops, at most at this boss health
FROG_DROP_FIELDS = [("pool", "@pool", "i"), ("loopCountRequirement", "LoopCountRequirement", "i"),
                    ("healthRatioRequirement", "HealthRatioRequirement", "f")]
FROG_MAX_DROPS = 8
# The stage's exotic objects (LvlObject.data indexes these): LeatherheadTrap, LeatherheadFrogCoaster
EXOTIC_FIELDS = [
    ("animSet", "@animSet", "s96"), ("faceRightOnStart", "FaceRightOnStart", "b"),
    ("renderPriority", "@renderPriority", "s32"),  # (drawing) its render priority's layer
    # LeatherheadTrap: a hole Leatherhead burrows into, opening and closing
    ("startOpen", "StartOpen", "b"), ("openAnim", "@openAnim", "s32"), ("openingAnim", "@openingAnim", "s32"),
    ("closingAnim", "@closingAnim", "s32"), ("closedAnim", "@closedAnim", "s32"),
    # LeatherheadFrogCoaster: a roller coaster car passing behind the fight now and then, throwing in its drops
    ("waitDuration", "WaitDuration", "rng"), ("moveStartSpeed", "MoveStartSpeed", "f"), ("moveMaxSpeed", "MoveMaxSpeed", "f"),
    ("moveAcceleration", "MoveAcceleration", "f"), ("throwHeightOffset", "ThrowHeightOffset", "i"),
    ("throwAcceleration", "ThrowAcceleration", "f3"), ("throwSpeed", "ThrowSpeed", "f3"),
    ("throwMaxSpeed", "ThrowMaxSpeed", "f3"), ("idleAnim", "@idleAnim", "s32"), ("preThrowAnim", "@preThrowAnim", "s32"),
    ("throwAnim", "@throwAnim", "s32"), ("postThrowAnim", "@postThrowAnim", "s32"),
    ("dropCount", "@dropCount", "i"), ("drops", "@drops", f"arr:LvlFrogDrop:{FROG_MAX_DROPS}"),
    # VacuumPortal: the wave's enemies (that can be) knocked within its reach get sucked in
    ("reach", "Reach", "f"), ("scalingStartReach", "ScalingStartReach", "f"), ("dieReach", "DieReach", "f"),
    ("portalSuckOffset", "PortalSuckOffset", "f3"), ("suckMinScale", "SuckMinScale", "f"), ("suckInSpeed", "SuckInSpeed", "f"),
    # MouserFactory: a conveyor of hooks; now and then a mouser hangs from one, dropped every so often
    ("size", "Size", "i"), ("speed", "Speed", "f"), ("spacing", "Spacing", "f"), ("moveRight", "MoveRight", "b"),
    ("spawnChance", "SpawnChance", "f"), ("dropDelay", "DropDelay", "rng"),
    ("activeSpawnAmountMax", "ActiveSpawnAmountMax", "i"), ("spawnAmountMax", "SpawnAmountMax", "i"),
    ("addMousersToCurrentWave", "AddMousersToCurrentWave", "b"), ("blockWaveCompletion", "BlockWaveCompletion", "b"),
    ("mouserSpawnOffset", "MouserSpawnOffset", "f2"), ("mouserPool", "@mouserPool", "i"),
    ("mouserSpawnRenderPriority", "MouserSpawnRenderPriority", "s32"),
    ("gearLeftAnimation", "GearLeftAnimation", "s32"), ("gearRightAnimation", "GearRightAnimation", "s32"),
    ("conveyorAnimation", "ConveyorAnimation", "s32"), ("hookAnimation", "HookAnimation", "s32"),
    ("hookPositionTopY", "HookPositionTopY", "f"), ("hookPositionBottomY", "HookPositionBottomY", "f"),
    ("hookDistanceIntoGearSprite", "HookDistanceIntoGearSprite", "f"),
]

# Character class settings shared by players and enemies (CharClass in source/character.h).
CHAR_FIELDS = [
    ("gravityAcceleration", "GravityAcceleration", "f"), ("gravityMaxSpeed", "GravityMaxSpeed", "f"),
    ("jumpGravityAcceleration", "JumpGravityAcceleration", "f"),
    ("walkSpeed", "WalkSpeed", "f"), ("walkAcceleration", "WalkAcceleration", "f"),
    ("runSpeed", "RunSpeed", "f"), ("runAcceleration", "RunAcceleration", "f"),
    ("idleAnim", "IdleAnim", "s32"), ("runAnim", "RunAnim", "s32"), ("turnAnim", "TurnAnim", "s32"),
    ("collisionBox", "CollisionBox", "rect"),
    ("cameraMarginX", "CollisionCameraBoundsOffsetHorizontal", "i"),
    ("cameraMarginY", "CollisionCameraBoundsOffsetVertical", "i"),
    ("vulnerabilityBoxDepth", "VulnerabilityBoxDepth", "rng"),
    ("maxHP", "MaxHP", "i"),
    ("flashOnHurt", "FlashOnHurt", "b"), ("shakeOnHurt", "ShakeOnHurt", "b"), ("canKnockdown", "CanKnockdown", "b"),
    ("knockdownGrantInvulnerability", "KnockdownGrantInvulnerability", "b"), ("canBeGrabbed", "CanBeGrabbed", "b"),
    ("canGrab", "CanGrab", "b"), ("applyPushbackOnKO", "ApplyPushbackOnKO", "b"),
    ("canCollideWithCamera", "CanCollideWithCamera", "b"), ("hasPermanentArmor", "HasPermanentArmor", "b"),
    ("knockdownThreshold", "KnockdownThreshold", "i"), ("juggleHitLimit", "JuggleHitLimit", "i"),
    ("knockdownImpulseScale", "KnockdownImpulseScale", "f"),
    ("knockdownPostRecoveryIgnoreDuration", "KnockdownPostRecoveryIgnoreDuration", "f"),
    ("pushbackSpeedFactor", "PushbackSpeedFactor", "f"), ("hurtDurationFactor", "HurtDurationFactor", "f"),
    ("hitSparkWallOffsetZ", "HitSparkWallOffsetZ", "f"),
    ("groundHorizontalBounce", "GroundHorizontalBounce", "imp"), ("groundVerticalBounce", "GroundVerticalBounce", "imp"),
    ("thrownBounceHorizontalBounce", "ThrownBounceHorizontalBounce", "imp"),
    ("thrownBounceVerticalBounce", "ThrownBounceVerticalBounce", "imp"),
    ("grabReach", "GrabReach", "f2"), ("grabZone", "GrabZone", "f2"), ("grabVictimOffset", "GrabVictimOffset", "f2"),
    ("preDeathDuration", "PreDeathDuration", "f"),
    ("hasPreDeathFX", "@hasPreDeathFX", "b"), ("hasDeathFX", "@hasDeathFX", "b"),
    ("preDeathFXPath", "PreDeathFXPath", "s48"), ("preDeathFXInheritFlip", "PreDeathFXInheritFlip", "b"),
    ("deathFXPath", "DeathFXPath", "s48"), ("deathFXInheritFlip", "DeathFXInheritFlip", "b"),
    ("hurtSound", "HurtSound", "s48"), ("knockdownSound", "KnockdownSound", "s48"), ("bounceSound", "BounceSound", "s48"),
    ("deathSound", "DeathSound", "s48"), ("blockSound", "BlockSound", "s48"),
    ("height", "Height", "f"),
    # The autoscroll stages': riding (VehicleStartingType) and scrolling along without a ride
    ("ignoreAutoScrollWithoutVehicle", "IgnoreAutoScrollWithoutVehicle", "b"),
    ("vehicleStartingType", "VehicleStartingType", "enum:VehicleType"),
    ("vehicleRunStartAnim", "VehicleRunStartAnim", "s32"), ("vehicleRunAnim", "VehicleRunAnim", "s32"),
    ("vehicleRunToIdleAnim", "VehicleRunToIdleAnim", "s32"),
]

# An enemy instance (Enemy, EnemySpawn and its Foot subclass), with its class settings.
ENEMY_FIELDS = [
    ("kind", "@kind", "enum:EnemyKind"),
    ("boss", "@boss", "i"),  # index into the level's LvlBoss table (-1: not a boss)
    # The weapon animator (Character's equipment animator): its set ("" for none) and animation pairs.
    ("equipmentAnimSet", "@equipmentAnimSet", "s96"),
    ("firstEquipPair", "@firstEquipPair", "i"), ("equipPairCount", "@equipPairCount", "i"),
    ("animSet", "AnimationSet", "s96"),
    ("shaderPaletteIndex", "ShaderPaletteIndex", "i"),
    ("faceRightOnStart", "FaceRightOnStart", "b"),
    # Enemy
    ("canKnockdownBounce", "CanKnockdownBounce", "b"), ("alwaysFaceTargetDist", "AlwaysFaceTargetDist", "f"),
    ("attackCooldownInitial", "AttackCooldownInitial", "dif"), ("attackCooldown", "AttackCooldown", "dif"),
    ("juggleImpulseZ", "JuggleImpulseZ", "f"),
    ("shoulderThrownDisplacement", "ShoulderThrownDisplacement", "f3"),
    ("flingSlammedDisplacement", "FlingSlammedDisplacement", "f3"),
    ("suplexedDisplacement", "SuplexedDisplacement", "f3"),
    ("getUpDelay", "GetUpDelay", "f"), ("attackReachExtensionX", "AttackReachExtensionX", "f"),
    ("grabWeaknessHPThreshold", "GrabWeaknessHPThreshold", "i"),
    ("jumpVerticalSpeed", "JumpVerticalSpeed", "f"), ("jumpHorizontalImpulse", "JumpHorizontalImpulse", "imp"),
    ("avoidCounterNoticeDelayRange", "AvoidCounterNoticeDelayRange", "rng"),
    ("avoidCounterIgnoreDelayRange", "AvoidCounterIgnoreDelayRange", "rng"),
    ("hasBigDust", "HasBigDust", "b"),
    ("walkAnim", "WalkAnim", "s32"), ("jumpAnticAnim", "JumpAnticAnim", "s32"), ("jumpUpAnim", "JumpUpAnim", "s32"),
    ("jumpPeakAnim", "JumpPeakAnim", "s32"), ("jumpFallAnim", "JumpFallAnim", "s32"), ("landAnim", "LandAnim", "s32"),
    ("shoulderThrownAnim", "ShoulderThrownAnim", "s32"), ("knockdownAscendingAnim", "KnockdownAscendingAnim", "s32"),
    ("knockdownDescendingAnim", "KnockdownDescendingAnim", "s32"), ("knockdownBounceAnim", "KnockdownBounceAnim", "s32"),
    ("flingSlammedAnim", "FlingSlammedAnim", "s32"), ("flingTossedAnim", "FlingTossedAnim", "s32"),
    ("suplexedAnim", "SuplexedAnim", "s32"), ("heldAnim", "HeldAnim", "s32"), ("hitstunAnim", "HitstunAnim", "s32"),
    ("wallSplatAnim", "WallSplatAnim", "s32"), ("getUpAnim", "GetUpAnim", "s32"), ("downAnim", "DownAnim", "s32"),
    ("koAnim", "KOAnim", "s32"), ("slipAnim", "SlipAnim", "s32"),
    ("grabReactionPushAwayAnim", "GrabReactionPushAwayAnim", "s32"),
    ("wallSplatSound", "WallSplatSound", "s48"), ("downSound", "DownSound", "s48"), ("landSound", "LandSound", "s48"),
    ("scoreReward", "ScoreReward", "i"),
    # EnemySpawn
    ("trigger", "Trigger", "enum:SpawnTrigger"), ("strategy", "Strategy", "enum:SpawnStrategy"),
    ("canBeGrabbedWhenSpawning", "CanBeGrabbedWhenSpawning", "b"), ("runInUseWalkSpeed", "RunInUseWalkSpeed", "b"),
    ("runInOffscreenDistance", "RunInOffscreenDistance", "f"),
    ("runInAnimOverride", "RunInAnimOverride", "s32"), ("runInWaitAnimOverride", "RunInWaitAnimOverride", "s32"),
    ("spawnAnimation", "SpawnAnimation", "s32"), ("postWalkInDownwardsAnimation", "PostWalkInDownwardsAnimation", "s32"),
    ("jumpThroughJumpAnimation", "JumpThroughJumpAnimation", "s32"),
    ("jumpThroughLandAnimation", "JumpThroughLandAnimation", "s32"), ("appearAnimation", "AppearAnimation", "s32"),
    ("canAcquireGrabSlot", "CanAcquireGrabSlot", "b"), ("weightAttack", "WeightAttack", "i"), ("weightGrab", "WeightGrab", "i"),
    ("grabDuration", "GrabDuration", "f"),
    ("retreatHorizontalImpulse", "RetreatHorizontalImpulse", "imp"), ("retreatVerticalSpeed", "RetreatVerticalSpeed", "f"),
    ("distanceCheckTime", "DistanceCheckTime", "rng"), ("maxConsecutiveAttacks", "MaxConsecutiveAttacks", "i"),
    ("specificBehavior", "SpecificBehavior", "enum:SpecificBehaviorType"), ("jumpKickChance", "JumpKickChance", "f"),
    ("runInDistance", "RunInDistance", "f"), ("blockingWaitToFaceDuration", "BlockingWaitToFaceDuration", "dif"),
    ("runInDistanceInstance", "RunInDistanceInstance", "f"), ("runInWaitTime", "RunInWaitTime", "f"),
    ("waitAndWalkInDownwardsDistance", "WaitAndWalkInDownwardsDistance", "f"),
    ("jumpToPositionAngleVertical", "JumpToPositionAngleVertical", "f"),
    ("jumpToPositionAngleHorizontal", "JumpToPositionAngleHorizontal", "f"),
    ("jumpToPositionSpeed", "JumpToPositionSpeed", "f"),
    ("groundPoundInitialSpeed", "GroundPoundInitialSpeed", "f"), ("groundPoundAcceleration", "GroundPoundAcceleration", "f"),
    ("groundPoundInitialHeight", "GroundPoundInitialHeight", "f"), ("groundPoundMaxSpeed", "GroundPoundMaxSpeed", "f"),
    ("groundPoundZone", "GroundPoundZone", "rect"),
    ("runInJumpKickDistance", "RunInJumpKickDistance", "f"),
    ("jumpKickHorizontalImpulse", "JumpKickHorizontalImpulse", "imp"), ("jumpKickVerticalSpeed", "JumpKickVerticalSpeed", "f"),
    ("counterAttackChance", "CounterAttackChance", "f"), ("opportunityAttackChance", "OpportunityAttackChance", "dif"),
    ("attackCooldownMinAfterBuzz", "AttackCooldownMinAfterBuzz", "rng"),
    ("grabAnim", "GrabAnim", "s32"), ("grabOverlayAnim", "GrabOverlayAnim", "s32"), ("deathAnim", "DeathAnim", "s32"),
    ("blockStartAnim", "BlockStartAnim", "s32"), ("blockLoopAnim", "BlockLoopAnim", "s32"), ("blockEndAnim", "BlockEndAnim", "s32"),
    ("grabOverlayOffset", "GrabOverlayOffset", "f3"),
    ("useAttackReachFurthestInsideCombatBounds", "UseAttackReachFurthestInsideCombatBounds", "b"),
    # FootThrower: what it carries and throws (pool index of ThrowablePath; -1 for other enemies)
    ("runInBlockAndWaitDuration", "RunInBlockAndWaitDuration", "f"),
    # FootKatana: the jump stab
    ("jumpStabDistance", "JumpStabDistance", "rng"), ("jumpStabDistanceToTimeRatio", "JumpStabDistanceToTimeRatio", "f2"),
    ("jumpStabAttackDistance", "JumpStabAttackDistance", "f"), ("jumpStabLandingDuration", "JumpStabLandingDuration", "f"),
    ("runInDownStabDistance", "RunInDownStabDistance", "f"),
    ("runInDownStabDistanceInstance", "RunInDownStabDistanceInstance", "f"),
    ("throwablePool", "@throwablePool", "i"), ("throwRange", "ThrowRange", "i"),
    ("throwHorizontalSpeed", "ThrowHorizontalSpeed", "f"), ("throwVerticalSpeed", "ThrowVerticalSpeed", "f"),
    ("throwableSpawnOffset", "ThrowableSpawnOffset", "f3"), ("throwableUseGravity", "ThrowableUseGravity", "b"),
    ("throwAttack", "ThrowAttackName", "attack"),
    ("idleHoldAnim", "IdleHoldAnim", "s32"), ("walkHoldAnim", "WalkHoldAnim", "s32"), ("runHoldAnim", "RunHoldAnim", "s32"),
    # FootAxe
    ("anticDuration", "AnticDuration", "f"), ("interruptHurtToAttackChance", "InterruptHurtToAttackChance", "f"),
    # FootBoomerang: how far it throws (it keeps at least the minimum away to throw)
    ("boomerangRange", "BoomerangRange", "rng"),
    # RoadkillRodney: its lasso grab (and how it reels the player in) and its melee loop
    ("specialAttack", "@specialAttack", "attack"),  # (RoadkillRodneyLassoGrab, FootWhipGrabAttack)
    ("specialAttack2", "@specialAttack2", "attack"),  # (RoadkillRodneyTurboGrenadeDrop)
    ("lassoGrabRange", "LassoGrabRange", "rng"), ("lassoGrabHeight", "LassoGrabHeight", "f"),
    ("lassoGrabDamageDelay", "LassoGrabDamageDelay", "f"), ("lassoGrabDamageRepetitions", "LassoGrabDamageRepetitions", "i"),
    ("lassoGrabMissDuration", "LassoGrabMissDuration", "f"), ("attackAnimationLoopCount", "AttackAnimationLoopCount", "i"),
    ("postAttackIdleDuration", "PostAttackIdleDuration", "f"), ("snapToPositionSpeed", "SnapToPositionSpeed", "f"),
    ("pushbackVerticalSpeed", "PushbackVerticalSpeed", "f"),
    # FootMotorcycle (its specialAttack: the explosion) and FootMotorcycleRider
    ("explosionRadius", "ExplosionRadius", "f"), ("dustFXOffset", "DustFXOffset", "f3"),
    ("slidingDeceleration", "SlidingDeceleration", "f"), ("attackStartOffset", "AttackStartOffset", "f"),
    ("slideAnim", "@slideAnim", "s32"), ("riderPool", "@riderPool", "i"), ("riderSpawnOffset", "RiderSpawnOffset", "f3"),
    ("attackDelay", "AttackDelay", "f"), ("aimAtPlayer", "AimAtPlayer", "b"),
    ("attackOnceAndDisappear", "AttackOnceAndDisappear", "b"),
    ("extraAttackSpeedStart", "ExtraAttackSpeedStart", "f"), ("extraAttackSpeedIncrease", "ExtraAttackSpeedIncrease", "f"),
    ("extraAttackSpeedMax", "ExtraAttackSpeedMax", "f"),
    ("cooldownSpeedFactorStart", "CooldownSpeedFactorStart", "f"),
    ("cooldownSpeedFactorIncrease", "CooldownSpeedFactorIncrease", "f"),
    ("cooldownSpeedFactorMax", "CooldownSpeedFactorMax", "f"), ("boundsY", "BoundsY", "rng"),
    ("laneCount", "@laneCount", "i"),  # (LanesY: none on the stages ported; only how many, for the assert)
    ("ignoreToken", "IgnoreToken", "b"),
    ("rollSoundLoop", "RollSoundLoop", "s48"), ("explodeSound", "ExplodeSound", "s48"),
    ("wheelieDustFXPath", "WheelieDustFXPath", "s48"),
    ("riderSpawnHorizontalSpeed", "RiderSpawnHorizontalSpeed", "f"), ("riderSpawnVerticalSpeed", "RiderSpawnVerticalSpeed", "f"),
    # Buzzer (BuzzerLaser: its burst of shots; BuzzerDynamite: how close it drops its dynamite)
    ("flyHeight", "FlyHeight", "f"), ("motionRange", "MotionRange", "f"), ("motionSpeed", "MotionSpeed", "f"),
    ("uturnMovementType", "UTurnMovementType", "enum:UTurnMovementTypes"),
    ("uturnStartOffset", "UTurnStartOffset", "f"), ("uturnExtraStartOffset", "UTurnExtraStartOffset", "f"),
    ("uturnForwardDuration", "UTurnForwardDuration", "f"), ("uturnForwardAcceleration", "UTurnForwardAcceleration", "f"),
    ("uturnForwardSpeed", "UTurnForwardSpeed", "f"),
    ("uturnDiagonalAcceleration", "UTurnDiagonalAcceleration", "f"), ("uturnDiagonalSpeed", "UTurnDiagonalSpeed", "f"),
    ("uturnDiagonalDuration", "UTurnDiagonalDuration", "f"), ("uturnReverseDuration", "UTurnReverseDuration", "f"),
    ("uturnReverseDisplacementX", "UTurnReverseDisplacementX", "f"),
    ("uturnReverseDisplacementY", "UTurnReverseDisplacementY", "f"),
    ("uturnEscapeAcceleration", "UTurnEscapeAcceleration", "f"), ("uturnEscapeSpeed", "UTurnEscapeSpeed", "f"),
    ("projectileDelay", "ProjectileDelay", "f"), ("projectileCount", "ProjectileCount", "i"),
    ("shootSound", "ShootSound", "s48"), ("attackTriggerRange", "AttackTriggerRange", "f"),
    # FootJetpack (FlyHeight and AttackTriggerRange: above)
    ("attackFlyHeight", "AttackFlyHeight", "f"), ("attackSpeedX", "AttackSpeedX", "f"),
    ("attackDecelerationX", "AttackDecelerationX", "f"), ("attackStartSpeedZ", "AttackStartSpeedZ", "f"),
    ("attackMaxSpeedZ", "AttackMaxSpeedZ", "f"), ("attackAccelerationZ", "AttackAccelerationZ", "f"),
    ("attackShotCount", "AttackShotCount", "i"), ("seekMovementAngleSpread", "SeekMovementAngleSpread", "rng"),
    ("idleOrbitAngularSpeed", "IdleOrbitAngularSpeed", "f"), ("idleOrbitMaxRadius", "IdleOrbitMaxRadius", "f"),
    ("idleOrbitRadiusGrowthSpeed", "IdleOrbitRadiusGrowthSpeed", "f"),
    # FootBow: shots before it leaves, and how long it waits first
    ("shotsToFire", "ShotsToFire", "i"), ("exitArenaDelay", "ExitArenaDelay", "f"),
    # FootWhip: its grab (the hold's damage, the miss)
    ("whipGrabDamageDelay", "WhipGrabDamageDelay", "f"), ("whipGrabDamageRepetitions", "WhipGrabDamageRepetitions", "i"),
    ("whipGrabMissDuration", "WhipGrabMissDuration", "f"),
    # RoadkillRodneyTurbo: its grenades
    ("grenadeDropDelay", "GrenadeDropDelay", "rng"), ("grenadeCount", "GrenadeCount", "i"),
    # FootKunai: its kunai throw (specialAttack): when it throws in each jump, how often it picks it, the run-in jump
    ("kunaiThrowAttackDelayAfterJump", "KunaiThrowAttackDelayAfterJump", "f"),
    ("kunaiThrowAttackDelayAfterRunInJump", "KunaiThrowAttackDelayAfterRunInJump", "f"),
    ("kunaiThrowAttackDelayAfterJumpToPosition", "KunaiThrowAttackDelayAfterJumpToPosition", "f"),
    ("weightThrow", "WeightThrow", "i"), ("runInJumpThrowDistance", "RunInJumpThrowDistance", "f"),
    ("runInJumpThrowDistanceInstance", "RunInJumpThrowDistanceInstance", "f"),
    ("jumpThrowDistanceToTimeRatio", "JumpThrowDistanceToTimeRatio", "f2"), ("projectileAnimPrefix", "ProjectileAnimPrefix", "s32"),
    # JumperGrabber (Mouser, MotherMouser, Rat): its jump attack and bite grab (specialAttack: the charge,
    # specialAttack2: the grab)
    ("attackDistanceToTimeRatio", "AttackDistanceToTimeRatio", "f2"), ("jumpDelay", "JumpDelay", "f"),
    ("jumpPeakRequiredSpeed", "JumpPeakRequiredSpeed", "f"), ("attackDistance", "AttackDistance", "rng"),
    ("attackBiteDistance", "AttackBiteDistance", "f"), ("biteGrabDamageDelay", "BiteGrabDamageDelay", "f"),
    ("biteGrabDamageRepetitions", "BiteGrabDamageRepetitions", "i"), ("grabRecoveryAnim", "GrabRecoveryAnim", "s32"),
    ("stunnedDuration", "StunnedDuration", "f"),  # (PizzaMonster: dazed so long, hit in the air)
    # Mouser: its charge
    ("chargeMinimumDistance", "ChargeMinimumDistance", "f"), ("chargeBiteJumpDistance", "ChargeBiteJumpDistance", "f"),
    ("chargeBiteJumpVerticalSpeed", "ChargeBiteJumpVerticalSpeed", "f"),
    # MotherMouser: the mousers it spawns (one player's numbers; the pool of MouserSpawnPath)
    ("mouserSpawnMaxInstances", "@mouserSpawnMaxInstances", "mpi"), ("mousersToSpawn", "@mousersToSpawn", "mpi"),
    ("mouserSpawnDelay", "MouserSpawnDelay", "rng"), ("mouserSpawnPool", "@mouserSpawnPool", "i"),
    # Rat: its stampede (its attack then: specialAttack3)
    ("stampedeSpeed", "StampedeSpeed", "f"), ("specialAttack3", "@specialAttack3", "attack"),
    # Knucklehead: its LargeRoamer (as a henchman's), its drops (specialAttack: the drop attack), its pilot's pool
    ("knShouldFacePlayerWhileRoaming", "ShouldFacePlayerWhileRoaming", "b"),
    ("knRoamRetargetPlayerDelay", "RoamRetargetPlayerDelay", "f"), ("knRoamRetargetSlotDelay", "RoamRetargetSlotDelay", "f"),
    ("knRoamRetargetPositionDelay", "RoamRetargetPositionDelay", "f"), ("knRoamPacingArea", "RoamPacingArea", "rect"),
    ("roamDuration", "RoamDuration", "f"), ("dropCount", "DropCount", "i"), ("dropRepeatDelay", "DropRepeatDelay", "f"),
    ("dropWarningDuration", "DropWarningDuration", "f"), ("dropInitialSpeed", "DropInitialSpeed", "f"),
    ("dropAcceleration", "DropAcceleration", "f"), ("dropInitialHeight", "DropInitialHeight", "f"),
    ("dropMaxSpeed", "DropMaxSpeed", "f"), ("stompAttackLoopDuration", "StompAttackLoopDuration", "f"),
    ("pilotPool", "@pilotPool", "i"),
    # KrangTorso (its roamer's the Knucklehead's fields): its owner (a level index), its heights, its beam (its hazards'
    # pool), its tornado, its grudge
    ("ktOwnerInstance", "@ktOwnerInstance", "i"), ("ktFlyHeight", "FlyHeight", "i"),
    ("ktSplitUpInitialOffsetZ", "SplitUpInitialOffsetZ", "f"), ("ktTornadoDuration", "TornadoDuration", "rng"),
    ("ktTornadoOrbitAngularSpeed", "TornadoOrbitAngularSpeed", "f"), ("ktTornadoOrbitMaxRadius", "TornadoOrbitMaxRadius", "f"),
    ("ktTornadoOrbitRadiusGrowthSpeed", "TornadoOrbitRadiusGrowthSpeed", "f"), ("ktTornadoStartDelay", "TornadoStartDelay", "f"),
    ("ktTornadoAttackFlyHeight", "TornadoAttackFlyHeight", "i"), ("ktBeamAttackFlyHeight", "BeamAttackFlyHeight", "i"),
    ("ktBeamAttackDuration", "BeamAttackDuration", "i"), ("ktSeekMovementAngleSpread", "SeekMovementAngleSpread", "rng"),
    ("ktGrudgeHitCountNormal", "@ktGrudgeHitCountNormal", "i"), ("ktGrudgeHitCountEnraged", "@ktGrudgeHitCountEnraged", "i"),
    ("ktArmoredWhenGrudgeAvailable", "ArmoredWhenGrudgeAvailable", "b"), ("ktBeamHazardPool", "@ktBeamHazardPool", "i"),
    ("ktBeamHazardSpawnDelay", "BeamHazardSpawnDelay", "f"), ("ktBeamAttackMovementSpeed", "BeamAttackMovementSpeed", "f"),
    # FootSpear: its charge (specialAttack), poke (specialAttack2), idle spear (specialAttack3) and the charge's bounce
    ("chargeBounceSound", "ChargeBounceSound", "s48"),  # (ChargeMinimumDistance: Mouser's field)
    ("chargeBounceDisplacement", "ChargeBounceDisplacement", "imp"),
    ("chargeBounceDizzyDuration", "ChargeBounceDizzyDuration", "f"),
    # FootBlimp: its way in (its curves on X and Z over the duration, from off screen and above), the riders it
    # carries (their pools, each one's drop delay), the wait before it leaves (back up the way in), and its fall
    ("blimpInCurveXCount", "@blimpInCurveXCount", "i"), ("blimpInCurveXPreLoop", "@blimpInCurveXPreLoop", "enum:CurveLoopType"),
    ("blimpInCurveXPostLoop", "@blimpInCurveXPostLoop", "enum:CurveLoopType"),
    ("blimpInCurveX", "@blimpInCurveX", f"arr:LvlCurveKey:{CURVE_MAX_KEYS}"),
    ("blimpInCurveZCount", "@blimpInCurveZCount", "i"), ("blimpInCurveZPreLoop", "@blimpInCurveZPreLoop", "enum:CurveLoopType"),
    ("blimpInCurveZPostLoop", "@blimpInCurveZPostLoop", "enum:CurveLoopType"),
    ("blimpInCurveZ", "@blimpInCurveZ", f"arr:LvlCurveKey:{CURVE_MAX_KEYS}"),
    ("blimpInCurveZAxisSize", "IncomingCurveZAxisSize", "f"), ("blimpInDuration", "IncomingDuration", "f"),
    ("blimpPostDropDelay", "PostDropDelay", "f"),
    ("blimpDeathHorizontalSpeed", "DeathHorizontalSpeed", "f"),
    ("blimpDeathHorizontalAcceleration", "DeathHorizontalAcceleration", "f"),
    ("blimpDeathFallMaxSpeed", "DeathFallMaxSpeed", "f"), ("blimpDeathFallGravity", "DeathFallGravity", "f"),
    ("blimpSpawnCount", "@blimpSpawnCount", "i"), ("blimpSpawns", "@blimpSpawns", f"arr:LvlBlimpSpawn:{BLIMP_MAX_SPAWNS}"),
    # FootGuandao: its idle guandao (specialAttack3) and the stuck after a miss
    ("stuckDuration", "StuckDuration", "f"), ("stuckLoop", "StuckLoop", "s32"), ("stuckRecover", "StuckRecover", "s32"),
    # FootArbalest: its bolt's range (its shot the default attack)
    ("arbalestRange", "ArbalestRange", "rng"),
    # FootElite: its teleport after the jump attack (its kunai throw: specialAttack; its throw's delay and projectile
    # animations: FootKunai's fields)
    ("teleportChance", "TeleportChance", "f"), ("teleportOutDelay", "TeleportOutDelay", "f"),
    ("teleportInDelay", "TeleportInDelay", "f"),
    # MouserModel3: its pounces (JumpDelay: JumperGrabber's field), jump attack, extending arms grab (specialAttack;
    # its throw specialAttack2) and the mousers its wreck lets out (their pool)
    ("jumpsUntilPounce", "JumpsUntilPounce", "i"), ("jumpAttackVerticalSpeed", "JumpAttackVerticalSpeed", "f"),
    ("jumpAttackFallSpeed", "JumpAttackFallSpeed", "f"), ("jumpAttackApexDelay", "JumpAttackApexDelay", "f"),
    ("jumpAttackApexShakeFrequency", "JumpAttackApexShakeFrequency", "f"),
    ("jumpAttackApexShakeAmplitude", "JumpAttackApexShakeAmplitude", "f"),
    ("jumpAttackTrailColor1", "JumpAttackTrailColor1", "rgba"), ("jumpAttackTrailColor2", "JumpAttackTrailColor2", "rgba"),
    ("jumpAttackRecovery", "JumpAttackRecovery", "f"), ("armsLength", "ArmsLength", "rng"),
    ("armsGrabHeight", "ArmsGrabHeight", "f"), ("armsExtensionSpeed", "ArmsExtensionSpeed", "f"),
    ("armsRetractionSpeed", "ArmsRetractionSpeed", "f"), ("mm3SwingMaxCount", "SwingMaxCount", "i"),
    ("mm3GrabRecoveryTime", "GrabRecoveryTime", "f"), ("mm3ThrowRange", "ThrowRange", "f"),
    ("mm3ThrowAngle", "ThrowAngle", "f"), ("deathMouserPool", "@deathMouserPool", "i"),
    ("deathMouserSpawnSpeed", "DeathMouserSpawnSpeed", "f3"),
    # Triceraton: its shot (specialAttack2) from far enough, its charge (specialAttack) from farther, its horns always
    # hurting (poke trigger: specialAttack4; the poke itself: specialAttack3) and the poke's effect
    ("shootMinimumDistance", "ShootMinimumDistance", "f"), ("triChargeMaxAngle", "ChargeMaxAngle", "f"),
    # StoneWarriorGrenadier: its charge against its grenade
    ("weightCharge", "WeightCharge", "i"), ("weightThrowGrenade", "WeightThrowGrenade", "i"),
    ("chargeStopDelay", "ChargeStopDelay", "f"), ("shootRepeatCount", "ShootRepeatCount", "difi"),
    ("pokeFXPath", "PokeFXPath", "s48"), ("specialAttack4", "@specialAttack4", "attack"),
    # TriceratonEnforcer (and Zorax): its shield (EnforcerShield: its own animation set), the turn, its shot's reach
    ("shieldHP", "ShieldHP", "i"), ("waitToTurnDuration", "WaitToTurnDuration", "f"),
    ("shieldShootDistance", "ShieldShootDistance", "f"), ("shieldAnimSet", "@shieldAnimSet", "s96"),
    # Enemy: its animation sucked into a VacuumPortal ("": it can't be)
    ("suckInPortalAnim", "SuckInPortalAnim", "s32"),
    # The animation its animator is on from the level's saved state ("": unknown, the set's first)
    ("initialAnim", "@initialAnim", "s32"),
    # Servibot: shoots from within its range, blocks everything until knocked over (then vulnerable a while), teleports
    # once hit while blocking (TeleportInDelay: FootElite's field)
    ("shootRange", "ShootRange", "rng"), ("vulnerableDelay", "VulnerableDelay", "f"),
    # Its AnimatedSpawnCoordinator (the level object index: the scene's object made for it, -1 for none)
    ("spawnCoordinator", "@spawnCoordinator", "i"),
    # (a pooled copy of an enemy that has one (a camera block's repeated wave): the original's, which the copy's own,
    # made at its first reset, copies)
    ("spawnCoordinatorCopyOf", "@spawnCoordinatorCopyOf", "i"),
    # Survival: its ranks 2 and 3 (Enemy.SetRank: max HP (0: the class's), aggressiveness, damage, speed and cooldown
    # factors, palette, an overlay set and its palette), the faster enemies modifier's speed factor, whether it can be an
    # exploding enemy and drops crystal shards
    ("rank2MaxHP", "Rank2MaxHP", "i"), ("rank3MaxHP", "Rank3MaxHP", "i"),
    ("rank2IsAggressive", "Rank2IsAggressive", "b"), ("rank3IsAggressive", "Rank3IsAggressive", "b"),
    ("rank2DamageMulti", "Rank2DamageMulti", "f"), ("rank3DamageMulti", "Rank3DamageMulti", "f"),
    ("rank2SpeedFactor", "Rank2SpeedFactor", "f"), ("rank3SpeedFactor", "Rank3SpeedFactor", "f"),
    ("rank2CooldownFactor", "Rank2CooldownFactor", "f"), ("rank3CooldownFactor", "Rank3CooldownFactor", "f"),
    ("rank2ShaderPaletteIndex", "Rank2ShaderPaletteIndex", "i"), ("rank3ShaderPaletteIndex", "Rank3ShaderPaletteIndex", "i"),
    ("rank2OverlayShaderPaletteIndex", "Rank2OverlayShaderPaletteIndex", "i"),
    ("rank3OverlayShaderPaletteIndex", "Rank3OverlayShaderPaletteIndex", "i"),
    ("rank2OverlayAnimSet", "@rank2OverlayAnimSet", "s96"), ("rank3OverlayAnimSet", "@rank3OverlayAnimSet", "s96"),
    ("customModeFasterEnemiesSpeedFactor", "CustomModeFasterEnemiesSpeedFactor", "f"),
    ("canBeExplodingEnemy", "CanBeExplodingEnemy", "b"), ("checkSurvivalPickupDrop", "@checkSurvivalPickupDrop", "b"),
    # MotherMouser.SurvivalLifetimeSpawnMaxInstances (survival: how many mousers it ever makes)
    ("survivalLifetimeSpawnMaxInstances", "@survivalLifetimeSpawnMaxInstances", "i"),
    # RoadkillRodneySurvival: its grenades by rank (2, 3) (its drops: specialAttack2 rank 2's, specialAttack3 rank 3's)
    ("grenadeDropDelayRank2", "GrenadeDropDelayRank2", "rng"), ("grenadeDropDelayRank3", "GrenadeDropDelayRank3", "rng"),
    ("grenadeCountRank2", "GrenadeCountRank2", "i"), ("grenadeCountRank3", "GrenadeCountRank3", "i"),
    # FootBaton: how often it blocks instead of attacking (its block's counter hit: specialAttack)
    ("weightBlock", "WeightBlock", "i"), ("weightAttackForBlock", "WeightAttackForBlock", "i"),
    # Servibot: how long it stays flipped over by rank (2, 3; 0: its VulnerableDelay)
    ("rank2VulnerableDelay", "Rank2VulnerableDelay", "f"), ("rank3VulnerableDelay", "Rank3VulnerableDelay", "f"),
]

# Boss, BossHenchman and Bebop: a boss's own settings (the multiplayer ones for 1 to 6 players).
BOSS_FIELDS = [
    ("standardAttack", "@standardAttack", "attack"), ("chargeAttack", "@chargeAttack", "attack"),
    ("blastAttack", "@blastAttack", "attack"), ("laserFrenzyAttack", "@laserFrenzyAttack", "attack"),
    ("introCutsceneObjectName", "IntroCutsceneObjectName", "s48"),
    ("hudName", "@hudName", "s32"),  # (its HUD name's English text)
    ("bossDeathStaggerStartSound", "BossDeathStaggerStartSound", "s48"), ("koSound", "KOSound", "s48"),
    ("koVOSound", "KOVOSound", "s48"), ("music", "Music", "s48"), ("musicLow", "MusicLow", "s48"),
    ("musicLowIntro", "MusicLowIntro", "s48"), ("shouldChangeMusic", "@shouldChangeMusic", "b"),
    ("outroCutsceneObjectName", "OutroCutsceneObjectName", "s48"),
    ("postCreditCutsceneObjectName", "PostCreditCutsceneObjectName", "s48"),
    ("summonMaxCount", "SummonMaxCount", "i"), ("initialSummonCooldown", "InitialSummonCooldown", "rng"),
    ("summonCount", "@summonCount", "i"),
] + [f for i in range(8) for f in (
    (f"summonHPRatio{i}", f"@summonHPRatio{i}", "f"), (f"summonCooldown{i}", f"@summonCooldown{i}", "rng"),
    (f"summonOnce{i}", f"@summonOnce{i}", "b"), (f"summonGroup{i}", f"@summonGroup{i}", "i"))] + [
    ("enragedHPRatio", "EnragedHPRatio", "f"), ("enragedMovementSpeedFactor", "EnragedMovementSpeedFactor", "f"),
    ("bossDeathShakeDuration", "BossDeathShakeDuration", "f"), ("bossDeathShakeAmplitude", "BossDeathShakeAmplitude", "f"),
    ("bossDeathShakeFrequency", "BossDeathShakeFrequency", "f"), ("bossDeathBounceCount", "BossDeathBounceCount", "i"),
    ("bossDeathBounceVerticalReboundMinSpeedX", "BossDeathBounceVerticalReboundMinSpeedX", "f"),
    ("bossDeathFallImpulseX", "BossDeathFallImpulseX", "f"), ("bossDeathFallImpulseZ", "BossDeathFallImpulseZ", "f"),
    ("bossDeathBounceDecelX", "BossDeathBounceDecelX", "f"),
    ("bossDeathBounceVerticalReboundMultiplierX", "BossDeathBounceVerticalReboundMultiplierX", "f"),
    ("bossDeathBounceVerticalReboundZ", "BossDeathBounceVerticalReboundZ", "f"),
    ("bossDeathBounceVerticalReboundExtraFactor", "BossDeathBounceVerticalReboundExtraFactor", "f"),
    ("bossDeathCameraBoundsOffsetHorizontal", "BossDeathCameraBoundsOffsetHorizontal", "i"),
    ("koFallAnim", "KOFallAnim", "s32"), ("midBoss", "MidBoss", "b"),
    ("bossPostDeathWaitDuration", "@bossPostDeathWaitDuration", "f"),
    # ComputeBossMaxHP: its max HP gain per additional player (and one more on hard; every boss is rank 0)
    ("maxHPGainPerAdditionalPlayer", "MaxHPGainPerAdditionalPlayer", "i"),
    # BossHenchman
    ("specialActionRepeatCooldown", "SpecialActionRepeatCooldown", "dif"),
    ("actionInterruptCooldown", "ActionInterruptCooldown", "dif"),
    ("hopIntensity", "HopIntensity", "f"), ("hopDuration", "HopDuration", "f"),
    ("tauntRememberDuration", "TauntRememberDuration", "f"), ("tauntCooldown", "TauntCooldown", "f"),
    ("friendlyDamageInvulnerabilityDuration", "FriendlyDamageInvulnerabilityDuration", "f"),
    ("friendlyDamageRoamTimeReduction", "FriendlyDamageRoamTimeReduction", "f"),
    ("attackPositionTopLeft", "AttackPositionTopLeft", "f2"), ("attackPositionTopRight", "AttackPositionTopRight", "f2"),
    ("attackPositionBottomLeft", "AttackPositionBottomLeft", "f2"),
    ("attackPositionBottomRight", "AttackPositionBottomRight", "f2"),
    ("shouldFacePlayerWhileRoaming", "ShouldFacePlayerWhileRoaming", "b"),
    ("roamMaxDurationNormal", "RoamMaxDurationNormal", "f"), ("roamMaxDurationEnraged", "RoamMaxDurationEnraged", "f"),
    ("roamRetargetPlayerDelay", "RoamRetargetPlayerDelay", "f"), ("roamRetargetSlotDelay", "RoamRetargetSlotDelay", "f"),
    ("roamRetargetPositionDelay", "RoamRetargetPositionDelay", "f"),
    ("roamAttackCountBeforeSpecial", "RoamAttackCountBeforeSpecial", "i"), ("roamPacingArea", "RoamPacingArea", "rect"),
    ("grudgeHitCountNormal", "@grudgeHitCountNormal", "mpi"), ("grudgeHitCountEnraged", "@grudgeHitCountEnraged", "mpi"),
    ("grudgeReactionSuperSpecialMinPlayers", "GrudgeReactionSuperSpecialMinPlayers", "i"),
    ("grudgeRememberDurationNormal", "@grudgeRememberDurationNormal", "mpf"),
    ("grudgeRememberDurationEnraged", "@grudgeRememberDurationEnraged", "mpf"),
    ("proximityReactionZone", "ProximityReactionZone", "rect"),
    ("proximityReactionActivateDelay", "ProximityReactionActivateDelay", "f"),
    ("proximityClearDelay", "ProximityClearDelay", "f"), ("reactionCooldown", "ReactionCooldown", "f"),
    ("chargeRecoveryLoopDuration", "ChargeRecoveryLoopDuration", "f"), ("chargeMaxAngle", "ChargeMaxAngle", "f"),
    ("chargeBackfireStunDuration", "ChargeBackfireStunDuration", "f"),
    ("specialBlastRandomWeight", "SpecialBlastRandomWeight", "i"),
    ("specialChargeRandomWeight", "SpecialChargeRandomWeight", "i"),
    ("specialMaxRandomDuplicates", "SpecialMaxRandomDuplicates", "i"),
    ("specialAttackRepeatCountNormal", "SpecialAttackRepeatCountNormal", "i"),
    ("specialAttackRepeatCountEnraged", "SpecialAttackRepeatCountEnraged", "i"),
    ("superSpecialAttackRequirement", "SuperSpecialAttackRequirement", "i"),
    ("superSpecialAttackRequirementRandom", "SuperSpecialAttackRequirementRandom", "rng"),
    ("superSpecialAttackNormalRequirement", "SuperSpecialAttackNormalRequirement", "i"),
    ("canDoSuperSpecialAttackAsGrudgeReaction", "CanDoSuperSpecialAttackAsGrudgeReaction", "b"),
    ("canDoSuperSpecialAttackAsPostGrudgeReaction", "CanDoSuperSpecialAttackAsPostGrudgeReaction", "b"),
    ("canPostGrudgeSpecialOverrideSuperSpecial", "CanPostGrudgeSpecialOverrideSuperSpecial", "b"),
    ("tauntAnim", "TauntAnim", "s32"), ("chargeRecoveryAnim", "ChargeRecoveryAnim", "s32"),
    ("chargeImpactAnim", "ChargeImpactAnim", "s32"), ("chargeImpactSound", "ChargeImpactSound", "s32"),
    # Bebop
    ("laserFrenzyWaveCountNormal", "LaserFrenzyWaveCountNormal", "i"),
    ("laserFrenzyWaveCountEnraged", "LaserFrenzyWaveCountEnraged", "i"),
    ("disableLaserFrenzy", "DisableLaserFrenzy", "b"),
    ("blastFXAnimSet", "@blastFXAnimSet", "s96"), ("blastFXChargingAnimation", "BlastFXChargingAnimation", "s32"),
    # Rocksteady (its blast's first attack is blastAttack and its grenade rain laserFrenzyAttack)
    ("blastMidAttack", "@blastMidAttack", "attack"), ("blastLastAttack", "@blastLastAttack", "attack"),
    ("disableCharge", "DisableCharge", "b"), ("blastSpreadCount", "BlastSpreadCount", "f"),
    ("blastSpreadAngle", "BlastSpreadAngle", "f"), ("grenadeRainGrenadeCount", "GrenadeRainGrenadeCount", "rng"),
    ("grenadeRainRandomArea", "GrenadeRainRandomArea", "rect"),
    ("gunHopAnim", "GunHopAnim", "s32"), ("gunLandAnim", "GunLandAnim", "s32"), ("gunIdleAnim", "GunIdleAnim", "s32"),
    # Tenderizer: its body, machine gun, dynamite and roll-over attacks, the mid-stage drive-by version, and its moves
    ("bodyAttack", "@bodyAttack", "attack"), ("machineGunAttack", "@machineGunAttack", "attack"),
    ("dynamiteAttack", "@dynamiteAttack", "attack"), ("rollOverAttack", "@rollOverAttack", "attack"),
    ("isMidCutscene", "IsMidCutscene", "b"),
    ("outOfControlStepCount", "OutOfControlStepCount", "i"), ("outOfControlSpeedMax", "OutOfControlSpeedMax", "f"),
    ("outOfControlFirstAcceleration", "OutOfControlFirstAcceleration", "f"),
    ("outOfControlAcceleration", "OutOfControlAcceleration", "f"),
    ("outOfControlDeceleration", "OutOfControlDeceleration", "f"),
    ("machineGunLoopCount", "MachineGunLoopCount", "i"), ("machineGunMoveSpeed", "MachineGunMoveSpeed", "f"),
    ("machineGunMoveAccel", "MachineGunMoveAccel", "f"), ("dynamiteProjectileCount", "DynamiteProjectileCount", "i"),
    ("rollOverBounceCount", "RollOverBounceCount", "i"), ("rollOverSpeedMax", "RollOverSpeedMax", "f"),
    ("rollOverAcceleration", "RollOverAcceleration", "f"), ("brakeDeceleration", "BrakeDeceleration", "f"),
    ("rollSound", "RollSound", "s48"), ("rollOverStartSound", "RollOverStartSound", "s48"),
    ("rollOverHitSound", "RollOverHitSound", "s48"), ("rollOverAttackSoundLoop", "RollOverAttackSoundLoop", "s48"),
    ("rollOverAttackHitWallSound", "RollOverAttackHitWallSound", "s48"),
    ("tenderizerMoveForwardAnim", "TenderizerMoveForwardAnim", "s32"),
    ("tenderizerMoveUpwardAnim", "TenderizerMoveUpwardAnim", "s32"),
    ("tenderizerMoveDownwardAnim", "TenderizerMoveDownwardAnim", "s32"),
    ("tenderizerOutOfControlAnim", "TenderizerOutOfControlAnim", "s32"),
    ("passengerOutOfControlAnticAnim", "PassengerOutOfControlAnticAnim", "s32"),
    ("passengerOutOfControlActiveAnim", "PassengerOutOfControlActiveAnim", "s32"),
    ("passengerRollOverTauntAnticAnim", "PassengerRollOverTauntAnticAnim", "s32"),
    ("passengerRollOverTauntActiveAnim", "PassengerRollOverTauntActiveAnim", "s32"),
    ("passengerRollOverTauntEndAnim", "PassengerRollOverTauntEndAnim", "s32"),
    ("passengerRollOverTauntActiveLoopCount", "PassengerRollOverTauntActiveLoopCount", "i"),
    ("tenderizerDeathFXPath", "TenderizerDeathFXPath", "s48"), ("tenderizerDeathFXPath2", "TenderizerDeathFXPath2", "s48"),
    # BossHenchman's team-ups (the fourth stage's pair)
    ("teamUpWaitForPartnerDuration", "TeamUpWaitForPartnerDuration", "f"),
    # Wingnut: its orbit and hover (roaming), its dives (blastAttack) and its missile volleys (laserFrenzyAttack: the
    # missile's projectile attack); its special effects' set is blastFXAnimSet
    ("orbitSpeed", "OrbitSpeed", "f"), ("orbitOffset", "OrbitOffset", "f2"), ("hoverSpeed", "HoverSpeed", "f"),
    ("hoverIntensity", "HoverIntensity", "f"), ("diveStartSpeed", "DiveStartSpeed", "f"),
    ("diveStartAccel", "DiveStartAccel", "f"), ("diveAttackSpeed", "DiveAttackSpeed", "f"),
    ("diveAttackHeightZ", "DiveAttackHeightZ", "f"), ("diveReturnSpeed", "DiveReturnSpeed", "f"),
    ("diveReturnAccel", "DiveReturnAccel", "f"), ("diveAttackCountNormal", "DiveAttackCountNormal", "i"),
    ("diveAttackCountEnraged", "DiveAttackCountEnraged", "i"), ("diveInitialDelay", "DiveInitialDelay", "f"),
    ("diveRepeatDelay", "DiveRepeatDelay", "f"), ("diveDelayEnragedFactor", "DiveDelayEnragedFactor", "f"),
    ("diveVerticalAttackDepth", "DiveVerticalAttackDepth", "rng"), ("diveAttackSoundLoop", "DiveAttackSoundLoop", "s48"),
    ("missileAttackBossFlySpeedX", "MissileAttackBossFlySpeedX", "f"),
    ("missileAttackBossFlyAccelX", "MissileAttackBossFlyAccelX", "f"),
    ("missileAttackBossDriftSpeedY", "MissileAttackBossDriftSpeedY", "f"),
    ("missileAttackBossDriftAccelY", "MissileAttackBossDriftAccelY", "f"),
    ("missileAttackBossDriftBorderY", "MissileAttackBossDriftBorderY", "f"),
    ("missileAttackPositionX", "MissileAttackPositionX", "f"), ("missileLaunchDelay", "MissileLaunchDelay", "f"),
    ("missileLaunchLoopCount", "MissileLaunchLoopCount", "i"),
    ("missileAttackInitialDelay", "MissileAttackInitialDelay", "f"),
    ("missileAttackRepeatDelay", "MissileAttackRepeatDelay", "f"),
    ("missileAttackWaveCountNormal", "MissileAttackWaveCountNormal", "i"),
    ("missileAttackWaveCountEnraged", "MissileAttackWaveCountEnraged", "i"),
    ("missileAttackOffsetYRandom", "MissileAttackOffsetYRandom", "rng"),
    ("missileAttackOffsetYScatter", "MissileAttackOffsetYScatter", "f"),
    ("missileDelayEnragedFactor", "MissileDelayEnragedFactor", "f"),
    ("missileAttackMissileCountPerWave", "MissileAttackMissileCountPerWave", "rng"),
    ("missileAttackWaveHeight", "MissileAttackWaveHeight", "f"),
    # Dirtbag (its poke is blastAttack, its blinding flash laserFrenzyAttack)
    ("digStartAnim", "DigStartAnim", "s32"), ("digBurrowedAnim", "DigBurrowedAnim", "s32"), ("digEndAnim", "DigEndAnim", "s32"),
    ("digNPokeBurrowRetargetDelay", "DigNPokeBurrowRetargetDelay", "rng"), ("digNPokeDuration", "DigNPokeDuration", "f"),
    ("digNPokeBurrowMoveSpeed", "DigNPokeBurrowMoveSpeed", "f"), ("digNPokeBurrowTurnSpeed", "DigNPokeBurrowTurnSpeed", "f"),
    ("digNPokeRepeatCount", "DigNPokeRepeatCount", "i"), ("digNPokeAttackRadius", "DigNPokeAttackRadius", "f"),
    ("digNPokeHoleTrapPath", "DigNPokeHoleTrapPath", "s48"), ("digNPokeHoleTrapSmallPath", "DigNPokeHoleTrapSmallPath", "s48"),
    ("digNPokeHoleTrapSpawnOffset", "DigNPokeHoleTrapSpawnOffset", "f2"),
    ("blindingFlashDurationNormal", "BlindingFlashDurationNormal", "i"),
    ("blindingFlashDurationEnraged", "BlindingFlashDurationEnraged", "i"),
    ("blindingFlashMultiplayerGrudgeChance", "BlindingFlashMultiplayerGrudgeChance", "f"),
    # Groundchuck (its rocket horn is blastAttack)
    ("fallInHoleAnim", "FallInHoleAnim", "s32"), ("fallInHoleDuration", "FallInHoleDuration", "f"),
    ("bullChargeTurnSpeedFactor", "BullChargeTurnSpeedFactor", "f2"), ("bullChargeSpeedY", "BullChargeSpeedY", "f"),
    ("bullChargeDuration", "BullChargeDuration", "f"), ("rocketHornRepeatCount", "RocketHornRepeatCount", "i"),
    ("rocketHornSpreadCount", "RocketHornSpreadCount", "f"), ("rocketHornSpreadAngle", "RocketHornSpreadAngle", "f"),
    ("rocketHornTeamDelay", "RocketHornTeamDelay", "f"),
    # RatKing: its grab (the charge catches the player, swings them round and throws them), its rats (one at a time,
    # and the pied piper's stampede), and their pools (its own, the stampede's, the player's grabbing rats')
    ("grabAnticAttack", "@grabAnticAttack", "attack"), ("grabSwingAroundAttack", "@grabSwingAroundAttack", "attack"),
    ("ratKingThrowAttack", "@ratKingThrowAttack", "attack"), ("playerSlidingKickAttack", "@playerSlidingKickAttack", "attack"),
    ("grabRange", "GrabRange", "f"), ("grabAngle", "GrabAngle", "f"), ("swingMaxCount", "SwingMaxCount", "i"),
    ("grabRecoveryTime", "GrabRecoveryTime", "f"), ("throwRange", "ThrowRange", "f"), ("throwAngle", "ThrowAngle", "f"),
    ("swingAnim", "SwingAnim", "s32"), ("swingEndAnim", "SwingEndAnim", "s32"),
    ("ratPool", "@ratPool", "i"), ("ratPiedPiperPool", "@ratPiedPiperPool", "i"), ("ratOwnedPool", "@ratOwnedPool", "i"),
    ("fluteNotesFXPath", "@fluteNotesFXPath", "s48"),
    ("ratSpawnFrequencyNormal", "RatSpawnFrequencyNormal", "f"), ("ratSpawnFrequencyEnraged", "RatSpawnFrequencyEnraged", "f"),
    ("ratSpawnRecoveryTime", "RatSpawnRecoveryTime", "f"), ("maxRatsSpawned", "@maxRatsSpawned", "mpi"),
    ("piedPiperDuration", "PiedPiperDuration", "f"), ("piedPiperSpawnFrequency", "PiedPiperSpawnFrequency", "f"),
    ("piedPiperRatCountPerWave", "PiedPiperRatCountPerWave", "i"),
    ("piedPiperTimeBetweenBands", "PiedPiperTimeBetweenBands", "f"),
    ("piedPiperMinTimeBetween", "PiedPiperMinTimeBetween", "f"), ("piedPiperPosition", "PiedPiperPosition", "f3"),
    ("ratSwarmSound", "RatSwarmSound", "s48"),
    # Tokka (its spinning shell: the bull charge fields), Rahzar
    ("disableVRDeath", "DisableVRDeath", "b"), ("roamTimeBeforeSpinningShell", "RoamTimeBeforeSpinningShell", "f"),
    ("smellyStunDuration", "SmellyStunDuration", "f"), ("roamTimeBeforeBurp", "RoamTimeBeforeBurp", "f"),
    # Tempestra: its zap (blastAttack) and its ring, the henchmen it brings in (level object indices)
    ("timeBeforeZap", "TimeBeforeZap", "f"), ("zapRingRadius", "ZapRingRadius", "f"),
    ("zapRingFXPath", "ZapRingFXPath", "s48"), ("tokkaInstance", "@tokkaInstance", "i"),
    ("rahzarInstance", "@rahzarInstance", "i"), ("goonsHPRatioThreshold1", "GoonsHPRatioThreshold1", "f"),
    ("goonsHPRatioThreshold2", "GoonsHPRatioThreshold2", "f"),
    # Leatherhead: tail slap (standardAttack), big bite (chargeAttack) and its grab (blastAttack), whack-a-mole
    # (laserFrenzyAttack); the grudge fields and ActionInterruptCooldown are BossHenchman's
    ("counterMeleeDistance", "CounterMeleeDistance", "f"), ("retreatDistance", "RetreatDistance", "f"),
    ("tailSlapCountNormal", "TailSlapCountNormal", "rng"), ("tailSlapCountEnraged", "TailSlapCountEnraged", "rng"),
    ("bigBiteDuration", "BigBiteDuration", "f"), ("bigBiteGrabDamageDelay", "BigBiteGrabDamageDelay", "f"),
    ("bigBiteGrabDamageRepetitions", "BigBiteGrabDamageRepetitions", "i"), ("bigBiteImpulse", "BigBiteImpulse", "imp"),
    ("whackAMoleDecisionChance", "WhackAMoleDecisionChance", "f"),
    ("whackAMoleDecisionRepeatMax", "WhackAMoleDecisionRepeatMax", "i"),
    ("whackAMoleRunToHoleSpeed", "WhackAMoleRunToHoleSpeed", "f"),
    ("whackAMoleRunToHoleAcceleration", "WhackAMoleRunToHoleAcceleration", "f"),
    ("whackAMoleAttackCountNormal", "WhackAMoleAttackCountNormal", "rng"),
    ("whackAMoleAttackCountEnraged", "WhackAMoleAttackCountEnraged", "rng"),
    ("whackAMoleBurrowInitialDuration", "WhackAMoleBurrowInitialDuration", "f"),
    ("whackAMoleBurrowRepeatDuration", "WhackAMoleBurrowRepeatDuration", "f"),
    ("whackAMoleBurrowSpeedMultiplierEnraged", "WhackAMoleBurrowSpeedMultiplierEnraged", "f"),
    ("whackAMoleJumpImpulseZ", "WhackAMoleJumpImpulseZ", "f"), ("whackAMoleJumpSpeed", "WhackAMoleJumpSpeed", "f"),
    ("whackAMoleJumpAcceleration", "WhackAMoleJumpAcceleration", "f"),
    ("whackAMoleOpenTrapSpeedOnBurrow", "WhackAMoleOpenTrapSpeedOnBurrow", "f"),
    ("whackAMoleOpenTrapSpeedOnAttack", "WhackAMoleOpenTrapSpeedOnAttack", "f"),
    ("whackAMoleJumpOutSound", "WhackAMoleJumpOutSound", "s48"),
    # Metalhead: its savate kick (standardAttack), extended punch (diagonal: blastAttack, horizontal: chargeAttack),
    # missile rain (laserFrenzyAttack; its dud's projectile and its shield) and their places
    ("mhPunchDiagonalAttack", "@mhPunchDiagonalAttack", "attack"), ("mhPunchHorizontalAttack", "@mhPunchHorizontalAttack", "attack"),
    ("mhMissileDudAttack", "@mhMissileDudAttack", "attack"), ("mhShieldAttack", "@mhShieldAttack", "attack"),
    ("savateKickAnticHorizontalImpulse", "SavateKickAnticHorizontalImpulse", "imp"),
    ("savateKickAnticVerticalSpeed", "SavateKickAnticVerticalSpeed", "f"),
    ("savateKickHorizontalImpulse", "SavateKickHorizontalImpulse", "imp"),
    ("savateKickVerticalSpeed", "SavateKickVerticalSpeed", "f"),
    ("extendedPunchTopLeft", "ExtendedPunchTopLeft", "f2"), ("extendedPunchTopRight", "ExtendedPunchTopRight", "f2"),
    ("extendedPunchRadius", "ExtendedPunchRadius", "f"), ("missileRainPosition", "MissileRainPosition", "f2"),
    ("missileRainCountMin", "MissileRainCountMin", "i"), ("missileRainCountMax", "MissileRainCountMax", "i"),
    ("missileRainFrequency", "MissileRainFrequency", "f"), ("missileShieldRadius", "MissileShieldRadius", "f"),
    ("missileShieldFXPath", "MissileShieldFXPath", "s48"), ("missileRainShootDustFXPath", "MissileRainShootDustFXPath", "s48"),
    # Zorax: its punch (standardAttack), laser blast, shield (the enemy's shield fields; its offset here), the safety
    # reaction to being spammed, and its stampede of Triceratons (their pool); its horns: the enemy's specialAttack3/4
    ("zxLaserBlastAttack", "@zxLaserBlastAttack", "attack"), ("shieldOffset", "ShieldOffset", "f3"),
    ("shieldRespawnInitial", "ShieldRespawnInitial", "f"), ("shieldRespawnDuration", "ShieldRespawnDuration", "rng"),
    ("safetyDetectionHitCount", "SafetyDetectionHitCount", "i"), ("safetyDetectionDuration", "SafetyDetectionDuration", "f"),
    ("safetyCooldownDuration", "SafetyCooldownDuration", "f"), ("safetyStampedeChance", "SafetyStampedeChance", "f"),
    ("safetyVsGrudgePriorityChance", "SafetyVsGrudgePriorityChance", "f"),
    ("laserBlastShotCountNormal", "LaserBlastShotCountNormal", "i"),
    ("laserBlastShotCountEnraged", "LaserBlastShotCountEnraged", "i"),
    ("stampedeSpawnCount", "StampedeSpawnCount", "rng"), ("stampedeSpawnDelayNormal", "StampedeSpawnDelayNormal", "f"),
    ("stampedeSpawnDelayEnraged", "StampedeSpawnDelayEnraged", "f"), ("stampedeDelay", "StampedeDelay", "dif"),
    ("stampedePool", "@stampedePool", "i"), ("stampedeActiveEncounterCount", "StampedeActiveEncounterCount", "rng"),
    ("laserBlastGunAnticAnim", "LaserBlastGunAnticAnim", "s32"),
    ("laserBlastGunRecoveryAnim", "LaserBlastGunRecoveryAnim", "s32"),
    ("laserBlastGunShotDiagonalDownAnim", "LaserBlastGunShotDiagonalDownAnim", "s32"),
    ("laserBlastGunShotForwardAnim", "LaserBlastGunShotForwardAnim", "s32"),
    ("laserBlastGunShotDiagonalUpAnim", "LaserBlastGunShotDiagonalUpAnim", "s32"),
    # Baxter: flying (its punch gun low: standardAttack), its quick fire sweeps across the arena (bxShootAttack), the
    # mousers it summons (their pool and spots), its capsule and the cannons it fires from there (BaxterLaser)
    ("bxShootAttack", "@bxShootAttack", "attack"), ("flyHeight", "FlyHeight", "i"),
    ("punchGunFlyHeight", "PunchGunFlyHeight", "i"), ("laserShootCountNormal", "LaserShootCountNormal", "i"),
    ("laserShootCountEnraged", "LaserShootCountEnraged", "i"), ("laserShootAllFrequency", "LaserShootAllFrequency", "i"),
    ("mouserSpawnAmountNormal", "MouserSpawnAmountNormal", "rng"),
    ("mouserSpawnAmountEnraged", "MouserSpawnAmountEnraged", "rng"),
    ("mouserSpawnDelayNormal", "MouserSpawnDelayNormal", "f"), ("mouserSpawnDelayEnraged", "MouserSpawnDelayEnraged", "f"),
    ("bxMouserPool", "@bxMouserPool", "i"), ("mouserSpawnPointA", "MouserSpawnPointA", "f3"),
    ("mouserSpawnPointB", "MouserSpawnPointB", "f3"), ("capsulePosition", "CapsulePosition", "f3"),
    ("shootMovementSpeedNormal", "ShootMovementSpeedNormal", "f"),
    ("shootMovementSpeedEnraged", "ShootMovementSpeedEnraged", "f"),
    ("shootMovementAccelerationNormal", "ShootMovementAccelerationNormal", "f"),
    ("shootMovementAccelerationEnraged", "ShootMovementAccelerationEnraged", "f"),
    ("shootAmount", "ShootAmount", "i"), ("shootWaveRepeatNormal", "ShootWaveRepeatNormal", "i"),
    ("shootWaveRepeatEnraged", "ShootWaveRepeatEnraged", "i"), ("shootDelayNormal", "ShootDelayNormal", "f"),
    ("shootDelayEnraged", "ShootDelayEnraged", "f"), ("playerKOSound", "PlayerKOSound", "s48"),
    ("bxShieldAnimSet", "@bxShieldAnimSet", "s96"),
    # GeneralTraag: its bazooka (traagShootAttack), the shield it tears from the wall (and drops, hit enough), the
    # Stone Warriors it summons (their group, at most so many)
    ("traagShootAttack", "@traagShootAttack", "attack"), ("shieldLossHitCountNormal", "ShieldLossHitCountNormal", "i"),
    ("shieldLossHitCountEnraged", "ShieldLossHitCountEnraged", "i"), ("maxStoneWarriorsNormal", "MaxStoneWarriorsNormal", "i"),
    ("maxStoneWarriorsEnraged", "MaxStoneWarriorsEnraged", "i"), ("grabShieldPosition", "GrabShieldPosition", "f3"),
    ("shieldDropInitialSpeed", "ShieldDropInitialSpeed", "f3"), ("traagSpawnGroup", "@traagSpawnGroup", "i"),
    ("traagShieldPool", "@traagShieldPool", "i"),
    # ChromeDome: his missile volley (its attack, how many, how far apart, its sound and launch dust), his first-person
    # attack (its punch; the fades; the summoned waves and the barrel they bring; the hurt shake; how long he's
    # vulnerable after), its POV HUD's animation set
    ("cdMissileLaunchAttack", "@cdMissileLaunchAttack", "attack"), ("cdPunchAttack", "@cdPunchAttack", "attack"),
    ("missileLaunchCount", "MissileLaunchCount", "i"),  # (and Wingnut's missileLaunchDelay)
    ("missileLaunchSound", "MissileLaunchSound", "s48"), ("missileLaunchShootDustFXPath", "MissileLaunchShootDustFXPath", "s64"),
    ("firstPersonAttackMaxDuration", "FirstPersonAttackMaxDuration", "f"),
    ("punchToVisibleDuration", "FirstPersonPunchOffsetTranslationToVisibleDuration", "f"),
    ("punchToPunchDuration", "FirstPersonPunchOffsetTranslationToPunchDuration", "f"),
    ("fadeOutDuration", "FadeOutDuration", "f"), ("fadeInDuration", "FadeInDuration", "f"),
    ("cdSpawnGroup", "@cdSpawnGroup", "i"), ("firstPersonHurtShakeIntensity", "FirstPersonHurtShakeIntensity", "f2"),
    ("firstPersonHurtShakeDuration", "FirstPersonHurtShakeDuration", "f"), ("vulnerableDuration", "VulnerableDuration", "f"),
    ("summonedWavesForBarrelToSpawn", "SummonedWavesForBarrelToSpawn", "i"),
    ("barrelInitialFallSpeed", "BarrelInitialFallSpeed", "f"), ("barrelSpawnPosition", "BarrelSpawnPosition", "f3"),
    ("firstPersonHurtSound", "FirstPersonHurtSound", "s48"), ("cdBarrelPool", "@cdBarrelPool", "i"),
    ("cdPOVAnimSet", "@cdPOVAnimSet", "s96"), ("cdTossedScalePivotOffset", "TossedScalePivotOffset", "f2"),
    # Slash: (his grab the Rat King's fields) his shell defense, his boulder (its pool, its throw), his stalactites,
    # his grab's swing about the arena, his spinning strike
    ("slashShellDefenseAttack", "@slashShellDefenseAttack", "attack"),
    ("slashBoulderThrowAttack", "@slashBoulderThrowAttack", "attack"), ("slashSpikeFallAttack", "@slashSpikeFallAttack", "attack"),
    ("slashThrowablePool", "@slashThrowablePool", "i"), ("slashThrowHorizontalSpeed", "ThrowHorizontalSpeed", "f"),
    ("slashThrowVerticalSpeed", "ThrowVerticalSpeed", "f"),
    ("slashGrabThrowRange", "GrabThrowRange", "f"), ("slashGrabThrowAngle", "GrabThrowAngle", "f"), # (GetPlayerInCone)
    ("grabSwingTurnSpeedFactor", "GrabSwingTurnSpeedFactor", "f2"),
    ("grabSwingSpeedY", "GrabSwingSpeedY", "f"), ("grabSwingDuration", "GrabSwingDuration", "f"),
    ("spinningStrikeDistance", "SpinningStrikeDistance", "f"),
    ("shellDefenseHorizontalBounce", "ShellDefenseHorizontalBounce", "imp"),
    ("shellDefenseVerticalBounce", "ShellDefenseVerticalBounce", "imp"), ("shellDefenseBounces", "ShellDefenseBounces", "i"),
    ("stalactitesToSpawn", "StalactitesToSpawn", "rng"), ("stalactiteSpawnDelay", "StalactiteSpawnDelay", "f"),
    ("stalactiteTimeToHitGround", "StalactiteTimeToHitGround", "f"),
    ("spinningStrikeHopMinimumDistance", "SpinningStrikeHopMinimumDistance", "f"),
    # Krang: his torso (a level index), his rocket punch, his split-up roam
    ("krangTorsoInstance", "@krangTorsoInstance", "i"), ("krangRocketPunchAttack", "@krangRocketPunchAttack", "attack"),
    ("splitUpRoamDuration", "SplitUpRoamDuration", "f"), ("rocketPunchHopNearPlayer", "RocketPunchHopNearPlayer", "b"),
    # Shredder: his slashes, savate (and its rebound), thunder; his grudges and counter; his shadow clones (their pool,
    # the spots they appear at; a clone: a pooled one, with its creator's attack positions)
    ("shSlash2Attack", "@shSlash2Attack", "attack"), ("shSlash3Attack", "@shSlash3Attack", "attack"),
    ("shSavateAttack", "@shSavateAttack", "attack"), ("shSavateReboundAttack", "@shSavateReboundAttack", "attack"),
    ("shThunderAttack", "@shThunderAttack", "attack"),
    ("shGrudgeCountBeforeSpecial", "GrudgeCountBeforeSpecial", "i"),
    ("shGrudgeCounterCountForSavate", "GrudgeCounterCountForSavate", "i"),
    ("shCounterDelayTimer", "CounterDelayTimer", "f"), ("shCounterDuration", "CounterDuration", "f"),
    ("shCounterSlashRandomWeight", "CounterSlashRandomWeight", "i"),
    ("shCounterLightningRandomWeight", "CounterLightningRandomWeight", "i"),
    ("shSavateMovementAccel", "SavateMovementAccel", "f"), ("shSavateMovementMaxSpeed", "SavateMovementMaxSpeed", "f"),
    ("shSavateStopDecel", "SavateStopDecel", "f"), ("shSavateStopDistance", "SavateStopDistance", "f"),
    ("shSavateStopMinTravelTime", "SavateStopMinTravelTime", "f"),
    ("shSavateVerticalLaunchImpulse", "SavateVerticalLaunchImpulse", "f"),
    ("shSavateVerticalGravityAccel", "SavateVerticalGravityAccel", "f"),
    ("shSavateVerticalGravitySpeed", "SavateVerticalGravitySpeed", "f"),
    ("shSavateReboundMovementAccel", "SavateReboundMovementAccel", "f"),
    ("shSavateReboundMovementMaxSpeed", "SavateReboundMovementMaxSpeed", "f"),
    ("shSavateReboundStopDecel", "SavateReboundStopDecel", "f"),
    ("shSavateReboundTargetDistance", "SavateReboundTargetDistance", "f"),
    ("shCloneAppearDelay", "CloneAppearDelay", "f"), ("shCloneHP", "CloneHP", "i"),
    ("shCloneHPGainPerAdditionalPlayer", "CloneHPGainPerAdditionalPlayer", "i"),
    ("shCloneDisappearDamage", "CloneDisappearMainBossDamageRequirement", "i"),
    ("shCloneDisappearDamagePerAdditionalPlayer", "CloneDisappearMainBossDamageRequirementPerAdditionalPlayer", "i"),
    ("shCloneAuraFXDuration", "CloneAuraFXDuration", "f"), ("shCloneAuraFXRepeatCount", "CloneAuraFXRepeatCount", "i"),
    ("shCloneAuraFXInitialCooldown", "CloneAuraFXInitialCooldown", "rng"),
    ("shCloneAuraFXCooldown", "CloneAuraFXCooldown", "rng"),
    ("shCloneAuraFXSplitCount", "CloneAuraFXSplitCount", "i"), ("shCloneAuraFXInitialSpacing", "CloneAuraFXInitialSpacing", "i"),
    ("shCloneAuraFXSpacing", "CloneAuraFXSpacing", "i"), ("shCloneAuraFXAngleStep", "CloneAuraFXAngleStep", "f"),
    ("shCloneAuraFXAlphaStep", "CloneAuraFXAlphaStep", "f"), ("shCloneAuraFXColor", "@shCloneAuraFXColor", "i"),
    ("shVanishAnim", "VanishAnim", "s32"), ("shCloneKOAnim", "CloneKOAnim", "s32"), ("shAppearAnim", "AppearAnim", "s32"),
    ("shCounterAnim", "CounterAnim", "s32"), ("shSavateLandingAnim", "SavateLandingAnim", "s32"),
    ("shClonePool", "@shClonePool", "i"), ("shIsClone", "@shIsClone", "b"),
    # StatueOfTyranny: its attacks, where they're from, their repeats and slides; its ballistic scream and sleep mode;
    # its layers' sets (its arms are its own set's) and their animations
    ("stPoundWaveAttack", "@stPoundWaveAttack", "attack"), ("stTiaraLaserAttack", "@stTiaraLaserAttack", "attack"),
    ("stMaraPalmsAttack", "@stMaraPalmsAttack", "attack"), ("stBallisticScreamAttack", "@stBallisticScreamAttack", "attack"),
    ("stAttackOriginPosition", "AttackOriginPosition", "f3"), ("stArmsVulnerabilityBoxDepth", "ArmsVulnerabilityBoxDepth", "rng"),
    ("stPoundWaveRandomWeight", "PoundWaveRandomWeight", "i"), ("stPoundWaveRepeatCountNormal", "PoundWaveRepeatCountNormal", "i"),
    ("stPoundWaveRepeatCountEnraged", "PoundWaveRepeatCountEnraged", "i"),
    ("stPoundWaveProjectileHeightOffset", "PoundWaveProjectileHeightOffset", "i"), ("stPoundWaveOffsetX", "PoundWaveOffsetX", "i"),
    ("stTiaraLaserRandomWeight", "TiaraLaserRandomWeight", "i"), ("stTiaraAttackArea", "TiaraAttackArea", "rect"),
    ("stTiaraLaserRepeatCount", "TiaraLaserRepeatCount", "i"),
    ("stTiaraLaserDistance", "TiaraLaserApproximateDistanceFromBossPosition", "i"),
    ("stTiaraRandomOffset", "TiaraRandomOffset", "rng"), ("stTiaraSlideAnticDuration", "TiaraSlideAnticDuration", "f"),
    ("stTiaraSlideBounceDuration", "TiaraSlideBounceDuration", "f"), ("stTiaraPreSlideDuration", "TiaraPreSlideDuration", "f"),
    ("stTiaraPostSlideDuration", "TiaraPostSlideDuration", "f"), ("stMaraPalmsRandomWeight", "MaraPalmsRandomWeight", "i"),
    ("stMaraPalmsRepeatCountNormal", "MaraPalmsRepeatCountNormal", "i"),
    ("stMaraPalmsRepeatCountEnraged", "MaraPalmsRepeatCountEnraged", "i"), ("stMuzzleFlashPool", "@stMuzzleFlashPool", "i"),
    ("stMaraPalmsProjectileHeightOffset", "MaraPalmsProjectileHeightOffset", "i"),
    ("stMaraPalmsAttackArea", "MaraPalmsAttackArea", "rect"), ("stMaraPalmsBackArmSpawnOffsetY", "MaraPalmsBackArmSpawnOffsetY", "f"),
    ("stBallisticScreamAttackRequirement", "BallisticScreamAttackRequirement", "rng"),
    ("stBallisticScreamHoldDuration", "BallisticScreamHoldDuration", "f"), ("stBallisticScreamOffset", "BallisticScreamOffset", "f3"),
    ("stBallisticScreamRandomOffset", "BallisticScreamRandomOffset", "rng"),
    ("stBallisticSlideOutDelay", "BallisticSlideOutDelay", "f"),
    ("stBallisticSlideOutAnticDuration", "BallisticSlideOutAnticDuration", "f"),
    ("stBallisticSlideOutDuration", "BallisticSlideOutDuration", "f"), ("stBallisticSlideInDuration", "BallisticSlideInDuration", "f"),
    ("stBallisticSlideInBrakeDuration", "BallisticSlideInBrakeDuration", "f"),
    ("stBallisticDeathSlideOutDuration", "BallisticDeathSlideOutDuration", "f"),
    ("stBallisticKickbackDuration", "BallisticKickbackDuration", "f"),
    ("stBallisticKickbackRecoveryDelay", "BallisticKickbackRecoveryDelay", "f"),
    ("stSleepModeDurationNormal", "SleepModeDurationNormal", "f"), ("stSleepModeDurationEnraged", "SleepModeDurationEnraged", "f"),
    ("stSleepModeOffset", "SleepModeOffset", "f3"), ("stSleepSummonDelay", "SleepSummonDelay", "f"),
    ("stTiaraLaserStartAnim", "TiaraLaserStartAnim", "s32"), ("stTiaraLaserEndAnim", "TiaraLaserEndAnim", "s32"),
    ("stBallisticScreamMoveOutAnim", "BallisticScreamMoveOutAnim", "s32"),
    ("stBallisticScreamShutDownAnim", "BallisticScreamShutDownAnim", "s32"),
    ("stBallisticScreamSleepAnim", "BallisticScreamSleepAnim", "s32"),
    ("stBallisticScreamStartOverAnim", "BallisticScreamStartOverAnim", "s32"),
    ("stKrangAnimSet", "@stKrangAnimSet", "s96"), ("stAntennaAnimSet", "@stAntennaAnimSet", "s96"),
    ("stAntennaActiveAnim", "AntennaActiveAnim", "s32"), ("stAntennaShutDownAnim", "AntennaShutDownAnim", "s32"),
    ("stAntennaSleepAnim", "AntennaSleepAnim", "s32"), ("stAntennaStartOverAnim", "AntennaStartOverAnim", "s32"),
    ("stSpecialFXAnimSet", "@stSpecialFXAnimSet", "s96"),
    ("stFXGroundPoundStartAnim", "SpecialFXGroundPoundStartAnim", "s32"),
    ("stFXTiaraLaserAnticAnim", "SpecialFXTiaraLaserAnticAnim", "s32"), ("stFXTiaraLaserAnim", "SpecialFXTiaraLaserAnim", "s32"),
    ("stFXBallisticScreamStartAnim", "SpecialFXBallisticScreamStartAnim", "s32"),
    ("stFXBallisticScreamEndAnim", "SpecialFXBallisticScreamEndAnim", "s32"),
    ("stFXBallisticScreamLoopAnim", "SpecialFXBallisticScreamLoopAnim", "s32"),
    # SuperShredder: his attacks (the standard one his shadow counter), teleports, grab, mutagen defect, burst, fire
    # trail and shadow link (its clones' and their particles' pools, its clone spots), his after images' pool
    ("ssBurstAttack", "@ssBurstAttack", "attack"), ("ssMutagenAttack", "@ssMutagenAttack", "attack"),
    ("ssGrabAnticAttack", "@ssGrabAnticAttack", "attack"), ("ssThrowAttack", "@ssThrowAttack", "attack"),
    ("ssFireTrailAttack", "@ssFireTrailAttack", "attack"),
    # ParadoxShredder: his combo attacks, the counts before his mutagen defect and his teleports, the rift's chance
    ("psParadox", "@psParadox", "b"), ("psComboAttack1Grudge", "@psComboAttack1Grudge", "attack"),
    ("psComboAttack2", "@psComboAttack2", "attack"), ("psComboAttack3", "@psComboAttack3", "attack"),
    ("psMutagenDefectStandardAttackCountRequirement", "MutagenDefectStandardAttackCountRequirement", "rng"),
    ("psTeleportStandardAttackCountRequirement", "TeleportStandardAttackCountRequirement", "rng"),
    ("psTeleportBurstAttackChance", "TeleportBurstAttackChance", "f"),
    ("ssAfterImagePool", "@ssAfterImagePool", "i"), ("ssClonePool", "@ssClonePool", "i"),
    ("ssParticlePool", "@ssParticlePool", "i"), ("ssShadowCounterReach", "ShadowCounterReach", "rect"),
    ("ssTeleportBackInDelay", "TeleportBackInDelay", "f"), ("ssGrabCooldownAfterUse", "GrabCooldownAfterUse", "rng"),
    ("ssGrabCooldownAfterRandomTeleport", "GrabCooldownAfterRandomTeleport", "rng"),
    ("ssGrabDashImpulse", "GrabDashImpulse", "imp"), ("ssMutagenStunDuration", "MutagenStunDuration", "f"),
    ("ssMutagenDefectLoopDuration", "MutagenDefectLoopDuration", "f"), ("ssMutagenDamageRadius", "MutagenDamageRadius", "f"),
    ("ssMutagenDamageDepthRange", "MutagenDamageDepthRange", "rng"), ("ssBurstWavesToSpawn", "BurstWavesToSpawn", "rng"),
    ("ssBurstDelayBeforeFirstAttack", "BurstDelayBeforeFirstAttack", "f"),
    ("ssBurstDelayBetweenWaves", "BurstDelayBetweenWaves", "f"),
    ("ssBurstInterruptDamageThreshold", "BurstInterruptDamageThreshold", "rng"), ("ssFireTrailSpeed", "FireTrailSpeed", "f"),
    ("ssFireTrailChargeCount", "FireTrailChargeCount", "rng"),
    ("ssFireTrailDelayBetweenFlames", "FireTrailDelayBetweenFlames", "f"),
    ("ssShadowLinkParticleEffectInitialDelay", "ShadowLinkParticleEffectInitialDelay", "f"),
    ("ssShadowLinkParticleEffectInterval", "ShadowLinkParticleEffectInterval", "f"),
    ("ssShadowLinkProjectileInitialDelay", "ShadowLinkProjectileInitialDelay", "f"),
    ("ssShadowLinkProjectileInitialDelayBetweenTurrets", "ShadowLinkProjectileInitialDelayBetweenTurrets", "f"),
    ("ssShadowLinkProjectileRepeatDelay", "ShadowLinkProjectileRepeatDelay", "rng"),
    ("ssShadowLinkActivateCooldown", "ShadowLinkActivateCooldown", "f"),
    ("ssShadowLinkRegenSinglePlayer", "ShadowLinkRegenSinglePlayer", "f"),
    ("ssShadowLinkRegenTwoPlayer", "ShadowLinkRegenTwoPlayer", "f"), ("ssShadowLinkRegenFourPlayer", "ShadowLinkRegenFourPlayer", "f"),
    ("ssKOLoopAnim", "KOLoopAnim", "s32"), ("ssMutagenDefectStartAnim", "MutagenDefectStartAnim", "s32"),
    ("ssMutagenDefectLoopAnim", "MutagenDefectLoopAnim", "s32"), ("ssMutagenDefectEndAnim", "MutagenDefectEndAnim", "s32"),
    ("ssStunnedAnim", "StunnedAnim", "s32"), ("ssStunnedEndAnim", "StunnedEndAnim", "s32"),
    ("ssFireTrailStartAnim", "FireTrailStartAnim", "s32"), ("ssFireTrailLoopAnim", "FireTrailLoopAnim", "s32"),
    ("ssFireTrailEndAnim", "FireTrailEndAnim", "s32"), ("ssFireTrailTurnAnim", "FireTrailTurnAnim", "s32"),
    ("ssBurstStartAnim", "BurstStartAnim", "s32"), ("ssBurstStartFXAnim", "BurstStartFXAnim", "s32"),
    ("ssBurstLoopAnim", "BurstLoopAnim", "s32"), ("ssBurstEndAnim", "BurstEndAnim", "s32"),
    ("ssShadowLinkBarrierStartAnim", "ShadowLinkBarrierStartAnim", "s32"),
    ("ssShadowLinkBarrierLoopAnim", "ShadowLinkBarrierLoopAnim", "s32"),
    ("ssShadowLinkBarrierEndAnim", "ShadowLinkBarrierEndAnim", "s32"),
    ("ssFaceGrabChargeStartAnim", "FaceGrabChargeStartAnim", "s32"), ("ssFaceGrabChargeLoopAnim", "FaceGrabChargeLoopAnim", "s32"),
    ("ssFaceGrabChargeMissAnim", "FaceGrabChargeMissAnim", "s32"), ("ssFaceGrabAnim", "FaceGrabAnim", "s32"),
    ("ssCloneSpawnCount", "@ssCloneSpawnCount", "i"), ("ssCloneSpawn0", "@ssCloneSpawn0", "f3"),
    ("ssCloneSpawn1", "@ssCloneSpawn1", "f3"), ("ssCloneSpawn2", "@ssCloneSpawn2", "f3"), ("ssCloneSpawn3", "@ssCloneSpawn3", "f3"),
    ("ssCollisionBox", "@ssCollisionBox", "rect"),
    ("shCloneSpawnCount", "@shCloneSpawnCount", "i"), ("shCloneSpawn0", "@shCloneSpawn0", "f3"),
    ("shCloneSpawn1", "@shCloneSpawn1", "f3"), ("shCloneSpawn2", "@shCloneSpawn2", "f3"), ("shCloneSpawn3", "@shCloneSpawn3", "f3"),
]

# Breakable (a Character too: its class settings come first, as for enemies)
BREAKABLE_FIELDS = [
    ("preDeathSound", "PreDeathSound", "s48"),  # (Breakable.GetDeathSound)
    ("animSet", "@animSet", "s96"),
    ("idleAnim", "IdleAnim", "s32"), ("preDeathAnimation", "PreDeathAnimation", "s32"),
    ("deathAnimation", "DeathAnimation", "s32"), ("postDeathAnimation", "PostDeathAnimation", "s32"),
    ("preDeathAnimationDuration", "PreDeathAnimationDuration", "f"), ("deathAnimationDuration", "DeathAnimationDuration", "f"),
    ("postDeathAnimationDuration", "PostDeathAnimationDuration", "f"),
    ("useGravity", "UseGravity", "b"), ("canOnlyBreakOnGround", "CanOnlyBreakOnGround", "b"),
    ("isPlayfield", "IsPlayfield", "b"),
    ("disableRepulseOnX", "DisableRepulseOnX", "b"), ("disableRepulseOnY", "DisableRepulseOnY", "b"),
    ("faceHitOnDeath", "FaceHitOnDeath", "b"),
    ("attackOnDeath", "AttackOnDeath", "attack"), ("attackOnDeathShoot", "AttackOnDeathShoot", "b"),
    ("attackOnDeath2", "AttackOnDeath2", "attack"),
    ("attackTargets", "AttackTargets", "enum:AttackTargetType"),
    ("attackRadius", "AttackRadius", "f"), ("attackRadiusPlayer", "AttackRadiusPlayer", "f"),
    ("attackRadiusOffset", "AttackRadiusOffset", "f3"),
    ("attackEvent", "AttackEvent", "enum:BreakableDeathState"), ("attackEvent2", "AttackEvent2", "enum:BreakableDeathState"),
    ("pickupSpawnEvent", "PickupSpawnEvent", "enum:BreakableDeathState"),
    ("despawnEvent", "DespawnEvent", "enum:BreakableDeathState"),
    ("blinkDuringDeath", "BlinkDuringDeath", "b"), ("postDeathResetToIdle", "PostDeathResetToIdle", "b"),
    ("deathHorizontalImpulse", "DeathHorizontalImpulse", "imp"), ("deathVerticalSpeed", "DeathVerticalSpeed", "f"),
    ("bumpEnabled", "BumpEnabled", "b"), ("blockWaveCompletion", "BlockWaveCompletion", "b"),
    # Its bump (knocked flying by a player riding into it)
    ("bumpAnimation", "BumpAnimation", "s32"), ("bumpZone", "BumpZone", "rect"),
    ("bumpBounceCount", "BumpBounceCount", "rng"), ("bumpBounceAngleRandomness", "BumpBounceAngleRandomness", "rng"),
    ("bumpBounceVerticalReboundMinSpeedX", "BumpBounceVerticalReboundMinSpeedX", "f"),
    ("bumpLaunchImpulseXY", "BumpLaunchImpulseXY", "f"), ("bumpLaunchImpulseZ", "BumpLaunchImpulseZ", "f"),
    ("bumpBounceDecelXY", "BumpBounceDecelXY", "f"),
    ("bumpBounceVerticalReboundMultiplierXY", "BumpBounceVerticalReboundMultiplierXY", "f"),
    ("bumpBounceVerticalReboundZ", "BumpBounceVerticalReboundZ", "rng"),
    ("bumpBounceVerticalReboundExtraFactor", "BumpBounceVerticalReboundExtraFactor", "f"),
    ("bumpDisappearDuration", "BumpDisappearDuration", "f"), ("bumpBlinkAwayDelay", "BumpBlinkAwayDelay", "rng"),
    ("manualAnimationOffset", "ManualAnimationOffset", "f3"),
    ("faceRightOnStart", "FaceRightOnStart", "b"),
    ("pickupToDrop", "@pickupToDrop", "i"),  # level object index of the pickup it drops (-1 for none)
    ("hasPickupPath", "@hasPickupPath", "b"),
    ("deathTrigger", "@deathTrigger", "i"),  # level object index of Character.DeathTriggerHandle's object (-1 for none)
    # Character.SnapRewardToLocation: the dropped pickup appears where this is (plus the offset)
    ("snapRewardToLocation", "SnapRewardToLocation", "b"), ("snapRewardOffset", "SnapRewardOffset", "f3"),
    # BalloonMiniGame: a pump (hurt only once its minigame has started) and the balloon it blows up
    ("isBalloon", "@isBalloon", "b"), ("balloonIndex", "BalloonIndex", "i"),
    # MetalheadGroundDud: a landed dud missile, ticking down to its explosion; hit, it flies back as a projectile
    ("isGroundDud", "@isGroundDud", "b"), ("dudSpawnAnim", "SpawnAnim", "s32"), ("dudTimeToDetonate", "TimeToDetonate", "f"),
    # SuperShredderClone: Super Shredder's shadow-link turret (its spawn animation SpawnAnim, its shot)
    ("isShredderClone", "@isShredderClone", "b"), ("cloneShootAnim", "ShootAnim", "s32"),
    ("cloneProjectileAttack", "@cloneProjectileAttack", "attack"),
    ("dudDeflectFXPath", "DeflectFXPath", "s48"), ("dudDeflectAttack", "DeflectProjectileAttack", "attack"),
    # Turret: every so often it pops out and attacks (its melee attack's boxes, or a projectile), then pops back in
    ("isTurret", "@isTurret", "b"), ("turretPreAttackAnim", "PreAttackAnimation", "s32"),
    ("turretPostAttackAnim", "PostAttackAnimation", "s32"), ("turretAttack", "@turretAttack", "attack"),
    ("turretAttackDelay", "AttackDelay", "f"), ("turretAttackInitialDelay", "AttackInitialDelay", "f"),
    ("turretAttackFXPath", "AttackFXPath", "s48"), ("turretAttackFXDuration", "AttackFXDuration", "f"),
    # MovingTurret: up and down a diagonal between its bounds in Y (none: it stays)
    ("isMovingTurret", "@isMovingTurret", "b"), ("movementSpeed", "MovementSpeed", "f"),
    ("movementAcceleration", "MovementAcceleration", "f"), ("movementLeft", "MovementLeft", "b"),
    ("movementInitialUp", "MovementInitialUp", "b"), ("movementBoundsY", "MovementBoundsY", "rng"),
    # BreakableDeactivator: broken, it switches its targets off (their level object indexes)
    ("deactivationEvent", "DeactivationEvent", "enum:BreakableDeathState"), ("deactivateCount", "@deactivateCount", "i"),
    ("deactivateTargets", "@deactivateTargets", "arr:LvlIndex:4"),
    # (Breakable.StateDeath's DeathSound, StateIdle's LandingSound on first landing; Character.HasShadow, a class
    # property, and RemoveShadowEvent: the death state its shadow goes off at, ProcessShadow)
    ("deathSound", "DeathSound", "s48"), ("landingSound", "LandingSound", "s48"),
    ("hasShadow", "@hasShadow", "b"), ("removeShadowEvent", "@removeShadowEvent", "enum:BreakableDeathState"),
    ("shadowType", "@shadowType", "enum:ShadowTypes"),  # (Character.ClassShadowType: MovingTurret's Blob)
]

# Projectile (and Throwable, its carried and falling kind)
PROJECTILE_FIELDS = [
    ("hitWallSound", "HitWallSound", "s48"), ("hitTargetSound", "HitTargetSound", "s48"), ("deathSound", "DeathSound", "s48"),
    ("postDeathSound", "PostDeathSound", "s48"),
    ("projClass", "@projClass", "i"),  # 0 Projectile/Throwable, 1 SplinterSuperFlyingKick, 2 KaraiSuperFlyingKick,
    # 3 KaraiSpecialAttackProjectile, 4 Boomerang, 5 RahzarBurp
    ("maxDistance", "MaxDistance", "f"),  # (SplinterSuperFlyingKick)
    ("autoScrollType", "AutoScrollStartingType", "enum:AutoScrollTypes"),  # (Projectile.Reset: AutoScrollType = AutoScrollStartingType)
    ("trailProject", "@trailProject", "i"),  # TrailParticleSystemPath's particle project (-1 for none)
    ("isThrowable", "@isThrowable", "b"),
    ("animSet", "@animSet", "s96"), ("collisionBox", "CollisionBox", "rect"),
    ("vulnerabilityBoxDepth", "VulnerabilityBoxDepth", "rng"), ("faceRightOnStart", "FaceRightOnStart", "b"),
    ("activeAnimation", "ActiveAnimation", "s32"),
    ("activeVerticalUpAnimation", "ActiveVerticalUpAnimation", "s32"),
    ("activeVerticalDownAnimation", "ActiveVerticalDownAnimation", "s32"),
    ("activeVerticalDownAnimationVerticalFlip", "ActiveVerticalDownAnimationVerticalFlip", "b"),
    ("activeDiagonalUpAnimation", "ActiveDiagonalUpAnimation", "s32"),
    ("activeDiagonalDownAnimation", "ActiveDiagonalDownAnimation", "s32"),
    ("activeDiagonalDownAnimationVerticalFlip", "ActiveDiagonalDownAnimationVerticalFlip", "b"),
    ("activeAnimationReverseOnFlip", "ActiveAnimationReverseOnFlip", "b"),
    ("preActiveAnimation", "PreActiveAnimation", "s32"),
    ("preActiveVerticalUpAnimation", "PreActiveVerticalUpAnimation", "s32"),
    ("preActiveVerticalDownAnimation", "PreActiveVerticalDownAnimation", "s32"),
    ("preActiveVerticalDownAnimationVerticalFlip", "PreActiveVerticalDownAnimationVerticalFlip", "b"),
    ("preActiveDiagonalUpAnimation", "PreActiveDiagonalUpAnimation", "s32"),
    ("preActiveDiagonalDownAnimation", "PreActiveDiagonalDownAnimation", "s32"),
    ("preActiveDiagonalDownAnimationVerticalFlip", "PreActiveDiagonalDownAnimationVerticalFlip", "b"),
    ("preActiveAnimationReverseOnFlip", "PreActiveAnimationReverseOnFlip", "b"),
    ("isStrictly2D", "IsStrictly2D", "b"), ("changeAnimDynamically", "ChangeAnimDynamically", "b"),
    ("canFlipHorizontal", "CanFlipHorizontal", "b"), ("canFlipVertical", "CanFlipVertical", "b"),
    ("deathAnimation", "DeathAnimation", "s32"), ("deathGroundAnimation", "DeathGroundAnimation", "s32"),
    ("postDeathAnimation", "PostDeathAnimation", "s32"), ("deathAnimationDuration", "DeathAnimationDuration", "f"),
    ("blinkOnDeath", "BlinkOnDeath", "b"), ("stopAnimationForBlinkOnDeath", "StopAnimationForBlinkOnDeath", "b"),
    ("waitForAnimationFinishForBlinkOnDeath", "WaitForAnimationFinishForBlinkOnDeath", "b"),
    ("timeLimit", "TimeLimit", "f"), ("armingDelay", "ArmingDelay", "f"),
    ("dieOnTimeLimit", "DieOnTimeLimit", "b"), ("dieOnHitTarget", "DieOnHitTarget", "b"),
    ("dieOnOutsideScene", "DieOnOutsideScene", "b"), ("deflectable", "Deflectable", "b"), ("dieOnDeflect", "DieOnDeflect", "b"),
    ("canCollideWithTiles", "CanCollideWithTiles", "b"),
    ("canHitWallOnX", "CanHitWallOnX", "b"), ("canHitWallOnY", "CanHitWallOnY", "b"), ("canHitWallOnZ", "CanHitWallOnZ", "b"),
    ("canBeAboveScreenWhileDropping", "CanBeAboveScreenWhileDropping", "b"),
    ("nullifyDamageOnDeath", "NullifyDamageOnDeath", "b"), ("activateDamageOnDeath", "ActivateDamageOnDeath", "b"),
    ("activateDamageOnPostDeath", "ActivateDamageOnPostDeath", "b"),
    ("customAttackTarget", "CustomAttackTarget", "enum:AttackTargetType"),
    ("bounceCount", "BounceCount", "rng"),
    ("minimumOffScreenTimeBeforeDestroying", "MinimumOffScreenTimeBeforeDestroying", "f"),
    ("hasDeathFX", "@hasDeathFX", "b"), ("hasPostDeathFX", "@hasPostDeathFX", "b"),
    ("deathParticleFXPath", "DeathParticleFXPath", "s32"), ("postDeathParticleFXPath", "PostDeathParticleFXPath", "s32"),
    # MetalheadMissile: up off the screen, then down on a target (a dud: lands as a ground dud, its pool)
    ("mhTimeBeforeTargeting", "TimeBeforeTargeting", "f"), ("mhTimeBeforeFalling", "TimeBeforeFalling", "f"),
    ("mhKnockbackSpeed", "KnockbackSpeed", "f"), ("mhGroundDudPool", "@mhGroundDudPool", "i"), ("mhIsDud", "IsDud", "b"),
    # (ChromeDomeMissile's are TimeBeforeTargeting and TimeBeforeFalling too)
    # Throwable
    ("idleAnimation", "IdleAnimation", "s32"), ("visibleWhenWaiting", "VisibleWhenWaiting", "b"),
    ("triggeredAttack", "TriggeredAttack", "attack"), ("canCameraShakeOnImpact", "CanCameraShakeOnImpact", "b"),
    ("breakOnDrop", "BreakOnDrop", "b"), ("classActivationDelay", "ClassActivationDelay", "f"),
    ("extraActivationDelay", "ExtraActivationDelay", "f"), ("gravityFactor", "GravityFactor", "f"),
    ("warningAnimation", "WarningAnimation", "s32"), ("showWarningMarker", "ShowWarningMarker", "b"),
    ("attackTargets", "AttackTargets", "enum:AttackTargetType"), ("blockWaveCompletion", "BlockWaveCompletion", "b"),
    # Its shadow (Projectile.HasShadow: the level's default type, none on a stage of reticles), drawn from another of its
    # animations if it has one (ShadowOverrideAnimation: the jetpacks' bullets')
    ("hasShadow", "HasShadow", "b"), ("shadowOverrideAnimation", "ShadowOverrideAnimation", "s32"),
]

CAMBLOCK_FIELDS = [
    ("zone", "Zone", "rect"),
    ("pathPosRatio", "PathPosRatio", "f"), ("pathMin", "PathMin", "f"), ("pathMax", "PathMax", "f"),
    # (GroupHorizontalWanderManager's screen offsets while it's on: 0 for the defaults)
    ("wanderScreenOffsetPositionTop", "WanderScreenOffsetPositionTop", "f"),
    ("wanderScreenOffsetPositionMiddle", "WanderScreenOffsetPositionMiddle", "f"),
    ("wanderScreenOffsetPositionBottom", "WanderScreenOffsetPositionBottom", "f"),
    ("triggerPoint", "TriggerPoint", "enum:TriggeredAt"), ("delayStart", "DelayStart", "f"),
    ("neverUnlockCamera", "NeverUnlockCamera", "b"), ("isManagedManually", "IsManagedManually", "b"),
    ("firstWave", "@firstWave", "i"), ("waveCount", "@waveCount", "i"),
    ("introWave", "@introWave", "i"), ("firstEndBlock", "@firstEndBlock", "i"), ("endBlockCount", "@endBlockCount", "i"),
    # (survival: a boss wave's block (StartWave resets its first wave's members and sends them a wave start); its
    # SurvivalCameraBlockTrigger's camera bounce)
    ("hasSurvivalBoss", "HasSurvivalBoss", "b"), ("cameraBounceFactor", "@cameraBounceFactor", "f"),
]

WAVE_FIELDS = [
    ("group", "@group", "i"),
    ("enemyThresholdToNextWave", "EnemyThresholdToNextWave", "i"), ("delayToNextWave", "DelayToNextWave", "f"),
    ("startActive", "StartActive", "b"), ("availableDifficulty", "AvailableDifficulty", "flags:WAVE_DIFFICULTY"),
]

# Player-only class settings (Player), next to each playable character's LvlCharClass.
PLAYER_FIELDS = [
    # The player's sounds (Player's) and its character's voice lines (CharacterInfo's, "info" prefixed)
    ("ninjaPowerBar1FilledSound", "NinjaPowerBar1FilledSound", "s32"),
    ("ninjaPowerBar2FilledSound", "NinjaPowerBar2FilledSound", "s32"),
    ("ninjaPowerBar3FilledSound", "NinjaPowerBar3FilledSound", "s32"),
    ("chargeAttackSoundLoop", "ChargeAttackSoundLoop", "s48"), ("slidingKickSound", "SlidingKickSound", "s32"),
    ("koSound", "KOSound", "s32"),
    # The HUD's: the character's short name (English), its lives' color, its spawn ID bubble's colors
    ("infoShortName", "@infoShortName", "s32"), ("infoMenuStarAColor", "@infoMenuStarAColor", "rgba"),
    ("infoSpawnIDBaseColor", "@infoSpawnIDBaseColor", "rgba"), ("infoSpawnIDFlashColor", "@infoSpawnIDFlashColor", "rgba"),
    ("infoShoulderThrowSound", "@infoShoulderThrowSound", "s48"),
    ("infoComboFinisherSound", "@infoComboFinisherSound", "s48"),
    ("infoSpawnSound", "@infoSpawnSound", "s48"),
    ("infoTauntSound", "@infoTauntSound", "s48"),
    ("infoKOSound", "@infoKOSound", "s48"),
    ("infoVictorySound", "@infoVictorySound", "s48"),
    ("infoKnockDownSound", "@infoKnockDown", "s48"),
    ("infoLevelIntroSound", "@infoLevelIntroSound", "s48"),
    ("infoNinjaPowerDepletedSound", "@infoNinjaPowerDepletedSound", "s48"),
    ("infoActivateTrapSound", "@infoActivateTrap", "s48"),
    ("infoPizzaPickupSound", "@infoPizzaPickupSound", "s48"),
    ("infoNinjaPowerPizzaPickupSound", "@infoNinjaPowerPizzaPickupSound", "s48"),
    ("infoSuperPizzaPickupSound", "@infoSuperPizzaPickupSound", "s48"),
    ("infoSushiPickupSound", "@infoSushiPickupSound", "s48"),
    ("infoFallInManholeSound", "@infoFallInManholeSound", "s48"),
    ("infoBittenSound", "@infoBittenSound", "s48"),
    ("infoSwangAroundSound", "@infoSwangAroundSound", "s48"),
    # Karai's slam (Karai's class settings; zero for the others)
    ("slamUpwardMaxSpeed", "SlamUpwardMaxSpeed", "f"), ("slamUpwardAcceleration", "SlamUpwardAcceleration", "f"),
    ("slamUpwardDuration", "SlamUpwardDuration", "f"), ("slamGroundImpactReach", "SlamGroundImpactReach", "f2"),
    ("slamGroundImpactFreeze", "SlamGroundImpactFreeze", "f"), ("isSlamVictimHittingOthers", "IsSlamVictimHittingOthers", "b"),
    ("shoulderThrowAttack", "ShoulderThrowAttackName", "attack"), ("hasSuplex", "HasSuplex", "b"),
    ("impulseFactors", "ImpulseFactors", "f2"), ("grabRecovery", "GrabRecovery", "f"),
    ("hasCustomSlam", "@hasCustomSlam", "b"),
    # CharacterInfo
    ("internalName", "@internalName", "s32"), ("superJumpFXAnimation", "@superJumpFXAnimation", "s32"),
    ("specialFlashColor", "@specialFlashColor", "rgba"), ("specialTrailColor", "@specialTrailColor", "rgba"),
    ("reviveFlash", "@reviveFlash", "flash"), ("superJumpFlash", "@superJumpFlash", "flash"),
    ("whirlwindFlash", "@whirlwindFlash", "flash"), ("infiniteNinjaPowerFlash", "@infiniteNinjaPowerFlash", "flash"),
    ("ninjaPowerGainFlash", "@ninjaPowerGainFlash", "flash"),
    # (radical mode's: its start's three trail colors, its flash's base color and cycle, its trail's three colors)
    ("radicalModeStartColor1", "@radicalModeStartColor1", "rgba"), ("radicalModeStartColor2", "@radicalModeStartColor2", "rgba"),
    ("radicalModeStartColor3", "@radicalModeStartColor3", "rgba"), ("radicalModeFlashBaseColor", "@radicalModeFlashBaseColor", "rgba"),
    ("radicalModeTrailColor1", "@radicalModeTrailColor1", "rgba"), ("radicalModeTrailColor2", "@radicalModeTrailColor2", "rgba"),
    ("radicalModeTrailColor3", "@radicalModeTrailColor3", "rgba"),
    ("radicalModeFlashCycleDuration", "@radicalModeFlashCycleDuration", "f"),
    ("radicalModeFlashIntensity", "@radicalModeFlashIntensity", "f"),
    ("startLassoGrabSound", "StartLassoGrabSound", "s48"), ("startBurntReactionSound", "StartBurntReactionSound", "s48"),
    ("startElectrifiedReactionSound", "StartElectrifiedReactionSound", "s48"),
    ("startFrozenReactionSound", "StartFrozenReactionSound", "s48"),
    ("startSquishedSound", "StartSquishedSound", "s48"), ("deflectSound", "DeflectSound", "s48"),
    # Specials
    ("specialFlashOffset", "SpecialFlashOffset", "f2"),
    ("specialAttackMoveSpeed", "SpecialAttackMoveSpeed", "f"),
    ("specialAttackMoveAcceleration", "SpecialAttackMoveAcceleration", "f"),
    ("specialAttackMoveSpeedOnlyOnInput", "SpecialAttackMoveSpeedOnlyOnInput", "b"),
    ("superFlyingKickImpulse", "SuperFlyingKickImpulse", "imp"),
    ("hasSuperDiveKickGroundImpact", "@hasSuperDiveKickGroundImpact", "b"),
    ("runLightningModeAnim", "RunLightningModeAnim", "s32"), ("runLightningModeMaxAnim", "RunLightningModeMaxAnim", "s32"),
    # Each character's own special settings (Mona, Karai, Mondo, Usagi; 0 for the others)
    ("specialAttackProjectileCount", "SpecialAttackProjectileCount", "i"),
    ("specialAttackProjectileSpawnCount", "SpecialAttackProjectileSpawnCount", "i"),
    ("specialAttackProjectileSpawnDelay", "SpecialAttackProjectileSpawnDelay", "f"),
    ("superDiveKickInitialVerticalSpeed", "SuperDiveKickInitialVerticalSpeed", "f"),
    ("superDiveKickLoopDuration", "SuperDiveKickLoopDuration", "f"),
    ("superDiveKickGroundImpactReach", "SuperDiveKickGroundImpactReach", "f2"),   # (Usagi's own)
    ("superDiveKickGroundImpactFreeze", "SuperDiveKickGroundImpactFreeze", "f"),
    ("superDiveKickMoveAcceleration", "SuperDiveKickMoveAcceleration", "f"),
    ("superDiveKickMoveSpeed", "SuperDiveKickMoveSpeed", "f"),
    ("superDiveKickMoveSpeedOnlyOnInput", "SuperDiveKickMoveSpeedOnlyOnInput", "b"),
    # Mondo's dive kick: a hit bounces him up into a jump he steers after a moment
    ("diveKickJumpHorizontalSpeed", "DiveKickJumpHorizontalSpeed", "f"),
    ("diveKickJumpVerticalSpeed", "DiveKickJumpVerticalSpeed", "f"),
    ("diveKickBounceMovementDelay", "DiveKickBounceMovementDelay", "f"),
    ("jumpAfterDiveKickMoveSpeed", "JumpAfterDiveKickMoveSpeed", "f"),
    # Each character's super flying kick (its own class properties; 0 for the others)
    ("superFlyingKickAttackButtonHoldDurationMax", "SuperFlyingKickAttackButtonHoldDurationMax", "f"),
    ("superFlyingKickClimbHeight", "SuperFlyingKickClimbHeight", "f"),
    ("superFlyingKickClimbHorizontalSpeed", "SuperFlyingKickClimbHorizontalSpeed", "f"),
    ("superFlyingKickClimbVerticalSpeed", "SuperFlyingKickClimbVerticalSpeed", "f"),
    ("superFlyingKickCloneCount", "SuperFlyingKickCloneCount", "i"),
    ("superFlyingKickCloneDelay", "SuperFlyingKickCloneDelay", "f"),
    ("superFlyingKickComboMovementSpeed", "SuperFlyingKickComboMovementSpeed", "f"),
    ("superFlyingKickDizzyImpactImpulse", "SuperFlyingKickDizzyImpactImpulse", "imp"),
    ("superFlyingKickEnemyFloatTime", "SuperFlyingKickEnemyFloatTime", "f"),
    ("superFlyingKickEnemyHitCount", "SuperFlyingKickEnemyHitCount", "i"),
    ("superFlyingKickEnemyHitDelay", "SuperFlyingKickEnemyHitDelay", "f"),
    ("superFlyingKickEnemyOffset", "SuperFlyingKickEnemyOffset", "f2"),
    ("superFlyingKickEnemyShakeAmplitude", "SuperFlyingKickEnemyShakeAmplitude", "f"),
    ("superFlyingKickEnemyShakeFrequency", "SuperFlyingKickEnemyShakeFrequency", "f"),
    ("superFlyingKickEnemyVerticalOffset", "SuperFlyingKickEnemyVerticalOffset", "f"),
    ("superFlyingKickFinisherEnemyOffset", "SuperFlyingKickFinisherEnemyOffset", "f2"),
    ("superFlyingKickFinisherFreezeDuration", "SuperFlyingKickFinisherFreezeDuration", "f"),
    ("superFlyingKickFinisherShakeDuration", "SuperFlyingKickFinisherShakeDuration", "f"),
    ("superFlyingKickFinisherShakeIntensity", "SuperFlyingKickFinisherShakeIntensity", "f2"),
    ("superFlyingKickFloatSpeed", "SuperFlyingKickFloatSpeed", "f"),
    ("superFlyingKickHitDelay", "SuperFlyingKickHitDelay", "f"),
    ("superFlyingKickJumpSpeed", "SuperFlyingKickJumpSpeed", "f2"),
    ("superFlyingKickProjectileCount", "SuperFlyingKickProjectileCount", "i"),
    ("superFlyingKickProjectileDelay", "SuperFlyingKickProjectileDelay", "f"),
    ("superFlyingKickProjectileSpacing", "SuperFlyingKickProjectileSpacing", "f"),
    ("superFlyingKickProjectileSpacingInitial", "SuperFlyingKickProjectileSpacingInitial", "f"),
    ("superFlyingKickRepositionDuration", "SuperFlyingKickRepositionDuration", "f"),
    ("superFlyingKickRollBounceCount", "SuperFlyingKickRollBounceCount", "i"),
    ("superFlyingKickRollBounceHorizontalImpulse", "SuperFlyingKickRollBounceHorizontalImpulse", "imp"),
    ("superFlyingKickRollBounceVerticalImpulse", "SuperFlyingKickRollBounceVerticalImpulse", "imp"),
    ("superFlyingKickRollFinisherFreezeDuration", "SuperFlyingKickRollFinisherFreezeDuration", "f"),
    ("superFlyingKickRollFinisherKnockdownHorizontalImpulse", "SuperFlyingKickRollFinisherKnockdownHorizontalImpulse", "imp"),
    ("superFlyingKickRollFinisherKnockdownVerticalImpulse", "SuperFlyingKickRollFinisherKnockdownVerticalImpulse", "imp"),
    ("superFlyingKickRollFinisherShakeDuration", "SuperFlyingKickRollFinisherShakeDuration", "f"),
    ("superFlyingKickRollFinisherShakeIntensity", "SuperFlyingKickRollFinisherShakeIntensity", "f2"),
    ("superFlyingKickSmallHitShakeDuration", "SuperFlyingKickSmallHitShakeDuration", "f"),
    ("superFlyingKickSmallHitShakeIntensity", "SuperFlyingKickSmallHitShakeIntensity", "f2"),
    ("superFlyingKickStartupVerticalSpeed", "SuperFlyingKickStartupVerticalSpeed", "f"),
    # Co-op (Player's): cheering up and reviving another player, its reach (an ellipse; the radius its larger side),
    # where it goes beside the other, the revive's effect and the get-up's delay
    ("cheerUpReach", "CheerUpReach", "f2"), ("reviveReach", "ReviveReach", "f2"),
    ("cheerUpPositionOffsetX", "CheerUpPositionOffsetX", "f"), ("revivePositionOffsetX", "RevivePositionOffsetX", "f"),
    ("reviveFXOffset", "ReviveFXOffset", "f3"), ("reviveAnimDelay", "ReviveAnimDelay", "f"),
    ("infoRevivingSound", "@infoRevivingSound", "s48"),
    # (and what it shows over itself, RenderOverlay's: a downed player's revive bubble, a reviver's button and gauge)
    ("reviveAnimOffset", "ReviveAnimOffset", "f2"), ("reviveInstigatorHUDOffset", "ReviveInstigatorHUDOffset", "f2"),
    # Co-op attacks (StartCoopAttack): the character's call as it starts one, and its reply when it's the partner
    ("infoCoopAttackSound", "@infoCoopAttackSound", "s48"), ("infoCoopAttackReplySound", "@infoCoopAttackReplySound", "s48"),
]

# Object pools (GameObjectPoolManager): pooled objects sit after the scene's objects in the object table.
POOL_FIELDS = [
    ("key", "@key", "s64"),
    ("firstObject", "@firstObject", "i"), ("count", "@count", "i"),
    ("sceneObject", "@sceneObject", "i"),  # SceneInstance pools: the scene object they copy; -1 otherwise
    ("sceneRoom", "@sceneRoom", "i"),  # (and the room it's in: sceneObject is its index there)
]

# Stage.Init's rooms (a stage's scenes): their objects (a contiguous range of LvlObject[]; references within a room are
# indices from its first object) and stage files.
ROOM_FIELDS = [
    ("firstObject", "@firstObject", "i"), ("objectCount", "@objectCount", "i"),
    ("stagePath", "@stagePath", "s96"), ("scenePath", "@scenePath", "s96"),
]

# AnimatedSpawner
SPAWNER_FIELDS = [
    ("pool", "@pool", "i"),
    ("addSpawneeToWave", "AddSpawneeToWave", "b"), ("spawnHorizontalFlipped", "SpawnHorizontalFlipped", "b"),
    ("spawnStrategy", "SpawnStrategy", "enum:SpawnStrategy"),
    ("jumpToPositionAngleHorizontal", "JumpToPositionAngleHorizontal", "f"),
    ("jumpToPositionAngleVertical", "JumpToPositionAngleVertical", "f"),
    ("spawnAnim", "SpawnAnim", "s48"), ("currentAnimation", "CurrentAnimation", "s48"),
    ("animSet", "AnimationSet", "s96"), ("startVisible", "StartVisible", "b"),
    ("horizontalFlip", "HorizontalFlip", "b"),
    # (drawing) its animator's palette row, and its render priority's layer ("": the default one)
    ("shaderPaletteIndex", "ShaderPaletteIndex", "i"), ("renderPriority", "@renderPriority", "s32"),
    # (drawing) its equipment's animator (EquipmentAnimationSet: the spear or guandao it holds), its shadow
    # (BasicShadowAnimatedGameObject: ShadowEnabled, under its detection zone or at the override height)
    ("equipAnimSet", "@equipAnimSet", "s96"), ("currentEquipmentAnimation", "CurrentEquipmentAnimation", "s48"),
    ("spawnEquipmentAnimation", "SpawnEquipmentAnimation", "s48"), ("shadowEnabled", "@shadowEnabled", "b"),
    ("shadowDetectionZone", "@shadowDetectionZone", "rect"),
    ("shadowFloorHeightOverride", "@shadowFloorHeightOverride", "f"),
]

# BasicAnimatedGameObject (stage decorations and cutscene puppets): an animation playing in place.
# Pickups (Pickup, BoxPickup and the pizzas)
PICKUP_FIELDS = [
    ("kind", "@kind", "enum:PickupKind"), ("animSet", "@animSet", "s96"), ("useGravity", "UseGravity", "b"),
    ("classPickupZone", "ClassPickupZone", "rect"), ("classPickupDepth", "ClassPickupDepth", "rng"),
    ("partyPickupZone", "@partyPickupZone", "rect"), ("partyPickupDepth", "@partyPickupDepth", "rng"),
    ("killOnPickup", "KillOnPickup", "b"), ("healAmount", "@healAmount", "i"), ("partyHealAmount", "@partyHealAmount", "i"),
    ("scoreReward", "@scoreReward", "i"), ("collisionBox", "CollisionBox", "rect"), ("visible", "Visible", "b"),
    ("canFlashDuringIdle", "CanFlashDuringIdle", "b"), ("canFlashDuringCollect", "CanFlashDuringCollect", "b"),
    ("flashPalette", "FlashPalette", "i"), ("openBoxDetectionRadius", "@openBoxDetectionRadius", "f"),
    ("pickupSound", "PickupSound", "s48"), ("pickupVO", "@pickupVO", "i"), ("shaderPaletteIndex", "ShaderPaletteIndex", "i"),
    # BoxPickup's animations (empty: none; the sushi box has no steam)
    ("unopenedIdleAnim", "@unopenedIdleAnim", "s32"), ("openedIdleAnim", "@openedIdleAnim", "s32"),
    ("openedIdleSteamAnim", "@openedIdleSteamAnim", "s32"), ("openingAnim", "@openingAnim", "s32"),
    ("openingSteamAnim", "@openingSteamAnim", "s32"),
    # StatusEffectPizza: the status effect it gives (Player.StatusEffectTypes; Count: none) and for how long
    ("statusEffectType", "@statusEffectType", "i"), ("statusEffectDuration", "StatusEffectDuration", "f"),
    # Story mode's CameoPickup and SideMissionCollectible: the object's GUID (the save's record of it), its animations,
    # how long the collectible's post-pickup lasts, its voice-over and its celebration message (English, formatted)
    ("storyId", "@storyId", "guid"), ("storyIdleAnim", "@storyIdleAnim", "s32"),
    ("storyPickupAnim", "@storyPickupAnim", "s32"), ("storyPostPickupAnim", "@storyPostPickupAnim", "s32"),
    ("postPickupDuration", "PostPickupDuration", "f"), ("voiceOverOnPickup", "VoiceOverOnPickup", "s48"),
    ("celebrationMessage", "@celebrationMessage", "s64"),
    # FlyingPizza.HasShadow (the only pickup with a shadow)
    ("hasShadow", "@hasShadow", "b"),
    # CrystalShardPickup (survival's): its bounces, its spawn sound and the effect it spawns (spawned and picked up)
    ("initialUpwardSpeed", "InitialUpwardSpeed", "f"), ("bounceCountMax", "BounceCountMax", "f"),
    ("spawnSound", "SpawnSound", "s48"), ("pickupFXPath", "PickupFXPath", "s48"),
]

# AnimatedSpawnCoordinator: the scenery an enemy spawns through (a window it breaks, a bush), playing its
# animations as the enemy comes out.
SPAWN_COORDINATOR_FIELDS = [
    ("animSet", "@animSet", "s96"), ("faceRightOnStart", "FaceRightOnStart", "b"),
    ("idleAnim", "IdleAnim", "s32"), ("preSpawnAnim", "PreSpawnAnim", "s32"), ("preSpawnDuration", "PreSpawnDuration", "f"),
    ("postSpawnAnim", "PostSpawnAnim", "s32"), ("postSpawnOverlayAnim", "PostSpawnOverlayAnim", "s32"),
    ("offset", "Offset", "f3"), ("shakeIntensity", "ShakeIntensity", "f2"), ("shakeDuration", "ShakeDuration", "f"),
    ("freezeDuration", "FreezeDuration", "f"),
    ("renderPriority", "@renderPriority", "s32"),  # (drawing) its render priority's layer ("": the default one)
]

# Hazard (and Boulder): a stage danger hurting whoever comes within its radius
HAZARD_FIELDS = [
    ("animSet", "@animSet", "s96"), ("isBoulder", "@isBoulder", "b"), ("faceRightOnStart", "FaceRightOnStart", "b"),
    ("collisionBox", "CollisionBox", "rect"), ("vulnerabilityBoxDepth", "VulnerabilityBoxDepth", "rng"),
    ("attack", "Attack", "attack"), ("attackRadius", "AttackRadius", "f"), ("attackRadiusPlayer", "AttackRadiusPlayer", "f"),
    ("attackRadiusOffset", "AttackRadiusOffset", "f3"), ("attackTargets", "AttackTargets", "enum:AttackTargetType"),
    ("isMultihit", "IsMultihit", "b"),
    ("waitingAnimation", "@waitingAnimation", "s32"), ("activeAnimation", "@activeAnimation", "s32"),
    ("deathAnimation", "@deathAnimation", "s32"), ("offAnimation", "@offAnimation", "s32"),
    ("spinOnAnimation", "@spinOnAnimation", "s32"), ("spinOffAnimation", "@spinOffAnimation", "s32"),
    ("deathFXPath", "DeathFXPath", "s48"), ("hitTargetSound", "HitTargetSound", "s48"),
    ("activeFXPool", "@activeFXPool", "i"),  # (ActiveFXPath's pool: its particles while it's active; -1 for none)
    ("timeLimit", "TimeLimit", "f"), ("onTimer", "OnTimer", "f"), ("offTimer", "OffTimer", "f"),
    ("offTimerInitial", "OffTimerInitial", "f"), ("dieOnHitTarget", "DieOnHitTarget", "b"),
    ("dieOnHitTargetDelay", "DieOnHitTargetDelay", "f"), ("blockWaveCompletionNonAutoScroll", "BlockWaveCompletionNonAutoScroll", "b"),
    ("despawnAfterDeath", "DespawnAfterDeath", "b"), ("blinkOnDeath", "BlinkOnDeath", "b"),
    ("stopAnimationForBlinkOnDeath", "StopAnimationForBlinkOnDeath", "b"),
    ("waitForAnimationFinishForBlinkOnDeath", "WaitForAnimationFinishForBlinkOnDeath", "b"),
    ("hasShadow", "HasShadow", "b"),
    # Boulder
    ("movementDir", "MovementDir", "f2"), ("movementSpeed", "MovementSpeed", "f"),
    ("movementAcceleration", "MovementAcceleration", "f"), ("rollSoundLoop", "RollSoundLoop", "s48"),
    ("rollSoundRequireOnGround", "RollSoundRequireOnGround", "b"), ("useGravity", "UseGravity", "b"),
    ("ignorePlayfieldCollisions", "IgnorePlayfieldCollisions", "b"),
    # Manhole (and Hazard's teleport on a hit)
    ("ignoreAutoScroll", "IgnoreAutoScroll", "b"), ("blockWaveCompletion", "BlockWaveCompletion", "b"),
    ("isBillboard", "@isBillboard", "b"), ("isManhole", "@isManhole", "b"), ("reach", "Reach", "f2"), ("reachOffset", "ReachOffset", "f2"),
    ("teleportTargetOnHit", "TeleportTargetOnHit", "b"), ("teleportOffset", "TeleportOffset", "f3"),
    ("showBubble", "ShowBubble", "b"), ("speechBubbleLocPrefix", "SpeechBubbleLocPrefix", "s32"),
    # (drawing) its render priority's layer (a Flat one lies on the floor, drawn on its layer all the same)
    ("renderPriority", "@renderPriority", "s32"),
    # SelfTriggerHazard: the trigger it makes for itself (its class zone and depth, at its position)
    ("isSelfTrigger", "@isSelfTrigger", "b"), ("selfTriggerZone", "TriggerZone", "rect"),
    ("selfTriggerDepth", "TriggerZoneDepth", "rng"),
    # LavaPit (a Manhole): closed (StartOpen) under its cover (its overlay) until a Stone Warrior leaps out of it, when
    # the cover shatters, flinging its shards (OpenAttackName's projectiles, from the cover's anchors); its embers
    ("isLavaPit", "@isLavaPit", "b"), ("startOpen", "StartOpen", "b"), ("overlayAnimSet", "@overlayAnimSet", "s96"),
    ("overlayIdleAnimation", "OverlayIdleAnimation", "s32"), ("overlayOpeningAnimation", "OverlayOpeningAnimation", "s32"),
    ("embersAnimSet", "@embersAnimSet", "s96"), ("embersIdleAnimation", "EmbersOverlayIdleAnimation", "s32"),
    ("openAttack", "@openAttack", "attack"), ("projectileSpawnOffsetZ", "ProjectileSpawnOffsetZ", "f"),
    # ExpandableHazard: a row of the same (so many, so far apart), each attacking around it
    ("isExpandable", "@isExpandable", "b"), ("expandSize", "Size", "i"), ("expandSpacing", "Spacing", "i"),
    # on an autoscroll stage: its warning at the screen's edge before it gets to the middle (WarningIcon)
    ("playWarningInAutoscroll", "@playWarningInAutoscroll", "b"),
    # Survival: it stays on outside the arena (Hazard.SurvivalEnabledOutsideArena)
    ("survivalEnabledOutsideArena", "SurvivalEnabledOutsideArena", "b"),
]

# StaticHazard (and Thrower: the monkeys): an animated object attacking every so often while on screen
STATIC_HAZARD_FIELDS = [
    ("animSet", "@animSet", "s96"), ("faceRightOnStart", "FaceRightOnStart", "b"),
    ("waitingAnimation", "WaitingAnimation", "s48"), ("idleAnimation", "IdleAnimation", "s48"),
    ("preAttackAnimation", "PreAttackAnimation", "s48"), ("attackAnimation", "AttackAnimation", "s48"),
    ("postAttackAnimation", "PostAttackAnimation", "s48"), ("overlayIdleAnimation", "OverlayIdleAnimation", "s48"),
    ("overlayPreAttackAnimation", "OverlayPreAttackAnimation", "s48"),
    ("overlayAttackAnimation", "OverlayAttackAnimation", "s48"),
    ("overlayPostAttackAnimation", "OverlayPostAttackAnimation", "s48"),
    ("attack", "Attack", "attack"), ("attackTargets", "AttackTargets", "enum:AttackTargetType"),
    ("attackDelay", "AttackDelay", "f"), ("attackDuration", "AttackDuration", "f"),
    ("attackSoundLoop", "AttackSoundLoop", "s48"), ("renderPriority", "@renderPriority", "s32"),
    # Thrower
    ("isThrower", "@isThrower", "b"), ("targetSelection", "@targetSelection", "i"), ("targetZone", "TargetZone", "rect"),
    ("adjustHorizontalSpeedToHitTarget", "AdjustHorizontalSpeedToHitTarget", "b"),
    # StaticHazard.AlwaysHurt: its attack's damage info made on reset
    ("alwaysHurt", "AlwaysHurt", "b"),
    # Laser: its beam (a ray at its angle) hurts whoever's in it while it attacks
    ("isLaser", "@isLaser", "b"), ("beamAngle", "BeamAngle", "f"), ("beamRadius", "BeamRadius", "f"),
    # BaxterLaser: a cannon Baxter slides in from the side and fires (its beam: its animation's attack boxes)
    ("isBaxterLaser", "@isBaxterLaser", "b"), ("isFrenzy", "@isFrenzy", "b"),
    ("hiddenPositionOffsetX", "HiddenPositionOffsetX", "f"), ("moveToShowDuration", "MoveToShowDuration", "f"),
]

# AutoScrollLayerInfo: one strip of the scrolling backdrop (its sprites repeat along the scroll)
SCROLL_LAYER_FIELDS = [
    ("name", "Name", "s32"), ("animSet", "@animSet", "s96"), ("animation", "Animation", "s48"),
    ("transitionAnimation", "TransitionAnimation", "s48"), ("offset", "Offset", "f2"),
    ("parallaxFactor", "ParallaxFactor", "f2"), ("transitionAxis", "TransitionAxis", "enum:AutoScrollTransitionAxis"),
    ("repeatEnabled", "RepeatEnabled", "b"), ("repeatSpacing", "RepeatSpacing", "f2"),
    ("repeatDirection", "RepeatDirection", "f2"), ("priority", "Priority", "s32"), ("visible", "Visible", "b"),
]
AUTOSCROLL_MAX_LAYERS = 24

# AutoScrollController: the world scrolls by (its displacement's speed), carrying what's on the playfield
AUTOSCROLL_FIELDS = [
    ("initialAcceleration", "InitialAcceleration", "f3"), ("initialSpeed", "InitialSpeed", "f3"),
    ("initialMaxSpeed", "InitialMaxSpeed", "f3"), ("canApplyPassiveSpeed", "CanApplyPassiveSpeed", "b"),
    ("roomExitSound", "RoomExitSound", "s48"),
    # Its backdrop (drawing only)
    ("layerCount", "@layerCount", "i"), ("layers", "@layers", f"arr:LvlScrollLayer:{AUTOSCROLL_MAX_LAYERS}"),
]

# CameraBlockSequencer: the camera blocks, in their order (its runtime list: sorted, the starting one first)
SEQUENCER_MAX_BLOCKS = 32
SEQUENCER_FIELDS = [("camBlockCount", "@camBlockCount", "i")] + [
    (f"camBlock{i}", f"@camBlock{i}", "i") for i in range(SEQUENCER_MAX_BLOCKS)]

# VehicleSpawner: what the players ride from their spawn
VEHICLE_SPAWNER_FIELDS = [("vehicleStartingType", "VehicleStartingType", "enum:VehicleType")]

# AutoScrollLayerChange: what an arrangement does to one of the backdrop's layers
LAYER_CHANGE_FIELDS = [
    ("name", "Name", "s32"), ("offsetChange", "OffsetChange", "b"), ("offset", "Offset", "f2"),
    ("repeatDirectionChange", "RepeatDirectionChange", "b"), ("repeatDirection", "RepeatDirection", "f2"),
    ("repeatActive", "RepeatActive", "b"), ("animation", "Animation", "s48"),
    ("transitionAnimation", "TransitionAnimation", "s48"), ("animationForceImmediately", "AnimationForceImmediately", "b"),
    ("visible", "Visible", "b"),
]
ARRANGEMENT_MAX_LAYER_CHANGES = 8

# RoomExit.RoomExitStep: where the players walk, run or jump to on their way out (a random spot in its zone)
ROOM_EXIT_STEP_FIELDS = [
    ("action", "Action", "enum:RoomExitAction"), ("zone", "Zone", "rect"), ("keepPreviousY", "KeepPreviousY", "b"),
]
ROOM_EXIT_MAX_STEPS = 4
# RoomExit (a Trigger): a player walking into its zone sends everyone out to another room's entrance
ROOM_EXIT_FIELDS = [
    ("zone", "ZoneAtWorldPos", "rect"), ("roomExitDelay", "RoomExitDelay", "f"),
    ("targetRoom", "@targetRoom", "i"), ("targetEntrance", "TargetEntrance", "s32"),
    ("decelerateAutoScroll", "DecelerateAutoScroll", "f"), ("stopAutoScroll", "StopAutoScroll", "b"),
    ("stepCount", "@stepCount", "i"), ("steps", "RoomExitSteps", f"arr:LvlRoomExitStep:{ROOM_EXIT_MAX_STEPS}"),
]

# HowToPlayEvent: a How To Play sequence's scripted step: its player's input (actions "+" separated, after a delay, held
# so long) or movement (towards the target object, P1 or P2, after a delay, to a stopping distance), a wait (so long, or
# until the player is hurt; a dramatic pause first), the enemies magnetized, the player's attacks made to always hit
HOWTOPLAY_EVENT_FIELDS = [
    ("type", "Type", "enum:HowToPlayEventType"), ("playerIndex", "PlayerIndex", "i"),
    ("inputAction", "PlayerInputAction", "s64"), ("inputDelay", "PlayerInputDelay", "f"),
    ("inputHoldDuration", "PlayerInputHoldDuration", "f"),
    ("movementTarget", "@movementTarget", "i"),  # (a level object's index; HOWTOPLAY_TARGET_P1 / P2; -1: none)
    ("movementDelay", "PlayerMovementDelay", "f"), ("movementStoppingDistance", "PlayerMovementStoppingDistance", "f"),
    ("movementStopOnGrab", "PlayerMovementStopOnGrab", "b"), ("waitDuration", "WaitDuration", "f"),
    ("waitUntilHurt", "WaitUntilHurt", "b"), ("waitDramaticPauseDuration", "WaitDramaticPauseDuration", "f"),
]
HOWTOPLAY_MAX_EVENTS = 20
# HowToPlayDisplayInput: up to 4 of the controls text's actions flashed (their index among its [action=...] codes; -1:
# none), after a delay (or once the player is hurt), for so long
HOWTOPLAY_INPUT_FIELDS = [
    ("action1", "DisplayedActionIndex", "i"), ("action2", "DisplayedActionIndex2", "i"),
    ("action3", "DisplayedActionIndex3", "i"), ("action4", "DisplayedActionIndex4", "i"), ("delay", "Delay", "f"),
    ("holdDuration", "HoldDuration", "f"), ("waitUntilHurt", "WaitUntilHurt", "b"),
]
HOWTOPLAY_MAX_INPUTS = 8
# HowToPlaySequence: one of the How To Play's demonstrations (its players, its enemy group's wave, its events, the
# controls text and what its notes say)
HOWTOPLAY_SEQUENCE_FIELDS = [
    ("playerCharacter", "PlayerCharacter", "s32"), ("secondPlayerCharacter", "SecondPlayerCharacter", "s32"),
    ("secondPlayerSpawnPosition", "SecondPlayerSpawnPosition", "f3"), ("enemyGroup", "@enemyGroup", "i"),
    ("enemyHP", "EnemyHP", "i"), ("enemyCanAttack", "EnemyCanAttack", "b"), ("enemyCanMove", "EnemyCanMove", "b"),
    ("controlsText", "ControlsText", "s48"), ("extraNoteText", "ExtraNoteText", "s48"),
    ("powerLevelRequirement", "PowerLevelRequirement", "i"), ("showPlayerHUD", "ShowPlayerHUD", "b"),
    ("consumesNinjaPower", "ConsumesNinjaPower", "b"), ("replenishesNinjaPower", "ReplenishesNinjaPower", "b"),
    ("requiresFullNinjaPower", "RequiresFullNinjaPower", "b"), ("consumedHP", "ConsumedHP", "i"),
    ("restoredHPToOtherPlayer", "RestoredHPToOtherPlayer", "i"), ("noteTextDelay", "NoteTextDelay", "f"),
    ("playerCanBeHurt", "PlayerCanBeHurt", "b"), ("playerHurtEscapeRoll", "PlayerHurtEscapeRoll", "b"),
    ("playerHurtWakeUpRoll", "PlayerHurtWakeUpRoll", "b"), ("playerHurtQuickStand", "PlayerHurtQuickStand", "b"),
    ("playerStartingHPEnabled", "PlayerStartingHPEnabled", "b"), ("playerMinHP", "PlayerMinHP", "i"),
    ("playerStartingHPValue", "PlayerStartingHPValue", "i"), ("playerAlwaysHit", "PlayerAlwaysHit", "b"),
    ("playerSecondStartingHPValue", "PlayerSecondStartingHPValue", "i"),
    ("playerStartingNPEnabled", "PlayerStartingNPEnabled", "b"), ("playerStartingNPValue", "PlayerStartingNPValue", "i"),
    ("playerSecondStartingNPValue", "PlayerSecondStartingNPValue", "i"), ("playerRadicalMode", "PlayerRadicalMode", "b"),
    ("hideInArcadeMode", "HideInArcadeMode", "b"),
    ("eventCount", "@eventCount", "i"), ("events", "Events", f"arr:LvlHowToPlayEvent:{HOWTOPLAY_MAX_EVENTS}"),
    ("inputCount", "@inputCount", "i"), ("inputs", "DisplayInputs", f"arr:LvlHowToPlayInput:{HOWTOPLAY_MAX_INPUTS}"),
]

# Record types other records hold arrays of ("arr:<name>:<count>")
# A level object's index (-1: none)
INDEX_FIELDS = [("index", "@index", "i")]
INT_FIELDS = [("v", "v", "i")]
FLOAT_FIELDS = [("v", "v", "f")]
# PowerLevelStats (PowerLevels\PowerLevels, story mode's power levels: 1 on)
POWER_LEVEL_FIELDS = [("scoreCost", "scoreCost", "i"), ("type", "type", "enum:PowerLevelUnlockType"),
                      ("bonusType", "bonusType", "enum:BonusPowerLevelUnlockType"), ("amount", "amount", "i")]
# ChallengeInfo (story mode: the stage's, every difficulty's) and its English texts (TMNTExtract story)
CHALLENGE_FIELDS = [("difficulty", "difficulty", "i"), ("id", "id", "guid"), ("type", "type", "enum:ChallengeType"),
                    ("count", "count", "i"), ("item1", "item1", "s32"), ("item2", "item2", "s32"),
                    ("title", "title", "s96"), ("completed", "completed", "s96"), ("failed", "failed", "s96")]
# The settings' challenge string pairs a stage's challenges use: kind 0 DefeatChallengeEnemiesGroups (a group, an
# enemy class), 1 DefeatChallengeAttacksGroups (a group, an attack), 2 ChallengeHurtFromType ("a;b")
CHALLENGE_PAIR_FIELDS = [("kind", "kind", "i"), ("a", "a", "s32"), ("b", "b", "s48")]
SUBSTRUCTS = {"LvlChallenge": CHALLENGE_FIELDS, "LvlChallengePair": CHALLENGE_PAIR_FIELDS, "LvlPowerLevel": POWER_LEVEL_FIELDS, "LvlIndex": INDEX_FIELDS, "LvlScrollLayer": SCROLL_LAYER_FIELDS, "LvlLayerChange": LAYER_CHANGE_FIELDS,
              "LvlRoomExitStep": ROOM_EXIT_STEP_FIELDS, "LvlCurveKey": CURVE_KEY_FIELDS, "LvlBlimpSpawn": BLIMP_SPAWN_FIELDS,
              "LvlFrogDrop": FROG_DROP_FIELDS, "LvlHowToPlayEvent": HOWTOPLAY_EVENT_FIELDS,
              "LvlHowToPlayInput": HOWTOPLAY_INPUT_FIELDS, "LvlInt": INT_FIELDS, "LvlFloat": FLOAT_FIELDS}

# AutoScrollArrangement: a wave object changing the scroll's speed (and its layers: drawing)
ARRANGEMENT_FIELDS = [
    ("maxSpeed", "MaxSpeed", "f2"), ("acceleration", "Acceleration", "f2"), ("postWaitDuration", "PostWaitDuration", "f"),
    ("colorFlashEnabled", "ColorFlashEnabled", "b"),
    # (its flash on the foreground color overlay: ColorOverlayGameObject.StartFlash)
    ("colorFlashStartColor", "ColorFlashStartColor", "rgba"), ("colorFlashEndColor", "ColorFlashEndColor", "rgba"),
    ("colorFlashColorBlendDuration", "ColorFlashColorBlendDuration", "f"), ("colorFlashAlpha", "ColorFlashAlpha", "f"),
    ("colorFlashTotalDuration", "ColorFlashTotalDuration", "f"),
    ("cameraFadeEnabled", "CameraFadeEnabled", "b"),
    ("cameraFadeOutDuration", "CameraFadeOutDuration", "f"), ("cameraFadeHoldDuration", "CameraFadeHoldDuration", "f"),
    ("cameraFadeInDuration", "CameraFadeInDuration", "f"),
    ("layerChangeCount", "@layerChangeCount", "i"),
    ("layerChanges", "@layerChanges", f"arr:LvlLayerChange:{ARRANGEMENT_MAX_LAYER_CHANGES}"),
]

BASICANIM_FIELDS = [
    ("animSet", "@animSet", "s96"), ("currentAnimation", "CurrentAnimation", "s48"), ("initialFrame", "InitialFrame", "i"),
    ("useRandomFrame", "UseRandomFrame", "b"), ("startVisible", "StartVisible", "b"), ("horizontalFlip", "HorizontalFlip", "b"),
    ("shaderPaletteIndex", "ShaderPaletteIndex", "i"), ("hasShadow", "@hasShadow", "b"),
    # BasicShadowAnimatedGameObject: the floor under it (its shadow's) is found over this zone, unless overridden
    ("shadowDetectionZone", "@shadowDetectionZone", "rect"), ("shadowFloorHeightOverride", "@shadowFloorHeightOverride", "f"),
    # TriggerableBasicAnim: a wave's start (message 33) plays its trigger animation, which stays or returns to idle
    ("isTriggerable", "@isTriggerable", "b"), ("triggerAnimation", "TriggerAnimation", "s48"),
    ("stayTriggered", "StayTriggered", "b"),
    # CutsceneTenderizer (Stage 3's intro: the Tenderizer driving in, a BasicShadowAnimatedGameObject): its dust once
    # it's on screen, and gone half a second after it's left
    ("cutsceneTenderizer", "@cutsceneTenderizer", "b"),
    # where its stage file has it (its decoration's place, which game.c links it to): its level position, unless the
    # stage moved it on load (Stage 8's camera blocks, each at the origin with its objects)
    ("decorPos", "@decorPos", "f3"),
    # The camera blocks' triggered fade: its color, and the one it fades to while a camera block is active
    ("animationColor", "AnimationColor", "rgba"), ("triggeredColor", "TriggeredColor", "rgba"),
    # BasicSurvivalBackgroundObject: the animations it plays while the survival manager celebrates or the game is over,
    # and the character whose being played hides it
    ("isSurvivalBackground", "@isSurvivalBackground", "b"), ("victoryAnimation", "VictoryAnimation", "s48"),
    ("defeatAnimation", "DefeatAnimation", "s48"), ("hideWhenCharacterInScene", "HideWhenCharacterInScene", "s32"),
]

# TextureGameObject (only those with a triggered fade: the others never change): its colors, and where its stage file
# has it (the static image it draws, which game.c links it to)
TEXTURE_FIELDS = [
    ("textureColor", "TextureColor", "rgba"), ("triggeredColor", "TriggeredColor", "rgba"),
    # (its static image: the room's stage file's sprite of its name at its place, -1 for none; a place alone isn't
    # enough, another image can share it: a ground's top left corner)
    ("stageSprite", "@stageSprite", "i"),
]

# Cutscenes (Paris.Engine.Cutscenes.Cutscene): casts, then every chapter's actions in order.
CUTSCENE_FIELDS = [
    ("firstCast", "@firstCast", "i"), ("castCount", "@castCount", "i"),
    ("firstAction", "@firstAction", "i"), ("actionCount", "@actionCount", "i"),
    ("waitUntilPlayersReady", "WaitUntilPlayersReady", "b"), ("canSendCutsceneUnlockIfLocked", "CanSendCutsceneUnlockIfLocked", "b"),
]
# A cast: a scene object by name (GameObjectCutsceneCast), a player (PlayerCast), its own animation (AnimationCutsceneCast)
# or text (TextCutsceneCast).
CUTSCENE_CAST_FIELDS = [
    ("kind", "@kind", "i"), ("objectName", "@objectName", "s64"), ("playerId", "PlayerID", "i"),
    ("startVisible", "StartVisible", "b"), ("animSet", "@animSet", "s96"), ("startAnimation", "StartAnimation", "s32"),
    ("startHorizontalFlipped", "StartHorizontalFlipped", "b"), ("renderFlashTexture", "RenderFlashTexture", "b"),
    ("flashColor", "FlashColor", "rgba"),
    ("text", "@text", "s64"), ("font", "@font", "s32"), ("scale", "Scale", "f"), ("alignment", "@alignment", "i"),
    ("textColor", "TextColor", "rgba"), ("outlineColor", "OutlineColor", "rgba"), ("dropShadow", "DropShadow", "b"),
]
CUTSCENE_ACTION_FIELDS = [
    ("kind", "@kind", "i"), ("cast", "@cast", "i"), ("blocking", "IsBlocking", "b"),
    ("duration", "Duration", "f"), ("pos", "@pos", "f3"), ("targetCast", "@targetCast", "i"),
    ("easeType", "@easeType", "i"), ("easeDirection", "@easeDirection", "i"),
    ("anim", "@anim", "s48"), ("animByName", "@animByName", "b"), ("loop", "Loop", "i"), ("flag", "@flag", "b"),
    ("shake", "Shake", "f2"), ("fadeOut", "@fadeOut", "b"),
    ("intensity", "Intensity", "f"), ("anticAnim", "AnticAnim", "s32"), ("jumpAnim", "JumpAnim", "s32"),
    ("peakAnim", "PeakAnim", "s32"), ("fallAnim", "FallAnim", "s32"), ("landAnim", "LandAnim", "s32"),
    ("bgFromCurrent", "BackgroundColorFromCurrent", "b"), ("bgStart", "BackgroundColorStart", "rgba"),
    ("bgEnd", "BackgroundColorEnd", "rgba"), ("fgFromCurrent", "ForegroundColorFromCurrent", "b"),
    ("fgStart", "ForegroundColorStart", "rgba"), ("fgEnd", "ForegroundColorEnd", "rgba"),
    # PlaySFX's SndID / PlayMusic's Music and IntroMusic; PlayVoiceOverOnCharacterFromList's VOs (LvlCutsceneVO
    # entries) and NeedsToBeAlive
    ("sound", "@sound", "s48"), ("introMusic", "IntroMusic", "s48"), ("firstVO", "@firstVO", "i"),
    ("voCount", "@voCount", "i"), ("needsToBeAlive", "NeedsToBeAlive", "b"),
    # CameraFade's FadeColor (FadeType Out: fadeOut)
    ("fadeColor", "FadeColor", "rgba"),
    # ZoomAnimation's Zoom (its animator's scale at the end)
    ("zoom", "Zoom", "f"),
    # SpawnGameObject's GameObjectPath (its pool); ColorFade's TargetColor (drawing only)
    ("pool", "@pool", "i"), ("targetColor", "TargetColor", "rgba"),
]
# CharacterVOInfo: a voice line and the character (internal name) that says it.
CUTSCENE_VO_FIELDS = [("character", "Character", "s32"), ("sound", "Sound", "s48")]
# CutscenePlayer: plays one cutscene (an index into the level's) when active.
CUTSCENE_PLAYER_FIELDS = [
    ("cutscene", "@cutscene", "i"), ("canSendCutsceneLock", "CanSendCutsceneLock", "b"),
    ("startOnReset", "StartOnReset", "b"), ("renderedAsOverlay", "RenderedAsOverlay", "b"),
    ("isPausingPlayerKO", "IsPausingPlayerKO", "b"), ("takeoverCamera", "TakeoverCamera", "b"),
]
# LvlCutsceneAction.kind (the action classes Stage 1 uses)
CUTSCENE_ACTION_KINDS = ["WaitCutsceneAction", "PlayAnimationCutsceneAction", "EasingTranslationAction",
                         "TeleportCutsceneAction", "SetVisibilityCutsceneAction", "SetHorizontalFlipCutsceneAction",
                         "SetGameObjectCollisionsAction", "SpawnPlayerCutsceneAction", "ShakeCameraCutsceneAction",
                         "AlphaFadeCutsceneAction", "HopCutsceneAction", "FadePlayfieldAmbientColorsAction",
                         "PauseAnimationCutsceneAction", "PlaySFXCutsceneAction", "PlayVoiceOverOnCharacterFromList",
                         "StopMusicCutsceneAction", "PlayMusicCutsceneAction", "CameraFadeCutsceneAction",
                         "ZoomAnimationCutsceneAction", "RefreshAllPlayerCastsCutsceneAction", "DespawnCutsceneAction",
                         "SetActiveCutsceneAction", "SpawnGameObjectCutsceneAction", "ColorFadeCutsceneAction",
                         "DoLevelCompleteActionCutsceneAction",
                         # (survival: a hop that flashes the player as the portal spits it out; the dimension portals'
                         # generation, message 128)
                         "SurvivalSpawnInCutsceneAction", "SurvivalDimensionControlPortalGenerateCutsceneAction",
                         "WaitAnimationFinishCutsceneAction"]
# (Subclasses that add nothing: played as their base.)
CUTSCENE_ACTION_ALIASES = {"PlayAnimationWithShadowCutsceneAction": "PlayAnimationCutsceneAction",
                           # (its VO of one character: a list of that one, VO\<character>\<VO>)
                           "PlayVoiceOverOnCharacter": "PlayVoiceOverOnCharacterFromList"}
CUTSCENE_CAST_KINDS = ["GameObjectCutsceneCast", "PlayerCast", "AnimationCutsceneCast", "TextCutsceneCast"]
EASING_TYPES = ["Linear", "Sine", "Quadratic", "Cubic", "Quartic", "Quintic", "Elastic", "Bounce", "Back", "Step"]
EASING_DIRECTIONS = ["InOut", "In", "Out"]

# FX (Paris.Engine.Effects.FX): a pooled animation that plays and goes away.
FX_FIELDS = [
    ("animSet", "@animSet", "s96"), ("startAnimation", "StartAnimation", "s32"),
    ("dieOnAnimationFinish", "DieOnAnimationFinish", "b"), ("dieOnTimeLimit", "DieOnTimeLimit", "b"),
    ("timeLimitMin", "TimeLimitMin", "f"), ("timeLimitMax", "TimeLimitMax", "f"), ("persistent", "Persistent", "b"),
    ("parallaxFactor", "ParallaxFactor", "f2"), ("faceRightOnStart", "FaceRightOnStart", "b"),
    ("renderPriority", "@renderPriority", "s32"),  # (drawing) its render priority's layer ("": the default one)
]

# ParticleFX: up to 4 particle systems (Definitions), as indices into the level's particle projects.
PARTICLEFX_FIELDS = [
    ("timeLimit", "TimeLimit", "f"), ("startWithAutoScroll", "StartWithAutoScroll", "b"),
    ("shouldFinishWhenStopped", "ShouldFinishWhenStopped", "b"), ("definitionCount", "@definitionCount", "i"),
    ("project0", "@project0", "i"), ("project1", "@project1", "i"), ("project2", "@project2", "i"), ("project3", "@project3", "i"),
]

# ParticleSystemProject and its parts, flattened (each list is a range of a level-wide table).
PARTICLE_PROJECT_FIELDS = [
    ("firstEmitterInstance", "@firstEmitterInstance", "i"), ("emitterInstanceCount", "@emitterInstanceCount", "i"),
    ("firstEmitterPattern", "@firstEmitterPattern", "i"), ("emitterPatternCount", "@emitterPatternCount", "i"),
    ("firstParticlePattern", "@firstParticlePattern", "i"), ("particlePatternCount", "@particlePatternCount", "i"),
]
EMITTER_INSTANCE_FIELDS = [
    ("patternId", "PatternID", "i"), ("stopped", "Stopped", "b"), ("offset", "Offset", "f3"),
    ("attachToSystem", "AttachToSystem", "b"), ("emitterInstanceDelay", "EmitterInstanceDelay", "f"),
    ("clusterId", "ClusterID", "i"),
]
EMITTER_PATTERN_FIELDS = [
    ("stopped", "Stopped", "b"), ("emitterClassDelay", "EmitterClassDelay", "f"), ("looping", "Looping", "b"),
    ("firstParticleInstance", "@firstParticleInstance", "i"), ("particleInstanceCount", "@particleInstanceCount", "i"),
]
PARTICLE_INSTANCE_FIELDS = [
    ("patternId", "PatternID", "i"), ("disabled", "Disabled", "b"), ("hidden", "Hidden", "b"),
    ("particleInstanceDelay", "ParticleInstanceDelay", "f"), ("offset", "Offset", "f3"), ("offsetStep", "OffsetStep", "f3"),
    ("attachToSystem", "AttachToSystem", "b"), ("attachSpawnPointToSystem", "AttachSpawnPointToSystem", "b"),
    ("spawnShape", "SpawnShape", "enum:SpawnShape"), ("spawnRangeMax", "SpawnRangeMax", "f3"),
    ("spawnRangeMin", "SpawnRangeMin", "f3"), ("spawnScatter", "SpawnScatter", "f3"),
    ("spawnIntervalMin", "SpawnIntervalMin", "f"), ("spawnIntervalMax", "SpawnIntervalMax", "f"),
    ("spawnChance", "SpawnChance", "f"), ("spawnMaxLoops", "SpawnMaxLoops", "i"),
    ("spawnExtraParticlesPerEmit", "SpawnExtraParticlesPerEmit", "i"),
    ("timeLimitOverrideEnabled", "TimeLimitOverrideEnabled", "b"), ("timeLimitOverrideMin", "TimeLimitOverrideMin", "f"),
    ("timeLimitOverrideMax", "TimeLimitOverrideMax", "f"), ("angle", "Angle", "ap"), ("angleSpreadMin", "AngleSpreadMin", "ap"),
    ("angleSpreadMax", "AngleSpreadMax", "ap"), ("angleScatter", "AngleScatter", "ap"),
    ("angleSpreadPerExtraParticle", "AngleSpreadPerExtraParticle", "ap"),
    ("speedRatioMin", "SpeedRatioMin", "f"), ("speedRatioMax", "SpeedRatioMax", "f"),
    ("targetOffset", "TargetOffset", "f3"), ("targetEnabled", "TargetEnabled", "b"), ("priority", "Priority", "s32"),
    ("rotationAngle", "RotationAngle", "f"), ("rotationDelayMin", "RotationDelayMin", "f"),
    ("rotationDelayMax", "RotationDelayMax", "f"), ("rotationClockwise", "RotationClockwise", "b"),
    ("horizontalFlipped", "HorizontalFlipped", "b"), ("verticalFlipped", "VerticalFlipped", "b"),
    ("bounceEnabled", "BounceEnabled", "b"), ("bounceLimitMin", "BounceLimitMin", "i"), ("bounceLimitMax", "BounceLimitMax", "i"),
    ("bounceSurfaceSpeedRatioMin", "BounceSurfaceSpeedRatioMin", "f"),
    ("bounceSurfaceSpeedRatioMax", "BounceSurfaceSpeedRatioMax", "f"),
    ("bouncePerpendicularSpeedRatioMin", "BouncePerpendicularSpeedRatioMin", "f"),
    ("bouncePerpendicularSpeedRatioMax", "BouncePerpendicularSpeedRatioMax", "f"),
]
PARTICLE_PATTERN_FIELDS = [
    ("disabled", "Disabled", "b"), ("hidden", "Hidden", "b"), ("animSet", "@animSet", "s96"),
    ("audioMessageEnabled", "AudioMesssageEnabled", "b"),
    ("startAnimation", "StartAnimation", "s32"), ("startAnimationEnabled", "StartAnimationEnabled", "b"),
    ("idleAnimation", "IdleAnimation", "s32"), ("idleAnimationLoopCount", "IdleAnimationLoopCount", "i"),
    ("endAnimation", "EndAnimation", "s32"), ("endAnimationEnabled", "EndAnimationEnabled", "b"),
    ("rotationSpeed", "RotationSpeed", "f"), ("rotationSnap90", "RotationSnap90", "b"), ("blinkNearDeath", "BlinkNearDeath", "b"),
    ("startSpeed", "StartSpeed", "f3"), ("startAngularSpeed", "StartAngularSpeed", "ap"), ("startAccel", "StartAccel", "f3"),
    ("startAngularAccel", "StartAngularAccel", "ap"), ("startAccelDelay", "StartAccelDelay", "f"),
    ("enableMidSpeedAdjust", "EnableMidSpeedAdjust", "b"), ("midSpeed", "MidSpeed", "f3"), ("midAccel", "MidAccel", "f3"),
    ("midAngularAccel", "MidAngularAccel", "ap"), ("midAccelDelay", "MidAccelDelay", "f"),
    ("midAngularSpeed", "MidAngularSpeed", "ap"), ("endSpeed", "EndSpeed", "f3"), ("endAngularSpeed", "EndAngularSpeed", "ap"),
    ("gravityAccel", "GravityAccel", "f3"), ("gravityStartSpeedMin", "GravityStartSpeedMin", "f3"),
    ("gravityStartSpeedMax", "GravityStartSpeedMax", "f3"), ("gravityEndSpeed", "GravityEndSpeed", "f3"),
    ("disappearAtEndSpeed", "DisappearAtEndSpeed", "b"), ("timeLimitMin", "TimeLimitMin", "f"), ("timeLimitMax", "TimeLimitMax", "f"),
    ("spawnEmitterOnDeathClusterId", "SpawnEmitterOnDeathClusterID", "i"),
]

# Global settings (GameSettings; "E:" keys come from EngineSettings). source/settings.h aliases the struct.
# Survival (a dimension's level): SurvivalPortal and SurvivalSpawnPortal
SURVIVAL_PORTAL_FIELDS = [
    ("animSet", "@animSet", "s96"), ("portalReach", "PortalReach", "f2"), ("spawnHeightOffset", "SpawnHeightOffset", "f"),
    ("openedSound", "OpenedSound", "s32"), ("isSpawnPortal", "@isSpawnPortal", "b"), ("faceRightOnStart", "FaceRightOnStart", "b"),
]
# SurvivalManager.CameraBlockInfo (OnDimensionLoaded's, from the engine: TMNTExtract level survival:<name>): a camera block's
# zone, spawn points, spawn portal, portals (level object indices) and background groups (group indices)
SURVIVAL_CAMBLOCK_FIELDS = [
    ("camBlock", "camBlock", "i"), ("zone", "zone", "rect"),
    ("spawnPointCount", "@spawnPointCount", "i"), ("spawnPoints", "@spawnPoints", "arr:LvlIndex:8"),
    ("spawnPortal", "spawnPortal", "i"),
    ("portalCount", "@portalCount", "i"), ("portals", "@portals", "arr:LvlIndex:4"),
    ("backgroundGroupCount", "@backgroundGroupCount", "i"), ("backgroundGroups", "@backgroundGroups", "arr:LvlIndex:8"),
]
# SurvivalWaveInfo (the dimension's, as GetWavesByDimensionID lists them): its scene's name (the objects' name prefix),
# type and camera block (FindCameraBlockForWave: the level object index of the camera block it names, or of a camera
# block sequencer's first; -1 none)
SURVIVAL_WAVE_FIELDS = [
    ("namePrefix", "namePrefix", "s48"), ("waveType", "waveType", "enum:SurvivalWaveType"), ("camBlock", "@camBlock", "i"),
]
# SurvivalDimensionInfo (every dimension's, in the list's order)
# PlayerMutationInfo (PlayerMutationList: survival's boss transformations, Rocksteady, Bebop, Shredder)
MUTATION_FIELDS = [
    ("internalName", "InternalName", "s16"), ("maxHP", "MaxHP", "i"),
    ("walkSpeed", "WalkSpeed", "f"), ("walkAcceleration", "WalkAcceleration", "f"),
    ("runStartSpeedUsed", "RunStartSpeedUsed", "b"), ("runStartSpeed", "RunStartSpeed", "f"), ("runSpeed", "RunSpeed", "f"),
    ("runAcceleration", "RunAcceleration", "f"), ("sprintCanHover", "SprintCanHover", "b"),
    ("sprintHoverOffset", "SprintHoverOffset", "f3"), ("sprintHoverIntensity", "SprintHoverIntensity", "f"),
    ("sprintHoverSpeed", "SprintHoverSpeed", "f"), ("sprintMinimumDuration", "SprintMinimumDuration", "f"),
    ("sprintMaximumDuration", "SprintMaximumDuration", "f"), ("animSet", "@animSet", "s96"),
    ("idleAnim", "IdleAnimation", "s32"),
    ("walkAnim", "WalkAnimation", "s32"),
    ("sprintAnim", "SprintAnimation", "s32"),
    ("hitWallAnim", "HitWallAnimation", "s32"),
    ("hitWallRecoveryAnim", "HitWallRecoveryAnimation", "s32"),
    ("jumpAnim", "JumpAnimation", "s32"),
    ("fallAnim", "FallAnimation", "s32"),
    ("landAnim", "LandAnimation", "s32"),
    ("hurtAnim", "HurtAnimation", "s32"),
    ("knockdownAscendingAnim", "KnockdownAscendingAnimation", "s32"),
    ("knockdownDescendingAnim", "KnockdownDescendingAnimation", "s32"),
    ("downAnim", "DownAnimation", "s32"),
    ("getUpAnim", "GetUpAnimation", "s32"),
    ("heavySwingChargingAnim", "HeavySwingChargingAnimation", "s32"),
    ("heavySwingAttackTimeoutAnim", "HeavySwingAttackTimeoutAnimation", "s32"),
    ("specialCounterChargingAnim", "SpecialCounterChargingAnimation", "s32"),
    ("specialCounterChargeTimeoutAnim", "SpecialCounterChargeTimeoutAnimation", "s32"),
    ("celebrationAnim", "CelebrationAnimation", "s32"),
    ("diveBounceAnim", "DiveBounceAnimation", "s32"),
    ("heavySwingChargeFXOffset", "HeavySwingChargeFXOffset", "f3"),
    ("heavySwingChargeSparkFXOffset", "HeavySwingChargeSparkFXOffset", "f3"),
    ("celebrationReturnToIdle", "CelebrationReturnToIdle", "b"), ("playerSpawnIDOffset", "PlayerSpawnIDOffset", "f2"),
    ("standardAttack", "@standardAttack", "attack"),
    ("standardMovingAttack", "@standardMovingAttack", "attack"),
    ("standardAirAttack", "@standardAirAttack", "attack"),
    ("standardAttackFinisher", "@standardAttackFinisher", "attack"),
    ("standardMovingAttackFinisher", "@standardMovingAttackFinisher", "attack"),
    ("sprintAttack", "@sprintAttack", "attack"),
    ("heavySwingAttack", "@heavySwingAttack", "attack"),
    ("heavySwingAttackCharged", "@heavySwingAttackCharged", "attack"),
    ("specialAttack", "@specialAttack", "attack"),
    ("diveAttack", "@diveAttack", "attack"),
    ("standardAttackFinisherVOChance", "StandardAttackFinisherVOChance", "f"),
    ("heavySwingChargingDuration", "HeavySwingChargingDuration", "f"),
    ("heavySwingTimeoutTimeLimit", "HeavySwingTimeoutTimeLimit", "f"),
    ("heavySwingLungeSpeed", "HeavySwingLungeSpeed", "f"), ("heavySwingLungeDeceleration", "HeavySwingLungeDeceleration", "f"),
    ("heavySwingLungeEnabled", "HeavySwingLungeEnabled", "b"), ("specialIsCounter", "SpecialIsCounter", "b"),
    ("specialAttackDurationOverride", "SpecialAttackDurationOverride", "f"),
    ("specialCounterTimeoutTimeLimit", "SpecialCounterTimeoutTimeLimit", "f"),
    ("specialAttackRechargeSpeed", "SpecialAttackRechargeSpeed", "f"), ("height", "Height", "f"),
    ("diveKickBounceImpulse", "DiveKickBounceImpulse", "f"), ("diveKickBounceAccel", "DiveKickBounceAccel", "f"),
    ("diveKickMinDuration", "DiveKickMinDuration", "f"), ("diveKickNoDive", "DiveKickNoDive", "b"),
    ("diveKickNoBounce", "DiveKickNoBounce", "b"),
    ("activateTrap", "ActivateTrap", "s48"),
    ("levelIntroSound", "LevelIntroSound", "s48"),
    ("comboFinisherSound", "ComboFinisherSound", "s48"),
    ("spawnSound", "SpawnSound", "s48"),
    ("tauntSound", "TauntSound", "s48"),
    ("fallInManholeSound", "FallInManholeSound", "s48"),
    ("revivingSound", "RevivingSound", "s48"),
    ("ninjaPowerDepletedSound", "NinjaPowerDepletedSound", "s48"),
    ("kOSound", "KOSound", "s48"),
    ("victorySound", "VictorySound", "s48"),
    ("knockDown", "KnockDown", "s48"),
    ("pizzaPickupSound", "PizzaPickupSound", "s48"),
    ("ninjaPowerPizzaPickupSound", "NinjaPowerPizzaPickupSound", "s48"),
    ("superPizzaPickupSound", "SuperPizzaPickupSound", "s48"),
    ("sushiPickupSound", "SushiPickupSound", "s48"),
]
SURVIVAL_DIMENSION_FIELDS = [
    ("name", "Name", "s16"), ("dimensionNumber", "DimensionNumber", "i"), ("levelsAvailable", "LevelsAvailable", "f2"),
    ("canImportCommonWaves", "CanImportCommonWaves", "b"), ("hasFinalBoss", "HasFinalBoss", "b"),
    ("foregroundVisibleBeforeIntro", "ForegroundVisibleBeforeIntro", "b"), ("nextDimension", "NextDimension", "s16"),
    ("music", "Music", "s48"), ("musicIntro", "MusicIntro", "s48"), ("musicAlt", "MusicAlt", "s48"),
    ("musicAltIntro", "MusicAltIntro", "s48"),
]
SURVIVAL_FIELDS = [
    ("dimension", "@dimension", "i"),  # (this level's, in dimensions)
    ("dimensionCount", "@dimensionCount", "i"), ("dimensions", "@dimensions", "arr:LvlSurvivalDimension:8"),
    ("introCutscenePlayer", "introCutscenePlayer", "i"),  # (the level object: SurvivalIntroCutscenePlayer)
    ("introGroup", "@introGroup", "i"),  # (#Cutscene_SurvivalIntro)
    ("camBlockCount", "@camBlockCount", "i"), ("camBlocks", "@camBlocks", "arr:LvlSurvivalCamBlock:72"),
    ("waveCount", "@waveCount", "i"), ("waves", "@waves", "arr:LvlSurvivalWave:64"),
    # GameSettings
    ("dimensionSkipLevelMax", "SurvivalDimensionSkipLevelMax", "i"), ("startingLifeCount", "SurvivalStartingLifeCount", "i"),
    ("bossBattleStartingChance", "SurvivalBossBattleStartingChance", "f"),
    ("bossBattleCumulativeChance", "SurvivalBossBattleCumulativeChance", "f"),
    ("infiniteNinjaPowerDuration", "SurvivalInfiniteNinjaPowerDuration", "f"), ("whirlwindDuration", "SurvivalWhirlwindDuration", "f"),
    ("portalMaxDuration", "SurvivalPortalMaxDuration", "f"), ("waveCountLock", "SurvivalWaveCountLock", "i"),
    # (the solo rank weights per level: SurvivalSolo<Rank>WeightsPerLevel; one player)
    ("rank1Weights", "@rank1Weights", "arr:LvlFloat:12"), ("rank2Weights", "@rank2Weights", "arr:LvlFloat:12"),
    ("rank3Weights", "@rank3Weights", "arr:LvlFloat:12"),
    ("rank1WeightCount", "@rank1WeightCount", "i"), ("rank2WeightCount", "@rank2WeightCount", "i"),
    ("rank3WeightCount", "@rank3WeightCount", "i"),
    ("partyPizzaArenaCooldown", "SurvivalPartyPizzaArenaCooldown", "i"),
    ("partyPizzaArenaForceDropThreshold", "SurvivalPartyPizzaArenaForceDropThreshold", "i"),
    ("perksArenaCooldown", "SurvivalPerksArenaCooldown", "i"),
    ("vampireHPLossPerSec", "SurvivalVampireHPLossPerSec", "f"), ("vampireHPGainPerKill", "SurvivalVampireHPGainPerKill", "i"),
    ("perkDurations", "@perkDurations", "arr:LvlInt:8"),
    ("bruteEnemyDamageMulti", "SurvivalBruteEnemyDamageMulti", "f"), ("brutePlayerDamageMulti", "SurvivalBrutePlayerDamageMulti", "f"),
    ("allInEnemyDamageMulti", "SurvivalAllInEnemyDamageMulti", "f"),
    ("startingCrystalsRequired", "SurvivalStartingCrystalsRequired", "i"),
    ("incrementCrystalsRequired", "SurvivalIncrementCrystalsRequired", "i"),
    ("crystalShardsSmall", "SurvivalCrystalShardsSmall", "i"), ("crystalShardsMedium", "SurvivalCrystalShardsMedium", "i"),
    ("crystalShardsLarge", "SurvivalCrystalShardsLarge", "i"), ("crystalShardsKidsMode", "SurvivalCrystalShardsKidsMode", "i"),
    ("travelDeeperScore", "SurvivalTravelDeeperScore", "i"),
    ("chefPickupSpawnDistance", "SurvivalChefPickupSpawnDistance", "f"), ("chefComboPointsStep", "SurvivalChefComboPointsStep", "i"),
    ("rushSpeedMultiplierMax", "SurvivalRushSpeedMultiplierMax", "f"), ("rushComboPointsFactor", "SurvivalRushComboPointsFactor", "f"),
    ("healthierHPGain", "SurvivalHealthierHPGain", "i"),
    ("rewardWeights", "@rewardWeights", "arr:LvlFloat:17"),
    ("modifierChance", "@modifierChance", "arr:LvlFloat:8"), ("modifierChanceCount", "@modifierChanceCount", "i"),
    ("modifierChanceAddBeyond", "SurvivalModifierChanceAddBeyond", "f"), ("modifierChanceMax", "SurvivalModifierChanceMax", "f"),
    ("crystalShardDropChance", "@crystalShardDropChance", "arr:LvlFloat:3"),
    ("lowGravityAcceleration", "SurvivalLowGravityAcceleration", "f"), ("lowGravityMaxSpeed", "SurvivalLowGravityMaxSpeed", "f"),
    ("lowGravityJumpAcceleration", "SurvivalLowGravityJumpAcceleration", "f"),
    ("lowGravityDiveKick", "SurvivalLowGravityDiveKick", "f"), ("lowGravitySuperDiveKick", "SurvivalLowGravitySuperDiveKick", "f"),
    ("lowGravityFlyingGuillotine", "SurvivalLowGravityFlyingGuillotine", "f"),
    ("lowGravityRisingKick", "SurvivalLowGravityRisingKick", "f"),
    ("bouncingEnemiesPushbackFactor", "SurvivalBouncingEnemiesPushbackFactor", "f"),
    ("missileAttackInitialCooldown", "SurvivalMissileAttackInitialCooldown", "f"),
    ("missileAttackCooldown", "SurvivalMissileAttackCooldown", "f"), ("missileAttackCount", "SurvivalMissileAttackCount", "rng"),
    ("missileAttackSpawnDelay", "SurvivalMissileAttackSpawnDelay", "f"),
    ("strongWindSpeed", "SurvivalStrongWindSpeed", "f"), ("strongWindAcceleration", "SurvivalStrongWindAcceleration", "f"),
    ("strongWindInitialCooldown", "SurvivalStrongWindInitialCooldown", "f"),
    ("strongWindIntroDuration", "SurvivalStrongWindIntroDuration", "f"), ("strongWindCooldown", "SurvivalStrongWindCooldown", "f"),
    ("strongWindDuration", "SurvivalStrongWindDuration", "f"),
    ("arenaPendingDuration", "SurvivalArenaPendingDuration", "f"), ("newDimensionWaitDuration", "SurvivalNewDimensionWaitDuration", "f"),
    ("newDimensionDisplayDuration", "SurvivalNewDimensionDisplayDuration", "f"),
    ("spawnPortalOpenDuration", "SurvivalSpawnPortalOpenDuration", "f"),
    ("rewardPortalSuckInIntensity", "SurvivalRewardPortalSuckInIntensity", "f"),
    ("rewardPortalSuckInDuration", "SurvivalRewardPortalSuckInDuration", "f"),
    ("rewardPortalMoveEaseDirection", "SurvivalRewardPortalMoveEaseDirection", "enum:EasingDirection"),
    ("rewardPortalMoveEaseType", "SurvivalRewardPortalMoveEaseType", "enum:EasingType"),
    ("rewardPortalMoveDuration", "SurvivalRewardPortalMoveDuration", "f"),
    ("hudSpawnCrystalShardInitialSpeed", "SurvivalHUDSpawnCrystalShardInitialSpeed", "f"),
    ("hudSpawnCrystalShardDelay", "SurvivalHUDSpawnCrystalShardDelay", "f"),
    ("hudSpawnCrystalShardSpeedIncrease", "SurvivalHUDSpawnCrystalShardSpeedIncrease", "f"),
    ("hudSpawnCrystalShardOrientationFactor", "SurvivalHUDSpawnCrystalShardOrientationFactor", "f"),
    ("hudCrystalSpinSpeed", "SurvivalHUDCrystalSpinSpeed", "f"), ("hudCrystalSpinSpeedIncrease", "SurvivalHUDCrystalSpinSpeedIncrease", "f"),
    ("hudCrystalSpinCircleShrinkSpeed", "SurvivalHUDCrystalSpinCircleShrinkSpeed", "f"),
    ("hudCrystalSpinCenterShiftFactor", "SurvivalHUDCrystalSpinCenterShiftFactor", "f"),
    ("perkSound", "SurvivalPerkSound", "s32"), ("pendingCelebrationDuration", "SurvivalPendingCelebrationDuration", "f"),
    ("gameOverCollapseShake", "SurvivalGameOverCollapseShake", "f2"), ("preArenaDuration", "SurvivalPreArenaDuration", "f"),
    ("backgroundFadeInDuration", "SurvivalBackgroundFadeInDuration", "f"),
    ("bossDeathShakeDuration", "SurvivalBossDeathShakeDuration", "f"),
    ("bossPostDeathWaitDuration", "SurvivalBossPostDeathWaitDuration", "f"),
    ("rewardBossTransformationPortalTier", "SurvivalRewardBossTransformationPortalTier", "i"),
    ("foregroundFadeDelayAfterNormalIntro", "SurvivalForegroundFadeDelayAfterNormalIntro", "f"),
    ("foregroundFadeDelayAfterMutationIntro", "SurvivalForegroundFadeDelayAfterMutationIntro", "f"),
    ("koSurvivalGameOver", "KOSurvivalGameOver", "f"),
    ("chefPickupPool", "@chefPickupPool", "i"), ("crystalShardPickupPool", "@crystalShardPickupPool", "i"),
    ("strongWindsFXPool", "@strongWindsFXPool", "i"), ("strongWindsIntroFXPool", "@strongWindsIntroFXPool", "i"),
    ("lightmoteTrailPool", "@lightmoteTrailPool", "i"), ("crystalSpinTrailPool", "@crystalSpinTrailPool", "i"), ("missileAttack", "@missileAttack", "attack"),
    # MainHUD's crystal meter icon (SurvivalShardsIcon: its position on the game's 480x270 screen; the reward shards fly to it)
    ("hudShardsIcon", "@hudShardsIcon", "f2"),
    # MainHUD.SetCrystalShardsCount's layout: the counter's default width, its group's initial X, whether the icon moves
    # with that group, and the counter's width ("9/<max>" or "<count/10>9/<max>") for every requirement 50, 75 .. 250,
    # 255 (10 rows) and count/10 0 .. 26
    ("hudCountDefaultSize", "@hudCountDefaultSize", "f"), ("hudLeftSideInitialX", "@hudLeftSideInitialX", "f"),
    ("hudIconInLeftSide", "@hudIconInLeftSide", "b"), ("hudCharWidths", "@hudCharWidths", "f11"),
    # the player mutations (PlayerMutationList, in its order), their morph's FX pool, Rocksteady's and Bebop's own settings
    ("mutations", "@mutations", "arr:LvlMutation:3"), ("mutationCount", "@mutationCount", "i"),
    ("mutationMorphFXPool", "@mutationMorphFXPool", "i"),
    ("rocksteadyMutationBlastSpreadCount", "RocksteadyMutationBlastSpreadCount", "i"),
    ("rocksteadyMutationBlastSpreadAngle", "RocksteadyMutationBlastSpreadAngle", "i"),
    ("rocksteadyMutationSpecialGrenadeCount", "RocksteadyMutationSpecialGrenadeCount", "i"),
    ("reviveMutatedInstigatorHUDOffset", "ReviveMutatedInstigatorHUDOffset", "f2"),
    ("bebopMutationBlastFXSet", "@bebopMutationBlastFXSet", "s96"),
    # SurvivalPowerLevelList: each hero's crystal total's unlocks (extra HP, NP stack, life; dimension skip; palettes)
    ("powerLevelCount", "@powerLevelCount", "i"), ("powerLevels", "@powerLevels", "arr:LvlSurvivalPowerLevel:12"),
    # MainHUD's portal collapse animations (the HUD menu's SurvivalPortalCollapseHole and ...Overlay)
    ("collapseAnimSet", "@collapseAnimSet", "s96"), ("collapseHoleAnim", "@collapseHoleAnim", "s32"),
    ("collapseOverlayAnim", "@collapseOverlayAnim", "s32"),
    # (the rank weights per level with two or three players: SurvivalTwoThree<Rank>WeightsPerLevel; the co-op cap is
    # two, so the four-or-more ones aren't needed)
    ("rank1Weights23", "@rank1Weights23", "arr:LvlFloat:12"), ("rank2Weights23", "@rank2Weights23", "arr:LvlFloat:12"),
    ("rank3Weights23", "@rank3Weights23", "arr:LvlFloat:12"),
    ("rank1WeightCount23", "@rank1WeightCount23", "i"), ("rank2WeightCount23", "@rank2WeightCount23", "i"),
    ("rank3WeightCount23", "@rank3WeightCount23", "i"),
]
SURVIVAL_POWER_LEVEL_FIELDS = [
    ("type", "@type", "i"), ("amount", "@amount", "i"), ("crystalRequirement", "@crystalRequirement", "i"),
]
SUBSTRUCTS.update({"LvlMutation": MUTATION_FIELDS, "LvlSurvivalPowerLevel": SURVIVAL_POWER_LEVEL_FIELDS})
SUBSTRUCTS.update({"LvlSurvivalCamBlock": SURVIVAL_CAMBLOCK_FIELDS, "LvlSurvivalWave": SURVIVAL_WAVE_FIELDS,
                   "LvlSurvivalDimension": SURVIVAL_DIMENSION_FIELDS})

SETTINGS_FIELDS = [
    ("gravityAcceleration", "GravityAcceleration", "f"), ("gravityMaxSpeed", "GravityMaxSpeed", "f"),
    ("footWhipGroupAttackDelay", "FootWhipGroupAttackDelay", "f"),
    ("playerSmallBiteGrabCooldown", "PlayerSmallBiteGrabCooldown", "f"),
    ("grabReactionShakeDuration", "GrabReactionShakeDuration", "f"),
    ("grabReactionShakeFrequency", "GrabReactionShakeFrequency", "f"),
    ("grabReactionShakeAmplitude", "GrabReactionShakeAmplitude", "f"),
    ("frozenDamageDelay", "FrozenDamageDelay", "f"), ("frozenDamageRepetitions", "FrozenDamageRepetitions", "i"),
    ("frozenDamageParadoxShredderRepetitions", "FrozenDamageParadoxShredderRepetitions", "i"),
    ("jumpGravityAcceleration", "JumpGravityAcceleration", "f"),
    ("maxHopStepSize", "MaxHopStepSize", "f"), ("enemyReachableHeight", "EnemyReachableHeight", "f"),
    ("jumpPeakRequiredSpeed", "JumpPeakRequiredSpeed", "f"), ("jumpImpulse", "JumpImpulse", "f"),
    ("hitShakeDuration", "HitShakeDuration", "f"), ("hitShakeFrequency", "HitShakeFrequency", "f"),
    ("hitShakeAmplitude", "HitShakeAmplitude", "f"),
    ("blockShakeDuration", "BlockShakeDuration", "f"), ("blockShakeFrequency", "BlockShakeFrequency", "f"),
    ("blockShakeAmplitude", "BlockShakeAmplitude", "f"),
    ("wallSplatDuration", "WallSplatDuration", "f"),
    ("thrownBounceShakeIntensity", "ThrownBounceShakeIntensity", "f2"), ("thrownBounceShakeDuration", "ThrownBounceShakeDuration", "f"),
    ("slamShakeIntensity", "SlamShakeIntensity", "f2"), ("slamShakeDuration", "SlamShakeDuration", "f"),
    ("slamFreezeDuration", "SlamFreezeDuration", "f"),
    ("suplexShakeIntensity", "SuplexShakeIntensity", "f2"), ("suplexShakeDuration", "SuplexShakeDuration", "f"),
    ("suplexFreezeDuration", "SuplexFreezeDuration", "f"),
    ("tossScaleStepDuration", "TossScaleStepDuration", "f"), ("tossScaleStepCount", "TossScaleStepCount", "i"),
    ("grabFacingDistanceThreshold", "GrabFacingDistanceThreshold", "f"),
    ("grabReactionMinimumLengthFactor", "GrabReactionMinimumLengthFactor", "f"),
    ("playerBurntInvulnerabilityDuration", "PlayerBurntInvulnerabilityDuration", "f"),
    ("fallInHoleDuration", "FallInHoleDuration", "f"), ("fallInHoleMessageDelay", "FallInHoleMessageDelay", "f"),
    ("fallInHoleDamage", "FallInHoleDamage", "i"),
    ("grabReactionLengthReductionPerInput", "GrabReactionLengthReductionPerInput", "f"),
    ("grabReactionPushAwayShakeDuration", "GrabReactionPushAwayShakeDuration", "f"),
    ("grabReactionPushAwayShakeFrequency", "GrabReactionPushAwayShakeFrequency", "f"),
    ("grabReactionPushAwayShakeAmplitude", "GrabReactionPushAwayShakeAmplitude", "f"),
    ("enemyWeakGrabReactionDuration", "EnemyWeakGrabReactionDuration", "f"),
    ("enemyStrongGrabReactionDuration", "EnemyStrongGrabReactionDuration", "f"),
    ("defaultDizzyDuration", "DefaultDizzyDuration", "f"),
    ("combatRingTokens", "CombatRingTokens", "difi"),
    ("combatRingTokenBaseCooldown", "CombatRingTokenBaseCooldown", "dif"),
    ("combatRingTokenPlayerMaxHPCooldown", "CombatRingTokenPlayerMaxHPCooldown", "f"),
    ("combatRingTokenPlayerHighHPCooldown", "CombatRingTokenPlayerHighHPCooldown", "f"),
    ("combatRingTokenPlayerMedHPCooldown", "CombatRingTokenPlayerMedHPCooldown", "f"),
    ("combatRingTokenPlayerLowHPCooldown", "CombatRingTokenPlayerLowHPCooldown", "f"),
    ("combatRingBuzzArea", "CombatRingBuzzArea", "rect"),
    ("combatRingBuzzMinDistFromOtherSlots", "CombatRingBuzzMinDistFromOtherSlots", "f"),
    ("combatRingBuzzMinDistFromOwner", "CombatRingBuzzMinDistFromOwner", "f"),
    ("combatRingWaitSlotOffset", "CombatRingWaitSlotOffset", "f2"),
    ("useEnemyDeathAnim", "UseEnemyDeathAnim", "b"), ("startingMaxHP", "StartingMaxHP", "i"),
    ("startingLifeCount", "StartingLifeCount", "i"),
    ("rollFromKnockdownDuration", "RollFromKnockdownDuration", "f"),
    ("quickStandAnimationSpeedMultiplier", "QuickStandAnimationSpeedMultiplier", "f"),
    ("playerGetUpInvulnerabilityDuration", "PlayerGetUpInvulnerabilityDuration", "f"),
    ("rollSpeed", "RollSpeed", "f"), ("rollAcceleration", "RollAcceleration", "f"),
    ("grabTriggerDelay", "GrabTiggerDelay", "f"), ("weakGrabAbortPushbackImpulse", "WeakGrabAbortPushbackImpulse", "imp"),
    ("tossScaleValues", "TossScaleValues", "rng"),
    ("koDurationSingle", "KODurationSingle", "f"), ("koDurationMulti", "KODurationMulti", "f"),
    ("deathBlinkInterval", "DeathBlinkInterval", "f"), ("deathBlinkDuration", "DeathBlinkDuration", "f"),
    ("enemyDeathBlinkDelay", "EnemyDeathBlinkDelay", "f"), ("enemyDeathBlinkDuration", "EnemyDeathBlinkDuration", "f"),
    ("enemyDeathFlashPreFlashColor", "EnemyDeathFlashPreFlashColor", "rgba"),
    ("enemyDeathFlashFlashStartColor", "EnemyDeathFlashFlashStartColor", "rgba"),
    ("enemyDeathFlashFlashEndColor", "EnemyDeathFlashFlashEndColor", "rgba"),
    ("enemyDeathFlashStartDuration", "EnemyDeathFlashStartDuration", "f"),
    ("enemyDeathFlashStartStepCount", "EnemyDeathFlashStartStepCount", "i"),
    ("enemyDeathFlashBlendDuration", "EnemyDeathFlashBlendDuration", "f"),
    ("enemyDeathFlashBlendStepCount", "EnemyDeathFlashBlendStepCount", "i"),
    ("enemyDeathFlashHoldDuration", "EnemyDeathFlashHoldDuration", "f"),
    ("enemyDeathFlashEndDuration", "EnemyDeathFlashEndDuration", "f"),
    ("enemyDeathFlashEndStepCount", "EnemyDeathFlashEndStepCount", "i"),
    ("enemyDeathDimStartColor", "EnemyDeathDimStartColor", "rgba"),
    ("enemyDeathDimEndColor", "EnemyDeathDimEndColor", "rgba"),
    ("enemyDeathDimFadeInDuration", "EnemyDeathDimFadeInDuration", "f"),
    ("enemyDeathDimFadeOutDuration", "EnemyDeathDimFadeOutDuration", "f"),
    ("maxNP", "MaxNP", "i"), ("maxHitsToGainNinjaPoints", "MaxHitsToGainNinjaPoints", "i"),
    ("comboExpirationTime", "ComboExpirationTime", "f"),
    ("karaiLightningModeComboPointsFactor", "KaraiLightningModeComboPointsFactor", "f"),
    ("karaiLightningModeComboPointsMin", "KaraiLightningModeComboPointsMin", "i"),
    ("karaiLightningModeComboPointsMax", "KaraiLightningModeComboPointsMax", "i"),
    ("karaiLightningModeDecay", "KaraiLightningModeDecay", "f"),
    ("heavyAttackChargeFX", "HeavyAttackChargeFX", "s32"), ("heavyAttackChargeSparkFX", "HeavyAttackChargeSparkFX", "s32"),
    ("superJumpFX", "SuperJumpFX", "s32"), ("ninjaPowerFlashFXPath", "NinjaPowerFlashFXPath", "s32"),
    ("whirlwindAttackFX", "WhirlwindAttackFX", "s48"), ("whirlwindAttackBurstStartFX", "WhirlwindAttackBurstStartFX", "s48"),
    ("whirlwindAttackFXDelay", "WhirlwindAttackFXDelay", "f"),
    ("infiniteNinjaPopupText", "@infiniteNinjaPopupText", "s48"),  # (mnuInfiniteNinjaPowerPopup)
    ("hitVFXPath", "HitVFXPath", "s32"), ("hitstunFrozenVFXPath", "HitstunFrozenVFXPath", "s32"),
    ("environmentalVFXPath", "EnvironmentalVFXPath", "s32"),
    ("particleHitLightVFXPath", "ParticleHitLightVFXPath", "plist"),
    ("particleHitHeavyVFXPath", "ParticleHitHeavyVFXPath", "plist"),
    ("particleKOVFXPath", "ParticleKOVFXPath", "plist"),
    ("particleGroundKOVFXPath", "ParticleGroundKOVFXPath", "plist"),
    ("projectileDeflectVFXPath", "ProjectileDeflectVFXPath", "plist"),
    # Specials (Player.StartSpecialActivation, the super dive kick)
    ("specialSparkFX", "SpecialSparkFX", "s32"), ("superDiveKickFX", "SuperDiveKickFX", "s32"),
    ("superDiveKickImpactAprilDunkFXPath", "SuperDiveKickImpactAprilDunkFXPath", "s32"),
    ("superDiveKickImpactCaseyDunkFXPath", "SuperDiveKickImpactCaseyDunkFXPath", "s32"),
    ("specialActivationFreezeFrameDuration", "SpecialActivationFreezeFrameDuration", "f"),
    ("specialActivationScreenDimInOutDuration", "SpecialActivationScreenDimInOutDuration", "f"),
    ("specialActivationScreenDimOpacity", "SpecialActivationScreenDimOpacity", "f"),
    ("specialActivationShakeDelay", "SpecialActivationShakeDelay", "f"),
    ("specialActivationShakeDuration", "SpecialActivationShakeDuration", "f"),
    ("specialActivationShakeSpeed", "SpecialActivationShakeSpeed", "f"),
    ("specialActivationShakeIntensity", "SpecialActivationShakeIntensity", "f"),
    ("specialFlashInterval", "SpecialFlashInterval", "f"), ("specialFlashIntervalTimeVisible", "SpecialFlashIntervalTimeVisible", "f"),
    ("superDiveKickInitialVerticalSpeed", "SuperDiveKickInitialVerticalSpeed", "f"),
    ("superDiveKickGravity", "SuperDiveKickGravity", "f"),
    ("superDiveKickGroundImpactReach", "SuperDiveKickGroundImpactReach", "f2"),
    ("superDiveKickGroundImpactHeight", "SuperDiveKickGroundImpactHeight", "f"),
    ("superDiveKickGroundImpactFreeze", "SuperDiveKickGroundImpactFreeze", "f"),
    ("superDiveKickGroundImpactShakeIntensity", "SuperDiveKickGroundImpactShakeIntensity", "f2"),
    ("superDiveKickGroundImpactShakeDuration", "SuperDiveKickGroundImpactShakeDuration", "f"),
    ("superDiveKickSpeedLineFadeOpacityStepCount", "SuperDiveKickSpeedLineFadeOpacityStepCount", "f"),
    ("superDiveKickSpeedLineFadeInDuration", "SuperDiveKickSpeedLineFadeInDuration", "f"),
    ("superDiveKickSpeedLineFadeOutDelay", "SuperDiveKickSpeedLineFadeOutDelay", "f"),
    ("superDiveKickSpeedLineFadeOutDuration", "SuperDiveKickSpeedLineFadeOutDuration", "f"),
    ("superDiveKickImpactFadeOutDelay", "SuperDiveKickImpactFadeOutDelay", "f"),
    ("superDiveKickImpactFadeOutDuration", "SuperDiveKickImpactFadeOutDuration", "f"),
    ("damageTakerInvulnerabilityDuration", "E:DamageTakerInvulnerabilityDuration", "f"),
    # The boards' effects (Character.VEHICILE_ANIM_INFOS' VFXPath)
    ("footboardFXPath", "FootboardFXPath", "s32"), ("footboardFlyingFXPath", "FootboardFlyingFXPath", "s32"),
    ("cheapskateFXPath", "CheapskateFXPath", "s32"), ("cheapskateFlyingFXPath", "CheapskateFlyingFXPath", "s32"),
    ("deathBlinkVehicleDuration", "DeathBlinkVehicleDuration", "f"),
    ("deathBlinkVehicleInterval", "DeathBlinkVehicleInterval", "f"),
    # The autoscroll stages' (EngineSettings)
    ("autoScrollEdgeSpawnOffset", "E:AutoScrollEdgeSpawnOffset", "f"),
    ("autoScrollPickupScrollSpeedFactor", "E:AutoScrollPickupScrollSpeedFactor", "f"),
    ("autoScrollParticleSpeedFactor", "E:AutoScrollParticleSpeedFactor", "f"),
    ("autoScrollActiveCharacterSpeedFactor", "E:AutoScrollActiveCharacterSpeedFactor", "f"),
    ("autoScrollDeadCharacterSpeedFactor", "E:AutoScrollDeadCharacterSpeedFactor", "f"),
    ("autoScrollGroundHazardSpeedFactor", "E:AutoScrollGroundHazardSpeedFactor", "f"),
    ("autoScrollAirHazardSpeedFactor", "E:AutoScrollAirHazardSpeedFactor", "f"),
    ("autoScrollDespawnBorder", "E:AutoScrollDespawnBorder", "f"),
    ("autoScrollHazardWarningTimeThreshold", "E:AutoScrollHazardWarningTimeThreshold", "f"),
    # The camera blocks' triggered fade (BasicAnimatedGameObject, TextureGameObject: EngineSettings)
    ("startTriggeredFadeDuration", "E:StartTriggeredFadeDuration", "f"),
    ("stopTriggeredFadeDuration", "E:StopTriggeredFadeDuration", "f"),
    ("damageTakerInvulnerabilityBlinkFrequency", "E:DamageTakerInvulnerabilityBlinkFrequency", "f"),
    # The HUD's button prompts (ButtonDisplay)
    ("buttonDisplayButtonOffset", "E:ButtonDisplayButtonOffset", "f2"),
    ("buttonDisplayTextOffset", "E:ButtonDisplayTextOffset", "f2"),
    ("buttonDisplayIconOffset", "E:ButtonDisplayIconOffset", "f2"),
    ("buttonDisplayButtonVerticalCenter", "E:ButtonDisplayButtonVerticalCenter", "b"),
    # Pickups
    ("playerPickupCollectionDepth", "PlayerPickupCollectionDepth", "rng"), ("healFXPath", "HealFXPath", "s32"),
    # Level completion
    ("completionPreAnimDelay", "CompletionPreAnimDelay", "f"),
    ("levelCompleteScorePerLifeReward", "LevelCompleteScorePerLifeReward", "i"),
    ("specialRewardScoreBonus", "SpecialRewardScoreBonus", "i"),
    ("radicalModeTime", "RadicalModeTime", "f"), ("radicalModeDmgMultiplier", "RadicalModeDmgMultiplier", "f"),
    # Arcade mode (the port's): the level's reward, a life every so many points, the lives and continues to start with
    ("arcadeLevelCompleteScoreReward", "ArcadeLevelCompleteScoreReward", "difi"),
    ("arcadeScoreForLife", "ArcadeScoreForLife", "i"),
    ("arcadeStartingLifeCount", "ArcadeStartingLifeCount", "difi"),
    ("arcadeStartingContinueCount", "ArcadeStartingContinueCount", "difi"),
    # The player's low health blink (HealthBlinkPlayer)
    ("playerHealthBlinkHPRatio", "PlayerHealthBlinkHPRatio", "f"),
    ("playerHealthBlinkFadeInDuration", "PlayerHealthBlinkFadeInDuration", "f"),
    ("playerHealthBlinkFadeInHoldDuration", "PlayerHealthBlinkFadeInHoldDuration", "f"),
    ("playerHealthBlinkFadeOutDuration", "PlayerHealthBlinkFadeOutDuration", "f"),
    ("playerHealthBlinkFadeOutHoldDuration", "PlayerHealthBlinkFadeOutHoldDuration", "f"),
    ("playerHealthBlinkColor", "PlayerHealthBlinkColor", "rgba"),
    ("playerHealthBlinkOpacityStepCount", "PlayerHealthBlinkOpacityStepCount", "i"),
    # The bosses' (HealthBlinkBoss): three speeds as their health drops
    ("bossHealthBlinkStandardHPRatio", "BossHealthBlinkStandardHPRatio", "f"),
    ("bossHealthBlinkStandardFadeInDuration", "BossHealthBlinkStandardFadeInDuration", "f"),
    ("bossHealthBlinkStandardFadeOutDuration", "BossHealthBlinkStandardFadeOutDuration", "f"),
    ("bossHealthBlinkFasterHPRatio", "BossHealthBlinkFasterHPRatio", "f"),
    ("bossHealthBlinkFasterFadeInDuration", "BossHealthBlinkFasterFadeInDuration", "f"),
    ("bossHealthBlinkFasterFadeOutDuration", "BossHealthBlinkFasterFadeOutDuration", "f"),
    ("bossHealthBlinkFastestHPRatio", "BossHealthBlinkFastestHPRatio", "f"),
    ("bossHealthBlinkFastestFadeInDuration", "BossHealthBlinkFastestFadeInDuration", "f"),
    ("bossHealthBlinkFastestFadeOutDuration", "BossHealthBlinkFastestFadeOutDuration", "f"),
    ("bossHealthBlinkColor", "BossHealthBlinkColor", "rgba"),
    ("bossHealthBlinkOpacityStepCount", "BossHealthBlinkOpacityStepCount", "i"),
    ("levelIntroChangeToPlay", "LevelIntroChangeToPlay", "i"), ("completionMusic", "CompletionMusic", "s48"),
    # The HUD's
    ("specialAttackReminderInitialDelay", "SpecialAttackReminderInitialDelay", "f"),
    ("specialAttackReminderRepeatDelay", "SpecialAttackReminderRepeatDelay", "f"),
    ("specialAttackReminderDuration", "SpecialAttackReminderDuration", "f"),
    ("specialAttackReminderBlinkInterval", "SpecialAttackReminderBlinkInterval", "f"),
    ("specialAttackReminderBlinkInDuration", "SpecialAttackReminderBlinkInDuration", "f"),
    ("specialAttackReminderBlinkOutDuration", "SpecialAttackReminderBlinkOutDuration", "f"),
    ("specialAttackReminderHUDOffset", "SpecialAttackReminderHUDOffset", "f2"),
    ("playerHUDLowHPPulseSpeed", "PlayerHUDLowHPPulseSpeed", "i"),
    ("playerHUDLowHPPulseFrameColorStart", "PlayerHUDLowHPPulseFrameColorStart", "rgba"),
    ("playerHUDLowHPPulseFrameColorEnd", "PlayerHUDLowHPPulseFrameColorEnd", "rgba"),
    ("playerHUDLowHPPulseFrameBaseAlpha", "PlayerHUDLowHPPulseFrameBaseAlpha", "f"),
    ("playerHUDLowHPPulseFrameAlphaIntensity", "PlayerHUDLowHPPulseFrameAlphaIntensity", "f"),
    ("playerHUDLowHPPulseOpacityStepCount", "PlayerHUDLowHPPulseOpacityStepCount", "i"),
    ("comboColorBase", "ComboColorBase", "rgba"),
    ("comboColorHueStep", "ComboColorHueStep", "i"),
    ("comboExpirationWarningTime", "ComboExpirationWarningTime", "f"),
    ("comboExpirationWarningBlinkFrequency", "ComboExpirationWarningBlinkFrequency", "f"),
    ("comboLossShakeDuration", "ComboLossShakeDuration", "f"),
    ("comboLossShakeAmplitude", "ComboLossShakeAmplitude", "f"),
    ("comboLossShakeFrequency", "ComboLossShakeFrequency", "f"),
    ("comboLossSaturationScaleStart", "ComboLossSaturationScaleStart", "f"),
    ("comboLossSaturationScaleEnd", "ComboLossSaturationScaleEnd", "f"),
    ("playerLifeLostInitialSpeed", "PlayerLifeLostInitialSpeed", "f"),
    ("playerLifeLostGravity", "PlayerLifeLostGravity", "f"),
    ("playerLifeLostFlashColor", "PlayerLifeLostFlashColor", "rgba"),
    ("playerLifeLostFlashTime", "PlayerLifeLostFlashTime", "f"),
    ("playerLifeLostFadeInDelay", "PlayerLifeLostFadeInDelay", "f"),
    ("playerLifeLostFadeInTime", "PlayerLifeLostFadeInTime", "f"),
    ("playerLifeLostFadeOutTime", "PlayerLifeLostFadeOutTime", "f"),
    ("playerLifeLostShakeDuration", "PlayerLifeLostShakeDuration", "f"),
    ("playerLifeLostShakeAmplitude", "PlayerLifeLostShakeAmplitude", "f"),
    ("playerLifeLostShakeFrequency", "PlayerLifeLostShakeFrequency", "f"),
    ("ninjaPowerColorStack0", "NinjaPowerColorStack0", "rgba"),
    ("ninjaPowerColorStack1", "NinjaPowerColorStack1", "rgba"),
    ("ninjaPowerColorStack2", "NinjaPowerColorStack2", "rgba"),
    ("ninjaPowerColorStack3", "NinjaPowerColorStack3", "rgba"),
    ("bossHUDEnabled", "BossHUDEnabled", "b"),
    ("lifeBarTrueMaxHP", "@lifeBarTrueMaxHP", "i"),  # (CharacterLifeBar: 16 HP and every power level's extra)
    # The HUD's English text: "Hit", "Hits", the score popups' "+{0} Pts."
    ("hudHitText", "@hudHitText", "s32"), ("hudHitsText", "@hudHitsText", "s32"),
    ("scorePopupFormat", "@scorePopupFormat", "s32"),
    # EnforcerShield.Render: a damaged shield's tint (drawing)
    ("enforcerShieldDamageTintShaderColor", "EnforcerShieldDamageTintShaderColor", "rgba"),
    ("enforcerShieldDamageTextureModulateColor", "EnforcerShieldDamageTextureModulateColor", "rgba"),
    # Story mode: the power levels' stats, the level's rewards, the challenges' popups
    ("maxNinjaPowerStacks", "MaxNinjaPowerStacks", "i"),
    ("challengeCompleteScoreReward", "ChallengeCompleteScoreReward", "i"),
    ("cameoFoundScoreReward", "CameoFoundScoreReward", "i"),
    ("discoverCameoScoreReward", "DiscoverCameoScoreReward", "i"),
    ("powerLevelUpSound", "PowerLevelUpSound", "s32"),
    ("challengeTitleColorUpdate", "ChallengeTitleColorUpdate", "rgba"),
    ("challengeTitleOutlineColorUpdate", "ChallengeTitleOutlineColorUpdate", "rgba"),
    ("challengeDescriptionColorUpdate", "ChallengeDescriptionColorUpdate", "rgba"),
    ("challengeDescriptionOutlineColorUpdate", "ChallengeDescriptionOutlineColorUpdate", "rgba"),
    ("challengeTitleColorCompleted", "ChallengeTitleColorCompleted", "rgba"),
    ("challengeTitleOutlineColorCompleted", "ChallengeTitleOutlineColorCompleted", "rgba"),
    ("challengeDescriptionColorCompleted", "ChallengeDescriptionColorCompleted", "rgba"),
    ("challengeDescriptionOutlineColorCompleted", "ChallengeDescriptionOutlineColorCompleted", "rgba"),
    ("challengeTitleColorFailed", "ChallengeTitleColorFailed", "rgba"),
    ("challengeTitleOutlineColorFailed", "ChallengeTitleOutlineColorFailed", "rgba"),
    ("challengeDescriptionColorFailed", "ChallengeDescriptionColorFailed", "rgba"),
    ("challengeDescriptionOutlineColorFailed", "ChallengeDescriptionOutlineColorFailed", "rgba"),
    ("powerLevelCount", "@powerLevelCount", "i"), ("powerLevels", "@powerLevels", "arr:LvlPowerLevel:12"),
    ("challengeCount", "@challengeCount", "i"), ("challenges", "@challenges", "arr:LvlChallenge:9"),
    ("challengePairCount", "@challengePairCount", "i"), ("challengePairs", "@challengePairs", "arr:LvlChallengePair:192"),
    # (MainHUD's power level up popup: each reward's English text, buttons as the port's)
    ("powerLevelUpHP", "@powerLevelUpHP", "s48"), ("powerLevelUpNP", "@powerLevelUpNP", "s48"),
    ("powerLevelUpLife", "@powerLevelUpLife", "s48"), ("powerLevelUpAir", "@powerLevelUpAir", "s64"),
    ("powerLevelUpAirDesc", "@powerLevelUpAirDesc", "s96"), ("powerLevelUpDodge", "@powerLevelUpDodge", "s64"),
    ("powerLevelUpDodgeDesc", "@powerLevelUpDodgeDesc", "s96"), ("powerLevelUpRadical", "@powerLevelUpRadical", "s64"),
    ("powerLevelUpRadicalDesc", "@powerLevelUpRadicalDesc", "s96"),
    # Co-op: the HP a cheer up passes on, a revive's, how long a revive is held, how long a KO waits for one
    ("cheerUpHPTransfered", "CheerUpHPTransfered", "i"), ("revivedHP", "RevivedHP", "i"),
    ("reviveInstigatorHoldDuration", "ReviveInstigatorHoldDuration", "f"), ("koBNODuration", "KO_BNO_Duration", "f"),
    ("cheerUpFXPath", "CheerUpFXPath", "s32"), ("reviveFXPath", "ReviveFXPath", "s32"),
    # Co-op attacks: the sandwich attack's zone beside its victim (the other side's mirrored), the time the other
    # player has to join in, its jump back out; the tubular spin's zone ahead of the thrower (x along, z up), its depth
    # (y) range, the time ahead its partner's dive kick is looked at, the thrown partner's bounce and where it starts
    ("sandwichAttackTriggerZone", "SandwichAttackTriggerZone", "rect"),
    ("sandwichAttackInputWindow", "SandwichAttackInputWindow", "f"),
    ("sandwichAttackHorizontalImpulse", "SandwichAttackHorizontalImpulse", "imp"),
    ("sandwichAttackVerticalImpulse", "SandwichAttackVerticalImpulse", "imp"),
    ("tubularSpinTriggerZone", "TubularSpinTriggerZone", "rect"), ("tubularSpinTriggerZoneDepth", "TubularSpinTriggerZoneDepth", "rng"),
    ("tubularSpinTriggerWindow", "TubularSpinTriggerWindow", "f"),
    ("tubularSpinBounceHorizontalImpulse", "TubularSpinBounceHorizontalImpulse", "imp"),
    ("tubularSpinBounceVerticalImpulse", "TubularSpinBounceVerticalImpulse", "imp"),
    ("tubularSpinProjectileOffsetX", "TubularSpinProjectileOffsetX", "f"),
]

SIZES = {"flash": 12 + 256 * 4, "ap": 8, "plist": 4 + 8 * 32, "rgba": 4, "difi": 12, "f": 4, "i": 4, "b": 4, "f2": 8, "f3": 12, "imp": 8, "rng": 8, "dif": 12, "rect": 16, "s16": 16, "s32": 32, "s48": 48,
         "s64": 64, "s96": 96, "attack": 4, "guid": 16, "f11": 44, "mpi": 24, "mpf": 24}


def size_of(t):
    if t.startswith("enum:") or t.startswith("flags:"):
        return 4
    if t.startswith("arr:"):
        _, sub, n = t.split(":")
        return struct_size(SUBSTRUCTS[sub]) * int(n)
    return SIZES[t]


def c_decl(name, t):
    if t.startswith("arr:"):
        _, sub, n = t.split(":")
        return f"{sub} {name}[{n}];"
    if t in ("f",):
        return f"float    {name};"
    if t in ("i", "attack") or t.startswith("enum:") or t.startswith("flags:"):
        return f"int32_t  {name};"
    if t == "difi":
        return f"int32_t  {name}[3];"
    if t == "mpi":  # (MultiplayerInt: 1 to 6 players)
        return f"int32_t  {name}[6];"
    if t == "mpf":  # (MultiplayerFloat)
        return f"float    {name}[6];"
    if t == "rgba":
        return f"uint8_t  {name}[4];"
    if t == "ap":
        return f"AnglePair {name};"
    if t == "plist":
        return f"LvlPathList {name};"
    if t == "flash":
        return f"LvlFlash {name};"
    if t == "b":
        return f"int32_t  {name};"
    if t == "f2":
        return f"float    {name}[2];"
    if t == "f11":
        return f"float    {name}[11];"
    if t in ("f3", "dif"):
        return f"float    {name}[3];"
    if t == "imp":
        return f"Impulse  {name};"
    if t == "rng":
        return f"Range    {name};"
    if t == "rect":
        return f"Rect     {name};"
    if t == "guid":
        return f"uint8_t  {name}[16];"
    if t.startswith("s"):
        return f"char     {name}[{t[1:]}];"
    raise ValueError(t)


def struct_size(fields):
    return sum(size_of(t) for _, _, t in fields)


def gen_struct(cname, fields):
    lines = ["typedef struct {"]
    for name, _, t in fields:
        lines.append("\t" + c_decl(name, t))
    lines.append(f"}} {cname};")
    lines.append(f'_Static_assert(sizeof({cname}) == {struct_size(fields)}, "{cname} layout");')
    return "\n".join(lines)


def pack(fields, values, attack_index):
    """values: dict json-key -> value (keys starting with @ are computed). Returns bytes."""
    out = b""
    for name, key, t in fields:
        v = values.get(key)
        if t == "f":
            out += struct.pack("<f", float(v or 0))
        elif t == "i":
            out += struct.pack("<i", int(v or 0))
        elif t == "b":
            out += struct.pack("<i", 1 if v else 0)
        elif t == "attack":
            out += struct.pack("<i", attack_index.get(v, -1) if v else -1)
        elif t.startswith("arr:"):
            _, sub, n = t.split(":")
            v = v or []
            assert len(v) <= int(n), f"{name}: too many ({len(v)})"
            for i in range(int(n)):
                out += pack(SUBSTRUCTS[sub], v[i] if i < len(v) else {}, attack_index)
        elif t.startswith("enum:"):
            members = ENUMS[t[5:]]
            out += struct.pack("<i", members.index(v) if v in members else (v if isinstance(v, int) else 0))
        elif t.startswith("flags:"):
            table = globals()[t[6:]]
            m = 0
            for part in str(v or "None").split(","):
                m |= table[part.strip()]
            out += struct.pack("<i", m)
        elif t in ("f2", "rng"):
            v = v or [0, 0]
            out += struct.pack("<2f", *v[:2])
        elif t == "f11":
            v = list(v or [])
            out += struct.pack("<11f", *(v + [0] * 11)[:11])
        elif t in ("f3", "dif"):
            v = v or [0, 0, 0]
            out += struct.pack("<3f", *v[:3])
        elif t in ("mpi", "mpf"):  # (MultiplayerInt/Float: its Values, 1 to 6 players)
            v = list((v or {}).get("Values", []) if isinstance(v, dict) else (v or [])) or [0] * 6  # (none: zeros)
            assert len(v) == 6, f"{name}: {len(v)} values"
            out += struct.pack("<6i" if t == "mpi" else "<6f", *v)
        elif t == "difi":
            v = v or {"Easy": 0, "Normal": 0, "Hard": 0}
            out += struct.pack("<3i", v["Easy"], v["Normal"], v["Hard"])
        elif t == "rgba":
            out += struct.pack("<4B", *(v or [0, 0, 0, 0])[:4])
        elif t == "ap":
            v = v or {"Direction": 0, "Tilt": 0}
            out += struct.pack("<2f", v["Direction"], v["Tilt"])
        elif t == "plist":
            v = v or []
            assert len(v) <= 8, f"{name}: too many paths"
            out += struct.pack("<i", len(v))
            for i in range(8):
                b = (v[i] if i < len(v) else "").encode("utf-8")
                assert len(b) < 32
                out += b + bytes(32 - len(b))
        elif t == "flash":
            v = v or {"Delay": 0, "Mode": "Flash", "Colors": []}
            cols = v["Colors"]
            assert len(cols) <= 256, f"{name}: too many flash colors"
            mode = {"Flash": 0, "Trail": 1, "AlphaBlend": 2}[v["Mode"]]
            out += struct.pack("<fii", v["Delay"], mode, len(cols))
            for i in range(256):
                out += struct.pack("<4B", *(cols[i] if i < len(cols) else [0, 0, 0, 0]))
        elif t == "imp":
            v = v or {"Speed": 0, "Deceleration": 0}
            out += struct.pack("<2f", v["Speed"], v["Deceleration"])
        elif t == "rect":
            v = v or [0, 0, 0, 0]
            out += struct.pack("<4i", *[int(x) for x in v])
        elif t == "guid":  # (a GUID's string, its hex digits in order)
            out += bytes.fromhex(v.replace("-", "")) if v else bytes(16)
        elif t.startswith("s"):
            n = int(t[1:])
            b = (v or "").encode("utf-8")
            assert len(b) < n, f"{name}: {v!r} too long"
            out += b + b"\0" * (n - len(b))
        else:
            raise ValueError(t)
    return out


# The format's version: the header's LVL_VERSION, and what tools/pack_level.py writes in each level (the game won't read
# a level of another)
LVL_VERSION = 18

HEADER = """// GENERATED by tools/level_format.py: the level data format (romfs:/tmn3ds/levels/*.lvl). Don't edit.
#pragma once
#include <stdint.h>

#include "../source/gametypes.h"

#define LVL_MAGIC   0x4C564C54u /* "TLVL" */
#define LVL_VERSION {version}

// File: LvlHeader, then the sections at the offsets it gives.
typedef struct {
	uint32_t magic, version;
	uint32_t attackCount, attacksOffset;          // LvlAttack[]
	uint32_t objectCount, objectsOffset;          // LvlObject[] in the game's scene order
	uint32_t enemyCount, enemiesOffset;           // LvlEnemy[]
	uint32_t camBlockCount, camBlocksOffset;      // LvlCamBlock[]
	uint32_t waveCount, wavesOffset;              // LvlWave[]
	uint32_t endBlockCount, endBlocksOffset;      // LvlWave[] (end-of-block activations: group, startActive)
	uint32_t groupCount, groupsOffset;            // LvlGroup[]
	uint32_t groupMemberCount, groupMembersOffset; // int32 object indices
	uint32_t settingsOffset;                      // GameSettings (source/settings.h)
	uint32_t playerClassCount, playerClassesOffset; // LvlPlayerClass[]: each playable character's class settings
	uint32_t poolCount, poolsOffset;              // LvlPool[]
	uint32_t spawnerCount, spawnersOffset;        // LvlSpawner[]
	uint32_t equipPairCount, equipPairsOffset;    // LvlEquipPair[]
	uint32_t projectileCount, projectilesOffset;  // LvlProjectile[]
	uint32_t breakableCount, breakablesOffset;    // LvlBreakable[]
	uint32_t trigger3DCount, trigger3DsOffset;    // LvlTrigger3D[]
	uint32_t fxCount, fxOffset;                   // LvlFX[]
	uint32_t particleFXCount, particleFXOffset;   // LvlParticleFX[]
	uint32_t particleProjectCount, particleProjectsOffset;   // LvlParticleProject[]
	uint32_t emitterInstanceCount, emitterInstancesOffset;   // LvlEmitterInstance[]
	uint32_t emitterPatternCount, emitterPatternsOffset;     // LvlEmitterPattern[]
	uint32_t particleInstanceCount, particleInstancesOffset; // LvlParticleInstance[]
	uint32_t particlePatternCount, particlePatternsOffset;   // LvlParticlePattern[]
	uint32_t basicAnimCount, basicAnimsOffset;    // LvlBasicAnim[]
	uint32_t cutsceneCount, cutscenesOffset;      // LvlCutscene[]
	uint32_t cutsceneCastCount, cutsceneCastsOffset;     // LvlCutsceneCast[]
	uint32_t cutsceneActionCount, cutsceneActionsOffset; // LvlCutsceneAction[]
	uint32_t cutscenePlayerCount, cutscenePlayersOffset; // LvlCutscenePlayer[]
	uint32_t bossCount, bossesOffset;             // LvlBoss[]
	uint32_t pickupCount, pickupsOffset;          // LvlPickup[]
	uint32_t cutsceneVOCount, cutsceneVOsOffset;  // LvlCutsceneVO[]
	uint32_t stringsOffset;
	uint32_t spawnCoordinatorCount, spawnCoordinatorsOffset; // LvlSpawnCoordinator[]
	uint32_t hazardCount, hazardsOffset;          // LvlHazard[]
	uint32_t autoScrollCount, autoScrollsOffset;  // LvlAutoScroll[]
	uint32_t sequencerCount, sequencersOffset;    // LvlSequencer[]
	uint32_t arrangementCount, arrangementsOffset; // LvlArrangement[]
	uint32_t vehicleSpawnerCount, vehicleSpawnersOffset; // LvlVehicleSpawner[]
	uint32_t staticHazardCount, staticHazardsOffset; // LvlStaticHazard[]
	uint32_t roomCount, roomsOffset;              // LvlRoom[] (a stage's scenes; 0: one, all the objects)
	uint32_t roomExitCount, roomExitsOffset;      // LvlRoomExit[]
	uint32_t exoticCount, exoticsOffset;          // LvlExotic[]
	uint32_t textureCount, texturesOffset;        // LvlTexture[]
	uint32_t howToPlayCount, howToPlayOffset;     // LvlHowToPlaySequence[]
	uint32_t survivalPortalCount, survivalPortalsOffset; // LvlSurvivalPortal[]
	uint32_t survivalOffset;                      // LvlSurvival (a survival dimension's: its settings, camera blocks, waves), or 0
} LvlHeader;

// LvlObject.kind
enum {
	LVL_OBJ_OTHER, LVL_OBJ_ENEMY, LVL_OBJ_CAMBLOCK, LVL_OBJ_CAMERA, LVL_OBJ_PLAYER_SPAWN, LVL_OBJ_BUMPER, LVL_OBJ_SPAWNER,
	LVL_OBJ_PROJECTILE, LVL_OBJ_BREAKABLE, LVL_OBJ_TRIGGER3D, LVL_OBJ_FX, LVL_OBJ_PARTICLEFX, LVL_OBJ_BASICANIM,
	LVL_OBJ_CUTSCENE_PLAYER, LVL_OBJ_PICKUP, LVL_OBJ_SPAWN_COORDINATOR, LVL_OBJ_HAZARD, LVL_OBJ_AUTOSCROLL,
	LVL_OBJ_SEQUENCER, LVL_OBJ_ARRANGEMENT, LVL_OBJ_VEHICLE_SPAWNER, LVL_OBJ_STATIC_HAZARD, LVL_OBJ_ROOM_EXIT,
	LVL_OBJ_ROOM_ENTRANCE, LVL_OBJ_BALLOON_COORDINATOR, LVL_OBJ_LEATHERHEAD_TRAP, LVL_OBJ_FROG_COASTER,
	LVL_OBJ_VACUUM_PORTAL, LVL_OBJ_MOUSER_FACTORY, LVL_OBJ_FIRE_LINK_PARTICLE, LVL_OBJ_TEXTURE,
	LVL_OBJ_HOWTOPLAY_SEQUENCE, LVL_OBJ_SURVIVAL_PORTAL,
};

// LvlHowToPlayEvent.movementTarget besides a level object's index: the sequence's players
enum { HOWTOPLAY_TARGET_P1 = -2, HOWTOPLAY_TARGET_P2 = -3 };

// LvlCutsceneCast.kind, LvlCutsceneAction.kind and its easing
enum { CS_CAST_GAMEOBJECT, CS_CAST_PLAYER, CS_CAST_ANIMATION, CS_CAST_TEXT };
enum {
	CS_WAIT, CS_PLAY_ANIMATION, CS_EASING_TRANSLATION, CS_TELEPORT, CS_SET_VISIBILITY, CS_SET_HORIZONTAL_FLIP,
	CS_SET_COLLISIONS, CS_SPAWN_PLAYER, CS_SHAKE_CAMERA, CS_ALPHA_FADE, CS_HOP, CS_FADE_AMBIENT_COLORS, CS_PAUSE_ANIMATION,
	CS_PLAY_SFX, CS_PLAY_VOICE_OVER, CS_STOP_MUSIC, CS_PLAY_MUSIC, CS_CAMERA_FADE, CS_ZOOM_ANIMATION,
	CS_REFRESH_PLAYER_CASTS, CS_DESPAWN, CS_SET_ACTIVE, CS_SPAWN_GAMEOBJECT, CS_COLOR_FADE, CS_LEVEL_COMPLETE,
	CS_SURVIVAL_SPAWN_IN, CS_SURVIVAL_GENERATE_PORTALS, CS_WAIT_ANIMATION_FINISH,
};
enum { EASE_LINEAR, EASE_SINE, EASE_QUADRATIC, EASE_CUBIC, EASE_QUARTIC, EASE_QUINTIC, EASE_ELASTIC, EASE_BOUNCE, EASE_BACK,
       EASE_STEP };
enum { EASE_IN_OUT, EASE_IN, EASE_OUT };

// A list of pool paths (GameSettings' randomized FX lists).
typedef struct {
	int32_t count;
	char    paths[8][32];
} LvlPathList;

// A TintedFlashAnimation: one color per delay seconds (mode: TintedFlashMode).
typedef struct {
	float   delay;
	int32_t mode;
	int32_t count;
	uint8_t colors[256][4];
} LvlFlash;

// LvlObject.flags for every object: pooled objects (after the scene's) aren't in the scene until spawned.
enum { LVL_OBJ_POOLED = 0x100 };

// LvlObject.flags for bumpers
enum { LVL_BUMPER_PERMIT_AIR_ENEMIES = 1, LVL_BUMPER_DISABLE_REPULSE_X = 2, LVL_BUMPER_DISABLE_REPULSE_Y = 4,
       LVL_BUMPER_PERMIT_PROJECTILES = 8 };

typedef struct {
	char     type[32];
	char     name[64];
	int32_t  kind;            // LVL_OBJ_*
	int32_t  data;            // index into the kind's table, or -1 (a player spawn point: its player index; LVL_OBJ_OTHER,
	                          // a survival background's TextureGameObject: its stage sprite)
	float    pos[3];
	int32_t  startActive;
	Rect     box;             // bumpers: collision box
	int32_t  flags;           // bumpers: LVL_BUMPER_*
} LvlObject;

typedef struct {
	int32_t firstMember, memberCount;
} LvlGroup;

// Character.EquipmentAnimationPairs: playing animation `anim` plays `equipmentAnim` on the weapon.
typedef struct {
	char anim[32], equipmentAnim[32];
} LvlEquipPair;

// Trigger3D: a zone that sets off its targets (falling light rigs...) when a player walks into it.
#define LVL_TRIGGER3D_MAX_TARGETS 8
typedef struct {
	Rect    zone;                   // Zone (the instance's, else the class's), from the object's position
	Range   depth;                  // Depth, from the object's Y
	int32_t onlyWhenVisibleOnScreen;
	int32_t targetCount;
	int32_t targets[LVL_TRIGGER3D_MAX_TARGETS]; // level object indices
} LvlTrigger3D;
"""

PLAYER_CLASS_HEADER = """typedef struct {
	char           name[32];
	LvlCharClass   cls;
	LvlPlayerFields p;
} LvlPlayerClass;"""


def gen_header():
    parts = [HEADER.replace("{version}", str(LVL_VERSION))]
    parts.append(gen_struct("LvlAttack", ATTACK_FIELDS))
    parts.append(gen_struct("LvlCharClass", CHAR_FIELDS))
    parts.append(gen_struct("LvlCurveKey", CURVE_KEY_FIELDS))
    parts.append(gen_struct("LvlBlimpSpawn", BLIMP_SPAWN_FIELDS))
    parts.append(gen_struct("LvlEnemyFields", ENEMY_FIELDS))
    parts.append(gen_struct("LvlPlayerFields", PLAYER_FIELDS))
    parts.append(PLAYER_CLASS_HEADER)
    parts.append("typedef struct {\n\tLvlCharClass   cls;\n\tLvlEnemyFields e;\n\t"
                 "int32_t        attacks[7]; // default, attack2, finisher, jumpKick, groundPound, counterPunch, melee\n"
                 "\tint32_t        slammedAttack, suplexedAttack, thrownAttack;\n} LvlEnemy;")
    parts.append(gen_struct("LvlCamBlock", CAMBLOCK_FIELDS))
    parts.append(gen_struct("LvlPowerLevel", POWER_LEVEL_FIELDS))
    parts.append(gen_struct("LvlChallenge", CHALLENGE_FIELDS))
    parts.append(gen_struct("LvlChallengePair", CHALLENGE_PAIR_FIELDS))
    parts.append(gen_struct("LvlSettings", SETTINGS_FIELDS))
    parts.append(gen_struct("LvlFX", FX_FIELDS))
    parts.append(gen_struct("LvlBasicAnim", BASICANIM_FIELDS))
    parts.append(gen_struct("LvlTexture", TEXTURE_FIELDS))
    parts.append(gen_struct("LvlCutscene", CUTSCENE_FIELDS))
    parts.append(gen_struct("LvlCutsceneCast", CUTSCENE_CAST_FIELDS))
    parts.append(gen_struct("LvlCutsceneAction", CUTSCENE_ACTION_FIELDS))
    parts.append(gen_struct("LvlCutsceneVO", CUTSCENE_VO_FIELDS))
    parts.append(gen_struct("LvlCutscenePlayer", CUTSCENE_PLAYER_FIELDS))
    parts.append(gen_struct("LvlBoss", BOSS_FIELDS))
    parts.append(gen_struct("LvlPickup", PICKUP_FIELDS))
    parts.append(gen_struct("LvlSpawnCoordinator", SPAWN_COORDINATOR_FIELDS))
    parts.append(gen_struct("LvlHazard", HAZARD_FIELDS))
    parts.append(gen_struct("LvlScrollLayer", SCROLL_LAYER_FIELDS))
    parts.append(gen_struct("LvlAutoScroll", AUTOSCROLL_FIELDS))
    parts.append(gen_struct("LvlLayerChange", LAYER_CHANGE_FIELDS))
    parts.append(gen_struct("LvlSequencer", SEQUENCER_FIELDS))
    parts.append(gen_struct("LvlArrangement", ARRANGEMENT_FIELDS))
    parts.append(gen_struct("LvlVehicleSpawner", VEHICLE_SPAWNER_FIELDS))
    parts.append(gen_struct("LvlStaticHazard", STATIC_HAZARD_FIELDS))
    parts.append(gen_struct("LvlRoom", ROOM_FIELDS))
    parts.append(gen_struct("LvlRoomExitStep", ROOM_EXIT_STEP_FIELDS))
    parts.append(gen_struct("LvlRoomExit", ROOM_EXIT_FIELDS))
    parts.append(gen_struct("LvlHowToPlayEvent", HOWTOPLAY_EVENT_FIELDS))
    parts.append(gen_struct("LvlHowToPlayInput", HOWTOPLAY_INPUT_FIELDS))
    parts.append(gen_struct("LvlHowToPlaySequence", HOWTOPLAY_SEQUENCE_FIELDS))
    parts.append(gen_struct("LvlFrogDrop", FROG_DROP_FIELDS))
    parts.append(gen_struct("LvlIndex", INDEX_FIELDS))
    parts.append(gen_struct("LvlInt", INT_FIELDS))
    parts.append(gen_struct("LvlFloat", FLOAT_FIELDS))
    parts.append(gen_struct("LvlSurvivalPortal", SURVIVAL_PORTAL_FIELDS))
    parts.append(gen_struct("LvlSurvivalCamBlock", SURVIVAL_CAMBLOCK_FIELDS))
    parts.append(gen_struct("LvlSurvivalWave", SURVIVAL_WAVE_FIELDS))
    parts.append(gen_struct("LvlSurvivalDimension", SURVIVAL_DIMENSION_FIELDS))
    parts.append("enum { SURVIVAL_UNLOCK_NONE, SURVIVAL_UNLOCK_EXTRA_NP, SURVIVAL_UNLOCK_EXTRA_HP, SURVIVAL_UNLOCK_EXTRA_LIFE,\n"
                 "       SURVIVAL_UNLOCK_DIMENSION_SKIP, SURVIVAL_UNLOCK_PALETTE };")
    parts.append(gen_struct("LvlSurvivalPowerLevel", SURVIVAL_POWER_LEVEL_FIELDS))
    parts.append(gen_struct("LvlMutation", MUTATION_FIELDS))
    parts.append(gen_struct("LvlSurvival", SURVIVAL_FIELDS))
    parts.append(gen_struct("LvlExotic", EXOTIC_FIELDS))
    parts.append(gen_struct("LvlParticleFX", PARTICLEFX_FIELDS))
    parts.append(gen_struct("LvlParticleProject", PARTICLE_PROJECT_FIELDS))
    parts.append(gen_struct("LvlEmitterInstance", EMITTER_INSTANCE_FIELDS))
    parts.append(gen_struct("LvlEmitterPattern", EMITTER_PATTERN_FIELDS))
    parts.append(gen_struct("LvlParticleInstance", PARTICLE_INSTANCE_FIELDS))
    parts.append(gen_struct("LvlParticlePattern", PARTICLE_PATTERN_FIELDS))
    parts.append(gen_struct("LvlWave", WAVE_FIELDS))
    parts.append(gen_struct("LvlPool", POOL_FIELDS))
    parts.append(gen_struct("LvlSpawner", SPAWNER_FIELDS))
    parts.append(gen_struct("LvlProjectile", PROJECTILE_FIELDS))
    parts.append(gen_struct("LvlBreakableFields", BREAKABLE_FIELDS))
    parts.append("typedef struct {\n\tLvlCharClass       cls;\n\tLvlBreakableFields b;\n} LvlBreakable;")
    for e, members in ENUMS.items():
        if e in ("DamageType", "HitDirectionReaction", "AttackerEffectType", "EasingDirection", "EasingType", "ShadowTypes"):
            continue
        prefix = {"SpawnStrategy": "STRAT_", "SpawnTrigger": "TRIG_", "SpecificBehaviorType": "BEHAVIOR_",
                  "TriggeredAt": "TRIGGERED_AT_", "AttackClass": "LVL_ATTACK_CLASS_", "EnemyKind": "ENEMY_", "UTurnMovementTypes": "UTURN_", "PickupKind": "PICKUP_",
                  "AttackTargetType": "ATTACK_TARGET_", "SpawnShape": "SPAWN_SHAPE_", "BreakableDeathState": "BREAKABLE_EVENT_",
              "VehicleType": "VEHICLE_", "AutoScrollTypes": "AUTOSCROLL_TYPE_",
              "AutoScrollTransitionAxis": "TRANSITION_AXIS_", "RoomExitAction": "ROOM_EXIT_",
              "CurveContinuity": "CURVE_", "CurveLoopType": "CURVE_LOOP_", "PowerLevelUnlockType": "POWER_LEVEL_", "ChallengeType": "CHALLENGE_",
              "BonusPowerLevelUnlockType": "POWER_BONUS_", "HowToPlayEventType": "HOWTOPLAY_EVENT_", "SurvivalWaveType": "SURVIVAL_WAVE_"}[e]
        import re
        names = [prefix + re.sub(r"(?<!^)(?=[A-Z])", "_", m).upper() for m in members]
        parts.append("enum { " + ", ".join(names) + " };")
    return "\n\n".join(parts) + "\n"


if __name__ == "__main__":
    import os
    here = os.path.dirname(os.path.abspath(__file__))
    path = os.path.join(here, "..", "include", "level_format.h")
    with open(path, "w", newline="\n") as f:
        f.write(gen_header())
    print("wrote", path)
