# Credits

## This project

All gameplay behaviour in this repository - the host-authoritative entity sync, the player puppet, the
combat/kill path (engine-native death via `CSrvNPCHealth::SetLife`, the combat is-alive service flag,
corpse handling), the guest->host kill/damage relay, identity via `HandleContainer::m_ObjectID`, the
swim/locomotion driving, the decompilation audit and the planning documents - is original work by
Davidoff-byte.

## Kamzik123: research the SDK builds on

The co-op SDK (`v2/sdk`, `docs/v2/sdk/README.md`) uses the following work by Kamzik123. Each item was checked in IDA
against `AC4BFSP.exe` 1.08 before use.

- The AI-context entry points `AIActor::EnterContext` (0x0052DFF0), `AIActor::ExitCurrentContext` (0x0052C330) and
  `AIActor::GetCurrentContextID` (0x0052C2E0) come from
  [AC4BFCommunityPatches](https://github.com/Kamzik123/AC4BFCommunityPatches) and are used with permission
  (`v2/engine/deadctx.h`, `v2/engine/npc.cpp`, `sdk::ai`).
- The custom-class route in AC4BFCommunityPatches (`CustomClasses.cpp`, `ClassManager::AddClass`) guided the entity and
  component study (`docs/v2/re/entity-component-tick.md` §2).
- His advice to drive co-op bodies through the engine's own movement started the movement SDK (`sdk::drive::nav`,
  `docs/v2/design/nav-replica.md`).
- His advice to add custom co-op classes into the game instead of hooking existing code is what the co-op classes
  build (`sdk::coop`, `v2/engine/coopclass.h`, `docs/v2/re/coop-classes.md`).

## Initial framework: replaced

The repository started from the initial commit of Kamzik123/AC4Coop (project skeleton, `Hook`/`HookMath`
helpers, `Scimitar` class declarations). That skeleton has now been **fully replaced**: every file under
`src/`, plus the project files, has been independently rewritten, with the layouts, virtual slots and
entry points re-derived from our own decompilation of `AC4BFSP.exe`. `git diff <initial commit> -- src/`
leaves no untouched file. The per-file record is in `docs/MIGRATION-OFF-UPSTREAM.md`.

The upstream commit remains in `git log` as history and nothing else; no upstream text is present in the
working tree.

No license file was present in the upstream repository. Because no upstream code remains in the tree, the
current sources are not redistributed under their terms; the upstream history is retained only for
provenance. The engine offsets and behaviour notes are facts about the game binary, established by
reverse engineering for interoperability.
