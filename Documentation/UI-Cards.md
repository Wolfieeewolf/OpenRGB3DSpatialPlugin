# UI cards

How the plugin's panels are laid out and drawn. The Effects tab is built from cards directly; the
rest of the plugin gets the same look through shared helpers:

- `PluginCardSection::TileGroupBoxes` turns every titled group box in the Setup columns and dialogs
  into a tile (checkable boxes, and any with the `pluginNoTile` property, stay as they are). Hiding
  the box hides its tile.
- `PluginCardSection::TidyPanel` puts captions on the left without a colon and moves a muted help
  paragraph at the top of a tile into its (i), together with a holder that only carried it
  (`EffectInfoLabel`). Italic muted text is a state message ("No ... yet") and stays.
- `PluginTabWidgetAccess::Adopt` gives a `QTabWidget` from a .ui form the flat tabs.
- `PluginCardSection::ApplyCardStyleOnShow` runs all three on a dialog when it first opens
  (Custom controller, Scene prop, Action editor). `OpenRGB3DSpatialTab::ApplyCardStyle` runs them on
  the Run / Setup columns and the Setup tabs, and again each second on the Setup tabs so editors
  that appear later are covered.
- Pages in a stack or tab widget inside a card size to the page shown, not the tallest one
  (`PluginUiFitStackToCurrent`), so a short page leaves no empty band under it.
- The Object Creator is one card with a tab per object type (Layouts, Points, Displays, Props,
  Zones, Actions, Triggers). Each page sits in one tile named after it and follows one order: help
  in the (i), the list, a full-width "New ..." button, then Edit / Delete, then any extra buttons.
- Small create / edit forms open in place, not as pop-ups: `PluginInlineEditor` is a tile under the
  list that hosts an existing `QDialog` form as it is (its OK / Cancel become the tile's buttons, Esc
  cancels). A form laid out as columns side by side (a preview beside its settings) is stacked one
  under the other so it fits the panel. Reference points, display planes, scene props, zones and triggers use it through
  `OpenRGB3DSpatialTab::OpenObjectEditor`. Large editors (Custom controller, Action editor) stay
  dialogs; their controls sit in a right-hand column of tiles beside the canvas.

## Rules

1. **The 3D grid comes first.** Side panels are narrow, can fold away, and never push the grid
   smaller than they have to. One key hides both side columns.
2. **One control, one place.** A setting is edited in exactly one panel. If the 3D view can edit it
   (the volume gizmo), the panel shows the same values, not a second copy.
3. **Show only what works.** An effect lists the shared controls it actually reads; anything else
   isn't shown.
4. **OpenRGB's theme.** No `setStyleSheet`, no palette overrides. Cards, rows and chips are painted
   with `QPainter` from the host palette (`ui/shell/PluginTheme`); everything inside them is a normal
   Qt widget, so it follows OpenRGB's light or dark theme.
5. **Saved settings don't change.** Moving a control to a new panel keeps its settings key, so
   scenes and presets load as before.

## Pieces

| Piece | File | What it is |
|---|---|---|
| Card | `ui/widgets/PluginCard` | Rounded frame with a header (icon, title, one-line subtitle, status chip, optional trailing widget) and a body. |
| Tabs | `ui/widgets/PluginTabBar` | Flat text tabs: the chosen one bold with an accent line under it. |
| Wrapping tabs | `ui/widgets/PluginWrapTabBar.h` | The same flat tabs for a narrow card: they wrap onto a second line instead of scrolling (Object Creator). |
| Segmented choice | `ui/widgets/PluginSegmented` | Joined buttons in one outline; the chosen one tinted with the accent. |
| Tile | `ui/widgets/PluginCardSection` (also through `PluginUiAddSectionBlock` and `EffectUiRows::AppendSectionBody`) | A small framed group inside a card, always open (nothing folds). Its header shows the title, an (i) when it has help text (hover to read; a muted paragraph at the top of a tile is moved there), a short summary, a dot when anything differs from the default, and Reset on hover. A tile inside another tile draws as a plain sub-heading. `setTab()` picks the card tab it shows on; `setFlat()` makes a wrapper with no frame whose sections become tiles. |
| Inline editor | `ui/widgets/PluginInlineEditor.h` | A tile that shows one edit form under a list instead of a pop-up. Opening another form cancels the open one. |
| Controller card | `ui/controllers/SpatialControllerCardWidget` (frame from `PluginUiApplyControllerCardChrome`) | One device in the Setup lists: rounded card painted from the palette (accent edge when selected, no style sheet), bold name, a muted line under it ("Custom controller", "2 zones · 40 LEDs free"), and flat icon buttons: + add, − remove, pencil edit. |
| Status chip | `ui/widgets/PluginStatusChip` | Short state text ("Mod linked", "Listening") in a tinted pill. |
| Chip button | `ui/widgets/PluginChipButton` | A button in the same pill shape, for beside a status chip (Start / Stop on the effect's card). |
| Library row | `EffectLibraryRowDelegate` in `ui/effects/EffectLibraryPanel` | One line per effect: category icon, name and a + that adds it. |
| Layer row | `ui/effects/EffectLayerDelegate` | One row per stack layer: drag handle, ON / OFF button, the effect's name with its zone under it, a button showing the blend mode, and a − that removes the layer. |
| Shared control list | Effects tab | Brightness, Speed, Smoothing and the other shared controls, each defined once. An engine lists the ones it uses plus its own. |

## Sizes

Fixed in `PluginTheme` (`kCardRadius`, `kCardPadding`, `kSectionHeaderHeight`, `kLayerRowHeight`)
so every tab is equally compact.

| | Size |
|---|---|
| Left column | about 320 px (drag wider if you like) |
| Card column | about 300 px |
| Layer row | 32 px |
| Tile header | 28 px |
| Card corner / padding | 8 px / 10 px |

## Status colours

`PluginTheme::StatusColor`:
- **Active:** the theme's highlight colour.
- **Off:** muted text.
- **Warning and error:** fixed amber and red, which are the only colours not taken from the theme.
  They mean the same thing in every theme.

## Effects tab layout

- **Left, top: the Effect Library card.** Search, category and (for games) game filter, then the
  effects. The row's +, a double-click, Enter or the right-click menu adds the effect as a new layer.
  New layers start with the Add blend. The right-click menu also has "New layers light a box in the
  room".
- **Left, bottom: the Effect Layers card.** A Presets menu in the header, the layer rows, then
  **Start all**, **Stop all** and **Remove**. A layer goes over the ones above it. Drag, Alt+Up /
  Alt+Down or the right-click menu reorders; moving a layer never changes its zone. ON / OFF, a
  double-click or Space switches a layer; Delete removes it. Right-click for blend, zone, box or
  whole room, move and remove.
- **Middle: the 3D grid.**
- **Right: the selected layer's card.** The header shows the effect (plus the zone when it isn't all
  of them), where it comes from (category or game) and a status chip, then the quick sliders
  (Brightness, plus Speed when the effect uses it), then tabs. Each tab is a page of open tiles; there
  are no folding sections. Every effect gets **Look** (its own settings and Motion), **Colour**
  (Colours, Output) and **Room** (Parts of the room; Floor, middle and ceiling) when it uses them, then **Placement** when the
  effect can be placed.
  Engines add their own tabs: Screen Mirror **Screen**, Minecraft **Game**, Movie Sync **Looks** and
  **Setup**. A tile that picks what the others are about, as Screen Mirror's **Display**, stays in view on
  all of them (`PluginCardSection::setOnEveryTab`). The blend is set from the layer row's blend button. An engine can report its own state for the chip
  (`SpatialEffect3D::CardStatusText`): Minecraft shows "Mod linked" / "Waiting for the mod", Movie
  Sync "Playing" / "Waiting for a player", Screen Mirror "Capturing"; others show Running / Stopped.
- **Lights and Spatial anchor** sit under the quick sliders, always in view: which LEDs the layer uses and
  where the effect is centred. **Automatic** is the middle of the lights when the effect fits itself to them, else the User point.
- **Placement tile** (`ui/effects/EffectPlacementSection`), on the Placement tab: first a choice,
  **All lights** or **Only in a box** (also on the layer row's right-click menu). For a box,
  **Move | Size | Turn** picks which three sliders show: centre (left-right, height, front-back, in cm
  from the room's front-left floor corner), size (width, height, depth) or rotation (tilt, turn,
  roll). The sliders run wall to wall; the value beside each can be typed past that. The choice is
  the same as the 3D gizmo's tool: picking Turn switches the gizmo to rotate, and W / E / R switch
  the buttons. The numbers follow the box while you drag it. The mouse wheel only changes a slider or
  field you clicked into. Skew is only on the gizmo. Under it, **Size and shape** holds **Effect
  fills** (**Automatic**: the effect suits itself to the lights), volume shape and room output.
