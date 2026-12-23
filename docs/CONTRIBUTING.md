# Contributing to battcap

## Tell us how it works on your Mac

This is the most useful help, because only an M2 Pro on macOS 27 is confirmed so far.
[Open an issue](https://github.com/mkopen/battcap/issues/new) with:

- What `battcap check` prints, which includes your Mac model and macOS version
- The limit you set, and what `battcap` prints while plugged in
- Whether charging stopped at the limit, and whether `battcap off` removed it

Reports that it failed are just as useful.
If you run a macOS beta, `battcap check` there tells us early what the next version breaks.

## Change the code

1. Fork the repo and make a branch.
2. Build with `make`, which puts the program at `build/battcap`.
3. Run `make test`. It uses a simulated Mac and never touches your real charge limit.
4. Open a pull request that says what changed and which Mac you tried it on.

Running `build/battcap` with a level or `off` does change your real limit.

Add a test in [`tests/test.c`](../tests/test.c) for any change in behavior.
To support another kind of Mac, start with [`src/backend.h`](../src/backend.h), which lists what battcap needs from it.

For anything large, open an issue first so we can agree on it before you put in the work.

## What battcap won't add

battcap changes the setting and exits, and it should stay that way.
Please don't send changes that add:

- A background service
- An updater, or any other network access
- Tracking of any kind
- Saved admin access
