# Contributing to HOM32

This page covers building, testing, the rules a change must pass, and how to send it.

## Build and run

[docs/getting-started.md](docs/getting-started.md) has the prerequisites for macOS, Linux and Windows. In short:

```bash
bin/hom32 doctor                       # what's missing, with the command to fix each
bin/hom32 sim                          # the hub in the simulator, with made-up Zigbee devices
bin/hom32-board flash                  # build and flash a board (ESP-IDF 5.5.2)
```

## Test before you send

No workflows run in this repository, so run the checks on your own computer before you open a pull request:

```bash
bin/hom32 check --quick                # the lint, and the hub's scenarios on its board's glass (about a minute)
bin/hom32 check                        # the same, and the harness's tests for the three boards, side by side
make -C tools/host BOARD=waveshare-c6-amoled-2.16 asan    # every scenario under AddressSanitizer
```

`make test` must pass for any change under `components/figos/`, `tools/host/` or `main/`. A change that touches the
board layer or anything the simulator can't show (timing, the panel, the radio, the sensors) also needs a run on a
board; say in the pull request which board and what you checked.

### Goldens

Each scenario's shots are compared with reference images (goldens). Update them only when the change to what is drawn
is intended:

```bash
cd tools/host && make update-goldens    # the OS's goldens
```

Look at the new images before committing them, and say in the commit which screens changed and why.

## The rules

- **The hub's screens** follow the rules in [AGENTS.md](AGENTS.md). `bin/hom32 check` enforces most of them: colours only from
  the theme, text only in type roles, nothing that blocks, every bottom button an EdgeButton. They know devices only through
  `fig_things.h`.
- **What comes over the radio is untrusted.** Check every length in a frame before reading it.
- **The OS** (`components/figos/`): keep the public API in `components/figos/include/` and everything else private.
  Every public name starts with `fig_` or `FIG_`. A change to the API says so in AGENTS.md in the same commit.
- **Memory** is scarce on the board (about 150 KB free with Zigbee and Wi-Fi up, and no PSRAM). Make a buffer when its page
  opens and free it once the page has left. `make test` budgets the static RAM.
- **Board facts** go in the board's profile (`tools/figos/profiles/*.json`), with what was checked on the board and
  how. `make test` checks the firmware's constants against the profiles.
- **Documentation** says what is true now, in plain sentences.

## Commits and pull requests

- One change per commit. The subject names the area and says what changed, for example
  `Zigbee: a bulb switched off at the wall is asked every five minutes`.
- Explain in the body why, and what you ran to check it.
- No workflows run in this repository. The test is the run on your computer (`make test`, `bin/hom32 check`).
- There are no published releases yet. `tools/board/make-release.py` builds a release folder from your own build.
- Don't add a workflow. Ask in an issue first if a change needs one.

## Licence

HOM32 is under the Apache License 2.0 (`LICENSE`). By sending a contribution you agree that it is licensed under the
same licence, as section 5 of the licence says. No contributor licence agreement or sign-off line is needed.
Third-party code must have a licence compatible with Apache-2.0, and goes in `NOTICE` with its licence file.

## Security

Report vulnerabilities privately, not in a public issue: see [SECURITY.md](SECURITY.md).
