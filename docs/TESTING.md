# Testing

```sh
meson test -C build                       # everything that can run here
meson test -C build --suite integration   # one suite
meson test -C build popup-remap           # one test
scripts/run-tests.sh                      # build, install, then meson test
```

Every test runs against its own private headless compositor
(`tools/headless-compositor.c`), never the desktop session's, so no display is
needed and the tests run in parallel. The suites:

| Suite | What | Needs |
|---|---|---|
| `unit` | the C test programs (TAP: each check is reported) | |
| `abi` | each library's exports match `tests/abi/*.symbols`, and differ from the Xorg library's (`tests/abi/xorg/`) only by the listed gaps | |
| `integration` | scenarios with scripted input, pixel checks and Wayland peers (`tests/integration/*.sh`) | Python 3 + Pillow for the pixel checks |
| `motif` | real Open Motif programs | `MW_APPS_PREFIX`: libXt + Motif built against the shim (`scripts/build-stack.sh`) |
| `nedit` | NEdit end to end | NEdit built under `MW_SRC` |
| `clients` | real X clients (xev, xdpyinfo, xterm, ...) and the client matrix | the clients installed |

A test whose requirements are missing is skipped, not failed. An export change
is deliberate only when the symbol lists are regenerated with
`MW_UPDATE_EXPORTS=1 meson test -C build --suite abi` and the diff committed;
that also rewrites the `tests/abi/xorg/*.gaps` lists of Xorg exports not yet
provided.

Continuous integration (`.github/workflows/ci.yml`) runs `scripts/ci.sh` in an
Arch Linux container: gcc and clang builds, a sanitizer build, a coverage
report and, nightly, the Motif suite on a freshly built stack. The same jobs
run locally:

```sh
podman run --rm -v "$PWD:/src:Z" -w /src archlinux:latest \
    bash -c 'scripts/ci.sh deps && scripts/ci.sh test gcc'
```

Writing a test: a C program includes `tests/harness.h` (`CHECK`, `NOTE`,
`return mw_test_done();`) and is registered in `meson.build`; a scenario is a
`t_<name>` function in a `tests/integration/<area>.sh` file, listed in
`tests/integration/meson.build`; pixel checks go in `tests/pixcheck.py`.
Synchronise on events, not time: compositor `--input` scripts wait for the
client (`wait popup`, `wait nopopup`, `wait mapped`, ...) and can `mark` a
point that a shell script waits for with `wait_for_line`; peers print a
readiness line; C clients block with `mw_test_wait()` (`tests/mw_wait.h`).
`headless-compositor --help` lists the commands and options.

There is no drop-in conformance suite for an in-process `libX11`: the X Test
Suite exercises the X wire protocol (which this shim does not speak), and libX11
ships no tests of its own. The effective substitute is to run real, widely used
X clients and see what they need:

```sh
scripts/run-x11-clients.sh        # or a subset: ... xterm xclock
```

