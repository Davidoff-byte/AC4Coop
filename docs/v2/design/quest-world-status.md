# Quest, world and status sync (2026-12-07)

The owner asked (2026-12-07) for quest, world and status sync. Where each stands, and the order of the next slices.

## Status (the players' own state)
- **Built:** `[Coop] PlayerStatus` (sync/status). Every copy sends its player's life, max life, dead, no player (loading)
  and a reload count, at 2 Hz and on change. It reads CSrvPlayerHealth (vt 0x0269BBF8, life +0x5C, max +0x5E; IDA:
  SetLife 0x0115ACC0 reads them through 0x01BFF520 and 0x01BFF530). `status::Partner()` exposes the partner's value.
- **Oracle:** S1 (`docs/v2/evidence/fixes-2026-12-07.md`, `tools/status_judge.py`).
- **Next uses, each behind its own flag:**
  - the partner's life on the PartnerMarker;
  - guards stop relaying hits to a dead or loading partner (v1 RespawnHitGraceMs did this on the receiving side);
  - S-link L6 excuses a stream stall while the partner reports no player.

## Quest (story missions)
Each copy runs its own save's mission chain (coop-model.md R-own-9: missions stay on the host).
- **Step 1, built:** `[Coop] MissionObserve` (sync/mission). It is a measurement only.
  - Each copy reads its mission with pure reads: MissionManager 0x02AC1E8C, the handle block at +0x0C (instance and u64
    ObjectID), and the first live objective at instance+0x20 (sub_67E760).
  - Each copy sends it to its peer and logs both sides.
  - Question it answers: do two copies on the same save report the same mission id and objective index?
- **Step 2, built (S2 PASS 2026-12-07):** the transitions, observed. An entry detour on the state setter 0x0072F370 `(obj, old, new)`, or on
  Complete 0x0072FD70, Fail 0x0725B70 and Restart 0x0725560. Each carries the u64 id. Every transition goes to the peer as
  a reliable event.
- **Step 3:** follow. The guest's copy enters the host's mission, objective and outcome. This needs:
  - the start path (MissionTransitionRequest 0x01E627C8 is a lead);
  - a decision by the owner on what the guest's save keeps.

  Not designed yet.

Open (from the recon, UNVERIFIED):
- what states 0-5 mean;
- which object type 0x0072F370 acts on;
- who calls the mission statechart 0x00731930, and on which thread.

## World
- **Done:**
  - time of day (WorldTime) and weather (WorldWeather);
  - wanted level (SharedNotoriety);
  - forts (Forts, FortCapture);
  - plunder (SharedRewards).
- **Not synced:**
  - collectables and chests: GcLCollectable vt 0x02716B00; collected is a statechart state, not a field;
  - viewpoints;
  - the map reveal.

  These are save progress. They come after quest step 2, so they reuse its event channel and its owner policy.
