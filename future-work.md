# Future work: proof coverage

Open limitations of `--proof-coverage`, found on the examples of the removable-lines study
(`../used_tests/novtestsall`). Each item says what goes wrong and what could fix it.

## Open issues

- **Constant propagation is off.** Proof coverage needs it off (see below), but CBMC depends on
  it: some tests time out where plain CBMC needs under a second (#70/#71 `howerj/q`), and
  library models can lose precision (`ccard-lib` `register_set_get_and_set_small`: plain CBMC
  proves it, proof coverage reports a violated assert; not yet explained).
- **Library calls are not credited.** Steps inside library code have no user line, so the call
  line is never covered; `strcpy`, `strncpy`, `realloc` etc. still use CBMC's models. Only
  `memcpy`/`memmove`/`memset` (rewritten into assignments) and `malloc`/`free` (under
  `--memory-restrict`) are handled.
  *Fix:* soft library steps credited to the call line, as `--memory-restrict` does.
- **Pointer comparison and byte copies make formulas larger.** On 51 study snippets (180 s), 6
  time out that finished before: `heatshrink_decoder_reset`, `vec_compact_` (pointer
  comparison), `bipbuf_offer` (memcpy rewrite), `heatshrink_encoder_sink`, `lwrb_read_ex`,
  `isotp_send_single_frame` (both together). `--proof-coverage-max-targets 0` and
  `--proof-coverage-keep-library-calls` switch the two off.
  *Fix:* no pointer comparison for the byte accesses the rewrite creates; unroll byte copies of
  constant size; compare only pointers set up in user code.
- **No pointer comparison for objects without a fixed size** (e.g. `void`/byte accesses in
  library models), because CBMC cannot lower byte updates of an unknown object. Pointers used
  only there are not credited.
- **Byte-loop copies need a large enough `--unwind`** (one iteration per byte).
- **`static` local array initialisers are never coverable.** CBMC initialises them in its
  start-up code (`__CPROVER_initialize`), not on their own line (e.g. the CRC table of
  `MODBUS_CRC16_v4`).

## MC/DC (`--proof-coverage-mcdc`)

- **Concrete inputs only.** With nondeterministic inputs the test has several runs and MC/DC stops.
  *Fix (cheap):* fix every nondeterministic value to one solution and report MC/DC for that run;
  repeat with other values to combine several runs.
- **Same cost as proof coverage**, so its timeouts apply (MC/DC itself adds about 6–8 %).

## `--memory-restrict`

Makes CBMC's leak, double-free and use-after-free checks proof obligations, so needed `free`
calls are covered.

- **`malloc` lines are always covered**, because switching off `malloc`'s leak bookkeeping makes
  the leak check fail. *Fix:* a switched-off call means "the call did not happen" (keep the old
  values), one switch per call.
- **Tests that leak on purpose get no proof** (the leak check fails). *Fix:* skip the leak check
  per allocation or test, or report coverage for the user asserts alone.
- **More solver work:** `malloc`/`free` bodies add soft constraints (e.g. 3 → 13 in
  `memory-restrict-ok`). *Fix:* one switch per library call instead of one per step.
- **Only the malloc family is tracked;** pools and arenas with a user buffer are invisible.
- **One allocation tracked at a time** (CBMC picks one nondeterministically): sound, but a
  counterexample shows only one object.

## Constant propagation in proof coverage

**Why it is off.** CBMC propagates constants during symbolic execution, before the formula
exists. If `x = 5;` is propagated into `assert(x > 0)`, the assert becomes `true`, the
assignment drops out of the formula and the line looks removable although the proof used it.
(`proofcov.py` simplifies inside z3, which keeps track of the assumption literals.)

**Example #70/#71 `test_matrix`:** plain CBMC proves all 13 asserts by simplification in under
1 s; proof coverage does not finish symbolic execution in 600 s (the loops have no known bounds).

**Options** (does it keep the definition, a minimal set of assignments and merges that proves
the assert?):

1. **One CBMC run per line, propagation on (yes).** Make the line nondeterministic; if the proof
   still holds, keep it so and try the next line.
   Pros: truly minimal, fast checks (#70: under 1 s each), a counterexample per needed line,
   any solver. Cons: one run per line (hours for heavy cases; group testing and parallel runs
   help); "remove" must be defined per statement kind (conditions, calls, returns, merges); per
   line, not per SSA instance; a check can still blow up (timeout = needed); unwinding failures
   count as proof failures; order-dependent.
2. **Propagation fixes loop counts and pointer targets only (partly).** Answers "the program as
   it ran"; safe only if exceeding the bounds is a proof obligation.
3. **Propagation for control flow, those lines counted as needed (no).** Safe but not minimal.
4. **Track the lines behind every propagated value (no).** A dependency slice, not a minimal
   core.
5. **MiniSat preprocessing with the activation literals frozen (yes).** Cheap, but does not help
   #70, which blows up before the solver.

**Hybrid, using option 1 only where needed:**

- *Step A:* propagate every assignment outside the measured function (harness, other functions,
  library); no credit is lost because those lines are not measured. Needs propagation decided
  per assignment instead of globally. May not be enough for #70, whose loop bounds are measured
  lines.
- *Step B:* option 1 for a small set R of measured lines that make symex blow up: first normal
  mode with R hard and propagated (minimal set S_out), then option 1 over R with S_out kept
  (S_R). S_out ∪ S_R is minimal, since removing R lines only makes the proof harder.
- *Choosing R:* from a quick run with propagation (assignments used for loop conditions or
  pointer targets), by an option (`--proof-coverage-exact-lines q.c:1286-1288`), or only when
  the normal mode times out.
- *Order:* step A first, then step B.
