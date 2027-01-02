# Lugormod achievements

## Installation

1. Stop the 32-bit server and back up the account data and game DLL. Replace `GameData/lugormod/jampgamex86.dll` and restart. Keep the existing server engine.
2. Close LugormodJK 1.0.6. Back up the client PK3s and extract the ZIP matching the executable architecture into the directory containing GameData. Allow both files under `GameData/LugormodJK` to be replaced. On pure servers, make matching PK3s available to players.
3. Join, log in, select a character and type `/ach`. Allow a few seconds for the first catalogue download. Older clients receive console text.

## Players

Search or filter the catalogue, select a row for details, and use Track to pin up to three goals. Escape closes the menu. The server stores progress across characters on the same account. The tracker clears a goal when you earn it.

| Command | Result |
| --- | --- |
| /ach or /achievements | Open the menu or text list |
| /ach list 2 | Show page two with IDs |
| /ach stats | Show totals and achievement points (AP) |
| /ach recent | Show recent unlocks |
| /ach track kill_1 | Pin First blood |
| /ach untrack kill_1 | Remove the pin |
| /ach player 0 | Inspect online player slot 0 |
| /ach top | Show the AP leaderboard |

Set any of `cg_achievementNotifications`, `cg_achievementSound` and `cg_achievementTracker` to 0 to turn that feature off. Each defaults to 1. The default `cg_achievementDuration` is 5000 milliseconds and `cg_achievementScale` defaults to 1.

## Progress and rewards

The 100 defaults cover 20 event types, each with five tiers. IDs use the event name and tier, such as `kill_1` through `kill_5`. See the series table in game/Lmd_Achievements.c for thresholds.

On first login the server imports available kills, duels, wins and stashes across characters and checks current credits and profession level. Imported unlocks give AP only. Other events start counting with this update. The defaults award no credits. New custom unlocks can pay credits once per account. Revoke does not refund or rearm a payout.

Gameplay progress excludes bots, spectators, noclip, god mode and cheat-enabled servers. Repeated kills against the same slot have a 30-second cooldown. The server sends progress through commands without using snapshot entity slots.

## Server configuration

The default definitions work without files. Add blocks in `GameData/lugormod/data/default/achievements/*.ach` for the default data profile. Use stable lowercase IDs. A matching ID replaces its entire definition. The catalogue holds 192 entries including defaults. Keep a backup before editing. Changing AP changes the leaderboard totals.

```text
{
    id vault_keeper
    name "Vault keeper"
    description "Find the hidden vault"
    category Exploration
    event trigger
    requirement 1
    rarity epic
    icon find
    credits 750
    hidden 1
    announce 0
}
```

Rarity defaults are common (5 AP), uncommon (10), rare (25), epic (50), legendary (100) and mythic (250). Use `points` to override. Use `announce 1` for a public notification. Use `hidden 1` to hide details until earned.

## Builders

After loading the example, place this entity and connect a button or trigger to its targetname.

```text
/place lmd_achievement 0 targetname,vault_button,achievement,vault_keeper
```

For multi-step trigger achievements, set `count` to the amount per activation. Add a distinct `collectible` key to each location to count it only once. Use globally unique lowercase keys up to 22 characters. With spawnflags 1, the entity only fires its target if the player already has the specified achievement.

For a secret that counts toward the built-in Pathfinder tiers, use the special name `find` with a required collectible key. This works without a custom file.

```text
/place lmd_achievement 0 targetname,secretroom,achievement,find,collectible,ffa3_vault
```

## Administration

The default rank for `achadmin` is 1. Reload after editing definitions, check the server log for errors and reopen the menu. Examples below use player slot 0. Grant and reaching the goal through progress can issue a configured payout.

```text
/achadmin reload
/achadmin inspect 0 1
/achadmin progress 0 kill_2 12
/achadmin grant 0 kill_2
/achadmin revoke 0 kill_2
```
