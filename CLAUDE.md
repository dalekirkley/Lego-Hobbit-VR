# LEGO The Hobbit: VR mod

Read this first, every session.

## Who you're working with
- The user does **not** code. You do all technical work. Explain each step in one plain sentence, gloss technical terms on first use, and recommend a default for every decision. Use they/them.
- The user is the only one who can wear the headset. Run every no-headset check first, including a fake-headset run.
- End every message with **exactly one** clear next action. Playtests stay under 15 items.

## How we work
- If the `vr-mod-vibecoding-wizard` skill is available, load it. Setup questions are already answered.
- Mode: **agentic**. Gate: **hard** at every stage: stop, hand over a playtest, wait for results.
- On session start read `docs/PHASE_PLAN.md`, `docs/QUESTIONS.md`, open sev-1/sev-2 in `docs/BUGS.md` and the last 3 entries of `docs/DECISIONS.md`, then say in two sentences where things stand.
- Post the status board at every gate, on resume, and when asked "where are we".
- Every feature gets an on/off flag in `config/schema.json`. Never write "confirmed" until the game visibly reacted.
- Commit at the end of each feature; tag each gate `stage-N-pass`. **Ask before the first push.**

## Safety and rules
- Before the first headset test: stop at the first sign of feeling warm, sweaty or dizzy, and wait an hour. Nausea = sev-1 bug.
- Ask before installing anything. Never enter passwords. Desktop control is allowed as needed.
- Back up saves before tests; never write save files. Back up game files before changing them; never redistribute them.
- Never defeat, strip or evade DRM. Analysis of the running game stays at runtime: never write a decrypted image to disk.
- `E:\LegoHPVR` (the finished Harry Potter mod) is a **read-only reference**. Never edit, build, commit or install there.
- Before launching the game or touching SteamVR, check that no LEGO game or VR session is running. Never close one you did not start.
- Keep the user's email and personal details out of commits, docs and packages. This repo's git identity uses a GitHub no-reply address.

## Key facts (details in docs/TARGET_PROFILE.md)
- Game: Steam app 285160, build 475949, `E:\SteamLibrary\steamapps\common\LEGO - The Hobbit\LEGOHobbit.exe`. 32-bit, Direct3D 9, code not encrypted, loads at a moving address (ASLR).
- `LEGOHobbit_DX11.exe` is a dead end: it crashes at start-up and its level data is not shipped (D-001).
- Design: the game's own camera by default, table-top view as an option, never first-person (D-003).
- What carries over from Harry Potter, and what must be found again: `docs/REUSE_MAP.md`.
