# Foot plants

Keep one `FootPlant` instance per boot. Supply the authored weight-bearing phase
at the animation playhead, including crossfades, starts, stops and interrupts.
`SoleContact::Heel` and `Ball` retain one pivot through a roll, `Flat` retains
both, and `Swing` releases them. Transitioning from heel to flat to ball keeps
each overlapping landmark's plant serial. A new support identity starts a new
plant. A moving support keeps its identity and updates its rigid transform.

After advancing the actor, sample the blended skeletal pose with
`AnimationComponent::evaluatedPose()`. Compute heel and ball world positions
on the boot and project each onto the actual support. Pass these values to
`FootPlant::advance`. It returns a world-space delta to multiply on the left
of the animated ankle transform. Convert that goal with `ikTargetFromWorld`
and use the existing two-bone solver with tip orientation. The game owns leg
bindings, support queries, knee poles and pelvis adjustment for reachable
targets. A rigid boot can use heel and ball offsets in ankle space. For a
flexible forefoot, sample the animated ball on its deforming skin and use the
appropriate pivot through toe-off.

The two flat landmarks preserve the boot's length along the projected sole
direction. Choose the actual load-bearing point when a shoe rests on a stair
edge. During an interrupted stride, retain the stance plant and let the swing
foot land. During resumed travel release on the authored step. Advance actor
translation and yaw once per frame, before the solver.

After applying the final pose, pass the independently skinned heel and ball
world positions and fresh surface projections to `FootPlant::measure`.
`FootPlantSample` includes the plant serial, world and support-local position,
tangential drift from the anchor and signed normal clearance, all in metres.
Compare diagnostics to a production tolerance throughout each plant. A zero
serial denotes a released landmark. For a trace, include the foot, landmark,
plant serial and frame, and project support-local positions into a common
support tangent frame for each plant.
