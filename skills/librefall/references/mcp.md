# librefall over MCP

A librefall game serves the Model Context Protocol when started with `--mcp` (Unix socket), `--mcp-stdio` (its own stdin/stdout) or `--mcp-http [HOST:]PORT`. One server per game instance; one game per character. The full reference is `docs/control/mcp.org` in the librefall tree.

## Connecting

| Situation | Command the MCP host runs |
|---|---|
| the user's game is running with `--profile wren --mcp` | `librefall-mcp --instance wren` |
| exactly one game serves MCP | `librefall-mcp` |
| the agent wants its own headless game | `librefall-mcp --spawn -- --profile scout --no-window --load quicksave` |
| the host starts the game directly | `librefall --no-window --profile scout --load quicksave --mcp-stdio` |
| a remote host (HTTP) | URL `http://127.0.0.1:PORT/` with `Authorization: Bearer $LIBREFALL_MCP_TOKEN` |

Sockets live in `$XDG_RUNTIME_DIR/librefall/mcp/<instance>.sock` (`<instance>` is the `--profile`, else `pid-N`). `librefall-mcp --list` prints the live ones. A second game on the same profile is refused rather than stealing the socket.

Claude Code: `claude mcp add librefall-wren -- librefall-mcp --instance wren`, or a `.mcp.json` entry (see `templates/mcp.json.template`).

## Tools

- **Every command of the game's command registry** is a tool (the same commands `librefallctl` runs), generated with the command's JSON schema. Names: the command name with `.` replaced by `_` (`window.focus` becomes `window_focus`). Read-only commands carry `readOnlyHint`, destructive ones (quit, loading over the running game) `destructiveHint`.
- **Commands that take game time** (walking, attacking, resting, travelling) answer at once: `{"pending": true, "call": "c7", "command": "walk-to", "since": 41}`. The outcome arrives later as a `command-completed` event `{"call": "c7", "ok": true, "result": {...}}` (or `"ok": false, "error": "..."`). Wait for it with `events` (`since` = the `since` from the pending answer, `kinds` = `["command-completed"]`), observing between polls.
- **`resource`** `{"name": "character"}`: any `librefall://` resource as JSON, for hosts that do not show resources to the model.
- **`events`** `{"since": N, "kinds": [...], "limit": 50}`: what happened after sequence number `N`. Pass the returned `next` as `since` next time. `missed: true` means older events were dropped (the record keeps 256): observe afresh.
- A command named like one of these two is served as `game_<name>`.
- A failed call is `isError` with the message and the error kind (`refused`, `not-found`, `invalid-params`, `unsupported`, ...). `refused` is the game saying "not now" (dead, in a menu, enemies near when resting): change the situation, do not retry blindly.

## Resources

| URI | Use it for |
|---|---|
| `librefall://character` | health / fatigue / magicka against their maxima, level, gold, attributes, skills, `dead` |
| `librefall://inventory` | items with `index`, `equipped` slot, value, weight, condition, `junk`; `encumbrance` vs `max_encumbrance` |
| `librefall://quests` | quest runs and the journal's lines: where to go next |
| `librefall://location` | space (exterior / dungeon / interior), place, region, position, facing, date, `daytime` |
| `librefall://nearby` | creatures (hostile?, health, level), people, loot within 40 m with `distance` and `bearing` |
| `librefall://messages` | the last 64 on-screen messages and chat lines |
| `librefall://instance` | which game this is: instance, pid, socket, tick, game time, last event number |

`bearing` is degrees clockwise from where the character faces: 0 ahead, 90 to the right, -90 to the left, 180 behind. Subscribe (`resources/subscribe`) to get `notifications/resources/updated` when one changes.

## Prompts

- `play-my-character` (`goal`, `style`): the general plan, quests first.
- `explore-dungeon` (`dungeon`, `minutes`): sweep a dungeon and get out alive.
- `grind-safely` (`minutes`, `min_health_percent`): experience and gold while the user is away.

Each ends with the character's state at the moment it was asked for.

## Notifications

Every event is sent as an MCP log message (`notifications/message`, logger `librefall`, `data` = `{"seq", "event", "tick", "time", "data"}`; level `warning` for `player-died`). Kinds include `message`, `chat-received`, `player-died`, `level-up`, `skill-raised`, `entity-died`, `item-picked-up`, `quest-started`, `quest-ended`, `quest-task-set`, `location-enter`, `dungeon-enter`, `rest-end`, `arrested`, `autoplay-changed`, `command-completed`, and the topics the game's command layer publishes. Most agent hosts do not show these to the model: poll `events` instead.
