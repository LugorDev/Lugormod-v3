# LugormodJK dashboard test build

Use the matching jampgamex86.dll and client PK3 updates together. Stop the 32-bit server, back up accounts and replace GameData/lugormod/jampgamex86.dll. Close LugormodJK 1.0.6, back up GameData/LugormodJK and extract the client update beside GameData. Match the ZIP to the client executable architecture. No engine update is needed.

Join the updated server, log in, then open the console and use `/lmdmenu`. The optional binding `/bind F4 lmdmenu` replaces any existing F4 binding. Escape closes the panel. Scroll over the sidebar for more pages and over a report to read more lines.

## Players

* Characters shows the level, profession and credits for each character. Click an inactive character twice to request a switch. The server enforces its normal restrictions.
* Statistics shows nine gameplay totals for the active character. Profiles lists connected players. Click one to request their achievement totals.
* Skills uses the server profession tree. Follow the marked rows. On an adjustable skill, click Raise or Lower twice. Select Skills again to go back to the root.
* Inventory combines general and quest items in pages of 12. Select an item to see details, use it or add it to a trade. Quest items link to the journal.
* Special skills opens read-only descriptions. Bounties, stash, friends, factions and the AP leaderboard use the existing server reports. They can be empty or unavailable under server rules. A report displays at most 160 wrapped lines.
* HiRuns lists the named timers. Click a numbered row for records. The HUD compares a new run to the fastest saved time for that course. Multiplayer timing ends when everyone finishes.
* Settings includes toggles for pinned achievements, unlock notices, sounds, shader tracing, the race timer and gameplay alerts. The latter two use cg_lmdTimer and cg_lmdAlerts. Credit, score and level alerts reflect net changes between samples. Score is the existing server score. Stash values respect the display flag. Duel summaries use local snapshots.

## Building

* `/lmdmenu Models imp_mine/crate` searches map objects. Type to filter, press Enter to preview the first match, or click a file. Scroll over the preview to cycle and over the list to move three rows. Model rendering needs cg_drawIcons and cg_draw3DIcons. Confirm placement to use misc_model_breakable with spawnflags 1 at the standard placement distance.
* `/lmdmenu Shaders hoth` searches JPG, TGA and PNG paths under textures. The client also indexes texture shader declarations in .shader files. Choose a source, choose a replacement and confirm. Reselect Shaders to clear the source. Both browsers index at most 16384 paths each from the client filesystem. Assets must also exist on the server and other clients for consistent results.
* Brush browser opens /funcs. Inspect entity runs /spawnstring view. Map entities requests the count. Available controls depend on server permissions. A matching server permission is always required to place or remap.

## Account and social controls

* Open **Login** from the menu or use /lmdmenu Login. Tab changes fields. Enter your account, password and optional security code. Log in with one click. Registration and logout require a second click. Use a unique game password. The client masks the password and security code, clears the form on close and does not save them as settings. It uses the game's existing login commands, so server command logging can expose them. Input supports printable ASCII except double quotes, semicolons and backslashes.
* **Messages** shows the last 32 tells in this client session. Find a slot in Profiles or open /lmdmenu Messages 1 to address slot 1. Check the recipient name, then click Send tell or press Enter from the message field. The normal chat restrictions apply. Server logs can contain private messages.
* **Trading** lets you choose a player, credits and an optional item from inventory. Click Send offer and confirm. With matching builds the server also checks that the original item still occupies the selected slot. An offer transfers the entire stack. Check the actual Give and Receive lines. Both players must click Accept and confirm the same numbered offer. Changing either offer resets both approvals. Closing the menu leaves a pending offer open. Cancel it explicitly or let it expire after 60 seconds. Opening the page again requests the latest offer.
* Each side may offer credits and one transferable inventory stack. Quest items, no-give items and items with custom ownership callbacks are excluded. Both players must be logged in, alive, in FFA and able to pay. The server checks identities, balances, permissions and item state again at settlement. Saves use the ordinary account save cycle. A process crash during separate account writes is outside this guarantee.
* Console equivalents are /trade offer 1 125, /trade offer 1 0 3 for item index 3, /trade for the current offer, /trade accept 7 for revision 7, and /trade cancel.
* **Manage faction** or /lmdmenu Faction Testers opens faction operations. Enter a faction name and cycle through the actions with Prev and Next. Read member lists, ranks and announcements. Recruit online players by account username, promote or remove members, create ranks, toggle rank permissions, assign ranks, change tags, and publish or remove news. Server permissions still apply. The Permissions field takes Ranks, Recruit, Promote, Kick or Announcements. Use zero days for permanent news.
* A recipient has two minutes to choose Join invitation or Decline invite for that faction. Console equivalents are /factions Testers accept and /factions Testers decline. Recruits start unranked. Invitations do not persist across map changes.

## Quest journal

Open /lmdmenu Journal. Select a quest with Prev, Next or the scroll wheel. Start it, track the current objective on the HUD, pause without losing progress, or claim the finished reward. The reward goes to the character active at claim time. Progress and the one-time claim are shared across the account. The tracker selection is local to the session. The three built-in quests cover combat, stash delivery and timed runs. The older Quest items inventory category is independent.

Console commands include /journal, /journal start trial, /journal pause trial and /journal claim trial. Custom quests use one .quest file per definition under GameData/lugormod/data/default/quests for the default data profile. The server reads them at startup and on /achadmin reload. The format is a stable lowercase ID, quoted title, quoted description, credit reward, then one to six ordered objectives. Each objective has an event, required count and quoted description. Use a new ID if you change the meaning of saved stages. The limit is 24 definitions including built-ins.

Example for vault.quest

    vault "Vault runner" "Reach the vault after a timed run." 300
    run 1 "Finish a timed run"
    quest_vault 1 "Activate the vault switch"

Use existing gameplay events such as kill, win, run, stash and bounty. For a map objective use a quest_ event and wire a button or trigger to an lmd_achievement entity. For this example place it with /place lmd_achievement 0 targetname,vault_switch,achievement,quest_vault. Each activation counts for the current matching objective. Avoid repeatable triggers for objectives meant to count distinct locations.

## Visual editing

Open /lmdmenu Editor while aiming at a custom entity, or /lmdmenu Editor 40 for a specific entity. These controls require SpawnString permission. The editor supports custom world entities and logical IDs. Enter the ID and click Select ID or choose Select aimed. Scroll the property list, click a row to populate its key and value, then Set key and confirm. Classname changes are intentionally excluded. The editor handles spawnstrings below 4096 bytes, keys up to 39 characters and typed values up to 159 characters. Use ordinary builder commands for more complex fields.

Use the X, Y and Z buttons to nudge the origin. Step cycles through powers of two from 1 to 64. XYZ gizmo or /lmdmenu Gizmo 40 shows the world overlay. Drag a handle and release to commit one edit. Use the buttons when viewing an axis end-on. Incoming links are gold and outgoing links are green. Links connect the target and targetname fields of up to 12 related entities. Return with Escape or Back to editor.

Undo and Redo cover the last 16 property and movement changes for the selected entity in the current editing session. Selecting another entity or an external edit invalidates that history. This does not undo placements, deletions or arbitrary console commands. Use the usual map entity save command to persist changes.

The Favorites tab and save controls are temporarily hidden. Existing entries are retained.
