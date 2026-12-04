"""Pack the playable characters' movement and attack values (exported by TMNTExtract's player trace with
PLYVALUES) into <romfsDir>/characters.bin (see include/character_format.h).

Usage:
    py tools/pack_characters.py <charactersJsonDir> <romfsDir>
"""
import json
import os
import struct
import sys

# The order characters are offered in (those exported: a DLC's left out by the data builder isn't).
ORDER = ["Leo", "Michelangelo", "Donatello", "Raphael", "April", "Splinter", "Casey", "Usagi", "Karai", "Mona", "Mondo"]
KIND = {"Mondo": 1, "Karai": 2}

# Attack slots, in TCHR_ATTACK_* order: the Player class field each comes from.
SLOTS = ["_stationaryAttack", "_stationaryAttack2", "_stationaryAttack3", "_stationaryAttack4", "_stationaryAttackFinisher",
         "_movingAttack", "_movingAttack2", "_movingAttack3", "_movingAttack4", "_movingAttackFinisher",
         "_aerialAttack", "_aerialAttack2", "_aerialAttack3", "_aerialAttackFinisher",
         "_backKickAttack", "_shoulderBashAttack", "_specialAttack",
         "_heavySwingAttack", "_heavySwingSecondAttack", "_heavySwingAttackCharged", "_heavySwingSecondAttackCharged",
         "_diveKickAttack", "_superDiveKickAttack", "_risingKickAttack", "_flyingKickAttack", "_superFlyingKickAttack",
         "_flyingGuillotineAttack", "_somersaultAttack", "_slidingKick", "_whirlwindAttack",
         "_homerunAttack", "_sandwichAttack", "_tubularSpin"]

# Player.BaseStateAttack: the state a combo continues into, picked by the next attack's name.
NEXT_STATES = [("StationaryAttack1", 6), ("StationaryAttack2", 7), ("StationaryAttack3", 8), ("StationaryAttack4", 9),
               ("StationaryAttackFinisher", 10), ("MovingAttack1", 11), ("MovingAttack2", 12), ("MovingAttack3", 13),
               ("MovingAttack4", 14), ("MovingAttackFinisher", 15), ("AerialAttack1", 16), ("AerialAttack2", 17),
               ("AerialAttack3", 18), ("AerialAttackFinisher", 19), ("PlayerBackKick", 20)]
NO_STATE = 255
ATTACK_SIZE = 208


def name_field(s, n):
    b = (s or "").encode("utf8")
    if len(b) >= n:
        raise ValueError(f"'{s}' doesn't fit in {n} bytes")
    return b.ljust(n, b"\0")


def next_state(name):
    for suffix, state in NEXT_STATES:
        if name and name.endswith(suffix):
            return state
    return NO_STATE


def pack_attack(a):
    if a is None:
        return bytes(ATTACK_SIZE)
    flags = (1 | (2 if a["KeepCurrentSpeedDuringAntic"] else 0) | (4 if a["IsJumpCancellable"] else 0)
             | (8 if a["IsCancelable"] else 0) | (16 if a["IsUsingNinjaPower"] else 0)
             | (32 if a["DisplacementStopOnImpact"] else 0) | (64 if a["IsKnockdown"] else 0))
    out = name_field(a["name"], 40) + name_field(a["Anim"], 40) + name_field(a["AnimLoop"], 40)
    out += name_field(a["AnimRecovery"], 40)
    out += struct.pack("<11fHBB", *a["Displacement"], a["HomingRadius"], a["HomingLength"], a["Damage"],
                       a["FreezeDuration"], a["HurtDuration"], *a["PushbackImpulse"], *a["Depth"], flags,
                       next_state(a["NextMovingAttackName"]), next_state(a["NextStationaryAttackName"]))
    assert len(out) == ATTACK_SIZE
    return out


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    src, romfs = sys.argv[1:3]
    names = [n for n in ORDER if os.path.exists(os.path.join(src, n + ".json"))]
    chars = [json.load(open(os.path.join(src, n + ".json"))) for n in names]
    s = chars[0]["settings"]
    settings = struct.pack("<19f4B", s["JumpImpulse"], s["JumpPeakRequiredSpeed"], s["JumpMoveAcceleration"],
                           s["SprintMaxVerticalSpeed"], s["SprintDigitalDoubleTapTime"], s["SprintAnalogDoubleTapTime"],
                           s["SprintAnalogFlickTime"], s["SprintMinimumDuration"], s["SuperJumpImpulseSprint"],
                           *s["SuperJumpImpulseDoubleTap"], s["SuperJumpDoubleTapTime"], *s["IdleWaitInitialDelay"],
                           *s["IdleWaitDelay"], s["IdleWaitConsecutiveDelayAdd"], s["InputBackBufferDuration"],
                           s["MaxHopStepSize"], 1 if s["SprintOnAnalogFlick"] else 0, 0, 0, 0)
    settings += struct.pack("<9f", s["BackflipSpeed"], s["BackflipAcceleration"], s["BackflipDeceleration"],
                            s["RoundOffSpeed"], s["RoundOffAcceleration"], s["RoundOffDeceleration"],
                            s["RollSpeed"], s["RollAcceleration"], s["RollDeceleration"])
    settings += struct.pack("<11fi", *s["SlidingKickImpulse"], s["SlidingKickDeceleration"],
                            s["DiveKickInitialVerticalSpeed"], s["RisingKickHeight"], *s["RisingKickHorizontalImpulse"],
                            s["HeavyAttackHoldButtonDuration"], s["HeavyAttackTiggerDelay"],
                            s["SomersaultGravityAcceleration"], s["SomersaultGravityMaxSpeed"], s["SomersaultAttackMax"])
    assert len(settings) == 164, len(settings)
    out = bytearray(struct.pack("<IHH", 0x52484354, 5, len(chars)) + settings)
    for name, c in zip(names, chars):
        anm = "anim/" + c["animationSet"].replace("\\", "/").replace("2d/Animations/", "") + ".anm"
        rec = name_field(name, 16) + name_field(anm, 64)
        rec += name_field(c["GetIdleAnim"], 16) + name_field(c["GetRunAnim"], 16) + name_field(c["TurnAnim"] or "", 16)
        rec += struct.pack("<3f8f4f4h2h4B4f", c["WalkSpeed"], c["RunSpeed"], c["MovementSpeedMultiplier"],
                           *c["CurrentWalkAcceleration"], *c["CurrentWalkDeceleration"], *c["CurrentRunAcceleration"],
                           *c["CurrentRunDeceleration"], c["SprintDeceleration"], c["GravityAcceleration"],
                           c["GravityMaxSpeed"], c["JumpGravityAcceleration"], *c["collisionRect"],
                           c["cameraBoundsOffsetHorizontal"], c["cameraBoundsOffsetVertical"],
                           1 if c["CanDoubleJump"] else 0, KIND.get(c["class"], 0),
                           1 if c["HasFlyingGuillotine"] else 0, 1 if c["CanAerialBackflip"] else 0,
                           c["WallJumpHorizontalImpulse"] or 0, c["WallJumpVerticalImpulse"] or 0,
                           c["WallJumpMovementDelay"] or 0, c["NearWallOrCameraDistance"] or 0)
        aerial = c.get("AerialBackflipImpulse") or [0, 0]
        rec += struct.pack("<14f", c["DiveKickMinHeight"], c["SuperDiveKickMinHeight"], c["FlyingGuillotineMinHeight"],
                           c["SlidingKickLoopDuration"], *c["FlyingKickImpulse"], *c["SuperFlyingKickImpulse"], *aerial,
                           c["DiveKickGravity"], c["FlyingGuillotineGravityAcceleration"],
                           c["RisingKickVerticalAcceleration"], c["HeavySwingChargingDuration"])
        rec += name_field(c["HeavySwingChargingAnimation"], 24)
        for slot in SLOTS:
            rec += pack_attack(c["attacks"].get(slot))
        assert len(rec) == 300 + ATTACK_SIZE * len(SLOTS), len(rec)
        out += rec
    os.makedirs(romfs, exist_ok=True)
    with open(os.path.join(romfs, "characters.bin"), "wb") as f:
        f.write(out)
    print(f"characters.bin: {len(chars)} characters, {len(out)} bytes")


if __name__ == "__main__":
    main()
