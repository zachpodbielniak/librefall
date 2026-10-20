# Playing a librefall character well

Daggerfall rewards caution. A character that dies loses everything since the last save (unless the game runs `death.mode spirit`), so an agent's first job is to keep it alive, its second to make progress. With `death.mode` classic (the default) the death stays: load a save, or, when there is none, `new-game` starts again from the configured start in this session. `new-game` does not resume an autoplay run a death already stopped. This page is the judgement the instructions in SKILL.md refer to.

## The loop

1. **Observe.** `status` (or the `librefall://status` resource, the same JSON) and `nearby`. Note health, fatigue, magicka, encumbrance, the place and what is hostile within 30-40 m.
2. **Decide one step.** One goal at a time: "kill the rat 10 m away", "loot the body", "walk to the exit", "rest to full". Write the reason in a sentence before acting; it keeps long sessions coherent.
3. **Act once.** One command. Commands that take game time (walking, fighting, resting, travelling) answer when they end; the world keeps moving meanwhile.
4. **Read what happened.** `events` since the last sequence number you saw (or `librefallctl subscribe`). Deaths, hits, loot, level-ups and quest steps all arrive there. Then observe again.

Never queue many actions blind: the world moves between calls (foes approach, guards notice crimes).

## Safety rules

| Situation | Do |
|---|---|
| health below 50 % | stop attacking; back off; rest or drink a healing potion once no hostile creature is within 20 m |
| health below 25 % | flee: walk directly away from the nearest hostile unit (`walk-to` a point on the far side of you from its `position`), towards the way you came in, or `exit`; leave the dungeon if needed |
| a foe several levels above the character | do not engage; go around or leave |
| several foes at once | retreat to a corridor or doorway so they come one at a time, or leave |
| fatigue near 0 | rest; an exhausted character barely hits |
| encumbrance above 80 % of `max_encumbrance` | drop or sell junk (`junk: true`, low value per weight first) |
| a quest step, a level, a good item | save (`save`, or the quicksave command) |
| poisoned or diseased | cure it now (potion, spell, temple) |
| in town | never attack townspeople or guards, never take what is not yours, never trespass at night: crimes end in prison, fines or death |

Resting is refused with enemies nearby: that refusal is information, not an error to retry.

## Making progress

- **Quests drive everything.** `quests` (or `librefall://quests`): the journal says whom to see and where to go. Quest timers are real game days: do not wander for weeks.
- **Skills level the character.** Daggerfall levels from skill use: fighting with the character's primary weapon, casting its schools, running, jumping, dodging. Use what the class is built around.
- **Gold buys safety.** Sell loot at general stores and pawnbrokers, buy healing potions and repairs. Repair a weapon below half condition before it breaks.
- **Guilds** give quests, training and services: join the ones that match the class (Fighters Guild, Mages Guild, a temple, a knightly order).
- **Dungeons** are mazes. Keep track of the route (the automap commands help); leave by the way you came. Doors may be locked (lockpicking skill, Open spells) or trapped.
- **Travel**: fast travel between towns costs days and gold; walking is free but the wilderness has encounters at night.

## Playing with the user online

- An agent's character is a player like any other: its own account, its own profile, no special commands. Follow the realm's rules and rate limits; be polite in chat; never grief, steal kills or spam.
- To group with the user, accept their invite with the game's slash command (`macro body='/accept'`; `/invite NAME` sends one), then follow the user's character (`autoplay start follow`) and assist their target. Ask before taking loot that might be theirs.
- Online deaths and losses are real for the user too: be more careful, not less.

## Autoplay

The game can play itself with built-in behaviours (fight what attacks, loot, rest, return to town) and script behaviours from mods. When an agent starts autoplay it still watches `events` and stops autoplay the moment a safety rule is at risk (low health, a strong foe, a crime about to happen). Any input the user gives in a windowed game stops autoplay on its own.
