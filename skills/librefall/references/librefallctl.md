# librefallctl: the control socket from a shell

Every headless game (`librefall --headless`) and every windowed game with `control.enabled` opens a control socket at `$XDG_RUNTIME_DIR/librefall/<instance>.sock` (owner only; `<instance>` is the `--profile`, or `control.instance`). `librefallctl` is its command-line client; the socket also speaks JSON-RPC 2.0 for programs. The full reference is `docs/control/` in the librefall tree (`librefallctl.org`).

## Picking the game

| Option | Effect |
|---|---|
| (none) | `$LIBREFALL_INSTANCE`, else the only game running (several: exit 2 naming them; pick one with `-i`) |
| `-i NAME`, `--instance NAME` | the game run with `--profile NAME` |
| `--socket PATH` | a socket path instead |
| `-t TOKEN` | the game's `control.token` when it set one (default `$LIBREFALL_CONTROL_TOKEN`) |
| `-a`, `--all` | send the command to every running game (multibox: `librefallctl -a pause`) |

`librefallctl list` prints the running games: instance, pid, headless or windowed, character (`list --names`: the names only).

## Commands

The game's own commands, discovered at run time: `librefallctl help` lists them by group, `librefallctl help walk-to` explains one (parameters, types, defaults, an example). The text form is positional or `key=value`: `walk-to 12.0 0 4.5`, `nearby 20 hostile`, `autoplay start grind radius=30`. `set` itself takes `key=value` or two arguments (`set death.mode=respawn`, `set death.mode respawn`); `get` only reads. After a classic death with no save, `new-game` starts again from the configured start in this session. It does not load a save and it does not resume an autoplay run a death already stopped. Two words of a group join: `autoplay start grind` is `autoplay.start`, `window focus` is `window.focus`, `online status` is `online.status`.

The groups (each grows with the game; trust `help`, not this list):

| Group | Commands |
|---|---|
| observe | `status`, `vitals`, `position`, `nearby`, `inventory`, `equipment`, `spells`, `quests`, `map`, `messages`, `target`, `party`, `roster`, `time`, `info` |
| act | `walk-to`, `approach`, `follow-waypoint`, `exit`, `move`, `jump`, `turn`, `look`, `face`, `stop`, `activate`, `attack`, `fight`, `auto-attack`, `swing`, `cast`, `equip`, `unequip`, `use-item`, `loot`, `loot-all`, `talk`, `topics`, `ask`, `quest-accept`, `shop`, `buy`, `sell`, `repair`, `travel`, `rest`, `wait`, `answer`, `respawn`, `new-game`, `save`, `load`, `saves` |
| control | `pause`, `resume`, `time-scale`, `screenshot`, `quit`, `set`, `get`, `macro`, `lua`, `run-script` |
| autoplay | `autoplay.start`, `autoplay.stop`, `autoplay.status`, `autoplay.list` |
| window | `window.info`, `window.focus`, `window.raise`, `window.geometry`, `window.title`, `focus`, `raise` |
| online | `online.connect`, `online.disconnect`, `online.status`, `online.say`, `online.players` |

Commands that take game time (`walk-to`, `approach`, `fight`, `rest`, `travel`, ...) reply when they end; `-T SECONDS` bounds the wait (default 600, 0 = forever).

## Output

- Text by default (indented `key: value` lines, `null` as `ok`); `-j` prints the result as one line of JSON, `-p` indents it. Parse JSON (`yq -p json`), never the text. Options come before the command: `librefallctl -i scout -j status`.
- `status` is the first call: `character` (name, class, level, gold), `vitals` (health, max_health, fatigue, magicka, dead), `position`, `place`, `time`, `nearby` (`units` with id, name, reaction, health, distance; `loot`), `target`, `autoplay`.
- Exit status: 0 ok, 1 the command failed (the game said why on stderr), 2 usage, 3 no game answered.

## Events

`librefallctl subscribe [TOPIC...]` prints the event stream until interrupted, one event per line (`-j` for JSON). Topics: `messages`, `combat`, `death`, `level-up`, `quest`, `location`, `chat`, `autoplay`, `control`. Run it in its own process (or terminal) and keep commands on another connection.

## Other built-ins

| Command | Does |
|---|---|
| `run FILE` | run a script (`.lua`, `.py`, `.js`, `.c`) in the game, like a mod |
| `call METHOD [JSON]` | a raw JSON-RPC call: `librefallctl call walk-to '{"x":12,"y":0,"z":4.5}'` |
| `--completion bash` | a bash completion script: `source <(librefallctl --completion bash)` |

## Starting games for it

```bash
librefall --headless --profile agent-1 --new-game --quick-start &   # a new character, no window
librefall --headless --profile agent-1 --load quicksave &           # an existing one
librefall --profile wren -s control.enabled=true                    # a windowed game with a socket
librefallctl list
```

Headless games run in real time (`--time-scale S` or the `time-scale` command speeds them up) with no window, GPU or sound, and always open the socket (`--no-control` closes it). Stop a game you started with `librefallctl -i NAME save NAME 'Before quitting' && librefallctl -i NAME quit`.
