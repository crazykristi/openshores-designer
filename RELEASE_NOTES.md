# Shipgen Designer 0.4.2

The triangle designer for Shores of Hazeron and OpenShores: draw a ship deck
by deck with triangles, draw its rooms, doors and windows on the same
triangles, paint it, and build a blueprint the game loads.

0.4.2 is about the **generator** and **screens that come alive**. Every
generated ship and building was drawn again with a real silhouette and detail,
with one roomy bridge in one of eight layouts, working turrets, city buildings
and a preview of what you will get. Walls can be viewscreens, holograms and
displays go where you want them, and a hook in the game's client can show the
view outside, the ship's real state and your own pictures on them.
The documentation is on the
[wiki](https://github.com/crazykristi/openshores-designer/wiki).

**Problems?** If something goes wrong, please either contact the author
(`crazykristi` on GitHub) or report an issue at
<https://github.com/crazykristi/openshores-designer/issues>. A screenshot, the
plan file (`.json`) and what you expected help most.

## New in 0.4.2

* **Viewscreens.** On the Build page, under "Holographic displays on any wall,
  floor or ceiling", choose *Viewscreen: the view outside* and click a wall: the
  whole wall becomes a screen, from corner to corner or up to a door, and over
  the decks above and below that are open to it as one. Or give it a width. With
  a hook in the game's client it shows what is outside behind the wall, as if the
  hull were not there; without one it is a picture of stars.
* **Generated ships have one roomy bridge.** Every station is on it: helm,
  navigator, sensors, shields, fire control for each weapon bay, an engineer
  for each FTL drive, and the captain behind them. Only the transporter (in
  its room, with the pads) and the medic (at the sick bay's surgery unit) are
  elsewhere, and there are no separate weapon bay rooms any more. The bridge
  is one open floor instead of a ring round the hall, sized for its desks,
  with a table each for the star map and the sensors where the hull has room.
  All of it can be moved, changed or taken away on the Crew page.
* **Hologram tables and pads can be placed by hand**, on the Crew page
  ("Place hologram tables and pads"): star map, sensors or damage control, on a
  table, on the floor or floating, in any room and as big as the ceiling allows.
  A floating one can have its own height over its pad, up through a room open to
  the deck below: the pad on the lower floor, the hologram level with the deck
  above. The plan tool is `add_hologram`.
* **Vehicles and holograms while flying through the 3D view** (F6): a vehicle on
  each parking spot, facing the way it parks, and a hologram with made-up data
  over each pad. The vehicles are the game's own models when OpenShores is
  installed; the ones it has no model of are plain shapes. A spot for any vehicle
  of a kind shows an example of one. They are only for the eye, never in the
  blueprint. *View > Parked vehicles and holograms while flying* turns them off.
* **A damage control display**: the sixth holographic display on a bridge with
  many, and a hologram of the ship itself. The hook in the game's client can
  draw the ship's real damage on both; without it they show a still picture.
* **Seven more bridge layouts**, each with a structure of its own, for generated
  ships ("Bridge" in the Generate window) and for any bridge ("Bridge layout"
  on the Rooms page):
  * **in the round**: the star map on a braced, lit table in a ring of pillars
    with rails under a lit ceiling ring, and the crew in a circle round it,
    facing consoles and screens along a curved wall;
  * **captain's platform**: the captain sits raised, up steps with handrails,
    with a big hologram floating before them and the crew round both under
    slanted ribs;
  * **command walkway**: a raised, dark walkway down the middle with the captain
    at its fore end, and the crew on both sides below it, facing walls of small
    lights;
  * **oval with a viewscreen**: the captain in the middle, two desks before
    them, a curved rail and desk behind, a viewscreen fore and a lit dome;
  * **throne on a dais**: a round, white and gold dais with a high chair, a
    great hologram before it and the crew lower down;
  * **rising rows**: desks on steps, the captain highest and aft, with lattice
    frames and an instrument bar overhead;
  * **round table, crew at the windows**: a round hologram table under a lit
    ceiling ring, and the crew along the windows.

  The last five are two decks high in a generated ship, the throne's three,
  where the hull has the room and the bridge keeps its view ahead; with "Tall
  even without a view ahead" (`bridgeTall`) wherever there is room. Where there
  is no window behind a window frame it shows a screen with stars. A ship of
  more than 600 ft has a larger bridge, up to 1.3 times. The colours
  follow the room's interior style. Stations can be moved afterwards; a bridge
  that is too small keeps its rows. The plan tools take
  `bridge` (`generate_plan`) and `bridgeLayout` (`edit_room`).
* **Turrets that work in the game.** A turret on the hull can be given a
  weapon ("Weapon" with the turret's settings): energy, ballistic or a missile
  launcher. It then becomes the game's own turret, with a gunner's seat and
  screen in a room and a troop berth for the gunner. A ship takes up to 30.
  * **Generated ships have a few of their own**, by the ship's size: where the
    hull hides the least, on top and, where a landed ship does not stand on
    them, underneath. "Working turrets" in the Generate window turns them off
    (`--no-turrets`, `turrets` in `generate_plan`).
  * A turret can **hang under the hull** ("Stands on": hangs under this deck).
  * **Fields of fire**: the ship's own hull stops a turret's shots. "Fields of
    fire" (Show, or Ctrl+Shift+T) draws a disc round each working turret of
    the deck, also before it is placed: the middle is straight up (straight
    down for one that hangs), the white ring is level; green it can fire, red
    the ship is in the way. The 3D view shows the blocked ways as red patches,
    and the build tells the share for each turret.
* **The generator's ships and buildings have real silhouettes and detail**
  (#11, #12). Every ship style was drawn again:
  * the **cruiser** is long and slender, with engine pods on pylons;
  * the **wedge** has terraces, a trench of small machinery, side batteries
    and three great drives;
  * the **saucer** has warp nacelles with lit collectors, a deflector and a
    bridge dome;
  * the **land battleship** has a ship's bow, triple turrets, funnels and a
    fighting top;
  * the **carrier** has marked runways and an island;
  * the **long-gun hull** carries its gun between two armoured prongs;
  * the **spaceplane** has thin delta wings, the **ring station** docking
    pylons and a spire, the **rocket** a smooth nose and swept fins.

  Power plants have proper cooling towers, a containment, a torus with its
  magnets, three-bladed wind turbines and tilted mirrors. Other buildings get
  cornices, pilasters, thin neon tubes, stepped spires and plant on the roofs.
  Each ship style has its own quiet paint scheme instead of the red stripe.
  The same seed gives another design than in 0.4.1.
* **A new ship style, the assault corvette**: a long, flat-topped hull with a
  blunt prow, armour skirts hanging from its sides, a vehicle bay with a ramp
  in its belly, the bridge amidships with a spine behind it, and a hood over
  two drives. In dark grey and orange, or blue and grey.
* **The Generate window shows what you will get**: a simplified preview of the
  seed's shape beside the settings, with its size and its paint colours. It is
  drawn again at once when the style, look, seed or size changes; drag to turn
  it, roll the wheel to zoom. *Previous* and *Next seed* step through designs,
  and *Generate this one* makes just the one shown. Windows, textures and
  sloped sides come with the build. `shipgen generate-plan --sketch` and
  `shipgen plan-sketch` save such a picture.
* **Ships of every size**: the Generate window has a *Size* list: one that can be
  built on a planet, one of about 200 m, and the biggest the game takes. A
  bigger ship gets more decks, bigger parts, more guns and detail, not the
  same three decks stretched. Also `generate-plan --size planet|medium|biggest`.
* **The rooms of a generated ship are laid out as a crew uses them**: one bridge
  at the front of the highest deck, the cabins, sick bay and transporter room
  together one deck down on the same hall, and the ladders and turbolift from
  there to the engine room and the vehicle bays. Every hall and bay is joined
  to them at any size.
* **Lift stops with names**: a generated ship's turbolift stops only on decks with
  something to visit, and each stop is called after the room its door leads to.
  The halls are named for what is on their deck, such as *Bridge Deck* or *Crew
  and Medical Deck*. The decks in between have only the ladder's shaft, no
  empty halls, and one lift now runs the whole height.
* **Clearer direction signs**: arrows with a stem are ways to walk, a U-turn means
  behind you, and double chevrons with a number mean another deck, up or down.
  Signs also carry the deck's name and list other decks under their own
  heading, the bridge and engineering always among them.
* **A hangar for whole ships**: a generated ship of about 550 ft or more gets a
  vehicle bay several decks high with a door to match, where its hull has
  room (*Hangar for ships*; `--hangar`, `--no-hangar`).
* **Weapon bays and FTL drives to choose**: up to ten weapon bays, each with a
  fire control station and an emitter where the hull hides the least of the
  sky; none, one or two FTL drives, each with an engineer of its own. The game
  takes one wormhole drive and one warp drive, so the second is of the other
  kind.
* **Displays ready for live data**: every holographic display on a bridge
  carries a mark in its part's name (`Holo 3 #osd1-status`), one each for
  navigation, the ship, tactical, status and FTL. A hook in the game's client
  can find them by it and draw the ship's real state there; without one the
  picture stays. The mark also names the console style (`#osd1-status-4h`).
  `shipgen displays <design.SoH>` lists them with their size and corners.
* **Hologram pads** on the bridge floor, for the navigator's star map, the sensor
  console or both (`holoMap`, and next to the holographic displays in the
  designer). A client hook can show a hologram above them. Each one stands on
  the floor, on a table or floats halfway up to the ceiling (`holoNavPlace`,
  `holoSensorPlace`).
* **Media screens on buildings**: a new building piece, any size, on an outside
  wall, on posts, on the roof (tilted if you like) or in a room. They are dark in
  the game; with the OpenShores Linux hook they can show the pictures, GIFs and
  videos of a folder of your own. Each is marked `#osd1-media` in its part's name.
* **City buildings in the generator**: a skyscraper (one or two towers of 20
  floors and more, each with a lift), a retail block (three or four floors of
  shops, with an arcade or awnings) and a small business (one to three floors).
  They come with media screens on their walls, a roof and in the hall: none, a
  few or many, for any building style (`--screens`). The look sets their colours
  and details, and every paint can be changed on the Paint page.
* **Parts among the building pieces**: engine, turret, fin or wing, upright
  fin, superstructure, mast or dish, surface detail, stack or tower, wind
  turbine, mirror or solar panel, pipe, barrel or truss, ring, wall detail and
  battlements. The generator uses them; they can also be placed by hand (Rooms
  page, "Place building pieces") and with the plan tool `add_piece`, which
  takes `trim` (a second paint), `lift` (feet up), `lean` (degrees) and `base`
  (what it stands on: `stand`, `roof` or `deck`).

## Experimental in 0.4.2

* **Holographic displays wherever you want them**: on the Build page, build, fly
  inside (F6), press *Add* under "Holographic displays on any wall, floor or
  ceiling" and click where one should go: on a room's wall, floor or ceiling, a
  wall panel or a console. Star chart, the ship, sensors, systems status, FTL or
  damage control, in any size. It shows there at once; the next build puts it in
  the blueprint.
* The holographic displays are lit up with example data while flying through the
  built blueprint, where they are in the game.
* **More purposes for a building**: shop, grocery, cantina, bank and hotel.
* **Hull type**: Unstreamlined, Atmospheric, Sea Surface or Submersible, on the
  Ship page (`hullType`).
* **A type for each FTL drive and weapon bay**: the Crew page lists those whose
  station is placed by hand, each with its own type to change (plan tool
  `edit_station`). Opening a blueprint keeps its hull type, FTL drive and weapon
  bay type.

## Changes and fixes in 0.4.2

* **Signs, deck plans, holographic displays and console controls are sharp.** The
  game's client makes any picture over 256 pixels smaller when it loads a
  design, and these shared pictures of up to 1,024 pixels, so they came out
  blurred. They are now spread over several pictures of 256 pixels, each in a
  texture slot of its own. A plan that leaves few slots free (many textured
  colours or decals, five displays) has them drawn somewhat smaller; the
  build's notes say so. Build a design again to get them.
* **Small ships with many windows**: their rooms no longer count as outside the
  hull, so the false warnings are gone and more status displays and
  maintenance consoles find a wall.
* **Decks of 10 ft at every size**: big generated ships got fewer, higher decks
  (up to 24 ft), with signs and displays far overhead. They now get more decks.
  In ships over 1,000 ft tall, where the decks are further apart, the rooms
  have a 9 ft ceiling. Signs and displays hang at reading height in high decks.
* **The ladder goes straight up**: one ladder on the same spot of every deck, with
  its landing beside it. It used to change sides on each deck.
* **No turret looks back at its own bridge**: those before it aim ahead, those
  behind it and in line with it aim astern.
* **Berths go in the quarters**: they went to the biggest room of a plan, even a
  vehicle bay. Now each kind goes to its own cabins first.
* **Parts on a roof stop above the rooms**: a turret's base or the foot of a
  superstructure block hung through the ceiling of the hall below it.
* **Fewer false "reaches out of the hull" warnings** on ships with engines,
  turrets, broad windows or a great bay door.

## Big ships build many times faster, since 0.4.1

* **A 1.6 km Battlecrab with 118 decks builds in 120 s** instead of 1,451 s,
  in 6 GB instead of 13 GB. The blueprint is the same, byte for byte.
* **The hull volume is counted in 0.22 s** on that ship instead of 119.5 s,
  with the same volume to the cubic meter. The count is the game's own
  (`AuScParts::HullVolume`), done by whole rows of cubes at a time, and it is
  kept while nothing it depends on changes. How it works, and how OpenShores
  could take it over: the wiki page
  [The hull volume](https://github.com/crazykristi/openshores-designer/wiki/Hull-volume-calculation).
* **Painting no longer shapes the hull again.** A new colour, finish,
  texture, brush stroke or decal only paints the faces again. A livery cut or
  a change of which cell has which colour still shapes the hull, as the
  merging of flat areas follows the colour edges.
* **Placing a hull door** no longer counts the whole hull volume again.
* **A model of more than a million faces** goes to the grid at once, instead
  of spending minutes and gigabytes trying it as the hull first.

## New in 0.4.1

* **Interior styles** (#25): Alliance (pale grey-green, tall and practical),
  Imperial (glossy black floors, grey panels with light strips), Rebel (worn
  beige, deck plates), Federation (carpet, beige and blue-grey) and Expanse
  (gunmetal, worn deck plates). Each gives the rooms drawn walls, floors and
  ceilings, door pictures in its colours, and a colour for the ceiling
  lights. One style for the whole ship (Rooms page, "Textures (whole
  ship)"), and a room can have its own or none; a texture from the game's library picked for a
  surface comes first. Also `interiorStyle` in the plan tools.
* **Wayfinding signs** (#29): by every lift door, ladder and stair, a sign
  with the deck number and arrows along the shortest walk to the bridge,
  engineering, sick bay and the rest, including places on other decks
  ("BRIDGE D3"). Two-sided signs hang at hall junctions.
* **"You are here" deck plans** beside them, turned so the way the reader
  faces is up. Buildings get them too (FLOOR n, LOBBY, SHOPS, EXIT). The
  generator turns signs and deck plans on (`--no-signs` or the dialog tick
  to leave them out).
* **Ceiling lights**: round lamps or light strips on the room ceilings, with
  the game's own lights among them. One colour for the whole plan, or a
  colour of its own for any room (Rooms page). A strength setting (0.10 by
  default) and an option to start the rooms' own light dimmed. Build page,
  or `ceilingLights`, `lightColour`, `lightStrength` and `lightRoomsDim` in
  the plan tools.
* **Texture compression** (#26): each colour's own image and the plan's
  other images (door and console pictures, decals) can be stored as 256, 64
  or 16 colours, greyscale or two colours. The Paint page opens a
  side-by-side preview with zoom and the bytes counted against the size
  limit. The plan default "auto" switches to 256 colours near the limit.
  Also `shipgen texcompress` and the plan tools.
* **Bigger texture images**: a colour's own image can keep up to 2048 px a
  side (256 by default), chosen in the compression dialog.
* **Copy a deck's paint to other decks** (Paint page, and `copy_paint` in the
  plan tools): write the decks as `6-12` or `6-11, 14-21`. Everything but
  the base coat is painted on the same triangles of those decks; where they
  have no hull there, it is left out.
* **Fighter cockpits: closed or open, for a pilot of any height.** Under the
  ceiling window tool:
  * *Canopy inside*: *Closed cockpit* (the default) keeps the walls up to
    just under the pilot's eyes, with a ledge from them out to the hull and a
    bulkhead behind the seat. Hull in the way ahead becomes glass; *Open all
    round* is the canopy as it was, looking out through the craft, as with a
    VR helmet.
  * *Pilot's eye height*: above the seat, about 2.4 ft for a human. The walls
    and the build's word on the view ahead go by it, and the build says for
    which eye heights the pilot sees out ahead.
  * Ceiling windows that follow the hull over a fighter's cockpit are built
    as a canopy, about 5 ft on over the nose: their frame stood in the way
    ahead. Windows in the front wall under it are left out. Flat ceiling
    windows stay as drawn.

  In the plan: `"canopyInside": "closed"` or `"open"`, `"pilotEye"` in feet.
* **The 3D view can look as the game does, normal or experimental** (*View >
  3D view look*; **F7** switches between the two):
  * *Working view*: the see-through hull, as before.
  * *As the game, normal*: a solid hull in sunlight in space, with glow,
    self-lit colours, shine and paint mixed over the texture as the game
    mixes them.
  * *As the game, experimental*: the same with OpenShores' new
    "Experimental" graphics style: HDR light, automatic exposure, bloom and
    its softer colours.

  Both hide the back of every face, as the game does, so a face turned the
  wrong way shows as a hole.

  It is an approximation: one white sun, no star sky, shadows, lens flare or
  planet light, and the exposure adapts at once. The choice is remembered.
  `shipgen-gui --look working|normal|experimental` does the same for
  pictures.
* **The game's hull volume limit is told** (a ship's hull may hold at most
  104,040,000 m3, 255 x 255 x 1600; above it the game says "Hull too big"):
  the 3D model import dialog shows the hull volume at the chosen length (the
  game's own count on the model's silhouettes, counted in the background) as
  a share of the limit, amber from 85% and red above 100% with the longest
  length that fits and a button to set it. The Hull page and the volumes box
  show the shaped hull's share the same way, `build-plan` warns before the
  engine's own error, and `plan-from-model` and the plan tool's `import_model`
  put the same line in their notes. `shipgen model-hull-volume <model> --length
  <ft|m>` counts it from the command line.

* **A warning when the game's Preview can freeze**: on a very big ship the
  game counts the whole hull again on entering Preview, and after 30 seconds
  it drops you out of the designer. The Hull page, the volumes box, the model
  import dialog, `build-plan` and the import notes say so.
* **Openings with no door** (Rooms page, "Place openings"): an opening
  that is always there and that everyone walks through. Drag it along a
  whole wall to take the wall away between two rooms. In the hull, a wide
  one takes vehicles, as a bay door does.
* **Shields** ("Place shields"): an opening with a glowing, nearly clear
  field of light in it, as at a docking bay. People and vehicles pass
  through it. **Shield doors** ("Place shield doors") look the same but
  open and close as doors do. The colour and how solid they look are on
  the Hull page, under Shields. The game counts only real doors as hull
  doors, so a ship whose only way in is a shield gets its warning "No hull
  doors".
* **Screens**: a window style (Glass: "Screen") for a room deep inside the
  ship, such as an armoured bridge. Only the room's wall is cut; the hull
  stays whole, with a faint glowing pane facing into the room. The game
  draws the hull from outside only, so from inside the room looks out and
  from outside nothing shows. Whatever lies between the wall and the hull
  and is drawn from inside (another room's floor or ceiling, a part of odd
  shape) stands in the view; the designer says so when a screen is placed.
* **Signs with your own words** (plan `labels`, plan tool `add_label`): on
  the nearest free wall of a room, in the style of the direction signs.
  Test ships use them to point out what to try.
* **Signs outdoors**: a plan label (add_label) in a cell outside every room
  stands on a post of its own there, a hull part a little larger than a wall
  sign, looking the way `face` (S, E, N or W) says; it is read on the ground,
  on a roof or a walkway beside a building piece.
* **Building pieces** (#24; Rooms page, "Place building pieces"; plan
  `pieces`, plan tool `add_piece`): glass domes (full, half or saucer;
  solid, or with iron ribs), spires and crystal shards (translucent, softly
  lit, never flashing), columns, colonnades (a row or a ring), arches (one,
  or an arcade), pitched, hipped and mansard roofs, glass vaults with iron
  ribs, and strips of light. Click or drag to place; the structure takes a
  palette paint, the glass and crystal a tint. They are hull parts, so they
  stand outside the hull where the game refuses other parts, and they block.
  They count against the face budget: a third of it at most, the rest of
  the pieces' detail is thinned first, then the hull's. The build report
  has a line for them.
* **Arches snap to doors** (piece tool, "Snap arches to doors", on by
  default): clicking an arch by a door fits it to that doorway: the arch takes
  the door's width, its height and its place from the door, with its piers just
  outside the opening so that nobody is blocked (wide doors and rows of doors
  too). With the box off, or with no door near the click, the arch is dragged
  out from one end to the other as before. The plan tool add_piece takes
  `"door": 3` (a door's number) or `"door": "nearest"` (the door nearest x, y)
  for an arch, and the piece keeps its ends and height, so the plan builds the
  same afterwards.
* **Pieces in separate parts**: a piece can be built with each of its solids
  (the bands and piers of an arch, the ribs of a dome) in a hull part of its
  own (add_piece `"split": true`), to compare with the usual one part.
* **Models made for printing as the hull**: a model of many pieces pushed
  into each other (with holes, or faces turned the wrong way round) has
  each piece closed and all of them joined into one surface, so the hull
  keeps the model's own sharp faces instead of being rebuilt from small
  cubes. Pieces that cannot be closed are left out; the build report says
  how many.
* **Bands with no thickness are kept** (models made for printing, joined
  into one surface): a band of a single surface, which is no solid and which
  the join used to leave out (a destroyer model lost 520 of them), is now
  drawn as a plain part seen from both sides, like the flat sheets. It adds
  no hull volume; the build report counts the bands.

* **Volume grid fit**: the game counts hull volume on a whole-metre grid, so
  the ship is moved by up to half a metre fore and aft and up and down
  (never sideways) to where that count is highest. On in generated plans,
  a checkbox on the Build page for others.
* **Ship blueprints may be 120 MB**, as OpenShores 2.0.9 allows (14 MB
  compressed, as before).
* **A warning for stairs**: since OpenShores 2.0.9 the game's crew find
  stairs harder to walk. They usually make it, but not always, so a design
  with stairs gets a warning when it is built and saved. A ladder is surer
  where the crew must get through.
* **The engine is in line with the newest OpenShores source** (c6bf709,
  24 December 2026).
  * A building may be 60 MB, not 14 MB; a ship stays at 120 MB. The
    compressed size is judged as the game does it now.
  * Faces are counted packed, as the game counts them: the same blueprint
    takes about a fifth to a third less of the limit.
  * `.SoH` files are as before. The game's new blueprint format is for its
    server only.
  * **Pictures past 256 pixels**: the game up to 2.0.9.1 makes them 256 when
    it loads a design; the newest source takes 2048. The texture dialog and
    the build notes say so now (they said the game keeps them). 256 stays
    the default.
* **Hulls with windows set into them are lit from the right side.** On a ship
  whose windows follow the hull (most ships made from a 3D model), the
  hull's shading pointed inwards, so sunlight from above lit the underside
  and left the top dark. The shape was right all along. Build such a ship
  again to get it. `shipgen facing-check` now tells how many hull triangles
  are lit from the inside.

## Experimental in 0.4.1

* **Apply a style paints the design** (Paint page; plan tool `apply_style`
  with `paint` palette, all or unpainted): besides adding a style's palette,
  it can lay the paints on by reading the plan, so it works on hand drawn
  designs: windows on every deck with rooms, bands on a building's ground
  deck, setbacks and every few floors (a stripe round a ship), accent on a
  building's outside corners (a ship's bridge and pods), the roof on the
  tops, and thin neon along the roofline. You choose: repaint everything,
  paint only what still has the base coat (your own paint stays), or add only
  the palette. One undo takes it back, and the message says what went where.
  Generated buildings with a look are painted by the same rules.
* **Fill hollow models** (Hull page, under "Built from"; plan tool setting
  `modelFillHollow`): for models made for 3D printing that are hollow
  inside. Keeps only the outside skin and fills everything inside it solid,
  so the hull uses the model's own faces instead of the grid. Inner tubes,
  cavities and rooms inside the model are lost. Off by default: such models
  use the blockier grid hull. The build report says when it was used.
* **Models of more than a million faces are thinned as they are read**: a
  binary STL is snapped onto a grid of a sixteenth of a cell (grown until
  about a million faces are left) while it is read, so the faces are never
  all held. The Shadow Battlecrab (9.3 million faces) builds in 1.3 GB
  instead of 6.2 GB, with a hull volume 2% off the unthinned one. Models of
  up to a million faces are read as before; the build report says when a
  model was thinned.
* **Window methods explained** (Rooms page, "Place windows" and "Place
  ceiling windows"; Hull page, "Hull window glass"): under each Glass choice
  a small cross-section of wall, hull and glass and a short text say what
  the choice does to the hull and the room's wall, how it looks from inside
  and outside, and when to pick it. "As the ship" and "Follow the hull" show
  what they come to with the Hull page's settings. The tools for doors,
  windows between rooms, balconies, openings, shields and shield doors say
  in a line what they do. With the window tool, the plan outlines the wall
  edge under the mouse in the style it will have and says how long the
  window or the joined run is.
* **The hull volume as you draw** (Hull page, and System volumes on the
  Build page): the game's own count of the shaped hull, done again after
  each change, on the shaping thread, and with it the volume each FTL drive
  and weapon bay gets when left on auto, and how much of the hull the
  volumes set by hand take. It is the hull before the doors and windows are
  cut and the rooms put in, so the built blueprint's figure can differ a
  little (the Battlecrab: 3,043,952 m³ shaped, 3,099,129 m³ built; the
  Vorlon carriers: the same).
* **Room shapes for the interior styles** (Rooms page, "Room shapes of the
  style"; "Room shapes" for one room): the style's own shapes in
  the rooms, as parts of their own for the eye, so doors, windows, desks and
  walk paths stay as they were. Alliance: bevelled corners, a skirting and
  round view screens. Imperial: bevelled dark corners, a lit strip and wedge
  pilasters. Rebel: small bevels, a conduit, a ceiling duct and ribs.
  Federation: rounded corners and a lit cove under the ceiling. The Expanse:
  bevels, a heavy skirting with a yellow line, pipes, grab handles and
  stencilled marks. They cost faces, counted against the face budget in the
  build notes.
* **Consoles follow the interior style**: the Bridge style "Follow the
  interior style" (now the default) builds the consoles that go with the
  interior style (Alliance upright desks, Imperial angular, Rebel
  switch-panel, Federation curved, The Expanse slab consoles); any other
  choice stays as it was picked.
* **Holographic bridge displays** (#28): see-through, glowing planes high on
  the bridge walls over emitter bars, with a star chart, the ship's own
  outline, a sensor plot, system dials and telemetry. None, few or many.
* **Panel lines**: thin lines a shade darker than the hull, round it at every
  deck line, or also across it every 20 ft. They cost no image memory and
  add no volume.
* **Decals inside**: while placing a decal, a click on a wall, floor or
  ceiling inside the design (View > Fly through the 3D view) puts the decal
  there, projected flat onto that surface.
* **Hull windows as panes in a recess**: a pane window in a simple hull of
  few, big faces stands in a tunnel through the hull instead of pressing the
  hull onto the glass, which stretched the hull round every window into
  blades.
* **Models with holes or pieces that touch keep their own shape**: cracks are
  zipped, open ends (of tubes, modules) get lids, and pieces that touch along
  an edge become hull parts of their own, so the model's own faces become the
  hull. A model drawn as open panels round an empty middle still uses the
  grid.
* **Flat sheets of a model** (solar wings, radiators drawn with no
  thickness), which no hull can hold, become a plain part seen from both
  sides: shown, but adding no hull volume and no hull faces.
* **Hulls from models keep more of their shape**: such a plan has a budget of
  20,000 faces instead of 5,000, and faces that hardly shape the hull are
  taken away. A model whose own faces are more than twice the budget goes to
  the grid instead, if that gives fewer faces.
* **Very long ships** (1.6 km and more): a model, a blueprint or a
  generated ship too long for the grid (400 cells each way) now gets bigger
  cells by itself (in steps of 2.5 ft, up to 40 ft) so that the whole ship
  fits, and bigger decks when it would need more than 100. A note and the
  import dialog say what the sizes became; the Ship page can change them
  afterwards. A ship that fits keeps its cells and decks as they were.
* **Volumes for each weapon bay and FTL drive** (Build page, System
  volumes): one for all of them, and a row of its own for each fire control
  and engineer station placed by hand. Also `systemVolumes` and `volume` in
  `add_station` in the plan tools.
* **Updates keep the AppImage's name**: the new AppImage takes the place of
  the old one under the same name, and the old one is kept beside it as
  `<name>.<version>.bak` (the latest only). On Windows the folder is copied
  into `previous-version` before the new version is unpacked over it.
* **Preview builds in the updater**: *Help > Offer preview builds too*, and
  the same tick in the update dialog. Off in full releases.

## Changes in 0.4.1

* Long halls (a ring station's corridor, say) have their space split into
  pieces, so the game has fewer faces to test whenever someone moves.
* `shipgen facing-check` also reports signs, decals and other open meshes
  that the game would show from the back; `shipgen parts` shows the colour
  and range of lights.

## Bug fixes in 0.4.1

* Pictures of the 3D view (the Generate dialog's previews, `--screenshot`, the
  plan tools' pictures) came out brighter than the screen, with yellow and red
  specks where see-through parts overlap. They now match the screen.
* The designer crashed on very big hulls (a 220 by 220 cell plan with 96
  decks): the shaping grid is now coarser past a size, with a note.
* A saved plan left out the settings at their usual value, so it built
  differently when a later version changed a default: every setting is
  written now. Old plans read as before.
* A plan made from a model had walls a deck high standing out on sloping
  sides.
* Filling a model's holes (mesh tool, model import) left a small hole in
  every lid.
* Window cuts could reach past the window's own height and leave cracks.
* `shipgen audit` reported parts at the mouth of a window recess as sticking
  out of the hull.

## The generator, new in 0.4.0 (in active development)

* **File > Generate** (#11, #12), `shipgen generate-plan` and the plan tool
  `generate_plan`: a plan from a style, a purpose and a seed. Several seeds
  are tried, the best are built and checked, and the Generate dialog lets
  you choose between them, each shown from three sides.
* **Ship styles**: cruiser, wedge, freighter, saucer and engineering hull
  (Galaxy and Voyager proportions), rocket, Expanse-style tower (corvette,
  cruiser, battleship), carrier, Earth Alliance destroyer (with a gravity
  drum, or sleek with outrigger pods), land battleship on tracks, long-gun
  hull, twin hull, hauler, ring station, spaceplane and dropship.
* **Building styles**: modern towers, stepped tower, courtyard, flats,
  factory, and coal or gas, fission, fusion, wind, solar and hydro power
  plants.
* **Ships are mostly volume**: rooms only where the ship needs them
  (bridge, engine room, berths, sick bay, transporter room, weapon bay,
  galley, vehicle bays), the rest of the hull is volume for its systems.
  Straight halls, the ladders in a central shaft with the turbolift beside
  them, and roomy bridges against the bow with a wide view.
* **The ship has**: ticks in the Generate dialog for a transporter room,
  sick bay, weapon bay and shields. **Vehicle bays**: none, ground (with a
  ramp), fighters (a bay door out into space, or launchers with recovery
  runways) or both.
* **Looks** from the style guide paint and shape what is made: setbacks,
  terraces and what stands on the roofs of buildings (gothic flying
  buttresses and pinnacles, Victorian smokestacks and a clock tower, neon,
  gardens), the paint and the consoles of ships. New look: Martian navy
  (MCRN-inspired).
* **Keep the style's proportions**: each style has its own ideal length,
  width and decks. Change one in the Generate dialog and the others follow,
  and the style's parts grow with the size. Untick it to set them apart.
* Lengths in the designer's units (`--length 70m`).

## Also new in 0.4.0

* **Console styles** (#10): integrated desks in a style of their own:
  curved, angular, slab, upright, LCARS-inspired, Stargate-inspired, Star
  Wars-inspired and holographic, each with its own desk shape, colours and
  controls round the game's screen.
* **Status displays on the bridge** (#10): the game's alert, mission, world
  map and life support displays, framed on the bridge walls.
* **Remembered folders**, and **library folders** for plans and blueprints
  (File > Library folders).
* **Textured paint**: a repeat's own height, an offset, and once up a
  colour's faces (one neon line along the whole ship). New procedural
  texture: camouflage.
* **My default textures**: save the whole-ship wall, floor, ceiling and door
  textures as the defaults for new plans.
* **Decals and markings follow "Mirror port and starboard"**.
* **FTL drives**: the build and the Stats page say why a drive falls short of
  its warp factor.
* The AI build report gives the blueprint's triangle count beside its faces;
  vehicle spots are named in the notes.

## Experimental in 0.4.0

* **Holographic panels**: a tick on the Build page turns the desks of any
  console style into thin, see-through, glowing panels over an emitter pad,
  the game's screen floating in them.

## Bug fixes in 0.4.0

* A window lining could be added twice over the same faces, a duplicate part
  the game refused.

## Bug fixes in 0.3.9 (since 0.3.8)

* **Blueprints with the game's own vehicle spots could not be opened**: the
  reader ran out of memory on the game's Vehicle Spot and Item Spot parts.
  They are now read, kept as they are and written back on save; the notes
  say each spot's vehicle and turn.
* **Generic vehicle spots are made as the game's own tool makes them**
  (#21): the game's small square face, and the turn stored the game's way.
* **Floor and ceiling doors that did not fit gave no sign why** (#22, #23):
  on a plan with lift problems the lift report replaced the reason. The
  reason now stays while the mouse is over the spot.
* **The room picked could show or keep another room's settings**: picking a
  room now fills every field from that room, and a change writes only the
  field changed. The settings for doors and stairs placed from now on, which
  belong to no room, are in a box of their own.
* **Closed models were seen as open**: on a fine model, corners a hair apart
  were joined, which made it look open, so its hull fell back to the grid
  and came out crumpled.
* **Plans with more than 64 decks** (a tall model, or many added decks) open
  again.
* **Buildings: two posts on one spot**: in a small room, guard and citizen
  posts past the room's end were all put on its last spot, which the game
  refuses. They now go on in rows.
* **Model buildings lost hull drawn beside the model** where it had no room,
  such as a thin dome round a small core. It is now kept.
* **Big plans build in minutes**: a 160 by 160 cell, 47-deck building went
  from 2,805 s to 104 s.

## New in 0.3.9

* **Straight edges and slopes** (#8): a Hull page tool draws a line from one
  grid corner to another. On one deck the hull's side follows it as one flat
  face, a shallow diagonal instead of a staircase; to another deck the hull
  slopes along it, for a raked bow or a sloped deck. In every hull style;
  plan tool `add_line`.
* **Greedy meshing for the angular hull** (#14): flat roofs, floors and walls
  are merged into big faces. A 120 by 120 cell box of 10 decks: 1.1 million
  raw faces now 174,000, the build 62.6 s now 18.5 s, a third of the memory.
  The slow steps run on all processor cores.
* **Model hulls from the model's own faces** (#15): *Built from* on the Hull
  page. By default a sharp model hull is the model's own faces, simplified
  to the face budget, when the model is one closed surface; *Model's faces
  + extra parts* adds hull drawn beside the model and rooms poking out of it
  as hull parts of their own; *Grid of cubes* is the route as before.
* **Import a model fitted to the grid**: *Fitted to the grid* in the import
  dialog makes the model an ordinary drawn plan whose hull follows it with
  few faces and stays editable. Also `shipgen plan-from-model --grid-fit`.
* **Joined model hulls**: *Model's faces + extra, joined* builds the model
  and what stands out of it as one closed surface, with the Manifold
  library (not in the macOS download yet, which builds them as separate
  parts).
* **Doors in floors and ceilings out through the hull** (#22, #23): up onto
  the roof through a ceiling, or down to the ground through the bottom
  floor, over one cell or many. Each can have a ladder at one of 8 spots
  in the opening, or, out through the hull, a ramp meeting the deck at one
  of 4 sides. A *Floor/ceiling doors* row on the Rooms page; plan tool
  `add_hatch`.
* **Effect density** (#17): a colour with a surface effect has a density
  from 0 to 1, as the game's Effect Density. In the finish settings and the
  `set_paint` plan tool.
* **Procedural textures**: brick, concrete, stone, plaster, panels,
  corrugated, planks, tiles, windows, strip windows, neon strips and hazard
  stripes, made for the design from a few settings (three colours, wear, lit
  windows, a seed), on the Paint page. The *facade* wrap lays one repeat per
  deck, so storeys and windows line up. `shipgen proctex` writes one as an
  image.
* **Apply a style**: 15 styles, cozy neon, brutalist, art deco and more, each
  a palette of colours and textures to paint with.
* **Door pictures**: doors without a texture of their own now show a metal
  door of their kind: a light door with a window between rooms, a heavier
  riveted door with warning stripes through the hull, two-leaf doors when
  wider than a cell, iris and long hatches in floors and ceilings. *Plain*
  keeps the old tinted look.
* **Ship and captain names on the hull**, beside the empire flag and name,
  all placed as decals: *Add marking* in the Decals box, aimed with a click
  on the hull in the 3D view (#16).
* **Which way a parked vehicle faces**: every vehicle spot shows where the
  vehicle's front goes, and R turns a spot a quarter turn (Shift+R the other
  way), so it can face fore, port, aft or starboard.
* **Weapon emitters fire for a fire control station picked**: each fire
  control station gets a weapon bay number, shown on the plan. Placing a
  weapon emitter needs a station picked, one emitter per station; a right
  click moves an emitter to the station picked.
* **Show the deck below or above** see-through while drawing: switches under
  *Drawing* and in the View menu (Ctrl+Shift+B, Ctrl+Shift+A).
* **Paint the whole deck** with the colour picked: a button on the Paint
  page.
* **What is it** on the first page: a plan can be switched between a
  spaceship, a space station, a fighter and a building at any time.
* **Size limit warning**: a build at 90 % or more of the game's size limit
  says what takes the room.
* **Metric by default** unless the computer's locale measures in US units,
  and every length shown follows the switch.
* **AI assistants**: `import_model` starts a plan (or a building) from a 3D
  model, `style_guide` gives building shapes and styles, clearer tool
  descriptions for smaller models, and a ready set-up for OpenCode in
  `integrations/opencode`.

## Experimental in 0.3.9

* **Walkways outside** (#19): roofs people can get onto (through a hull
  door, a door out through a ceiling, outdoor stairs, or a walkway drawn
  there) are walkways, and walkways with or without railings can be drawn
  on any deck, a balcony in the air included. *Roofs are walkways* on the
  Hull page; plan tools `add_walkway` and `set_settings roofsWalkable`.
* **Outdoor stairs and ramps** (#18): a flight that starts outside climbs
  from the ground, a roof or a walkway to a roof or walkway a deck up, or to
  a room's hull door. Plan tool `add_outdoor_stairs`.
* **Space vehicle launchers**: a 12 by 17 m pad on a room's floor that
  launches a space vehicle the way it faces, through a door the game opens
  for the launch; the build warns when the room has no door that way.
* **Space vehicle recovery runways**: 20 m wide and 500 m long, the way it
  faces. Space fighters, transports and rockets asking to be recovered are
  brought aboard onto free space vehicle spots.

## Bug fixes in 0.3.8 (since 0.3.7)

* **Openings between rooms showed a wall from one side** (issues #3, #4 and
  #5). The engine's cut sometimes left a panel across the opening inside one
  of the rooms, and since rooms are drawn from inside only, it showed from
  one side and not the other. Rooms open to the deck below kept a floor and
  ceiling between the decks, windows between rooms showed a wall from one
  room, and open doors showed a wall behind them. Those panels are now taken
  away. Build older blueprints again to get the fix.
* **Tall hull doors**: from inside, the open door showed strips across it
  where the decks meet, and the closed door was only drawn on its lowest
  deck. The strips are cut away, and the closed door is drawn on every deck
  it reaches.
* **The sides of a hull doorway could be seen through**: between the room's
  wall and the hull's surface the doorway had no walls, and the hull is drawn
  from outside only. Each hull doorway is now lined out to the hull, like a
  window's shaft.

## New in 0.3.8

* **Slice-only 3D model import**: *New spaceship from a 3D model* has *Keep
  the model*. Untick it and the model is only sliced into decks and then let
  go: the plan is drawn triangles alone, its hull shaped from them with far
  fewer faces, and the plan no longer needs the model file. Also
  `shipgen plan-from-model --slices-only`.
* **What a design needs**: a guide to the rooms, stations, berths, ways in and
  round, hull volume and the game's limits for ships, stations, fighters and
  buildings, on the wiki page *Designing a valid blueprint*. AI assistants
  read the same text with the new `design_rules` tool.
* `shipgen tris <design.SoH> <part> [state]` lists every triangle of one part.
* **The README is short now**, about the designer; the rest of the
  documentation is on the wiki.

## Bug fixes in 0.3.7 (since rc4-hf1)

* **Crew could not walk between the pieces of a room.** A room drawn in
  separate pieces on one deck (cut in two by a ladder shaft, a lift or
  another room) had walk paths only in the piece holding its middle, so
  stairs, ladders and doors in the other pieces led nowhere. Each piece is
  now joined from its own middle. On a 21-deck land battleship this joined
  11 separate path networks into 2, and the crew routes that work went from
  235 to 704 of 812; the rest need a ladder the plan does not have, which
  the new warning below points out.
* **Walk paths no longer run through hull doors of rooms open to the deck
  below** (a vehicle bay's upper deck), where there is no floor to walk on.
* **Walk paths go straight across a room** instead of zigzagging from
  triangle to triangle, so a ship has a few hundred path parts instead of
  thousands.
* **Big ships went over the game's blueprint size limit** (28 MB). Rooms kept
  a corner at every cell along their floor and wall edges, so a long
  corridor had over 2,000 faces. Those corners are taken out where the edge
  runs straight; the rooms keep exactly their shape. A 600 m battleship went
  from 28.6 MB to under 8 MB.
* **The corner normals of the built parts pointed inwards.** The triangles
  themselves faced the right way (the game draws a triangle from the side
  its corners go round clockwise), but the normal kept at each corner was
  the opposite of the face's. Build blueprints again to get the fix.
* **Big angular hulls took very long to build** (one took over 12 minutes);
  the hull comes out the same, in a fraction of the time.
* **Turbo Lift was missing from the ship room types**; the room type list
  scrolls instead of reaching past the screen.
* **Effect faces got no effect texture coordinates**, so the game showed a
  single pixel of the effect picture.
* **The game's walking outlines of each part were saved from partway through
  the build**; they are now made at the very end, when every part is in
  place.

## New in 0.3.7

* **Expected stats** (Build page): the game's own design report for a chosen
  quality, and the raw materials the build uses up, as a guide; the game can
  change, so check the design in the game before building it. Ships can set
  system volumes by hand, and the structure makes up the difference. A
  yellow box on the Build and Crew pages warns when the berths may be short
  for the stations. Also `shipgen stats`.
* **A choice of maneuver drive** (Ship page): a Gravity Drive Module, which
  runs on power, or a Rocket Drive Module, which burns fuel and needs no
  power. Opening a blueprint keeps its drive.
* **A building's site**: an area kind for buildings, the building's plot on
  every deck. Generated parking goes inside it; anything drawn outside it is
  shown in red and stops the build.
* **New ships** ask for the cell size, length and beam in cells, with the
  real size shown as you type. *New from a 3D model* links the length and
  the number of cells both ways, and warns when a ship is too long for the
  grid (400 cells).
* **Room borders**: bold two-tone lines between rooms, and between rooms and
  the outside, so two rooms of one colour can be told apart.
* **A compass in the 3D view**: fore, aft, port, starboard and up, turning
  with the camera. The *New* menu names say spaceship and building plainly.
* **Rooms the crew cannot reach** are a warning in the build report. The
  game's crew walk and climb; they never ride a turbo lift, so every deck
  needs ladders or stairs to the rest of the ship as well. A stair whose
  walk path cannot be joined to its room is a warning too.
* New commands: `shipgen path-check` (the separate networks of walk paths in
  a blueprint, and the rooms in each), `shipgen facing-check` (which way the
  hull triangles face, by the game's rule), `shipgen probe` (what stops
  someone standing at a point), `shipgen effects`, `shipgen stats`, and
  `shipgen inspect` now shows how much of the game's size limit each kind
  of part uses.

## Experimental in 0.3.7

* **AI assistants in the designer (MCP).** `shipgen-designer --mcp` opens the
  designer as usual and is also an MCP server, so an AI app (Claude Desktop,
  Claude Code and others) can design in the open window while you watch. It
  has tools that work in cells and rooms by name: draw each deck's hull, add
  rooms, doors (also tall ones), windows, ladders and stairs, stations,
  berths, landing and vehicle spots and weapon emitters, paint the hull with
  colours, empire colours and the game's textures, check the plan, see a
  deck as a text map or a picture, build, expected stats, save and open.
  Every change is one undo step, and files stay in one folder
  (`--mcp-folder`). Redrawing the 3D view while drawing stays your choice.
  `shipgen plan-tool` runs the same tools on a plan file.
* **Tall doors**: a door into a room open to the deck below can reach up
  through the decks above, inside or in the hull, with one door the full
  height.
* **Walking room round the hull**: the game stops people at outlines of the
  hull that are bigger than its real shape, so they got stuck beside curved
  hulls, under wings and between engines. The build opens the ground up
  there (`build-plan --no-hull-clearance` leaves it out).
* **Surface effect previews**: the 3D view animates the game's surface
  effects, each only when the game would run it (shields up, weapons
  firing, FTL drives charged, ...), set under *View > Surface effects*.
  Effects that can never run on the design are tinted pink, with the reason.

## Hotfix 1 of rc4

* **The 3D view stayed empty with NVIDIA drivers on Windows**, with the
  message "The 3D view needs OpenGL 3.3" even though the driver gives 3.3 or
  newer. NVIDIA writes its OpenGL version with three numbers ("4.6.0
  NVIDIA ..."), which the check misread. Only the first two numbers are read
  now.

## New in rc4 (since rc3)

* **Updates from inside the designer**: *Help > Check for a new version...*
  shows the notes of a newer release and can download and install it (the
  AppImage is put next to the old one and started; on Windows the new zip is
  unpacked over the folder once the designer has closed; on macOS the disk
  image is downloaded and opened). The download is checked against the
  checksum GitHub gives. *Look for new versions at start* looks once a day
  and can be switched off in the Help menu. It works from this release on.
* **Drag and drop**: drop a plan (`.json`) or a blueprint (`.SoH`) on the
  window to open it, or an image on the Decals box to add it as a decal.
* **Open a blueprint as a plan**: *File > Open blueprint (.SoH)...* (and
  `shipgen plan-from-blueprint`) makes a plan from a blueprint, with its
  hull, rooms (also over several decks), doors, ladders and turbolifts.
* **Copy decks**: *Copy this deck...* stacks copies of a deck on top of it,
  with its rooms, doors, windows and the rest; *Copy the floor...* copies
  only the outline and paint. The Decks box is on the Hull page as well.
* **Fly through the 3D view** (*View*, F6): W A S D, Q and E, Shift for
  speed, drag to look round, Esc leaves.
* **Pictures of the game's textures** in the texture boxes, read from the
  game's own texture library when it is installed (*View > The game's
  texture pictures...*).
* **Turbolifts are checked while you draw**: a lift only works on one
  vertical shaft; the Rooms page marks shaft cells drawn wrong, and the build
  warns.
* **Which way a desk faces** shows on the Crew page (desk, screen edge, seat
  and an arrow), and in its tooltip.
* **Engineer stations placed by hand can run their own FTL drive.**
* **Window lining can be switched off** (Hull page).
* `shipgen window-check` counts where the sky shows through round windows;
  `shipgen decal` puts an image on any blueprint.
* **Building mode**: *File > New building...* (or from a 3D model) turns a
  drawn plan into a building blueprint with its site, industry and volumes,
  outdoor parking (also rocket and boat spots), ground areas (fields, lawns,
  paving, build zones) and trees, shrubs, lamps and posts.
* **Decals**: an image on the hull at a place you click in the 3D view, flat
  or wrapped round the hull, on one side or both, turned, mirrored, self-lit
  or see-through (at most 256 pixels). The Decals box is on the Build page.
* **Textured paint**: a colour on the Paint page can be one of the game's
  textures or an image of your own, wrapped per face, flat from above, the
  side or the front, round the length or round a ball, with the size of one
  repeat, a turn, and how much of the colour lies over it.
* **Doors in floors and ceilings**: two tools on the Rooms page; drag over
  cells for one door. A ladder can stand under it and is climbed while the
  door is open.
* **Doors that start open**: *Doors start* closed or open, per door row
  (right click). A door that starts open is a standard door, since an
  automatic one would close again.
* **Clearer hull windows**: windows that follow the hull now have a flat
  pane of glass the size of the window by default (upright or on the hull's
  slope), instead of the hull's own faces, which on a thinned model hull
  could be large shards reaching far past the window. *The hull's own faces*
  is still a choice, for the whole ship and per window.
* **Vehicle spots**: *Place vehicle spots* (Rooms page) puts in the game's
  vehicle spot for one vehicle (SUV, dirt bike, helicopter, space fighter,
  ...), drawn at the vehicle's size.
* **Space stations**: *Space station* on the first page; built in space,
  with no FTL drive.
* **Military weapons bases and shield bases**: two new building industries
  and templates. A weapons base gets a fire control station for every weapon
  bay (*Weapon bays* in the Building box, and one for each weapon emitter
  drawn on the Rooms page), with its bay volume, its weapon emitter on the
  hull and a battery for energy bays; what the bays are is the *Fire
  control* choice. A shield base gets its shields and a shield station.
  Sensor, shield, fire control, medic and transporter stations placed by
  hand on the Crew page are used in buildings as well.

## Experimental in rc4

* **A paint brush in the 3D view** (Paint page): paint straight on the hull
  with the colour or texture picked, a round or square brush of a size in
  feet. Only the first face in view under the brush is painted. The strokes
  are kept in the plan and stay where they were brushed when the hull is
  shaped again; *Rub out* goes back to the drawn paint.
* **Stairs and ramps in several versions** (Rooms page, the Stairs tool):
  stairs or a ramp, 1, 2 or 3 cells wide, steep, normal or gentle; the
  length and angle show under the choice, and a right click on a flight
  gives it the choice picked. A ramp is a smooth slope instead of steps.

## Changes and fixes in rc4

* **Maintenance consoles** no longer stand in doorways or stick out of the
  hull: they go only into an engine room, on a stretch of its own wall with
  no door or window, clear of ladders, stairs and furniture. A ship without
  an engine room gets none.
* **Zero-G shafts**: a ladder placed in a shaft is the crew's way up, its
  opening has no gravity any more, and a shaft without a ladder is a warning
  in the build report.
* **Holes round windows**: the game does not draw the hull from inside, so
  the sky showed through beside the glass. The hull seen from inside through
  a window is now covered (a *Window Lining* part).
* **Weapon bays chosen by hand** at a fire control station were overwritten
  by the weapon emitter's choice; the station's choice now wins.
* **Door buttons of long door rows**: buttons are found along the whole row,
  and outside buttons of hull doors are no longer left out where the wall
  lies on the hull.
* **Decals on buildings** reach the blueprint.
* **Generated parking no longer overlaps** the building, its berths or spots
  drawn by hand.
* **Building rules**: parks are ground only, platforms have no rooms and get
  a build zone, street lights a dimmed lamp; the build warns about known
  traps. New templates: power plant, farm, park, street light and three
  platforms.
* **Very big models** (over a thousand feet) no longer run out of memory when
  the hull is shaped.
* **The 3D view** shows images the right way up, and the hull no longer turns
  see-through after text or the brush outline is drawn over it.

## New in rc2 and rc3 (since rc1)

* **Door buttons go where you click** along the wall, no longer only at the
  middle of a cell edge.
* **`shipgen view-check`**: what the helm and the captain see from their
  seats (ahead, to the sides, up, down ahead): glass, hull, open sky, or what
  is in the way. A fighter's build report says how much of the view ahead the
  pilot has.
* `shipgen audit` lists parts that reach out of the hull.

## Experimental in rc2 and rc3

* **A finish for each colour** (Paint step): transparency, self-lit,
  shininess, reflectivity, glow and the game's animated surface effects, with
  ready finishes (matte, satin metal, polished metal, tinted glass, light,
  energy field).
* **Canopy**: a ceiling window shape for a cockpit under a bubble of glass.
  The hull's own faces over the cockpit become its glass, so the canopy ends
  where the model's does; it may reach over the hull ahead of the cockpit.
* **A button outside a hull door**: click beyond the door's wall, beside the
  door, for a button on the hull that opens it from outside.

## Changes and fixes in rc2 and rc3

* **Less sticks out of the hull**: room corners, frames and door linings are
  moved back inside where the hull curves in over them, and service panels
  sit side by side on one wall (in a fighter they were stacked and stuck out).
* **A large hull door could hang the build** and the designer with it (a 79 ft
  bay door on a curved hull); it builds in seconds now.

## New in rc1

* **A Crew step (tab 4)** for placing stations, berths, transporter pads and
  walk paths by hand. It is optional: anything you do not place is still put
  in automatically, and you can switch the automatic part off per kind. A
  station can have a swivel chair or an integrated desk; an outline shows
  green where it fits in one room, R turns it, and the mirror places the
  other side too.
* **Choose what gets built.** The Build step lists every kind of thing in
  the plan (doors, door buttons, windows, ladders, ramps, parking, emitters,
  stations, berths, pads, systems, walk paths, ...). Untick a kind, or single
  items in it, to leave them out of the blueprint without deleting them. It
  is saved with the plan.
* **Turbolifts** for people and vehicles (a room of type *Turbo Lift*).
* **Landing spots for spacecraft**, on a deck or on top of the hull.
* **The owner's empire flag and name** painted on the hull.
* **Door buttons**: after placing a door, click the walls beside it.
* **Windows between rooms and balconies**, each its own tool.
* **Windows that follow the hull**: the hull's own triangles become the
  glass, for model hulls. Now chosen per window (*Window frame* or *Follow
  the hull*) as well as for the whole ship.
* **Dragged window rows** that build as one window, and **ceiling windows**
  per triangle, following the hull or flat; they follow the brush size.
* **Liveries**: mark a colour to keep its edges sharp on a model or angular
  hull (stripes, insignia, pixel art).
* **Who may enter a room** (officers, crew, passengers, troops).
* **Several weapon bays**, each of its own type, and **ship-wide textures**
  for walls, floors, ceilings and doors.
* **Each hull door or row has its own way down** (ramp, ladder or none) and
  ramp length.
* **Quarter turns**: turn the whole ship or one deck 90° either way.
* **FBX, glTF, Collada, PLY, Blender and more** 3D models can be read (on
  Linux and macOS; the Windows build still reads STL, OBJ and 3DS).
* **A check on start**: when libraries the 3D view needs are missing, a clear
  warning with the issue tracker's address, and you may go on at your own
  risk.
* **Help > About** shows the version, author and build time.
* New commands: `shipgen walk`, `shipgen faces --where`, `plan-flip
  --clockwise/--anticlockwise`, `plan-from-model --fighter`.

## Experimental in rc1

Marked as experimental in the program as well; please try them in the game
before relying on them, and tell us how they behave.

* **Fighter mode.** *File > New fighter* or *New fighter from a 3D model*
  (or *Fighter mode* on the Ship page): small cells (2.5 ft) and low decks
  (4.5 ft), the model itself as the hull, one pilot at the helm, no FTL drive,
  windows that follow the hull for the canopy. Draw the cockpit, a hull door
  on its side and the canopy, and place the seat in the Crew step. Not there
  yet: a hatch in the belly, an opening canopy.
* **Turbolifts**, **landing spots**, **liveries**, **ceiling windows** and
  **windows that follow the hull** have not all been tried in every
  combination in the game yet.
* **Integrated desks** (from 0.3.6-alpha) and the **Windows** and **macOS**
  downloads (built and tested automatically, little tried on real machines).

## Changes in rc1

* The steps are now 1 Ship, 2 Hull, 3 Rooms, **4 Crew**, 5 Paint, 6 Build
  (`--step` counts that way).
* Room types now matter in the game: sick bays get the medic station,
  transporter rooms their transporter, and so on.
* Every ship has a cargo hold of at least 2% of its hull; up to 12
  transporter pads per room.
* The AppImage uses the system's own Wayland libraries, and asks for OpenGL
  3.3 where a driver only gives it on request.
* Small craft get a capacitor big enough for their idle power, and without an
  engineer station their power plant and drive stay under 100 m³, so the
  engine's two power warnings are gone.

## Bug fixes in rc1

* **The 3D view stayed empty in the AppImage on some PCs** (KDE Plasma on
  Wayland: "EGL not available").
* **Hull doors above the ground could not be reached from outside**, and
  ladders at hull doors could not be taken hold of from the ground.
* **Inside ladders threw you off at the top**; **a ledge and an invisible
  strip at the foot of ramps** are gone.
* **A door could not be taken away right after placing its first button.**
* **Swivel chairs could stick out of small rooms.**
* **Liveries and pixel art on rising roofs came out in pieces** (the MCRN
  logo).
* **Window frames ran through doorways**; windows on stepped walls blocked
  each other; the shaft of a hull-following ceiling window had no walls; door
  buttons showed through the wall.
* **Binary STL files with colours** could not be read.
* "Only while the door is open" ramps did not work in the game and are
  retired (old plans keep loading).

## Running it

**Linux:**

```
chmod +x shipgen-designer-0.4.1-x86_64.AppImage
./shipgen-designer-0.4.1-x86_64.AppImage                 # the designer
./shipgen-designer-0.4.1-x86_64.AppImage gui             # shipgen-gui
./shipgen-designer-0.4.1-x86_64.AppImage shipgen --help  # the command line
```

Needs: 64-bit Linux from about 2022 on (built on Ubuntu 22.04: glibc 2.35
or newer, so Ubuntu 22.04, Debian 12, Fedora 36 and later), and OpenGL 3.3
for the 3D view. Blueprints go in the game's design folder like any other.

**Windows (experimental):** unpack
`shipgen-designer-0.4.1-windows-x86_64.zip` and start
`shipgen-designer.exe` in the folder (`shipgen-gui.exe`, `shipgen-mesh.exe`
and `shipgen.exe` are beside it). 64-bit Windows 10 or 11. It is built on
Linux and tried under Wine, so please report what goes wrong on Windows
itself. Windows may warn about an unknown publisher (the programs are not
signed): *More info*, then *Run anyway*.

**macOS (experimental):** use `shipgen-designer-0.4.1-macos-arm64.dmg`
for Apple processors or `...-macos-x86_64.dmg` for Intel. The app is not signed
with an Apple Developer account, so macOS blocks it the first time: try to open
it, then choose *Open Anyway* under *System Settings > Privacy & Security*. The
dmg holds a note with the details. The dmgs are added a little after the other
downloads, once GitHub has built them.

## What the designer does

* **Hull:** triangles on a grid of cells, deck by deck, shaped into a
  closed hull within a face budget: smooth, angular or classic. *Slope the
  hull between decks* lets a smooth hull rise from a wider deck instead of
  stepping in (the drawn triangles are always the least the hull may be),
  and drawn **straight edges and slopes** make long flat faces.
* **Rooms** of the engine's own types, **doors** (neighbouring door edges
  make one wide bay door, as tall as the room), **hull doors** with a
  ramp down to the ground (or a ladder, for doors over 15 ft up, or none),
  **ladders** and **stairs** between decks, **zero-G shafts**, **windows** on cell edges and
  diagonals (adjustable height, optionally joined into long windows),
  **doors in floors and ceilings**, **walkways** and **outdoor stairs**,
  **vehicle parking spots** facing the way you pick, space vehicle
  **launchers** and **recovery runways**.
* **Inside:** walk paths for the crew, floors, walls and ceilings told
  apart (walls tinted by the room's colour), doors painted to stand out,
  swivel chairs facing the front, at the bridge's front windows.
* **Furnishing** from a ship template (stations, berths, systems sized to
  the hull, 3.5 times the maneuver drive), with shields, weapon bay and
  transporter optional.
* **Paint** in plain or empire colours, with a finish, a surface effect, a
  texture of the game's, your own or one made for the design, styles to
  start from, or a brush in the 3D view; **decals** and the owner's
  **markings** on the hull.
* **Buildings** as well as ships, space stations and fighters.
* **From a 3D model:** *File > New plan from a 3D model* slices an STL,
  3DS or OBJ file into decks and makes the model itself the hull, sharp or
  smooth, simplified to the face budget, with its progress shown at the
  bottom of the window.
* **Turn and flip** the ship or one deck; **contrail and weapon
  emitters**.
* Feet or meters (*View > Metric units*).

## Known limits

* Window lining can reach a few feet out of the hull on a narrow upper deck
  with windows.

* The paint brush paints whole faces: the hull's own faces set how fine it
  can paint. The game up to 2.0.9.1 shrinks pictures to 256 pixels a side.

* Fighter mode: no belly hatch yet; wings and other thin parts stay on the
  hull but get no cells, so a side door over a wing gets a ladder that runs
  into it (a low door gets a ramp instead).

* Rooms are one deck high; doors are one deck high except tall doors into
  rooms open to the deck below.
* Coming down a ladder from the top, crew may lie level for a moment.
* Desks do not block walking, and at unusual heights a seated or standing
  character's hands may not meet the desk. A bridge over several decks is not
  staggered yet.
* On big round hulls, rooms far from the skin get no windows.
* A very detailed model loses fine detail at the usual 20,000 faces; a higher
  face budget keeps more. A model that cannot be closed into one hull is
  built from cubes a quarter of a cell across, so details smaller than that
  (about 1.25 ft) go; the notes say why.
* The angular style follows the drawing exactly: an outline drawn as a
  staircase comes out as vertical fluting. Draw a straight edge over it, use
  the diagonals, or the model as the hull.
* The game's blueprints are limited in size (120 MB for ships, 60 MB
  for buildings, uncompressed); the build warns from 90 %.
* Big models take a while: the Truman carrier (4 million faces) takes about
  two minutes and 2.5 GB of memory. A big model used as the hull also
  takes a while to shape (a 400 ft ship from a 95,000-face model: about
  three minutes, mostly tidying up the surface); the bar at the bottom
  shows where it is.

## Licence

Includes source from Shores of Hazeron, copyright Hazeron Freehold LLC,
under the Shores of Hazeron licence (`third_party/soh/LICENSE`).

The Linux and Windows downloads include the Manifold library (Apache License 2.0) and
Clipper2 (Boost Software License 1.0), used to join model hulls.
