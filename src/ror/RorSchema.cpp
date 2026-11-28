#include "RorSchema.hpp"
#include "RorText.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <unordered_map>

namespace ror {
namespace {

// Compact description of every section.
//   @ name Category mode [lenient] | summary
//     column kind[?] key=value ... | hint
// kinds: id node node? nodes int num flags text asset mat enum rest
// keys : def unit min max rec opts  (opts = key:text;key:text, '_' means space)
const char *const kSchema = R"RORDEF(
# ------------------------------------------------------------ file information
@ author File inline lenient | Credits: role, forum account id, name and optional e-mail.
 type text | Role of the author (chassis, textures, ...)
 forum_id int | Forum account id, or -1
 name text | Author name
 email text? | Contact e-mail
@ fileinfo File inline lenient | Mod repository metadata.
 uniqueid text | Unique id string, or -1
 category_id int | Category id used by the vehicle selector
 version int? | Version of this file
@ fileformatversion File inline | Truck file format version.
 version int def=3 | Current RoR files use version 3
@ guid File inline | Globally unique id of this vehicle. Press Ctrl+Shift+G to generate one.
 guid text | 36 character GUID such as 3f2c8f0e-5a41-4a5c-9b61-2d7e1a0c9e44
@ description File free | Free text shown in the vehicle selector. Ends with end_description.
@ comment File free | Block comment. Ends with end_comment.
@ help File rows lenient | Material of the in-game help panel.
 material mat | Material name
@ hideInChooser File none | Hides the vehicle from the selection list.
@ end_description File none | Ends a description block.
@ end_comment File none | Ends a comment block.
@ end Misc none | End of the file. RoR ignores everything after this line.

# ---------------------------------------------------------------- configurations
@ sectionconfig Config inline lenient | Declares a configuration (variant) of the vehicle.
 number int | Configuration number
 name text | Name shown in the selector
@ section Config inline lenient | Starts a block used only by the listed configurations. Ends with end_section.
 configs rest | Configuration numbers
@ end_section Config none | Ends a section block.

# --------------------------------------------------------------------- defaults
@ set_beam_defaults Defaults inline | Beam properties used by every following beam until changed. A negative value restores RoR's own default.
 springiness num def=9000000 unit=N/m rec=RoR_default_is_9000000._Soft_chassis_beams_use_less. | Spring rate
 damping num def=12000 unit=Ns/m | Damping constant
 deform_threshold num def=400000 unit=N | Force at which the beam starts to deform permanently
 break_threshold num def=1000000 unit=N | Force at which the beam breaks
 diameter num? def=0.05 unit=m | Visual diameter
 material mat? def=tracks/beam | Beam material
 plastic_coef num? def=0 | Plastic deformation coefficient, 0 = none
@ set_beam_defaults_scale Defaults inline | Multipliers applied to the beam defaults.
 spring_scale num def=1 | Spring multiplier
 damping_scale num def=1 | Damping multiplier
 deform_scale num def=1 | Deformation threshold multiplier
 break_scale num def=1 | Break threshold multiplier
@ set_node_defaults Defaults inline | Properties used by every following node until changed.
 load_weight num? def=-1 unit=kg | Fixed node mass, -1 = calculate
 friction num? def=-1 | Node friction, -1 = default
 volume num? def=-1 | Buoyancy volume coefficient, -1 = default
 surface num? def=-1 | Drag surface coefficient, -1 = default
 options flags? | Default node options
@ set_inertia_defaults Defaults inline lenient | Default inertia of hydros, commands and rotators.
 start_delay num def=0 unit=s | Start delay
 stop_delay num def=0 unit=s | Stop delay
 start_function text? | Start function name
 stop_function text? | Stop function name
@ set_managedmaterials_options Defaults inline | Rendering options for following managed materials.
 double_sided int def=0 opts=0:single_sided;1:double_sided | 1 draws both sides
@ set_collision_range Defaults inline | Distance at which nodes collide with the ground.
 range num unit=m | Collision range
@ set_skeleton_settings Defaults inline | Skeleton (F10 view) display settings.
 view_distance num unit=m | Distance up to which the skeleton is drawn
 beam_thickness num unit=m | Thickness of beams in skeleton view
@ set_default_minimass Defaults inline | Default minimum node mass for everything that follows.
 min_mass num unit=kg | Minimum mass
@ minimass Defaults inline | Minimum mass of a node. RoR raises lighter nodes to this value.
 min_mass num def=50 unit=kg min=0 rec=RoR_default_is_50_kg._Lower_it_for_small_vehicles. | Minimum node mass
@ detacher_group Structure inline | Beams below belong to this detacher group: when one breaks they all break. Use "detacher_group end" to close.
 group text | Group number, or "end"
@ submesh_groundmodel Body inline | Ground model used by the following submesh.
 name text | Ground model name
@ forset Body inline lenient | Nodes a flexbody deforms with (follows a flexbodies row).
 nodes rest | Node numbers and ranges such as 1-10, 15
@ forvert Body inline lenient | Vertex ranges of a flexbody.
 vertices rest | Vertex numbers and ranges
@ flexbody_camera_mode Body inline lenient | Camera behaviour of the following flexbodies.
 mode int | Camera mode
 camera_id int? | Camera id
@ prop_camera_mode Body inline lenient | Camera behaviour of the following props.
 mode int | Camera mode
 camera_id int? | Camera id
@ disable_flexbody_shadow Body inline lenient | Disables shadows for the flexbody.
 flexbody rest? | Flexbody index
@ add_animation Body inline lenient | Attaches an animation to the previous prop.
 parameters rest | Factor, limits, source and mode
@ set_shadows Defaults inline lenient | Toggles vehicle shadows.
 enabled int? def=1 | 0 disables shadows

# --------------------------------------------------------------------------- body
@ globals Body rows | Vehicle masses and the material of the cab surface.
 dry_mass num unit=kg min=1 def=2000 | Mass without cargo, spread over the nodes by beam length
 cargo_mass num unit=kg def=0 | Cargo mass, divided between nodes with the l option
 material mat? def=tracks/semi | Material of the cab (submesh) surface

# --------------------------------------------------------------------------- nodes
@ nodes Geometry rows | Vertices of the structure. RoR identifies numbered nodes by position, so ids should run 0, 1, 2, ...
 id id | Node number
 x num unit=m | Position along X
 y num unit=m | Height (Y is up)
 z num unit=m | Position along Z
 options flags? opts=l:cargo_share;n:mouse_grab;m:no_mouse_grab;f:no_sparks;x:exhaust_origin;y:exhaust_direction;c:no_ground_contact;h:hook_point;e:terrain_edit_point;b:extra_buoyancy;p:no_particles;L:log_node | Node options. Combine letters, for example "lc"
 load_weight num? unit=kg | Fixed mass of this node, replaces the calculated one
@ nodes2 Geometry rows | Like nodes, but every node has a name instead of a number.
 name id | Unique node name
 x num unit=m | Position along X
 y num unit=m | Height (Y is up)
 z num unit=m | Position along Z
 options flags? opts=l:cargo_share;n:mouse_grab;m:no_mouse_grab;f:no_sparks;x:exhaust_origin;y:exhaust_direction;c:no_ground_contact;h:hook_point;e:terrain_edit_point;b:extra_buoyancy;p:no_particles;L:log_node | Node options. Combine letters, for example "lc"
 load_weight num? unit=kg | Fixed mass of this node, replaces the calculated one

# -------------------------------------------------------------------- structure
@ beams Structure rows | Structural beams between two nodes.
 node1 node | First node
 node2 node | Second node
 options flags? opts=i:invisible;r:rope;s:support;v:visible | Beam options. Combine letters, for example "ir"
@ shocks Structure rows | Shock absorbers: spring and damper with travel limits.
 node1 node | First node
 node2 node | Second node
 spring num unit=N/m min=0 def=500000 rec=Cars_200_000-600_000,_trucks_from_1_000_000._Use_the_Shock_calculator. | Spring rate
 damping num unit=Ns/m min=0 def=20000 | Damping
 short_bound num def=0.2 | Compression travel limit (fraction of rest length, meters with the m option)
 long_bound num def=0.2 | Extension travel limit (fraction of rest length, meters with the m option)
 precompression num def=1 | Pre-compression, 1 = none
 options flags? opts=i:invisible;L:log;m:metric_bounds;M:absolute_metric_bounds | Shock options
@ shocks2 Structure rows | Shocks with separate compression and extension spring/damping and progressive factors.
 node1 node | First node
 node2 node | Second node
 spring_in num unit=N/m min=0 | Spring rate while compressing
 damping_in num unit=Ns/m min=0 | Damping while compressing
 progress_spring_in num def=0 | Progressive spring factor while compressing
 progress_damping_in num def=0 | Progressive damping factor while compressing
 spring_out num unit=N/m min=0 | Spring rate while extending
 damping_out num unit=Ns/m min=0 | Damping while extending
 progress_spring_out num def=0 | Progressive spring factor while extending
 progress_damping_out num def=0 | Progressive damping factor while extending
 short_bound num def=0.2 | Compression travel limit
 long_bound num def=0.2 | Extension travel limit
 precompression num def=1 | Pre-compression, 1 = none
 options flags? opts=i:invisible;L:log;m:metric_bounds;M:absolute_metric_bounds;s:soft_bump_bounds | Shock options
@ shocks3 Structure rows lenient | Shocks with slow/fast damping split by piston velocity.
 node1 node | First node
 node2 node | Second node
 parameters rest | Spring/damping in and out, split velocities, bounds, precompression and options
@ hydros Structure rows | Hydraulic beams that change length with steering or control input.
 node1 node | First node
 node2 node | Second node
 factor num def=0.1 | Lengthening factor (fraction of the rest length, negative reverses the direction)
 options flags? opts=i:invisible;s:speed_dependent_steering;a:aileron;r:rudder;e:elevator;u:elevator_and_aileron;v:elevator_and_rudder;x:aileron_and_rudder;y:aileron_elevator_and_rudder | Hydro options
 start_delay num? | Inertia start delay
 stop_delay num? | Inertia stop delay
 start_function text? | Inertia start function
 stop_function text? | Inertia stop function
@ commands Structure rows | Beams moved by keys (for example cranes and plows).
 node1 node | First node
 node2 node | Second node
 rate num def=0.1 | Speed of the length change
 max_contraction num def=0.5 | Shortest length as a fraction of the rest length
 max_extension num def=1.5 | Longest length as a fraction of the rest length
 contract_key int min=1 max=48 | Command key that shortens the beam
 extend_key int min=1 max=48 | Command key that lengthens the beam
 options flags? opts=i:invisible;r:rope;c:auto_center;f:not_faster;p:press_once;o:press_once_and_center | Command options
 description text? | Text shown in the command list
@ commands2 Structure rows | Like commands, with separate contract and extend rates and inertia.
 node1 node | First node
 node2 node | Second node
 contract_rate num def=0.1 | Speed while shortening
 extend_rate num def=0.1 | Speed while lengthening
 max_contraction num def=0.5 | Shortest length as a fraction of the rest length
 max_extension num def=1.5 | Longest length as a fraction of the rest length
 contract_key int min=1 max=48 | Command key that shortens the beam
 extend_key int min=1 max=48 | Command key that lengthens the beam
 options flags? opts=i:invisible;r:rope;c:auto_center;f:not_faster;p:press_once;o:press_once_and_center | Command options
 description text? | Text shown in the command list
 start_delay num? | Inertia start delay
 stop_delay num? | Inertia stop delay
 start_function text? | Inertia start function
 stop_function text? | Inertia stop function
 affect_engine num? | How much the command loads the engine (0-1)
 needs_engine int? | 1 = only works while the engine runs
@ ropes Structure rows | Ropes: beams that only pull. The end node is the part that can grab ropables.
 root_node node | Fixed end
 end_node node | Free end
 options flags? opts=i:invisible | Rope options
@ ties Structure rows | Tie hooks that latch onto ropables of other vehicles.
 root_node node | Node the tie starts at
 max_reach_length num unit=m def=1 | Maximum reach
 auto_shorten_rate num def=0.1 | Shortening speed after tying
 min_length num def=0.1 unit=m | Shortest tie length
 max_length num def=1 unit=m | Longest tie length
 options flags? opts=n:normal;i:invisible;s:no_self_lock | Tie options
 max_stress num def=100000 unit=N | Force at which the tie breaks
 group int? | Tie group
@ hooks Structure rows lenient | Hooks that lock onto other hooks or ropables.
 node node | Hook node
 options rest? | Option words (autolock, selflock, nodisable, norope, visible) and numeric parameters
@ slidenodes Structure rows lenient | Nodes that slide along a rail made of nodes.
 slide_node node | Node that slides
 rail_nodes nodes | Nodes forming the rail
 options rest? | Letters followed by values: s spring, b break force, t tolerance, r railgroup, g group
@ railgroups Structure rows lenient | Named rails that slidenodes can use.
 id int | Rail group id
 rail_nodes nodes | Nodes forming the rail
@ ropables Structure rows | Nodes that ropes and ties may latch onto.
 node node | Ropable node
 group int? def=-1 | Ropable group, -1 = any
 multilock int? opts=0:single_lock;1:multiple_locks | 1 allows several ties on this node
@ fixes Structure rows | Nodes that are fixed in space.
 node node | Fixed node
@ contacters Structure rows | Nodes that collide with other vehicles.
 node node | Contacter node
@ triggers Structure rows lenient | Beams that trigger commands, hydros or sounds when they reach a length limit.
 node1 node | First node
 node2 node | Second node
 contraction_limit num | Limit when the beam shortens
 expansion_limit num | Limit when the beam lengthens
 shortbound_action text? | Action at the short limit
 longbound_action text? | Action at the long limit
 options flags? | Trigger options
@ lockgroups Structure rows | Groups of nodes that hooks of the same lockgroup may lock to.
 number int | Lockgroup number
 nodes nodes | Nodes in the group
@ lockgroup_default_nolock Structure none | Hooks without a lockgroup cannot lock.
@ slidenode_connect_instantly Structure none | Slidenodes attach to their rails when the vehicle spawns.
@ enable_advanced_deformation Structure none | Enables advanced (plastic) beam deformation for the whole vehicle.
@ animators Structure rows lenient | Beams whose length follows a vehicle value (rpm, throttle, speed, ...).
 node1 node | First node
 node2 node | Second node
 factor num | Lengthening factor
 options rest | Animator source and mode words such as throttle, rpm, brake, steering
@ rotators Structure rows lenient | A plate rotating around an axis made of two nodes.
 axis1 node | Axis node 1
 axis2 node | Axis node 2
 a1 node | First plate node 1
 a2 node | First plate node 2
 a3 node | First plate node 3
 a4 node | First plate node 4
 b1 node | Second plate node 1
 b2 node | Second plate node 2
 b3 node | Second plate node 3
 b4 node | Second plate node 4
 rate num | Rotation rate
 key_left int | Key for the positive direction
 key_right int | Key for the negative direction
 description text? | Command list text
@ rotators2 Structure rows lenient | Like rotators with inertia and engine coupling.
 axis1 node | Axis node 1
 axis2 node | Axis node 2
 a1 node | First plate node 1
 a2 node | First plate node 2
 a3 node | First plate node 3
 a4 node | First plate node 4
 b1 node | Second plate node 1
 b2 node | Second plate node 2
 b3 node | Second plate node 3
 b4 node | Second plate node 4
 rate num | Rotation rate
 key_left int | Key for the positive direction
 key_right int | Key for the negative direction
 description text? | Command list text
 rest rest? | Inertia, engine coupling
@ forwardcommands Misc none | Forwards command keys to connected vehicles.
@ importcommands Misc none | Accepts command keys forwarded by a connected vehicle.
@ rollon Misc none | Flag section without arguments.
@ rescuer Misc none | Marks the vehicle as a rescue vehicle.
@ collisionboxes Misc rows lenient | Boxes that trigger events when entered.
 nodes nodes | Nodes defining the box

# ------------------------------------------------------------------------ wheels
@ wheels Wheels rows | Simple wheels with generated tire and rim nodes.
 radius num unit=m min=0.05 def=0.45 | Tire radius
 width num def=-1 | Unused, keep -1
 rays int min=3 def=12 rec=12-16_rays_for_cars,_16-24_for_big_wheels | Number of rays (segments) of the wheel
 node1 node | Axle node on one side
 node2 node | Axle node on the other side
 rigidity_node nodeopt def=9999 | Rigidity node, 9999 for none
 braking int def=1 opts=0:no_brake;1:foot_brake;2:foot_and_parking_brake | Brake type
 drive int def=0 opts=0:not_driven;1:driven | 1 = powered by the engine
 arm_node node | Reference arm node: the wheel torque reacts against it
 mass num unit=kg def=100 | Mass of the wheel
 springiness num unit=N/m def=500000 | Tire spring rate
 damping num unit=Ns/m def=4000 | Tire damping
 face_material mat? def=tracks/wheelface | Material of the wheel side
 band_material mat? def=tracks/wheelband1 | Material of the tread
@ wheels2 Wheels rows | Wheels with separate rim and tire springs.
 rim_radius num unit=m min=0.03 def=0.3 | Rim radius
 tyre_radius num unit=m min=0.05 def=0.45 | Tire radius
 width num def=0.3 unit=m | Tire width
 rays int min=3 def=12 | Number of rays
 node1 node | Axle node on one side
 node2 node | Axle node on the other side
 rigidity_node nodeopt def=9999 | Rigidity node, 9999 for none
 braking int def=1 opts=0:no_brake;1:foot_brake;2:foot_and_parking_brake | Brake type
 drive int def=0 opts=0:not_driven;1:driven | 1 = powered by the engine
 arm_node node | Reference arm node
 mass num unit=kg def=100 | Mass of the wheel
 rim_springiness num unit=N/m def=900000 | Rim spring rate
 rim_damping num unit=Ns/m def=4000 | Rim damping
 tyre_springiness num unit=N/m def=500000 | Tire spring rate
 tyre_damping num unit=Ns/m def=4000 | Tire damping
 face_material mat? def=tracks/wheelface | Material of the wheel side
 band_material mat? def=tracks/wheelband1 | Material of the tread
@ meshwheels Wheels rows | Wheels drawn with a custom mesh.
 tyre_radius num unit=m min=0.05 | Tire radius
 rim_radius num unit=m min=0.03 | Rim radius
 width num unit=m | Tire width
 rays int min=3 def=12 | Number of rays
 node1 node | Axle node on one side
 node2 node | Axle node on the other side
 rigidity_node nodeopt def=9999 | Rigidity node, 9999 for none
 braking int def=1 | Brake type
 drive int def=0 | 1 = powered
 arm_node node | Reference arm node
 mass num unit=kg | Mass of the wheel
 springiness num unit=N/m | Spring rate
 damping num unit=Ns/m | Damping
 side enum opts=r:right;l:left | Side of the vehicle the wheel is mounted on
 mesh asset | Wheel mesh file
 material mat | Material of the wheel
@ meshwheels2 Wheels rows | Mesh wheels with separate rim and tire springs.
 tyre_radius num unit=m min=0.05 | Tire radius
 rim_radius num unit=m min=0.03 | Rim radius
 width num unit=m | Tire width
 rays int min=3 def=12 | Number of rays
 node1 node | Axle node on one side
 node2 node | Axle node on the other side
 rigidity_node nodeopt def=9999 | Rigidity node, 9999 for none
 braking int def=1 | Brake type
 drive int def=0 | 1 = powered
 arm_node node | Reference arm node
 mass num unit=kg | Mass of the wheel
 rim_springiness num unit=N/m | Rim spring rate
 rim_damping num unit=Ns/m | Rim damping
 tyre_springiness num unit=N/m | Tire spring rate
 tyre_damping num unit=Ns/m | Tire damping
 side enum opts=r:right;l:left | Side of the vehicle
 mesh asset | Wheel mesh file
 material mat | Material of the wheel
@ flexbodywheels Wheels rows | Wheels whose rim and tire are flexbodies.
 tyre_radius num unit=m min=0.05 | Tire radius
 rim_radius num unit=m min=0.03 | Rim radius
 width num unit=m | Tire width
 rays int min=3 def=12 | Number of rays
 node1 node | Axle node on one side
 node2 node | Axle node on the other side
 rigidity_node nodeopt def=9999 | Rigidity node, 9999 for none
 braking int def=1 | Brake type
 drive int def=0 | 1 = powered
 arm_node node | Reference arm node
 mass num unit=kg | Mass of the wheel
 tyre_springiness num unit=N/m | Tire spring rate
 tyre_damping num unit=Ns/m | Tire damping
 rim_springiness num unit=N/m | Rim spring rate
 rim_damping num unit=Ns/m | Rim damping
 side enum opts=r:right;l:left | Side of the vehicle
 rim_mesh asset | Rim mesh file
 tyre_mesh asset | Tire mesh file
@ wheeldetachers Wheels rows | Lets a wheel detach when its detacher group breaks.
 wheel_id int min=0 | Wheel index (counted over all wheel sections, from 0)
 detacher_group int | Detacher group
@ axles Wheels rows lenient | Differentials between two wheels. Written as w1(node node), w2(node node), d(types) with types from o (open), l (locked), s (split), v (viscous).
 axle rest | w1(axle node, axle node), w2(axle node, axle node), d(differential types)
@ interaxles Wheels rows lenient | Differentials between two axles, for example a1(1), a2(2), d(l).
 axles rest | Axle numbers and differential types
@ transfercase Wheels rows lenient | Transfer case between axles.
 axle1 int | First axle
 axle2 int | Second axle
 has_2wd int? | 1 = two wheel drive mode available
 has_2wd_lo int? | 1 = low range available
 ratios rest? | Gear ratios
@ brakes Wheels rows | Braking forces.
 braking_force num unit=N def=30000 | Foot brake force
 parking_force num? unit=N | Parking brake force, defaults to half the braking force
@ AntiLockBrakes Wheels inline lenient | Anti-lock braking system.
 regulation_force num | Regulation force
 min_speed num | Speed below which ABS is off
 pulse_per_sec num? | Pulses per second
 mode text? | Mode words (ON, OFF, NODASH, NOTOGGLE)
@ TractionControl Wheels inline lenient | Traction control system.
 regulation_force num | Regulation force
 wheelslip num | Wheel slip limit
 fade_speed num | Fade speed
 pulse_per_sec num? | Pulses per second
 mode text? | Mode words (ON, OFF, NODASH, NOTOGGLE)
@ SlopeBrake Wheels inline lenient | Hill hold brake.
 regulating_force num | Regulating force
 attach_angle num | Angle that engages the brake
 release_angle num | Angle that releases the brake

# ------------------------------------------------------------------------ engine
@ engine Engine rows | Engine and gearbox. The gear list ends with -1.
 min_rpm num unit=rpm def=900 min=0 | Idle rpm used by the gearbox
 max_rpm num unit=rpm def=6000 min=0 | Rev limit
 torque num unit=Nm def=500 min=0 | Maximum engine torque
 differential num def=3.5 | Differential (final drive) ratio
 reverse num def=3.2 | Reverse gear ratio
 neutral num def=0 | Neutral ratio, normally 0
 gears rest | Forward gear ratios from 1st up, terminated by -1
@ engoption Engine rows | Engine behaviour options. Only the inertia is required, RoR uses defaults for every value that is left out.
 inertia num def=10 | Engine inertia
 type enum? def=t opts=t:truck;c:car;e:electric_car | Engine type
 clutch_force num? def=10000 | Clutch force
 shift_time num? unit=s def=0.2 | Time to shift
 clutch_time num? unit=s def=0.5 | Time to engage the clutch
 post_shift_time num? unit=s def=0.2 | Pause after shifting
 stall_rpm num? unit=rpm def=300 | Engine stalls below this rpm
 idle_rpm num? unit=rpm def=800 | Idle rpm
 max_idle_mixture num? def=0.2 | Maximum idle mixture
 min_idle_mixture num? def=0 | Minimum idle mixture
 braking_torque num? unit=Nm | Engine braking torque
@ engturbo Engine rows lenient | Turbocharger.
 version int | Turbo model version (1 or 2)
 inertia_factor num | Turbine inertia factor
 turbo_count int | Number of turbos
 parameters rest | Turbo parameters
@ torquecurve Engine rows lenient | Custom torque curve as rpm/torque pairs.
 rpm num | Engine rpm or fraction of max rpm
 torque num | Torque or torque factor
@ cruisecontrol Engine inline lenient | Cruise control.
 min_speed num | Minimum speed
 autobrake int? | 1 = brake automatically
@ speedlimiter Engine inline lenient | Speed limiter.
 max_speed num | Maximum speed

# ----------------------------------------------------------------- body / visuals
@ submesh Body none | Starts a new submesh: the cab and texcoords rows below belong to it.
@ backmesh Body none | Gives the current submesh a black back side.
@ cab Body rows | Triangles of the cab (collision, buoyancy and visible surface).
 node1 node | First corner
 node2 node | Second corner
 node3 node | Third corner
 options flags? opts=c:contact;b:buoyancy;D:contact_and_buoyancy;p:10x_tougher;u:invulnerable;F:10x_tougher_and_buoyant;S:invulnerable_and_buoyant;s:buoyancy_no_drag;r:buoyancy_only_drag | Cab triangle options
@ texcoords Body rows | Texture coordinates of the nodes of the current submesh.
 node node | Node the coordinate belongs to
 u num min=0 | Horizontal texture coordinate (0-1)
 v num min=0 | Vertical texture coordinate (0-1)
@ managedmaterials Body rows lenient | Materials created by RoR from texture file names.
 name text | Material name used elsewhere in the file
 type enum opts=mesh_standard:standard;mesh_transparent:transparent;flexmesh_standard:flexbody;flexmesh_transparent:flexbody_transparent | Material type
 textures rest | Diffuse texture, then damage and specular textures (use - for none)
@ props Body rows | Meshes fixed to three reference nodes.
 ref node | Origin node
 x node | Node giving the X direction
 y node | Node giving the Y direction
 offset_x num unit=m def=0 | Offset along X
 offset_y num unit=m def=0 | Offset along Y
 offset_z num unit=m def=0 | Offset along Z
 rot_x num unit=deg def=0 | Rotation around X
 rot_y num unit=deg def=0 | Rotation around Y
 rot_z num unit=deg def=0 | Rotation around Z
 mesh asset | Mesh file, or a special prop name (leftmirror, rightmirror, dashboard, beacon, ...)
 extra rest? | Parameters of special props
@ flexbodies Body rows | Deformable meshes that follow a set of nodes (add a forset line after each row).
 ref node | Origin node
 x node | Node giving the X direction
 y node | Node giving the Y direction
 offset_x num unit=m def=0 | Offset along X
 offset_y num unit=m def=0 | Offset along Y
 offset_z num unit=m def=0 | Offset along Z
 rot_x num unit=deg def=0 | Rotation around X
 rot_y num unit=deg def=0 | Rotation around Y
 rot_z num unit=deg def=0 | Rotation around Z
 mesh asset | Mesh file
@ flares Body rows | Lights: headlights, brake lights and blinkers.
 ref node | Reference node
 x node | X direction node
 y node | Y direction node
 offset_x num unit=m | Offset along X
 offset_y num unit=m | Offset along Y
 type enum? opts=f:headlight;b:brake_light;l:left_blinker;r:right_blinker;R:reverse_light;u:user_controlled | Light type
 control_number int? def=-1 | Control number for user lights
 blink_delay num? unit=ms def=-2 | Blink delay, -2 = default
 size num? def=-1 | Light size, -1 = default
 material mat? def=default | Flare material
@ flares2 Body rows | Lights with an extra Z offset.
 ref node | Reference node
 x node | X direction node
 y node | Y direction node
 offset_x num unit=m | Offset along X
 offset_y num unit=m | Offset along Y
 offset_z num unit=m | Offset along Z
 type enum? opts=f:headlight;b:brake_light;l:left_blinker;r:right_blinker;R:reverse_light;u:user_controlled | Light type
 control_number int? def=-1 | Control number for user lights
 blink_delay num? unit=ms def=-2 | Blink delay, -2 = default
 size num? def=-1 | Light size, -1 = default
 material mat? def=default | Flare material
@ flares3 Body rows lenient | Lights with extra Z offset and default state.
 ref node | Reference node
 x node | X direction node
 y node | Y direction node
 offset_x num unit=m | Offset along X
 offset_y num unit=m | Offset along Y
 offset_z num unit=m | Offset along Z
 type enum? opts=f:headlight;b:brake_light;l:left_blinker;r:right_blinker;R:reverse_light;u:user_controlled | Light type
 control_number int? def=-1 | Control number for user lights
 blink_delay num? unit=ms def=-2 | Blink delay
 size num? def=-1 | Light size
 rest rest? | Default state, material and extra parameters
@ materialflarebindings Body rows | Binds a flare to a material that lights up with it.
 flare_number int min=0 | Flare index (counted from 0 over all flare sections)
 material mat | Material to change
@ exhausts Body rows | Exhaust smoke emitters.
 ref_node node | Emitter position
 dir_node node | Node giving the smoke direction
 factor num? | Unused, keep 1
 material mat? def=default | Smoke material
@ particles Body rows | Particle emitters (smoke, sparks, water).
 emitter_node node | Node where particles appear
 reference_node node | Node giving the emission direction
 particle_name text | Particle script name
@ videocamera Body rows lenient | Camera whose image appears on a material (mirrors, screens).
 ref_node node | Reference node
 left_node node | Node on the left of the reference
 bottom_node node | Node below the reference
 alt_ref_node nodeopt | Alternative reference node
 alt_orientation_node nodeopt | Alternative orientation node
 parameters rest | Offsets, rotations, field of view, resolution, clip distances, role, mode, material, name
@ airbrakes Aero rows lenient | Air brakes (flaps) attached to nodes.
 ref node | Reference node
 x node | X direction node
 y node | Y direction node
 z node | Z direction node
 parameters rest | Offsets, size, angle, texture coordinates and lift coefficient

# ----------------------------------------------------------------------- cameras
@ cameras Camera rows | Camera orientation nodes.
 center_node node | Node at the camera center
 back_node node | Node behind the center (defines the backward direction)
 left_node node | Node to the left (defines the roll)
@ cinecam Camera rows | In-vehicle camera position, attached to eight nodes.
 x num unit=m | X position of the camera
 y num unit=m | Y position of the camera
 z num unit=m | Z position of the camera
 node1 node | Attachment node 1
 node2 node | Attachment node 2
 node3 node | Attachment node 3
 node4 node | Attachment node 4
 node5 node | Attachment node 5
 node6 node | Attachment node 6
 node7 node | Attachment node 7
 node8 node | Attachment node 8
 spring num? def=8000 | Camera spring
 damping num? def=800 | Camera damping
 rest rest? | Node weight, bounds and options
@ camerarail Camera rows lenient | Nodes the external camera slides along.
 nodes nodes | Rail nodes
@ extcamera Camera inline lenient | Behaviour of the external camera.
 mode text | Mode: classic, cinecam or node
 node nodeopt | Node followed in node mode

# ------------------------------------------------------------------------- sound
@ soundsources Sound rows | Sound sources fixed to a node.
 node node | Node the sound comes from
 sound text | Sound script name
@ soundsources2 Sound rows | Sound sources limited to certain cameras.
 node node | Node the sound comes from
 mode int opts=-2:external_camera;-1:every_camera;0:cinecam_0 | Camera mode
 sound text | Sound script name
@ disabledefaultsounds Sound none | Disables the default engine and vehicle sounds.

# ----------------------------------------------------------------- air and water
@ wings Aero rows lenient | Wings made of two quads, with an airfoil.
 nodes rest | Eight nodes (root quad, tip quad), eight texture coordinates, control type, chord point, deflections, airfoil, efficacy
@ fusedrag Aero rows lenient | Fuselage drag.
 front_node node | Front node
 rear_node node | Rear node
 width num? unit=m | Approximate fuselage width
 airfoil text? | Airfoil used for drag
@ turbojets Aero rows lenient | Jet engines.
 front_node node | Front node
 back_node node | Back node
 side_node node | Side node
 reversable int | 1 = has thrust reverser
 dry_thrust num unit=kN | Thrust without afterburner
 wet_thrust num unit=kN | Thrust with afterburner
 front_diameter num unit=m | Intake diameter
 back_diameter num unit=m | Nozzle diameter
 nozzle_length num unit=m | Nozzle length
@ turboprops Aero rows lenient | Turboprop engines.
 ref_node node | Reference node
 axis_node node | Axis node
 blade_tips nodes | Blade tip nodes
 parameters rest | Power and airfoil
@ turboprops2 Aero rows lenient | Turboprops with pitch control.
 ref_node node | Reference node
 axis_node node | Axis node
 blade_tips nodes | Blade tip nodes
 parameters rest | Power, pitch and airfoil
@ pistonprops Aero rows lenient | Piston engine propellers.
 ref_node node | Reference node
 axis_node node | Axis node
 blade_tips nodes | Blade tip nodes
 parameters rest | Couple node, power, pitch and airfoil
@ screwprops Aero rows lenient | Boat propellers.
 prop_node node | Propeller node
 back_node node | Node behind the propeller
 top_node node | Node above the propeller
 power num unit=kW | Propeller power

# --------------------------------------------------------------------------- misc
@ beams2 Structure rows lenient | Legacy alias of beams that some old files use.
 node1 node | First node
 node2 node | Second node
 options rest? | Beam options
@ default_skin Misc inline lenient | Name of the skin used when no other skin is chosen.
 skin text | Skin name
@ customdashboardinputs Misc rows lenient | Extra inputs for custom dashboards.
 inputs rest | Input definitions
@ flaregroups_no_import Misc none | Flares are not imported from a vehicle this one is merged with.
@ sections Config rows lenient | Legacy list of configuration sections.
 sections rest | Configuration entries
@ comments Misc rows lenient | Legacy comment lines.
 text rest | Free text
@ guisettings Misc rows lenient | Settings for the in-game dashboard.
 setting rest | Key and value pairs
@ scripts Misc rows lenient | AngelScript files attached to the vehicle.
 script text | Script file name
@ assetpacks Misc rows lenient | Asset packs that must be loaded for this vehicle.
 pack text | Asset pack name
)RORDEF";

Kind kindFromName(const std::string &name, bool *optional)
{
    std::string key = name;
    *optional = false;
    if (!key.empty() && key.back() == '?') {
        *optional = true;
        key.pop_back();
    }
    if (key == "id") return Kind::Id;
    if (key == "node") return *optional ? Kind::NodeOpt : Kind::Node;
    if (key == "nodeopt") return Kind::NodeOpt;
    if (key == "nodes") return Kind::NodeList;
    if (key == "int") return Kind::Int;
    if (key == "num") return Kind::Num;
    if (key == "flags") return Kind::Flags;
    if (key == "asset") return Kind::Asset;
    if (key == "mat") return Kind::Material;
    if (key == "enum") return Kind::Enum;
    if (key == "rest") return Kind::Rest;
    return Kind::Text;
}

std::string underscoresToSpaces(std::string value)
{
    std::replace(value.begin(), value.end(), '_', ' ');
    return value;
}

std::vector<Option> parseOptions(const std::string &value)
{
    std::vector<Option> options;
    size_t start = 0;
    while (start <= value.size()) {
        const size_t semicolon = value.find(';', start);
        const std::string item = value.substr(start, semicolon == std::string::npos ? std::string::npos : semicolon - start);
        const size_t colon = item.find(':');
        if (!item.empty() && colon != std::string::npos) {
            options.push_back({item.substr(0, colon), underscoresToSpaces(item.substr(colon + 1))});
        }
        if (semicolon == std::string::npos) break;
        start = semicolon + 1;
    }
    return options;
}

std::vector<Section> buildSections()
{
    std::vector<Section> sections;
    std::istringstream input(kSchema);
    std::string line;
    while (std::getline(input, line)) {
        if (trim(line).empty() || trim(line)[0] == '#') continue;
        const size_t bar = line.find(" | ");
        const std::string left = trim(bar == std::string::npos ? line : line.substr(0, bar));
        const std::string hint = bar == std::string::npos ? std::string() : trim(line.substr(bar + 3));
        std::istringstream words(left);
        std::vector<std::string> w;
        std::string word;
        while (words >> word) w.push_back(word);
        if (w.empty()) continue;

        if (w[0] == "@") {
            if (w.size() < 4) continue;
            Section section;
            section.display = w[1];
            section.name = lower(w[1]);
            section.category = w[2];
            const std::string mode = w[3];
            section.mode = mode == "inline" ? Mode::Inline : mode == "free" ? Mode::Free : mode == "none" ? Mode::None : Mode::Rows;
            for (size_t i = 4; i < w.size(); ++i) {
                if (w[i] == "lenient") section.lenient = true;
            }
            section.summary = hint;
            sections.push_back(std::move(section));
            continue;
        }
        if (sections.empty() || w.size() < 2) continue;
        Column column;
        column.name = w[0];
        bool optional = false;
        column.kind = kindFromName(w[1], &optional);
        column.optional = optional;
        column.hint = hint;
        for (size_t i = 2; i < w.size(); ++i) {
            const size_t equals = w[i].find('=');
            if (equals == std::string::npos) continue;
            const std::string key = w[i].substr(0, equals);
            const std::string value = w[i].substr(equals + 1);
            if (key == "def") column.def = value;
            else if (key == "unit") column.unit = value;
            else if (key == "rec") column.rec = underscoresToSpaces(value);
            else if (key == "opts") column.opts = parseOptions(value);
            else if (key == "min") { column.min = std::atof(value.c_str()); column.hasMin = true; }
            else if (key == "max") { column.max = std::atof(value.c_str()); column.hasMax = true; }
        }
        sections.back().cols.push_back(std::move(column));
    }
    return sections;
}

} // namespace

int Section::requiredColumns() const
{
    int count = 0;
    for (const Column &column : cols) {
        if (column.optional) break;
        ++count;
    }
    return count;
}

bool Section::hasNodeColumns() const
{
    for (const Column &column : cols) {
        if (column.kind == Kind::Node || column.kind == Kind::NodeOpt || column.kind == Kind::NodeList) return true;
    }
    return false;
}

int Section::leadingNodeColumns() const
{
    int count = 0;
    for (const Column &column : cols) {
        if (column.kind == Kind::Node || column.kind == Kind::NodeOpt) ++count;
        else break;
    }
    return count;
}

const std::vector<Section> &allSections()
{
    static const std::vector<Section> sections = buildSections();
    return sections;
}

const Section *findSection(std::string_view name)
{
    static const std::unordered_map<std::string, const Section *> index = [] {
        std::unordered_map<std::string, const Section *> map;
        for (const Section &section : allSections()) map.emplace(section.name, &section);
        return map;
    }();
    const auto it = index.find(lower(name));
    return it == index.end() ? nullptr : it->second;
}

std::vector<std::string> sectionCategories()
{
    std::vector<std::string> categories;
    for (const Section &section : allSections()) {
        if (std::find(categories.begin(), categories.end(), section.category) == categories.end()) {
            categories.push_back(section.category);
        }
    }
    return categories;
}

std::string closestSection(std::string_view word)
{
    const std::string key = lower(word);
    if (key.size() < 3) return {};
    std::string best;
    int bestDistance = 3;
    for (const Section &section : allSections()) {
        const int distance = editDistance(key, section.name);
        if (distance < bestDistance) {
            bestDistance = distance;
            best = section.display;
        }
    }
    return best;
}

int columnIndexFor(const Section &section, int tokenIndex)
{
    if (section.cols.empty() || tokenIndex < 0) return -1;
    if (tokenIndex < static_cast<int>(section.cols.size())) {
        return tokenIndex;
    }
    const Kind last = section.cols.back().kind;
    if (last == Kind::Rest || last == Kind::NodeList) return static_cast<int>(section.cols.size()) - 1;
    return -1;
}

const Column *columnFor(const Section &section, int tokenIndex)
{
    const int index = columnIndexFor(section, tokenIndex);
    return index < 0 ? nullptr : &section.cols[static_cast<size_t>(index)];
}

std::string signature(const Section &section, int activeColumn)
{
    std::string out = section.display;
    if (section.cols.empty()) return out;
    out += ": ";
    for (size_t i = 0; i < section.cols.size(); ++i) {
        const Column &column = section.cols[i];
        std::string name = column.name;
        if (static_cast<int>(i) == activeColumn) name = "<<" + name + ">>";
        if (column.optional) name = "[" + name + "]";
        if (i) out += ", ";
        out += name;
    }
    return out;
}

const std::vector<std::string> &standardSoundScripts()
{
    static const std::vector<std::string> names = {
        "tracks/default_diesel", "tracks/default_starter", "tracks/default_turbo",
        "tracks/default_horn", "tracks/default_pump", "tracks/default_air_purge"
    };
    return names;
}

const std::vector<std::string> &standardWheelMaterials(bool face)
{
    static const std::vector<std::string> faces = {
        "tracks/wheelface", "tracks/wheelfaceb", "tracks/daffwheelface", "tracks/dafrwheelface",
        "tracks/dodgewheelface", "tracks/tatrawheelface", "tracks/ttwinwheelface", "tracks/an12wheelface"
    };
    static const std::vector<std::string> bands = {
        "tracks/wheelband1", "tracks/wheelband2", "tracks/dafwheelband", "tracks/dodgewheelband",
        "tracks/tatrawheelband", "tracks/ttwinwheelband", "tracks/an12wheelband"
    };
    return face ? faces : bands;
}

} // namespace ror
