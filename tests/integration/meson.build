# Integration tests: each scenario in tests/integration/<area>.sh is its own
# meson test, run in a private runtime directory (so they run in parallel).
# MW_APPS_PREFIX and MW_SRC are passed through from the caller's environment;
# the motif, nedit and clients tests that need them skip without them.

integration_env = environment()
integration_env.set('MW_BUILD', meson.project_build_root())
integration_env.set('MW_SRCROOT', meson.project_source_root())

# [area script, suite, timeout in seconds, [test names]]
integration_tests = [
  ['differential', 'unit', 60, ['offline', 'display', 'extensions', 'core-extra', 'xkb', 'core-more']],
  ['xlib', 'integration', 30, ['draw', 'session', 'xembed', 'csd']],
  ['clipboard', 'integration', 30, ['clip-x-to-wl', 'clip-incr', 'clip-wl-to-x',
   'clip-stale-owner', 'clip-png-wl-to-x', 'clip-png-x-to-wl',
   'primary-png-wl-to-x', 'primary-text-x-to-wl']],
  ['dnd', 'integration', 30, ['xdnd-wl-to-x', 'xdnd-x-to-wl']],
  ['extensions', 'integration', 30, ['xext', 'composite',
   'xft-render', 'xinerama', 'render-extra', 'xft']],
  ['input', 'integration', 30, ['xi2-touch', 'xi2-events', 'xim',
   'xim-position', 'wheel', 'repeat', 'global-pointer']],
  ['menus', 'integration', 30, ['popup', 'popup-remap', 'popup-dismiss', 'popup-paint']],
  ['motif', 'motif', 60, ['xm-hello', 'xm-filesel', 'xm-menubar', 'xm-resize',
   'xm-flow', 'xm-msg', 'xm-kbd', 'xm-backspace', 'xm-dnd']],
  ['nedit', 'nedit', 60, ['nedit-cursor', 'nedit-dragselect', 'nedit-ctrl-keys',
   'nedit-cutpaste', 'nedit-clip-to-wl', 'nedit-paste-wl', 'nedit-undo']],
  ['clients', 'clients', 60, ['xev', 'xdpyinfo', 'xinput', 'setxkbmap', 'xt',
   'xv']],
  ['clients', 'clients', 300, ['x11-clients']],
]

foreach group : integration_tests
  script = find_program(group[0] + '.sh')
  foreach name : group[3]
    test(name, script, args: [name], env: integration_env,
      suite: group[1], timeout: group[2])
  endforeach
endforeach
