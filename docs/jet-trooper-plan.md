# Jet Trooper profession

Jet Trooper is a working name. Side project proposal. Vulkan remains the primary project. No gameplay changes are enabled by this document.

## The first playable minute

Take a blaster into a courtyard. Strafe left and boost onto a balcony while keeping the crosshair on a target below. Fire one rocket at the floor near the target. When a saber user closes in, dash backward off the balcony while keeping them in sight. The landing leaves a short window where both movement abilities are recovering. A good opponent can punish that choice.

Mercenary keeps sustained flight, equipment variety and fuel management. Jet Trooper specializes in short bursts of movement, accurate blaster fire and a single explosive shot. Start with a blaster, melee and standard health. Leave sustained flight, Force powers, cortosis, flame and a permanent rocket launcher out of the first prototype.

## Proposed first playtest

| Existing Force action | Ability | First tuning target | Recovery |
| --- | --- | --- | --- |
| Mind Trick | Jet Boost | Rise about 128 units and travel about 160 horizontally at normal gravity | 7 seconds |
| Heal | Vector Dash | Travel about 144 units in 0.22 seconds, preserving vertical momentum | 4 seconds |
| Speed | Wrist Rocket | Fire one visible unguided rocket along the crosshair with a short launch cue | 14 seconds |

All values are starting points. Test the jump against actual ledges on Station and the dash against an ordinary saber lunge. Start the rocket at 70 direct damage and up to 45 splash within 100 units. Exclude the direct victim from splash. Retain self-damage, team rules and existing Force interactions. Test damage with armor and skill modifiers before committing to numbers.

- Both movement abilities use normalized forward and strafe input relative to view yaw. Backward, sideways and diagonal moves work while aiming independently. With no movement input use horizontal facing. Looking at the ceiling cannot turn a dash into another boost.
- Allow a grounded boost followed by one air dash, or an air dash after an ordinary jump. Require solid footing before boosting again. Keep gravity during the dash, preserve external knockback and cap the speed added by thrusters. No teleportation, invulnerability or automatic fall protection.
- Use ordinary swept player movement. Slide along walls, stop upward thrust at a ceiling and reject a fully blocked launch without spending its cooldown. Check moving platforms and low doorways. Test boost height under altered gravity.
- Keep independent cooldowns. Start on successful activation. Do not allow class changes or quick reconnects to refresh charges in combat. Use server time. Clear active thrust on death, spectator entry, stuns and class changes.
- Reject uses while dead, restrained, in a vehicle, carrying a rescue body or in restricted duels. Disable abilities during timed runs by default, including cooperative runs. Respect map restrictions and make race exceptions explicit. Verify objective and credit-stash rules with server owners.

## Presentation and controls

Use a distinct rising jet sound and paired exhaust for boost, a short angled puff for dash and an audible ignition for the rocket. Make direction readable to opponents. Keep the crosshair stable and effects clear of first-person aim. Offer reduced camera motion.

Use the player's existing Force bindings. The proposed mapping above preserves the original movement and rocket layout for the current test profile. Physical keys are never assigned, saved, swapped or restored by this feature. A player who moves Heal to a mouse button also moves Vector Dash. A class change changes only the meaning of the action.

- In game/g_active.c route GENCMD_FORCE_DISTRACT, GENCMD_FORCE_HEAL and GENCMD_FORCE_SPEED to the corresponding ability only for this profession. Consume the action even on cooldown or rejection. Preserve the existing handlers for every other profession. The Mercenary use of Lightning for Flame in game/w_force.c is the precedent.
- Test direct action binds separately from cycling and using a selected power. Route both through one server activation check, once per press. Verify vanilla selection availability before promising wheel support. Avoid granting real Force powers to populate a menu. Reserve held inputs such as Grip, Drain and Lightning for abilities that need sustained input or explicit press detection.
- On LugormodJK show the class ability name, icon, actual bound key or unbound hint, cooldown and ready cue. Show the underlying Force action in controls. Keep the HUD clear of chat, pinned achievements and the scoreboard. Respect menu and builder input. Only display class actions when the server advertises support.
- Vanilla players use existing direct Force commands with the same gameplay. Explain the mappings on class selection and provide brief cooldown feedback. Test with an unmodified client and without learned Force powers. Prototype server-authoritative impulses with stock player state and measure correction at realistic latency before adding optional client prediction.

## Implementation order and acceptance

1. **Movement sandbox.** On an isolated server, test boost and dash through the shared Force actions. Measure travel, vertical peak, landing error and camera corrections on both clients at low latency and simulated 80 and 150 ms. Include ledges, stairs, elevators, diagonals, repeated inputs and interrupted movement. Reject any approach that lets a player clip through a thin wall.
2. **Combat prototype.** Add a single server-owned projectile using the existing rocket behavior. Verify muzzle clearance, cooldowns, damage attribution, self-damage, friendly fire, Force Push and protected zones. Playtest against a saber user and a flying Mercenary in both open space and narrow halls.
3. **Profession integration.** Append a profession after Mercenary in game/Lmd_Professions.h and the matching registry in game/Lmd_Prof_Core.c. Preserve saved IDs. Audit profession masks, account serialization, team eligibility, spawn loadouts, restrictions, entity checks, skill menus and transitions. Round-trip existing accounts before enabling selection.
4. **Progression and UI.** Give all three abilities at entry. Trial optional skill choices such as lateral control versus height, or faster dash recovery versus longer distance. Avoid stacking damage and cooldown upgrades. Add the profession page, HUD, binds and feedback after movement feels right.
5. **Release gate.** Keep opt-in until mixed vanilla and enhanced matches, save/reload, remapped and unbound actions, held inputs, class switching, race restrictions and map changes pass. Compare kill rates, escape frequency and time vulnerable after spending both moves. Keep sustained flight with Mercenary unless testing finds a distinct role for a second variant.
