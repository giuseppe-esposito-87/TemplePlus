# Python: radial menu actions (`tpactions.radial_entries` / `tpactions.radial_activate`)

These two functions let Python UI mods (for example an action or quick-cast bar built with `tpgui`) offer the same actions as the radial menu, with the same targeting.

## `tpactions.radial_entries(obj)`

Rebuilds the radial menu of a party member (unless the player has a radial menu open) and returns its entries as a list of tuples:

`(index, parent_index, entry_type, action_type, data1, spell_enum, spell_class, spell_level, inv_idx, value, text, min_value, max_value)`

- `entry_type`: 0 action, 1 slider, 2 toggle, 3 choice, 4 parent
- `value`: current value of a toggle, slider or choice; otherwise -1
- `text`: the radial menu label

## `tpactions.radial_activate(obj, index, action_type, data1, spell_enum, spell_class, spell_level, inv_idx)`

Activates an action entry the same way a radial menu hotkey does. If the action needs a target, the normal targeting picker opens.

Pass the values from `radial_entries`. If the menu changed in the meantime, the entry is looked up again by its action and spell data.

Returns an action error code: `0` done, `9` (`AEC_TARGET_INVALID`) waiting for the player to pick a target, anything else failed. In combat, only the character whose turn it is can act.

```python
import tpactions
from toee import game

pc = game.selected[0]
for e in tpactions.radial_entries(pc):
    if e[2] == 0 and e[5] > 0:  # a spell action
        print e[0], e[10]

# cast the entry with index 42 (values from the list above)
e = [x for x in tpactions.radial_entries(pc) if x[0] == 42][0]
tpactions.radial_activate(pc, e[0], e[3], e[4], e[5], e[6], e[7], e[8])
```

## `tpactions.radial_set_value(obj, index, text, value)`

Sets a toggle, slider or choice entry (for example Power Attack or Combat Expertise) the same way the radial menu does: by writing the value into the condition argument the entry is linked to. Toggles take 0 or 1; sliders are clamped to `min_value`..`max_value`.

Pass the `index` and `text` from `radial_entries`. If the menu changed in the meantime, the entry is looked up again by its text. Returns the value set, or -1 if the entry was not found.

## `tpactions.radial_show_help(obj, index, text)`

Opens the game's help window on the entry's help topic, the same text the radial menu shows. Returns 1 if shown, 0 if the entry has no help topic, -1 if it was not found.

## `Button.set_right_click_handler(fn)` (module `tpgui`)

Calls `fn()` when the right mouse button is released over a Python button. Call it after `set_click_handler`; the left click keeps working.

## game.char_ui_critter

Read-only. The critter whose character sheet / inventory window is open, or `OBJ_HANDLE_NULL` when it is closed.
Right-clicking a party portrait switches this window without changing `game.selected`, so scripts that act on
"the inventory being looked at" should use this value.

## Mouse: clicks no longer leak to the game world

- Python buttons (`set_click_handler`, `set_right_click_handler`) now capture the mouse on press and release it on button-up.
  Before, a click handler that moved widgets on press let the release land on the map, where turn-based combat reads it
  as a move order (`UiIntgamePathSequenceHandler` runs on LMB release). Same pattern as `WidgetScrollBarHandle`.
- `Container.block_mouse()`: the container eats mouse messages over its empty area (gaps between buttons).
- `~WidgetBase` releases the mouse capture if the widget being destroyed holds it.
