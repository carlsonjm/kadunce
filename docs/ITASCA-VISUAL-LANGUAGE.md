# Visual language

The visual grammar Kadunce shares with Tettegouche, Temperance, Gooseberry and
the Shuffle Keyboard, and Kadunce's own geometry. How each component behaves is
set by its own interaction documents. The file keeps an earlier name, Itasca,
because code comments cite it.

## Intent

These components should feel quiet, spatial, and touch-native. Shape, spacing,
and contrast should explain what an object does before copy has to explain it.
Preserve the character already visible in Tettegouche's launcher, Temperance's
rail and popups, and Kadunce's cards rather than adopting a generic desktop
theme wholesale.

## Shape means function

### Pills are controls

A pill means the user can act, choose, switch, filter, or change state.

- Radius equals half the control height.
- Related controls stay adjacent. A media transport is one compact cluster.
- Icon-only controls may be circular when their hit area is square.
- Selected controls may use a quiet fill. Hover may add a lighter fill. Focus may
  add an outline.
- Don't make a passive label a pill just because it is short.

Examples: search, Do Not Disturb, power actions, sort choices, file actions,
previous/play/next, Cancel, and popup action buttons.

### Rounded boxes are information

A rounded rectangle means content, context, or a bounded region of information.

- Corners come in three tiers. Paper takes 10 px: windows and cards, the sheets
  that take a card's place, and everything laid in any surface, such as rows,
  tiles, highlights and cards in a list. Notes that float above everything and
  close take 12 px: pop-ups, menus, alerts and the dock sheet. Anything whose
  job is to be pressed is a pill.
- Nothing but a pill is rounder than the surface that holds it.
- Keyboard keys are paper, since round keys read as dots; Table's cards keep
  their own corners.
- Information boxes may contain pills. The outer box stays distinct from the
  controls inside it.
- Do not make informational status button-shaped unless the whole object acts.

Examples: notification cards, alert cards, file tiles, menus, transfer details,
and expanded system surfaces.

### Rounded continuity

- Align the centerlines of adjacent controls.
- Use one radius treatment for all members of a control family.
- Keep a minimum 4 px visual gap between separate pills; use 6–8 px when controls
  are not one tight transport cluster.
- A highlight follows the object's silhouette instead of introducing another
  unrelated corner radius.
- Put surplus width after a complete activity or group, not between its children.

## Spacing hierarchy

Use a 4 px base rhythm. These are semantic roles, not a list of values to change
right away.

| Role | Value | Use |
|---|---:|---|
| Hairline | 2 px | Baseline correction, stacked-label gap, optical offset |
| Tight | 4 px | One control cluster, icon/badge relationship |
| Compact | 8 px | Icon-to-label, compact internal grouping |
| Standard | 12 px | Card padding, ordinary row grouping |
| Comfortable | 16 px | Larger control inset, related content groups |
| Section | 20 px | Pane columns and major local groups |
| Surface | 24 px | Popup breathing room and section separation |

- Keep spacing within a group smaller than spacing between groups.
- Preserve touch targets when glyphs are compact. Panel icon hit areas should
  normally stay at least 40–44 px. Icons set closer so they read as one group,
  as Temperance's status icons are 34 px apart, answer the panel's full height
  instead. Test a control by pointer as well as by touch.
- Responsive layouts remove optional information before crushing useful spacing.
- If content fits naturally, show it. Do not leave usable space empty while
  eliding or hiding information.

## Color roles

These values apply to everything these components draw themselves.

| Role | Current baseline | Purpose |
|---|---|---|
| Surface | `#141414` | Primary dark popup/card surface |
| App chrome | `#1C1C1C` | Applications' title bars, toolbars and sidebars, one step above content |
| Raised control | `#242424` | Resting filled control |
| Divider / quiet border | `#333333` | Low-emphasis separation |
| Strong border | `#5A5A5A` | Focusable edge or control outline |
| Primary text/glyph — Ghost White | `#F8F8FF` | Main labels and icons |
| Soft primary | `#F2FFFFFF` | Large content surfaces where primary is too bright |
| Secondary text | `#A8FFFFFF` | Supporting labels and metadata |
| Edge hint | `#88FFFFFF` | Spatial invitations and quiet edge affordances |
| Subtle fill | `7–8% white` | Resting information-card separation |
| Hover fill | `12–13% white` | Pointer hover and light emphasis |
| Selected fill | `24% white` | Current result, row, or local option |
| Accent | Ghost White, or your Plasma accent | Active state, progress, high-value signal |
| Dark accent foreground | `#102729` | Content on a bright accent fill |
| Error | `#FFB5A8` | Actionable failure copy |

- Accent signals state. Don't use it as decoration or as the default hover.
- Prefer opacity steps of soft white over unrelated grays on translucent surfaces.
- Keep primary text and glyphs near-white; use opacity for supporting context.
- Application artwork and source icons keep their own color. Suite chrome stays
  monochrome unless state requires accent or error color.
- These are the dark values. Kadunce's own surfaces follow the color scheme:
  these exactly on a dark scheme, and on a light one its text laid over its
  ground in the same steps.

### Terminal palette

For a terminal that wants the same look; neither Kadunce nor Shuffle changes
your terminal's colors. Each color comes from a role above.

| Slot | Normal | Bright | Role |
|---|---|---|---|
| Black | `#141414` | `#5A5A5A` | Surface; strong border |
| Red | `#FF8A7A` | `#FFB5A8` | Warm red; error |
| Green | `#00D3B8` | `#5CEBD4` | The suite's teal, success |
| Yellow | `#F2A65A` | `#FFC078` | Amber, warning |
| Blue | `#7AA7FF` | `#A5C3FF` | A soft blue that reads on black |
| Magenta | `#C49BFF` | `#DCC2FF` | Lavender |
| Cyan | `#5ED8F0` | `#9BE8F7` | Cyan |
| White | `#AFAFAF` | `#F8F8FF` | Secondary text; Ghost White |

The background is `#141414` and solid; text and cursor are Ghost White, with
`#141414` under the cursor; a selection is 24% white, `#4C4C4C`, under Ghost
White. Programs print through these slots, not fixed colors, so they follow the
terminal's palette.

## Highlights and state

| State | Treatment |
|---|---|
| Resting control | Transparent or `#242424`, based on whether its boundary must be visible |
| Hover | 12–13% white fill, 100–150 ms ease-out |
| Pressed | Slightly stronger fill; no dramatic scale change |
| Selected/current | 24% white fill, or accent for durable active state |
| Keyboard focus | Near-white/strong-border outline following the same silhouette |
| Disabled | Reduced contrast without implying selection |
| Attention | Small accent, badge, or purposeful motion |
| Success | Brief check only when completion is authoritative |
| Error | Warm error copy/icon and direct recovery action when available |

Hover scale may reach roughly 1.06 for isolated panel icons. Do not combine scale,
strong fill, outline, and color change for one ordinary hover.

## Motion and animation

Motion explains state, causality, spatial continuity, or completion. It should not
decorate an idle interface or delay an action the system already understands.

### Timing tiers

| Tier | Duration | Use |
|---|---:|---|
| Immediate feedback | 80–120 ms | Press response, tiny color/opacity acknowledgement |
| Micro transition | 120–160 ms | Hover, focus, toggle fill, icon state change |
| State transition | 160–200 ms | Reveal/hide, popup opacity, compact content replacement |
| Spatial transition | 220–280 ms | Drawer, card, sheet, responsive geometry, mode continuity |
| Confirmation hold | 700–900 ms | Brief authoritative success/check state before removal |

Durations describe perceived motion. Use platform-scaled/Kirigami durations where
they preserve these relationships and respect the user's animation settings.

### Easing

- Use ease-out cubic for entrances and direct manipulation settling.
- Use ease-in-out cubic for reversible geometry or state morphs.
- Exits may be slightly faster than entrances, but should not feel abrupt.
- Use linear motion only for continuous progress or a constant-rate indicator.
- Use springs only for physical or spatial continuity, such as an arriving
  floating surface. Don't spring routine hover, text, or status changes.

### Choreography

- Animate the container or relationship before individually animating its details.
- Keep related controls together during motion; never scatter a cluster to fill
  changing width.
- The Active card turns along the row as one strip: the leaving and arriving
  cards at full size, 10 px apart. Under the finger it follows 1:1 and settles
  with ease-out cubic; a tap, the wheel or a key plays the turn over 260 ms with
  ease-in-out cubic. At a row end the card gives about 6% of its width and
  settles back. Bento, other displays and Table keep their own motion.
- Responsive disclosure should fade/settle optional information without moving the
  stable actionable core unnecessarily.
- Small sequencing delays may clarify order, but repeated stagger should stay
  subtle and normally below 60 ms.
- A source-authoritative completed activity may become a check for 700–900 ms,
  then leave. Filesystem quiet time alone cannot claim success.
- Progress changes should stay legible and stable; don't bounce or overshoot a
  factual value.

### Interruption and ownership

- Every transition must be safe to interrupt, reverse, or retarget from its current
  visible state.
- User input wins immediately over decorative or settling animation.
- Whatever owns the state decides when it is complete. Presentation may
  interpolate known state but never invents progress, success, or failure.
- Source loss removes stale activity without playing a false success animation.
- Repeated events update an existing surface when identity is stable instead of
  replaying the full entrance.

### Reduced motion

- Follow the platform animation scale and accessibility preference where exposed.
- Motion that carries on from the hand (a flicked row, a row parting under a
  carried card, a card springing back or thrown away) keeps the hand's pace at
  every speed, and at instant lands where it was going on the next frame.
- Under reduced motion, preserve state communication with short opacity/color
  changes and final geometry; remove travel, overshoot, and stagger.
- Never make animation the only indication of state.

## Kadunce geometry

- Kadunce cuts every application window and dialog to the paper tier, 10 px
  unless set, with no outline, whether it is a card, a pane or loose on the desktop, and
  whether it has a title bar or draws its own. A window that casts its own
  shadow, or is maximized or full screen, keeps its corners, and Kadunce trims
  nothing while the separately installed Rounded Corners effect runs.
- The Active card's gutter is output-relative, 10 px by default and bounded to
  0–48 px, the same on every edge. Bento's panes stand that far apart and that
  far in from the screen's edges too, on every display, so they stand 10 px
  apart by default. At 0 the card and the panes meet the
  screen's edges: nothing is kept for the tap or swipe beside it, or for a
  hidden panel's strip, which then lies over the card's edge.
- kwinrc `[Effect-kadunce]` tunes the cards, each key read as it changes and
  listed in the installed `kadunce/settings-keys`: `ActiveCardGutter`;
  `CardCornerRadius`, the paper tier at 0–30 px; `SleepingDimmed`, true to
  dim every sleeping card in Spread and false to draw each at full strength;
  `StackPauseMs`, 100–2000 ms (450 unset), how long a carried pane rests on
  another before they stack;
  `StackBehind`, `hairline` or `none`, whether Spread shows the cards behind a
  Stack's front; `SpreadPeek`, 0–1 (0.5 unset), how far Spread's neighbours
  show, narrowing the space between its cards from 12% of the work area to 2%; `CardShadow`, 0–1 (0, none, unset), how
  deep a soft shadow every window Kadunce trims casts below itself, outside
  Spread and Table; and `PulledOutTab`, `pane` (unset), `stack` or `none`:
  a pulled-out tab pairs with its window, stacks on it, or opens plainly.
- Spread with two entries draws its centre card at 64% of the work area and the
  shoulders at 54%; with three or more, every card is 54%.
- The chosen card in Spread wears a ring on its edge: 2 px of the line ink at
  55%, meeting the window as it is drawn with no seam between them, a Stack's
  front turned with it, so it shows on a light window and a dark one alike.
  Search hosted in the row wears none.
- Opening Spread from the Active card or a Bento layout shrinks it from the
  screen it filled into its place in the row, a layout's panes as their own
  cards side by side, while the cards beside it slide in.
- Where a carried window or a placed application would land shows as a
  box of frosted glass with the paper corner and no ring: what lies under it
  blurred about as far as 24 px, under a mid grey veil at 24%, so it reads by
  texture on a light wallpaper and a dark one alike. It lies under the window
  in hand. Without the blur it is a filled box at the hover fill.
- While Shuffle Settings stands over the work on a display, everything under
  that display's panels is frosted with the same glass, so it has no edge of
  its own: the panels and their fades stand over it as they are, a fade
  that lies under the windows, as the Context Panel's tail does, included. It fades in
  over 140 ms, and dissolves over 300 ms once Settings has gone. The
  question before a restart, shut down or sign out is frosted behind alike,
  and KDE's own blur across its whole display is held off so the panels and
  the glass show as they do behind Settings. Settings asks for it with `frostBehind` on Kadunce's bus
  object, and any layer surface of the asking program frosts while it shows,
  until the program asks no more or leaves the bus. The keyboard sheet does
  not ask, and frosts nothing. Table frosts its display alike while it is
  open, whichever workspace it shows, except over Spread, and clears while it
  previews a card; a finger pulling it down frosts as far as it has come.
- Session end: once that question is answered, the glass stays over every
  display, panels included, while the cards are given back and the
  windows close. A window that opens then, such as one asking whether to
  save, or KDE's word that something did not close, clears the glass until
  it goes. Meanwhile the glass darkens to black over a second (instant
  motion: 150 ms), so power-off is never seen.
  If the session goes on instead, the glass dissolves and the windows go
  back into cards: the sign-out is cancelled, a window's question is left
  standing, or four seconds pass with nothing closing. Plasma stopping the
  session is never read as going on (`SessionEndHold.h`).
- While another window shows beside it on its display, the window the
  keyboard types into is outlined just inside its edge, following the corner
  it has, the paper corner or the application's own, and fading in over
  140 ms. The outline is a soft neutral rim, 1.5 px of the scheme's text at
  26%, a little brighter than a window's edge in Dark and a little darker in
  Light. Settings can make it 2 px of the accent instead, where the scheme's
  text stands in for an accent too close to its ground, or switch it off. A
  lone window, Spread and a window in hand show none.
- A wheel turned while a window is held on a monitor changes
  that box's width notch by notch, with no motion of its own, so the
  box always shows exactly where the window will land.
- Room a side snap leaves open has no box behind it; once the snapped card
  stands in its place, across the gutter, the room offers the display's other
  cards as pictures 240 px wide, at most 150 px tall, 24 px apart, each named
  beneath as in Spread, in Spread's order; the one under the pointer takes a
  24% ring. A line under them says how to choose and how not to.
- A Stack a carried window would join shows no box: rested there, the window
  shrinks to 80% about the pointer and tilts 1.5 degrees over 150 ms, as a
  card joining a deck, and straightens off it. A card held in its own Stack in
  Spread marks its place with the filled box.
- A carried window never jumps. Cancelled, refused or interrupted, it glides
  home from where it was under the hand; let go at the top edge it glides into
  the Active card's place, and at a side it grows into its pane from where it
  was let go. A pane leaving its layout or arriving in one glides there, the
  last pane of a layout grows into the Active card's place from where it stood,
  and a pane that gives way to an arrival fades where it stood.
- A search launcher hosted in Spread arrives over a 220 ms settle that changes
  no final geometry. Dragging previews only the first 18% of its travel: the
  shoulder lifts 16 px and leans by less than a degree, then falls flat into the
  centre while the opposite neighbour stays still.
- A stuck note placed on its window stands on the card in the same place, as
  big as there, both scaled with the card and never smaller than 64 by 44 px;
  one never resized starts 30% of the window wide, from 140 to 220 px, and
  88 px tall. Its corners, margin and words shrink with it to 6 px, 5 px and
  9 px. While the notes are put away it shows at 60%. It is drawn on the
  window's picture as the card draws it each frame, so it moves with the card.
- A card's stuck notes never placed show as one 64 by 44 px mini note, 12 px
  inside the card's bottom-right corner: the top note in its colour with a 6 px
  corner, a soft shadow and its first words in two lines of 9 px demibold. When
  there are several, the next note's edge peeks 4 px above it a shade deeper,
  and the count sits in 8 px at 65% in the mini note's bottom-right corner.
  It keeps its size on every card, and a note carried is 136 by 88 px.
- Notes folded on their window show as Gooseberry's dot there: an 18 px disc
  in the top note's colour with a 1 px soft edge and the notes' shadow, the
  count in 11 px demibold, "9+" past nine, in a 44 px target hung from the top
  note's top-right corner. On a card it stands in the same place, scaled with
  the card, but keeps its size on every card.

## Type hierarchy and casing

Use the system UI family. Create hierarchy with size, weight, opacity, and spacing.

| Role | Treatment |
|---|---|
| Primary content | 15–16 px, regular/medium, primary color |
| Section/card title | 15–16 px, demi-bold only when needed |
| Supporting metadata | 11–13 px, regular/medium, secondary color |
| Compact panel content | Established panel size; restrained weight |
| Large transition label | 20–24 px, demi-bold, short text only |
| Tiny state tag | 10–11 px, bold, lightly tracked; rare |

### Casing

- Use **sentence case** for headings, menus, buttons, settings, and descriptive
  labels: `Open system settings`, `Keep for review`, `New folder`.
- Use **lowercase** for the time's day period: `9:41 a.m.`.
- Use **ALL CAPS** only for a tiny established state tag such as `OPEN`; never for
  headings or ordinary actions.
- Preserve casing from people, applications, files, songs, artists, and sources.
- Use title case only for proper names. Existing Title Case controls can migrate
  to sentence case when their surface is next touched.

## Icons

### The Shuffle window set

Window and card actions use the **Shuffle window set**: marks and
meanings in Shuffle's `appearance/window-set/`, copied under the same
`shuffle-*` names. Directions are single chevrons; an action on a thing is
one lit piece over a faint one.

### Lucide

**Lucide** is the icon family for the rest of the suite's own action chrome. Each repository
vendors a pinned subset of the SVGs it uses. The pinned version is Lucide Static
1.46.0 under the ISC license, including its inherited Feather MIT notice.

- Use rounded, optically balanced geometry on a consistent grid.
- Use monochrome/current-color SVGs for suite chrome.
- Test optical size and stroke weight at actual panel scale.
- Keep media transport ordered previous, play/pause, next.
- Do not ship raw Unicode symbols as control icons.
- Do not mix families inside one control cluster.
- Draw custom glyphs only for genuine suite-specific gaps.
- Keep KDE Breeze/provider lookup for application, file, weather, and other
  externally owned identity.
- Use identical semantic names across repositories even when each repository
  vendors only its required subset.

Temperance's bell uses Lucide Bell geometry, redrawn locally for its animated
clapper and slash. It is the one exception so far.

### Protected custom icon work

These are each component's own marks, and stay as they are:

- Tette Dot, Tettegouche's launcher dot.
- Temperance's animated Bell and custom Weather glyph.
- Kadunce's pearl-card tray mark: one card between its neighbours' edges,
  shared with Shuffle's dock Spread button.

Don't replace, redraw or simplify them with Lucide, or fold them into it. Keep
their geometry and behavior unless a deliberate redesign changes them.

## Responsive composition

Width reveals information, not capability.

- Measure the real available span.
- Reserve the actionable core and the spacing that keeps it legible.
- Add context in order of importance at natural widths.
- Use the exact remaining width before eliding.
- Remove optional information only when its useful minimum cannot fit.
- Keep activities compact and left-packed; place unused width afterward.
- Concurrent activities retain recognizable cores.

Ambient media is the reference:

`[previous · play/pause · next]  Song  Artist  runtime`

## Review checklist

1. Can shape alone distinguish controls from information?
2. Are related controls grouped and aligned?
3. Does spacing show which elements belong together?
4. Does the layout use available space before truncating content?
5. Are hover, selection, focus, and attention visibly different?
6. Does copy follow the casing rule for its role?
7. Do colors come from semantic roles rather than one-off decoration?
8. Does the result remain coherent at tablet and monitor widths?
9. Are icons from one approved family at a consistent optical size?
10. Does motion explain state or continuity rather than decorate the interface?
11. Can every animation be interrupted or retargeted without jumping or lying?

## Durable decisions

- Lucide is the suite's action icon family.
- `#F8F8FF` is named **Ghost White** and is the primary foreground.
- The animated Temperance bell is a documented Lucide-derived exception.
- Tette Dot, Bell, Weather, and Kadunce's pearl-card tray mark are protected.
- Corners come in three tiers: 10 px paper, 12 px notes, pills for actions.
- Each repository keeps its own pinned Lucide subset; no repository loads
  another's assets at run time.

Soft primary (`#F2FFFFFF`) is a separate foreground level. App-specific outer
silhouettes may differ when they encode a component's identity or interaction.
