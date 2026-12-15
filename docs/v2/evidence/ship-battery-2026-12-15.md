# Ship accuracy battery, 2026-12-15 (run by Claude at krys's request, hands-free)

Build: feat/movement-sdk (DevTools asi), game copy D:\AC4-MOVESDK\game, Havana save
D:\AC4-RE\saves\havana-checkpoint-20261129-070951, AC4_GAME_DIR set. Outputs: D:\AC4-MOVESDK\ship2_<scenario>.txt.

First attempt: the rigs hard-coded the Steam install as the log folder, so on another game copy they counted 0 log lines
and the judges read empty windows (S-naval "0 of 0"). Fixed: rigs honour AC4_GAME_DIR. S-sea-ai's first try was INVALID
(the guest's map retries used up the 12 min); rerun with -Minutes 18.

| Scenario | Verdict | Numbers |
|---|---|---|
| S-naval (damage, cripple/sink) | PASS | N1 17/17 hits relayed; N2 17/17 hull drops; N3 mirror 433/441; N4 1/1 cripple/sink shown on guest within 2 s; N5 12/12 AI hits on guest; M1 2232/2232, M2 2201/2201 |
| S-board-real (boarding) | PASS | R1 host Boarded (08->18); R2 guest phase 1 after 0.01 s; R3 neither copy sank it in the window (agree, no sink observed) |
| S-sea-ai (enemy AI ships) | PASS | A2 bound share 1.00 over 48 lines, position error mean 0.02 m / p95 0.06 m over 3222 pairs; A3 0 guest-only hulls; A1 4.94 % jerky frames vs natural 15.29 % |
| S-crewdeck arm 1 (crew on deck) | PASS | N 67865, K1 0.9977 on deck, K2 p95 0.182 m, 0 crash contexts |

S-link L6 reported FALSE in every run; link_l6_reload excuses each stall as inside the other copy's pause (naval 8/8,
board 2/2, sea-ai 2/2, crewdeck 10/10).
