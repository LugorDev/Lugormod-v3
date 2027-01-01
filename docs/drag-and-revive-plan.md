# Dragging and revival

## Playtest build

Install the new jampgamex86.dll in GameData/lugormod on a stopped server. Enable with `set lmd_rescue 1` in server.cfg. It defaults to 0. No engine update is required for rescue. The older lmd_enableCorpseDrag setting only handles leftover corpses and is independent.

For the graphical HUD, replace the matching client PK3 in GameData/LugormodJK with the game closed. Use only one architecture. Clients without the rescue HUD receive center-screen prompts.

- FFA players press Use after dying to request help from nearby players. Team FFA automatically requests help from teammates. Use again to withdraw. Attack still respawns after the usual delay.
- Aim at the fallen player within 80 units. Tap Use to grab. Walk, then tap Use to release. Hold Use for three seconds while stationary to revive. Rescuers move at 40 percent speed while dragging. Damage interrupts a revive.
- The window lasts up to 20 seconds, subject to forced respawn. Recovery requires clear standing space on safe ground. The player gets up at the rescue location with up to 30 HP and no armor. This uses normal class spawn initialization and preserves Lugormod player flags. Active solo and co-op HiRuns keep counting during rescue. Normal respawn, disconnect, an expired rescue window or an ineligible death cancels the attempt. A queued player who dies leaves the queue.
- The server excludes bots, spectators, duels, vehicles, suicide, telefrags, falls, drowning, lava, slime, trigger hurt and bodies marked for removal or disintegration. Mission scripting can independently end or reset the quest.
- The HUD marks one nearby visible casualty at a time. Dragging uses existing character poses and collision traces. The game does not simulate a physical hand grip on a ragdoll.

## Original design and future checks

The proposal below describes design goals. The playtest behavior above takes precedence, including FFA consent and the supported modes.

## Player experience

If a Station runner goes down, their partner can drag them behind cover and revive them. The original start time and any existing finish marks stay intact. A downed runner cannot trigger the finish, and the team cannot score until everyone is back up.

- Aim at a fallen ally. Tap Use to grab, walk to drag, tap again to release. Hold Use for three seconds while stationary to revive. Resolve the tap on release so beginning a revive never grabs the body.
- Show the fallen player a 20-second rescue countdown, rescuer name and progress. Keep normal manual respawn available after the existing delay. A fresh respawn input, forced respawn or giving up ends rescue eligibility.
- Start at 30 health with no bonus armor. Cancel on damage to the rescuer, lost sight, release, invalid ground or separation beyond 80 units. Show a short reason when blocked.
- Use server text prompts for vanilla players and a contextual progress bar in LugormodJK. No new keybinds required. These timings and values are proposed tuning defaults.

## Server implementation order

1. **Eligibility and cleanup.** Opt in per server. Start with cooperative missions and same-team players. In free-for-all require explicit mission membership or the fallen player's consent. Exclude spectators, duels, vehicles, disintegration, falls into voids and other deaths without a recoverable body. Respect forced respawn and mission resets.
2. **Body ownership.** Existing lmd_enableCorpseDrag handles ET_BODY copies made by MaintainBodyQueue during respawn. Track a rescue against the dead player before respawn, keyed by connection and life. Make old body copies ineligible. Keep at most one rescuer per player. Clear both ends on respawn, disconnect, team change, death, map change or timeout.
3. **Movement.** Reuse the dragging animation and speed penalty. Trace the casualty hull across the ground, stop at walls and drop on excessive separation. Disallow attacks, vehicles and teleport shortcuts during dragging. Do not let rescue movement fire pickups, checkpoint or finish triggers.
4. **Revive.** Recheck both players and trace for clear standing room on safe ground before restoring life. Block on failure and let the rescuer move the casualty. Use one server-authoritative completion path. Avoid duplicate corpses, kill credit, payouts, inventory duplication or a second quest entry.
5. **UI and rollout.** Ship text prompts first, then client HUD. Keep revival disabled until the safety and compatibility checks pass. Preserve existing behavior for maps without rescue enabled.

## Acceptance checks

Test two real players on ctf1_station with both vanilla and LugormodJK clients. Cover slot zero, two simultaneous rescuers, death while dragging, fast respawn, slot reuse, forced respawn, slopes, doors, walls, hazards, quest resets and a blocked revive. Check that the body disappears exactly once, rewards are issued once and no time is saved after an unsuccessful rescue. Test whether station exit events need a mission-specific adjustment to preserve access while a player waits for rescue.
