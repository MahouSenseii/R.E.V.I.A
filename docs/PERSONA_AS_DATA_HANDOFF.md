# Persona-as-data branch: handoff

Written 21 December 2026 for whoever continues this work, human or agent. Branch
`persona-as-data`, based on `main` at `dc9e8c1`. Nothing here is merged into `main`.

The last CI run on this branch before this note,
[50808989783](https://github.com/MahouSenseii/R.E.V.I.A/actions/runs/50808989783) on
`26dea44`, passed all six jobs (161 tests). The desktop Decisions table has compiled and
passed the desktop suites, but nobody has looked at it on screen yet.

## The goal

Revia should be a companion whose personality is authored in a profile, so the same
application can run a butler, a sci-fi ship's computer or Revia herself. The owner wants
less behaviour fixed in C++ and more decided by the model, on the owner's own PC, on
Windows and Linux, with a review screen showing what the gates did.

Agreed order of work:

1. Persona as data. Done on this branch, apart from the items under "Still hard-coded".
2. She decides what to remember. Started: the `remember` tool and the decision journal.
3. Emotion shapes delivery (reply length, sampling, voice style), not only wording.
4. Tune latency for the owner's PC, time to first audio first.

## What this branch changes

| Area | Change | Where |
|---|---|---|
| Reply reviewer | Persona-neutral template filled from the active profile | `Private/Agents/replyReviewPrompt.cpp` |
| Profile fields | `age`, `presentsAsChild`, `reviewerAllowances` | `Public/Core/profile.h`, `configManager.cpp` |
| Age rule | Fixed host rule appended to every system prompt | `Private/Identity/personaIdentity.cpp`, `promptBuilder.cpp` |
| Child presentation | Decisive markers plus a weighted score, with reasons | `AssessChildPresentation` in `personaIdentity.cpp` |
| Model-facing prompts | Memory selector, self-opinion judge, planners, deliberation, proactive openings use the profile's name | `llamaCppService.cpp`, `conversationRuntime.cpp`, `goalPlanner.cpp` |
| Active persona name | Published by the session, read by parsers and guidance | `Private/Identity/activePersona.cpp` |
| `remember` tool | The model chooses to save one fact; the host checks wording and owner | `chosenMemory.cpp`, `toolRegistry.cpp`, `conversationRuntime.cpp` |
| Decision journal | Local JSONL record of memory verdicts | `Private/Diagnostics/decisionJournal.cpp` |
| Decisions screen | Table in the Memory tab with filter, archive toggle and flag | `Desktop/decisionReviewPanel.cpp` |

New tests: `ReviaPersonaIdentityTests`, `ReviaChosenMemoryTests`, `ReviaDecisionJournalTests`.

## Decisions that are settled

- **The romance lock fails closed.** Romantic and sexual content is closed unless the
  profile declares an age of eighteen or more and the character is not written as a
  child. A declared adult age never unlocks a character presented as a child. Explicit
  markers lock on their own; the weighted score only handles softer words. The owner
  asked for scores wherever a check sits in a grey area, and that is the pattern to
  follow, but the decisive tier is not to be loosened.
- **The fixed rule is host text.** It is appended after the authored prompt so a profile
  cannot remove it.
- **Refused content is never written to the journal.** The journal runs the
  sensitive-content check itself and withholds text even when a caller mislabels it.
- **Retention.** Thirty days in the normal view, six months kept, and a flagged record
  stays in the normal view for the six months.
- **The automatic memory selector still runs** beside the `remember` tool. Remove it only
  when the journal shows she saves as well without it.

## Things to know before changing this code

- **Revia has no `age` in `Config/Profiles/revia.json`,** so she is locked, as the old
  reviewer treated her. The owner chooses the number.
- **The two Revia files disagree.** `Config/Profiles/revia.json` says adult;
  `Config/CompanionSeeds/revia.json` says "young" and "childlike", so the seed is locked
  whatever age it is given.
- **The active persona name is process-wide state.** It was chosen over threading a name
  through dozens of signatures. It assumes one active profile per process. In
  `Revia.Foundation`, which runs many suites in one process, an earlier suite changes the
  name, so tests must compare against `ActivePersonaName()`, not the literal "Revia".
- **Old "revia" literals remain in parser lists on purpose,** beside the active name, so
  nothing that worked before stops working.
- **`ReviaProcessExecutionTests` failed once** on this branch ("Cancellation did not
  interrupt the running process", 7 s) and passed on the runs either side. It looks like
  a timing flake unrelated to this work; that has not been proven.

## Still hard-coded

- Quoted-speech detection matches "Revia said" by name in its patterns
  (`Private/Core/speechAttribution.cpp`); "you said" works for any persona.
- The public web-demo persona in `ConversationRuntime::PublicGuestProfile()` is a fixed,
  reviewed Revia. Leaving it fixed is deliberate.
- Status and error messages name the application ("Revia is not ready yet").

## Next steps

1. Look at the Decisions table on screen. Two tables share the Memory tab; if that is
   cramped, give Decisions its own tab.
2. A refused `remember` call appears on the next refresh, not at once, because no
   component status is published for it.
3. Extend the journal's `kind` beyond `memory`: replies the filter changed or replaced,
   then errors and warnings. The owner wants to see what was filtered.
4. Research findings are saved by a fixed rule (cited means saved). Let her choose.
5. Add a Linux job that builds the core and runs the tests. Today only the relay and one
   storage test run on Linux, and `Private/Windows`, the SAPI fallback voice and the
   PowerShell setup scripts are Windows-only.

## Reported by the owner after the first run

- **Panels open as separate windows.** By design today; the owner wants them docked in
  the main window. See [Docked panels: specification](DOCKED_PANELS_SPEC.md).
- **The Revia Bright voice was not used.** Not a code fault: the folder the app ran from
  had no `ThirdParty/QwenTTS`, so the voice service could not start and speech fell back
  to Windows SAPI. `Tools/InstallQwenTTS.ps1` installs it; `ThirdParty/whisper` and the
  memory reranker were missing from that folder too.
- **A desktop profile save erased `reviewerAllowances`,** and would have erased `age`.
  Fixed in `51e374b`: those fields are only ever written by a save, never cleared.

## Building and testing

```powershell
.\Tools\Build.ps1              # debug build and the full CTest suite
.\Tools\Build.ps1 -SkipTests   # build only
```

A cold CI build takes about an hour; an incremental one about twenty minutes. A new
CTest target must be added to both `CMakeLists.txt` and
`Tools/Build/ctest-windows-expected.txt`.
