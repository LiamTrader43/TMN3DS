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
    "EnemyKind": ["FootSoldier", "FootShortMelee", "FootKatana", "FootThrower", "FootBlocking", "Bebop"],
    "PickupKind": ["Pizza", "PartyPizza", "ScorePickup", "CameoPickup", "SideMissionCollectible", "BoxPickup", "Pickup"],
    "AttackTargetType": ["PlayersAndEnemies", "Enemies", "Players", "NotSet"],
    "BreakableDeathState": ["None", "PreDeath", "Death", "PostDeath"],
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
    ("hurtSound", "HurtSound", "s48"), ("knockdownSound", "KnockdownSound", "s48"), ("bounceSound", "BounceSound", "s48"),
    ("deathSound", "DeathSound", "s48"), ("blockSound", "BlockSound", "s48"),
    ("height", "Height", "f"),
]

# An enemy instance (Enemy, EnemySpawn and its Foot subclass), with its class settings.
ENEMY_FIELDS = [
    ("kind", "@kind", "enum:EnemyKind"),
    ("boss", "@boss", "i"),  # index into the level's LvlBoss table (-1: not a boss)
    # The weapon animator (Character's equipment animator): its set ("" for none) and animation pairs.
    ("equipmentAnimSet", "@equipmentAnimSet", "s64"),
    ("firstEquipPair", "@firstEquipPair", "i"), ("equipPairCount", "@equipPairCount", "i"),
    ("animSet", "AnimationSet", "s64"),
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
]

# Boss, BossHenchman and Bebop: a boss's own settings (one-player values of the multiplayer ones).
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
    ("grudgeHitCountNormal", "@grudgeHitCountNormal", "i"), ("grudgeHitCountEnraged", "@grudgeHitCountEnraged", "i"),
    ("grudgeReactionSuperSpecialMinPlayers", "GrudgeReactionSuperSpecialMinPlayers", "i"),
    ("grudgeRememberDurationNormal", "@grudgeRememberDurationNormal", "f"),
    ("grudgeRememberDurationEnraged", "@grudgeRememberDurationEnraged", "f"),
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
]

# Breakable (a Character too: its class settings come first, as for enemies)
BREAKABLE_FIELDS = [
    ("preDeathSound", "PreDeathSound", "s48"),  # (Breakable.GetDeathSound)
    ("animSet", "@animSet", "s64"),
    ("idleAnim", "IdleAnim", "s32"), ("preDeathAnimation", "PreDeathAnimation", "s32"),
    ("deathAnimation", "DeathAnimation", "s32"), ("postDeathAnimation", "PostDeathAnimation", "s32"),
    ("preDeathAnimationDuration", "PreDeathAnimationDuration", "f"), ("deathAnimationDuration", "DeathAnimationDuration", "f"),
    ("postDeathAnimationDuration", "PostDeathAnimationDuration", "f"),
    ("useGravity", "UseGravity", "b"), ("canOnlyBreakOnGround", "CanOnlyBreakOnGround", "b"),
    ("isPlayfield", "IsPlayfield", "b"),
    ("faceHitOnDeath", "FaceHitOnDeath", "b"),
    ("attackOnDeath", "AttackOnDeath", "attack"), ("attackOnDeathShoot", "AttackOnDeathShoot", "b"),
    ("attackOnDeath2", "AttackOnDeath2", "attack"),
    ("attackTargets", "AttackTargets", "enum:AttackTargetType"),
    ("attackEvent", "AttackEvent", "enum:BreakableDeathState"), ("attackEvent2", "AttackEvent2", "enum:BreakableDeathState"),
    ("pickupSpawnEvent", "PickupSpawnEvent", "enum:BreakableDeathState"),
    ("despawnEvent", "DespawnEvent", "enum:BreakableDeathState"),
    ("blinkDuringDeath", "BlinkDuringDeath", "b"), ("postDeathResetToIdle", "PostDeathResetToIdle", "b"),
    ("deathHorizontalImpulse", "DeathHorizontalImpulse", "imp"), ("deathVerticalSpeed", "DeathVerticalSpeed", "f"),
    ("bumpEnabled", "BumpEnabled", "b"), ("blockWaveCompletion", "BlockWaveCompletion", "b"),
    ("manualAnimationOffset", "ManualAnimationOffset", "f3"),
    ("faceRightOnStart", "FaceRightOnStart", "b"),
    ("pickupToDrop", "@pickupToDrop", "i"),  # level object index of the pickup it drops (-1 for none)
    ("hasPickupPath", "@hasPickupPath", "b"),
    # Character.SnapRewardToLocation: the dropped pickup appears where this is (plus the offset)
    ("snapRewardToLocation", "SnapRewardToLocation", "b"), ("snapRewardOffset", "SnapRewardOffset", "f3"),
]

# Projectile (and Throwable, its carried and falling kind)
PROJECTILE_FIELDS = [
    ("hitWallSound", "HitWallSound", "s48"), ("deathSound", "DeathSound", "s48"),
    ("postDeathSound", "PostDeathSound", "s48"),
    ("projClass", "@projClass", "i"),  # 0 Projectile/Throwable, 1 SplinterSuperFlyingKick, 2 KaraiSuperFlyingKick,
    # 3 KaraiSpecialAttackProjectile
    ("maxDistance", "MaxDistance", "f"),  # (SplinterSuperFlyingKick)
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
    # Throwable
    ("idleAnimation", "IdleAnimation", "s32"), ("visibleWhenWaiting", "VisibleWhenWaiting", "b"),
    ("triggeredAttack", "TriggeredAttack", "attack"), ("canCameraShakeOnImpact", "CanCameraShakeOnImpact", "b"),
    ("breakOnDrop", "BreakOnDrop", "b"), ("classActivationDelay", "ClassActivationDelay", "f"),
    ("extraActivationDelay", "ExtraActivationDelay", "f"), ("gravityFactor", "GravityFactor", "f"),
    ("warningAnimation", "WarningAnimation", "s32"), ("showWarningMarker", "ShowWarningMarker", "b"),
    ("attackTargets", "AttackTargets", "enum:AttackTargetType"), ("blockWaveCompletion", "BlockWaveCompletion", "b"),
]

CAMBLOCK_FIELDS = [
    ("zone", "Zone", "rect"),
    ("pathPosRatio", "PathPosRatio", "f"), ("pathMin", "PathMin", "f"), ("pathMax", "PathMax", "f"),
    ("triggerPoint", "TriggerPoint", "enum:TriggeredAt"), ("delayStart", "DelayStart", "f"),
    ("neverUnlockCamera", "NeverUnlockCamera", "b"), ("isManagedManually", "IsManagedManually", "b"),
    ("firstWave", "@firstWave", "i"), ("waveCount", "@waveCount", "i"),
    ("introWave", "@introWave", "i"), ("firstEndBlock", "@firstEndBlock", "i"), ("endBlockCount", "@endBlockCount", "i"),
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
]

# Object pools (GameObjectPoolManager): pooled objects sit after the scene's objects in the object table.
POOL_FIELDS = [
    ("key", "@key", "s64"),
    ("firstObject", "@firstObject", "i"), ("count", "@count", "i"),
    ("sceneObject", "@sceneObject", "i"),  # SceneInstance pools: the scene object they copy; -1 otherwise
]

# AnimatedSpawner
SPAWNER_FIELDS = [
    ("pool", "@pool", "i"),
    ("addSpawneeToWave", "AddSpawneeToWave", "b"), ("spawnHorizontalFlipped", "SpawnHorizontalFlipped", "b"),
    ("spawnStrategy", "SpawnStrategy", "enum:SpawnStrategy"),
    ("jumpToPositionAngleHorizontal", "JumpToPositionAngleHorizontal", "f"),
    ("jumpToPositionAngleVertical", "JumpToPositionAngleVertical", "f"),
    ("spawnAnim", "SpawnAnim", "s48"), ("currentAnimation", "CurrentAnimation", "s48"),
    ("animSet", "AnimationSet", "s64"), ("startVisible", "StartVisible", "b"),
    ("horizontalFlip", "HorizontalFlip", "b"),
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
                         "StopMusicCutsceneAction", "PlayMusicCutsceneAction"]
CUTSCENE_CAST_KINDS = ["GameObjectCutsceneCast", "PlayerCast", "AnimationCutsceneCast", "TextCutsceneCast"]
EASING_TYPES = ["Linear", "Sine", "Quadratic", "Cubic", "Quartic", "Quintic", "Elastic", "Bounce", "Back", "Step"]
EASING_DIRECTIONS = ["InOut", "In", "Out"]

# FX (Paris.Engine.Effects.FX): a pooled animation that plays and goes away.
FX_FIELDS = [
    ("animSet", "@animSet", "s96"), ("startAnimation", "StartAnimation", "s32"),
    ("dieOnAnimationFinish", "DieOnAnimationFinish", "b"), ("dieOnTimeLimit", "DieOnTimeLimit", "b"),
    ("timeLimitMin", "TimeLimitMin", "f"), ("timeLimitMax", "TimeLimitMax", "f"), ("persistent", "Persistent", "b"),
    ("parallaxFactor", "ParallaxFactor", "f2"), ("faceRightOnStart", "FaceRightOnStart", "b"),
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
SETTINGS_FIELDS = [
    ("gravityAcceleration", "GravityAcceleration", "f"), ("gravityMaxSpeed", "GravityMaxSpeed", "f"),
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
    # Arcade mode (the port's): the level's reward, a life every so many points, the lives to start with
    ("arcadeLevelCompleteScoreReward", "ArcadeLevelCompleteScoreReward", "difi"),
    ("arcadeScoreForLife", "ArcadeScoreForLife", "i"),
    ("arcadeStartingLifeCount", "ArcadeStartingLifeCount", "difi"),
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
]

SIZES = {"flash": 12 + 128 * 4, "ap": 8, "plist": 4 + 8 * 32, "rgba": 4, "difi": 12, "f": 4, "i": 4, "b": 4, "f2": 8, "f3": 12, "imp": 8, "rng": 8, "dif": 12, "rect": 16, "s32": 32, "s48": 48,
         "s64": 64, "s96": 96, "attack": 4}


def size_of(t):
    if t.startswith("enum:") or t.startswith("flags:"):
        return 4
    return SIZES[t]


def c_decl(name, t):
    if t in ("f",):
        return f"float    {name};"
    if t in ("i", "attack") or t.startswith("enum:") or t.startswith("flags:"):
        return f"int32_t  {name};"
    if t == "difi":
        return f"int32_t  {name}[3];"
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
    if t in ("f3", "dif"):
        return f"float    {name}[3];"
    if t == "imp":
        return f"Impulse  {name};"
    if t == "rng":
        return f"Range    {name};"
    if t == "rect":
        return f"Rect     {name};"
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
        elif t in ("f3", "dif"):
            v = v or [0, 0, 0]
            out += struct.pack("<3f", *v[:3])
        elif t == "difi":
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
            assert len(cols) <= 128, f"{name}: too many flash colors"
            mode = {"Flash": 0, "Trail": 1, "AlphaBlend": 2}[v["Mode"]]
            out += struct.pack("<fii", v["Delay"], mode, len(cols))
            for i in range(128):
                out += struct.pack("<4B", *(cols[i] if i < len(cols) else [0, 0, 0, 0]))
        elif t == "imp":
            v = v or {"Speed": 0, "Deceleration": 0}
            out += struct.pack("<2f", v["Speed"], v["Deceleration"])
        elif t == "rect":
            v = v or [0, 0, 0, 0]
            out += struct.pack("<4i", *[int(x) for x in v])
        elif t.startswith("s"):
            n = int(t[1:])
            b = (v or "").encode("utf-8")
            assert len(b) < n, f"{name}: {v!r} too long"
            out += b + b"\0" * (n - len(b))
        else:
            raise ValueError(t)
    return out


HEADER = """// GENERATED by tools/level_format.py: the level data format (romfs:/tmn3ds/levels/*.lvl). Don't edit.
#pragma once
#include <stdint.h>

#include "../source/gametypes.h"

#define LVL_MAGIC   0x4C564C54u /* "TLVL" */
#define LVL_VERSION 1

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
} LvlHeader;

// LvlObject.kind
enum {
	LVL_OBJ_OTHER, LVL_OBJ_ENEMY, LVL_OBJ_CAMBLOCK, LVL_OBJ_CAMERA, LVL_OBJ_PLAYER_SPAWN, LVL_OBJ_BUMPER, LVL_OBJ_SPAWNER,
	LVL_OBJ_PROJECTILE, LVL_OBJ_BREAKABLE, LVL_OBJ_TRIGGER3D, LVL_OBJ_FX, LVL_OBJ_PARTICLEFX, LVL_OBJ_BASICANIM,
	LVL_OBJ_CUTSCENE_PLAYER, LVL_OBJ_PICKUP,
};

// LvlCutsceneCast.kind, LvlCutsceneAction.kind and its easing
enum { CS_CAST_GAMEOBJECT, CS_CAST_PLAYER, CS_CAST_ANIMATION, CS_CAST_TEXT };
enum {
	CS_WAIT, CS_PLAY_ANIMATION, CS_EASING_TRANSLATION, CS_TELEPORT, CS_SET_VISIBILITY, CS_SET_HORIZONTAL_FLIP,
	CS_SET_COLLISIONS, CS_SPAWN_PLAYER, CS_SHAKE_CAMERA, CS_ALPHA_FADE, CS_HOP, CS_FADE_AMBIENT_COLORS, CS_PAUSE_ANIMATION,
	CS_PLAY_SFX, CS_PLAY_VOICE_OVER, CS_STOP_MUSIC, CS_PLAY_MUSIC,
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
	uint8_t colors[128][4];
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
	int32_t  data;            // index into the kind's table, or -1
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
    parts = [HEADER]
    parts.append(gen_struct("LvlAttack", ATTACK_FIELDS))
    parts.append(gen_struct("LvlCharClass", CHAR_FIELDS))
    parts.append(gen_struct("LvlEnemyFields", ENEMY_FIELDS))
    parts.append(gen_struct("LvlPlayerFields", PLAYER_FIELDS))
    parts.append(PLAYER_CLASS_HEADER)
    parts.append("typedef struct {\n\tLvlCharClass   cls;\n\tLvlEnemyFields e;\n\t"
                 "int32_t        attacks[7]; // default, attack2, finisher, jumpKick, groundPound, counterPunch, melee\n"
                 "\tint32_t        slammedAttack, suplexedAttack, thrownAttack;\n} LvlEnemy;")
    parts.append(gen_struct("LvlCamBlock", CAMBLOCK_FIELDS))
    parts.append(gen_struct("LvlSettings", SETTINGS_FIELDS))
    parts.append(gen_struct("LvlFX", FX_FIELDS))
    parts.append(gen_struct("LvlBasicAnim", BASICANIM_FIELDS))
    parts.append(gen_struct("LvlCutscene", CUTSCENE_FIELDS))
    parts.append(gen_struct("LvlCutsceneCast", CUTSCENE_CAST_FIELDS))
    parts.append(gen_struct("LvlCutsceneAction", CUTSCENE_ACTION_FIELDS))
    parts.append(gen_struct("LvlCutsceneVO", CUTSCENE_VO_FIELDS))
    parts.append(gen_struct("LvlCutscenePlayer", CUTSCENE_PLAYER_FIELDS))
    parts.append(gen_struct("LvlBoss", BOSS_FIELDS))
    parts.append(gen_struct("LvlPickup", PICKUP_FIELDS))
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
        if e in ("DamageType", "HitDirectionReaction", "AttackerEffectType"):
            continue
        prefix = {"SpawnStrategy": "STRAT_", "SpawnTrigger": "TRIG_", "SpecificBehaviorType": "BEHAVIOR_",
                  "TriggeredAt": "TRIGGERED_AT_", "AttackClass": "LVL_ATTACK_CLASS_", "EnemyKind": "ENEMY_", "PickupKind": "PICKUP_",
                  "AttackTargetType": "ATTACK_TARGET_", "SpawnShape": "SPAWN_SHAPE_", "BreakableDeathState": "BREAKABLE_EVENT_"}[e]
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
