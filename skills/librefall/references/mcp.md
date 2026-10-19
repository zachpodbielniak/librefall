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
- **Commands that take game time** (`walk-to`, `approach`, `attack`, `fight`, `loot-all`, `rest`, `wait`, `travel`, ...) answer when they end: `walk-to` on arrival, `attack` with `{"killed": true, ...}`, `fight` when no foe is left. The game keeps running meanwhile; with a progress token the server sends a progress notification every second ("walk-to: still running (4 s)"). Cancelling the request (or disconnecting) stops the command. Each outcome is also a `command-completed` event in the `events` stream.
- **`resource`** `{"name": "status"}`: any `librefall://` resource as JSON, for hosts that do not show resources to the model.
- **`events`** `{"since": N, "kinds": [...], "limit": 50}`: what happened after sequence number `N`. Pass the returned `next` as `since` next time. `missed: true` means older events were dropped (the record keeps 256): observe afresh.
- A command named like one of these two is served as `game_<name>`.
- A failed call is `isError` with the message and the error kind (`refused`, `not-found`, `invalid-params`, `unsupported`, ...). `refused` is the game saying "not now" (dead, in a menu, enemies near when resting): change the situation, do not retry blindly.

## Resources

Each resource is **exactly the result of the read-only command of the same name** (the same JSON as the tool and `librefallctl -j`), so there is one shape to learn:

| URI | Use it for |
|---|---|
| `librefall://status` | the first read: `character` (name, class, level, gold), `vitals`, `position`, `place`, `time`, `weather`, `nearby`, `target`, `autoplay`, `paused` |
| `librefall://vitals` | `health` / `fatigue` / `magicka` against their maxima, `dead`, `level` |
| `librefall://nearby` | `units` (foes, people, players: `id`, `name`, `reaction`, `health`, `level`, `position`, `distance`) and `loot`, nearest first |
| `librefall://inventory` | the items (`uid`, `name`, `value`, `weight`, `condition`, `equipped`) and the gold |
| `librefall://equipment`, `librefall://spells` | what is worn and wielded; the spellbook |
| `librefall://quests` | quest runs, the newest journal lines, the waypoint: where to go next |
| `librefall://position`, `librefall://map` | the feet and look; space, location, region, map pixel, the quest's next step |
| `librefall://messages`, `librefall://party`, `librefall://time`, `librefall://info` | HUD messages; the group; date and hour; this instance |
| `librefall://mcp` | this MCP server (its own shape): instance, socket, clients, the last event number |

Subscribe (`resources/subscribe`) to get `notifications/resources/updated` when one changes.

## Prompts

- `play-my-character` (`goal`, `style`): the general plan, quests first.
- `explore-dungeon` (`dungeon`, `minutes`): sweep a dungeon and get out alive.
- `grind-safely` (`minutes`, `min_health_percent`): experience and gold while the user is away.

Each ends with the character's state at the moment it was asked for.

## Notifications

Every event is sent as an MCP log message (`notifications/message`, logger `librefall`, `data` = `{"seq", "event", "tick", "time", "data"}`; level `warning` for `player-died`). Kinds: the command layer's topics (`messages`, `chat`, `combat`, `death`, `level-up`, `quest`, `location`, `autoplay`, `control`; hook events carry the hook's name in `data.hook`), the hook points it does not cover (`item-picked-up`, `item-bought`, `item-sold`, `inventory-changed`, `rest-start`, `rest-end`, `talk-started`, `travel-started`, `crime-committed`, `arrested`, `achievement-unlocked`, `save-slot-written`, ...), and `command-completed`. Most agent hosts do not show these to the model: poll `events` instead.
