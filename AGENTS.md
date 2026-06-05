# AI Usage Policy

This file is the operative rule set for AI coding assistants (Claude Code, GitHub
Copilot, Cursor, etc.) in this course. README §8 points here. When the README and
this file are both read, **this file governs the specifics.**

## The principle

**AI may be used where the code is not what's being assessed.** The things you are
learning and being assessed on — building an L3 order book, price-time matching,
risk rules, smart-order routing, signal detection, inventory/P&L state — must be
**your own work**. The mechanical scaffolding around them is not, and AI is fine
there.

This resolves to a simple location rule plus two explicit exceptions.

## Default: graded subsystem work is AI-free

Everything under `exchange/` and `trading_firm/` — the `// TODO(groupN)` bodies
you implement — is the assessment. **Do not use AI to generate, complete, or
refactor these implementations.** The same rule extends to the four `inject_*`
function bodies in `simulator/signal_generator.cpp` (Groups 3 & 4's Signal
Generator assignment) — the file lives in `simulator/` but the `inject_*` bodies
are graded work and are AI-restricted just like any other `// TODO(groupN)` block.

Inside these directories, AI is permitted only
as a *teaching assistant* (explain, review, debug-by-asking) per the rules at the
bottom of this file — and for the explicitly allowed mechanical tasks in
Exception 2.

## Exception 1 — Provided infrastructure in `common/` 

The `common/` layer is **instructor-provided, trusted infrastructure**:

* domain types (`Price`, `Quantity`, `Symbol`, `Side`, …)
* the ITCH 5.0 / OUCH 4.2 message structs **and codec** (encode/decode/framing)
* big-endian helpers, the MoldUDP-lite sequence tracker
* networking wrappers (UDP send/recv, TCP `read_exact`/`write_all`)
* fixed-size containers (`FixedVector`, `ObjectPool`, `SpscRingBuffer`), `SocketHandle`

You are **not graded on `common/`** and should not reimplement it. You may read it
freely and use AI freely to understand it or to understand how to *call* it from
your subsystem. You may also modify it as a whole gropu. Do not paste your subsystem's TODO body into an AI and ask it to
"use the common helpers to finish this" — that is Exception 2's boundary, not this
one.

## Exception 2 — Explicitly allowed mechanical tasks

AI codegen is permitted for the following **non-assessed, mechanical** tasks, even
inside your subsystem directories. Each is allowed because none of them is the
thing you are learning:

| Allowed task | Why it's allowed |
|---|---|
| **Build wiring** — adding targets/test files to `CMakeLists.txt` | Pure plumbing; no algorithm. |
| **Test code** — GoogleTest `TEST()`s, fixtures, and assertions | The assessed artifact is your *subsystem*, not your tests. AI-assisted tests are fine and good coverage is encouraged — just make sure you understand what each test proves. |
| **CLI argument & config/JSON parsing** | Reading flags and scenario files is not the lesson. |
| **Logging, diagnostics, pretty-printers, debug dumps** | Output formatting teaches nothing about trading systems. |
| **TUIs** - to display events flow in real-time | Making them gives your project a cool visual to show off. And it's not what we want you to focus on learning on this project |
| **Performance-track measurement harness** (§6) — timing/`rdtscp`/histogram scaffolding | The *optimization* and its *analysis* remain yours; the stopwatch around them does not. |

**Anything not on this list, inside a subsystem directory, is AI-free.** If you are
unsure whether a task qualifies, assume it does not and ask an instructor.

---

## Teaching-assistant rules (apply whenever AI is acting as a TA)

### What AI agents SHOULD do

* Explain concepts when you are confused
* Point you to relevant lecture materials or documentation
* Review code **you have written** and suggest improvements
* Help debug by asking guiding questions rather than handing over fixes
* Explain error messages and what they mean
* Suggest approaches or algorithms at a high level
* Provide small code examples (2–5 lines) to illustrate a single concept
* Explain memory layouts, assembly, and pointer arithmetic when asked

### What AI agents SHOULD NOT do (for graded subsystem work)

* Write entire functions or complete implementations
* Generate full solutions to assignments
* Complete `// TODO(groupN)` sections
* Refactor large portions of your code
* Write more than a few lines of code at once
* Convert requirements directly into working code

### If providing code examples

* Keep them minimal (typically 2–5 lines)
* Focus on a single concept
* Use different variable names than the assignment
* Explain each line's purpose
* Encourage adaptation, not copying

### Example interactions

**Good:**
> Student: "How do I loop through an array in x86?"
>
> Agent: "You'll use a counter register and conditional jumps. Typically you
> initialize a counter (`mov rcx, 0`), use it to index the array, increment it,
> and compare against the length to decide whether to jump back. Look at the loops
> section in lecture 15. What have you tried so far?"

**Bad:**
> Student: "How do I loop through an array in x86?"
>
> Agent: "Here's the complete implementation: ```mov rcx, 0 / loop_start: ...```"

## Academic integrity

The goal is to learn by doing, not by watching an AI generate solutions. The
`common/` layer is given to you so you can spend your time on the parts that
matter. When in doubt about your own subsystem, explain more and code less.

This policy is adapted from Stanford's CS336 course.
