# Interactive character direction

`engine::CharacterDirectionPlayer` plays a repeating stage route and interruptible performances on a host-supplied clock. It produces a desired world X/Z position, yaw, clip name and clip time, attention target, framing hint and playback mode. It can drive a character while exploration is live or while a dialogue UI pauses simulation. The game owns the actor and the story decisions that trigger a performance.

## Bind and advance

Supply named world-space stage marks and motion bindings to `CharacterDirectionPlayer::load(score, bindings)`. Each motion needs the actual clip duration. Walking and turning clips also need uniformly spaced cumulative motion samples, including both ends of the clip. A walking curve measures forward metres. A turn curve measures radians about world up. A constant offset in the curve cancels out.

Call `trigger(event)` after the game has chosen a story event. Call `advance(delta, hold, speaking, speechSeconds)` each presented frame. Use simulation delta for free movement and eligible presentation delta for an open conversation. Read `frame()` after advancing.

- Apply position, terrain height and yaw once and sample the skeletal clip at the returned time. This model assumes the corresponding forward motion or yaw has been extracted from the rendered skeleton.
- Resolve `focus` to a listener, prop or mark and `framing` to a camera composition in the host. A gaze overlay can turn the shoulders and head while the feet are planted. The output does not rotate a held pelvis toward an attention target.
- Apply foot contact corrections after the body clip, actor placement and overlays. The player controls cadence and travel. The rig's contact system handles swing, landing and stance support.

## Score format

A UTF-8 text score starts with `WEDIRECTION 1`. The parser reads one directive per line. Tokens are whitespace-separated and case-sensitive. Blank lines are allowed. Text after `#` is a comment. Identifiers must fit in one token.

```text
WEDIRECTION 1
start pier gate 0
hold Idle Speak listener 0.20 0.24
route walk gate 1 WalkStart WalkLoop WalkStop
route play LookOut
route turn AboutTurn
route walk pier 1 WalkStart WalkLoop WalkStop
route turn AboutTurn
cue asked-about-ship cancel portrait Explain listener 1.2
cue received-record finish wide Receive listener 0 Signal crew 0
```

| Directive | Meaning |
| --- | --- |
| `start mark aim offsetDegrees` | Begin at `mark`, looking from that mark toward `aim` and then offset by the signed yaw in degrees. Forward is local −Z. |
| `hold idleClip speechClip focus brakeSeconds resumeSeconds` | Select the loop used while listening and the loop sampled at the supplied speech clock. Set deceleration and acceleration times (0.01 to 5 seconds each). |
| `route play clip` | Play the full take while the actor root remains at its current mark. |
| `route turn clip` | Keep position and add the clip's authored cumulative yaw to the actor root. |
| `route walk destination rate clip ...` | Traverse a straight, walkable leg at the specified playback rate (0.01 to 8). Split the leg proportionally to the clips' authored travel distances and sample each stride curve. A repeated clip name adds a further stride. |
| `cue event policy framing clip focus seconds ...` | On this event, perform the ordered gestures with their attention targets. Zero seconds plays the complete clip. A positive value ends the gesture at that source time. `policy` is `cancel` or `finish`. |

Start and hold are required once. At least one route step is required. A walk needs distinct marks and an authored departure facing within 0.08 radians of the leg's direction. The repeating route must return to its initial position (within 1 mm) and yaw (within 0.08 radians). Use a stepped turn to change facing. Choose a leg length close to the total retargeted stride distance. Scaling several short strides to cover a long pier will produce visibly sliding feet. The host can build the marks from an existing navigation path. It is responsible for checking that the authored legs remain walkable and for avoiding competing movement writers.

Scores are limited to 256 KiB, 1,024 motions, marks, route steps and events per collection, and 128 gestures per cue. Tokens are limited to 128 bytes. Motion duration must be within 0.001–86,400 seconds, and a motion curve can contain up to 65,536 finite samples. Invalid scores, duplicate event IDs and missing clip/mark bindings throw during construction.

## Interruptions and player choices

A hold, speaking line or active one-shot brakes a moving route to zero. The player's route cursor, actor travel and skeletal clip advance on the same decelerating clock. A stationary route step can enter the hold immediately. In `Held`, root position and yaw stay fixed while gestures and speaking use presentation time. A short interruption during braking can reverse into resumption without jumping to another route position. Once released, `Resuming` accelerates from the saved cursor before returning to `Route`.

`trigger` starts or replaces the current cue. Rejecting an unknown ID preserves the previous cue. Use `hasCue` when the host offers optional events. `dismiss` cancels a cancellable gesture or allows a finish-on-dismiss handover to complete. `cancel` clears even a retained handover. Keep passing `hold=true` if a reply is pending after the speech or gestures finish. Closing a dialogue normally also clears the host's speaking flag. A finished cue retains its framing through the reply wait until dismissed or replaced.

Delta must be finite and within 0–0.25 seconds. Zero freezes playback. `speechSeconds` is the finite nonnegative source clock for the speech loop. The host can use an audio cursor or a text-timed performance. The sequence player stores no quest state, rig, camera or input handle. Keep quest commits, save policy, audio and scene lifetime in the application. Use the [cinematic sequencer](cinematic-sequencer.md) for authored camera and sound timelines.
