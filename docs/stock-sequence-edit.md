# Stock Finger and Pattern edits · owner proposal

[Issue 294](https://github.com/LaP0573/open-field/issues/294#issuecomment-7952083389)
asks the base, the extension shared by all packs, to own one reversible working
edit. A pack is a client extension. The proposed interface is exercised on a
host. The current base has no stock sequence owner that can implement it.
This change adds a portable policy and isolated tests only. No new mark is
advertised and no card, symbol, loader, release file or device file changes.

## Operation

The host types are in `tools/tests/host/stock_sequence_edit.h`. A pack sees
only a typed port with read, submit and status. The base knows which card
made the call. The card is the pack's registered identity. The pack cannot
choose a different identity through the port. A target always includes an
instrument (synth or drum) and an editor (Finger or Pattern). There is no
implicit current target and no operation for Endless.

1. Ask for an owned snapshot only after the named stock editor has been
   opened and is visible on the right instrument. No editor data or token
   is read before this gate. The owner must guarantee a coherent view and
   a settled saved projection. Refuse motion, winding, held or sequenced
   notes, playing, recording, an edit or save in progress and disk mode.
2. Submit a complete value and its token. The token binds instrument, editor,
   boot, context, revision and kit. A screen transition, kit or assignment
   change, or stock hand edit must invalidate stale work. Validate before
   queueing. Copy the whole input, issue a numbered ticket and hold one
   request per target. A no-op does not start a save or consume Undo.
3. On a serialized owner turn recheck eligibility and pin the first original
   on durable base-owned storage before any swap. A provisional reservation
   cannot silently become a later hand edit's baseline. Refused first rolls
   retire it where safe. If disk access is lost, retain it for reconciliation.
   Uncertain outcomes block further requests in that lane. Later rolls keep
   the same confirmed original until a deliberate Keep or Restore.
4. Recheck after storage work and under owner exclusion at the swap. Apply
   the whole checked value and request the unit's own save. Poll for separate
   confirmation. A notification alone only wakes a worker. It does not prove
   that the working and saved projections agree. Do not write the unit's
   settings file directly. A known pre-commit failure must preserve both
   projections. On a missed acknowledgement preserve the original, stop
   editing and reconcile the current revision before proceeding.
5. Restore uses that original even after a hand edit and a restart. It is
   explicit because it discards work since the first roll on this target.
   Only release protection after confirming both copies. Keep checks the
   current context and saved projection, then releases protection without a
   sequence write. Another card cannot Keep or Restore this card's take.
   A second Restore after a completed Restore reports no history. This is
   one protected original per target. It does not touch tape Undo.

Recovery cannot infer publication by comparing the notes. A hand edit can
produce exactly the proposed notes after a refusal. The test saver stores
a per-target publication counter alongside the synthetic settings in one
atomic record. Only a successful owner publication advances it. This lets
the test distinguish a refused swap from a committed swap with a lost
acknowledgement, even after a hand edit and restart. The counter models
evidence required from the owner. It is **not** a proposed stock settings
field. If the owner cannot resolve that ambiguity, keep the original and
refuse automatic recovery.

## Accepted host subset

Finger has 14 lengths from 1 to 32 and two positions in each of 32 steps per
slot. A captured rest is -1, with velocity 0 through 127 where present. An
absent velocity column is preserved as absent and unused scratch is zero.
New values supply velocities. A hit must precede its slot length, have
velocity 1 through 127 and use note 53 through 76 on drum. The synthetic
synth exercise uses 0 through 127. Undo accepts the valid captured original,
including dormant cells outside the stricter incoming subset.

Pattern uses version 2 and 16 rows of 24 editable lanes. Start is 0 through
15. Length is 1 through 16 minus start. Zero is silent and 1 through 127 is
a hit. Check all 384 cells. Replacements preserve the window and hidden rows.
The lane count does not specify simultaneous audio voices. These are proposed
input shapes. Confirm native representation on both hosts before binding.
Reject unsupported shapes and validate full spans, counts and numeric ranges
before narrowing external input. Never interpret these C++ values as an
on-disk layout or an existing ABI.

## Missing integration

[Level 5](level-5.md) registers custom sequencers and enumerates other packs.
A pack page, a screen image or the currently selected instrument cannot
certify ownership of an initialized stock editor. [Tape state](base.md#base-71-the-tapes-place-and-a-capture)
can be a preflight check but spans sequential reads. [Tape writes](base.md#base-72-a-write-into-a-tape-track)
illustrate acceptance and later completion. Their Undo is tape-specific.
The documented saver notification in [firmware interfaces](firmware-interfaces.md)
describes the tape saver. It does not supply the sequencer settings owner
or a durable completion signal. Pack file replacement also lacks a documented
power-loss acknowledgement for this transaction.

We need the maintainer to confirm the following integration points.

- A supported, per-target opened-once and currently visible editor signal,
  coherent snapshot, stable content identity and invalidation on changes.
- The serialized turn allowed to check notes, recording and transport under
  exclusion, perform a whole-value swap, roll back a known failure, and
  request the correct unit saver with a verifiable completion and readback.
- A base-owned protected record with exclusive creation, power-loss ordering,
  corruption handling, stable identity across boots and explicit recovery.
  The Linux store here is a disposable test double only.
- A discoverable action while that editor stays visible. Preserve the
  64-byte card and existing symbols and add a dedicated capability mark
  only when all of this is qualified. A missing provider must refuse.

## Reproduction and acceptance

On Linux with a C++17 compiler, run from the root

```sh
python3 -I -B -m unittest discover -s tools/tests -p test_stock_sequence.py -v
```

The fixture compares every synthetic settings field after each swap. The
expected differences are confined to one named sequence. After Restore the
complete original matches. It exercises both instruments and both editors,
ten rolls, manual edits, cold and immediate Restore, Keep, refusal and
interrupted storage. The process exits demonstrate host filesystem behavior.
The test files contain no actual saved settings, stock captures or device code.

Before enabling a native capability, repeat that matrix on an emulated unit.
Include the unopened screen, a wrong target, invalid notes, playing, recording
and disk mode. Compare actual settings before and after each step, require
only the intended sequence to differ and no differences after Restore. Verify
no side effects on sound, kit, tape, transport or other sequencers. Also test
a power interruption between protection, apply, save and release. That native
matrix is outstanding.
