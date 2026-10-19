# Multibox: several of the user's characters, lined up

`librefall --multibox N` (N = 2 .. 10) starts N clients of the user's own characters (profiles `box-1` .. `box-N`, or `BASE-1` .. with `--profile BASE`) and keeps them arranged the way ISBoxer does: one **main** window where the user plays, the other **boxes** small around it, every window in its **slot** of a **layout** chosen for the monitor. The launcher stays running and hosts the box controller; windows are placed by gowl's IPC (or sway; otherwise each client sizes itself). The full reference is `docs/control/multibox-layouts.org` in the librefall tree.

## Layouts

| Layout | Chosen for | Arrangement |
|---|---|---|
| `tall-16x18` | 2560x2880 (16:18) | main on the bottom half; the others on the top half in 1 .. 3 rows of up to 3 (10 boxes = main + a 3x3 grid) |
| `wide-16x9` | 16:9, 16:10 | main at the top left four fifths; others down the right and along the bottom |
| `ultrawide-21x9` | 21:9 | main on the left three quarters; others two abreast on the right |
| `superwide-32x9` | 32:9 | main on the left half; others in up to 3 rows of 3 on the right |
| `dual-monitor` | by name | main fills the first output; the others share the second |
| `fallback` | anything | main on the left three fifths, the others in a grid |

`multibox.layout` is `auto` (by the main output's resolution and aspect) or a name; the user's own layouts are YAML files in `~/.config/librefall/multibox-layouts/`.

## Commands

Every command is one line, given to the running launcher from the shell (`librefall --box-command "LINE"`, with `--profile BASE` for a group other than `box`) or in a game window (`/box LINE`, or the unbound `box-*` key bindings):

| Command | What |
|---|---|
| `main N` | box N becomes the main box (swaps slots with the old main) |
| `swap A B` | two boxes trade slots |
| `focus N`, `next`, `previous` | the keyboard focus to a box |
| `lineup` | line everything up again (after moving windows or monitors) |
| `layout NAME` / `layout auto` / `layouts` | pick or list layouts |
| `broadcast on` / `broadcast off [GROUP]` | the key broadcast, or one key group (`movement`, `bars`, `combat`) |
| `round-robin on` / `round-robin off` | each press to the next box in turn (movement still to all) |
| `focus-follows-main on/off`, `main-follows-focus on/off` | the focus rules |
| `label N [TEXT]` | box N's overlay label |
| `save`, `restore` | the seating (which character sits in which slot) |
| `status` | everything as YAML: placer, layout, outputs, slots, boxes, focus, switches |

A refused command prints why and `--box-command` exits 4.

## With librefallctl

Each box is also an instance on the control socket when it runs with `control.enabled` (`-s control.enabled=true` passed to `--multibox` reaches every client):

```bash
librefallctl list                      # box-1 .. box-10
librefallctl -a pause                  # every box at once
librefallctl -i box-3 status           # one box
librefallctl -i box-3 window info      # its window (the window group a layout manager uses)
librefallctl -i box-3 focus            # raise it (through gowl when a layout manager handles it)
```

## Rules

- Line up only the boxes the user asked for; never move, resize or close the user's other windows, and never start a compositor.
- The key broadcast copies the main box's key presses to the others; commands sent with `librefallctl` are not key presses and reach only the box they name (`-a` for all).
- Under `cmacs --gowl`, windows embedded in Emacs refuse placement; leave them alone.
