project('xlib-wayland', 'c',
  version: '0.1.0',
  license: 'MIT',
  meson_version: '>=0.60',
  default_options: ['c_std=gnu11', 'warning_level=2', 'buildtype=release'])

cc = meson.get_compiler('c')

wl_dep      = dependency('wayland-client')
wcursor_dep = dependency('wayland-cursor')
xkb_dep     = dependency('xkbcommon')
cairo_dep   = dependency('cairo')
ft_dep      = dependency('freetype2')
fc_dep      = dependency('fontconfig')
pixman_dep  = dependency('pixman-1')
protos_dep  = dependency('wayland-protocols', version: '>=1.49')
threads_dep = dependency('threads')
xrender_dep = dependency('xrender')
xcb_dep     = dependency('xcb')
m_dep       = cc.find_library('m', required: false)

# The shim compiles against the system's X11 headers (it installs none of its
# own) but must never link the libraries it replaces, so take only their
# compile flags.  Declaring them makes a missing header a configure error.
x_headers = []
foreach h : ['x11', 'x11-xcb', 'xau', 'xext', 'xfixes', 'xdamage', 'xcomposite',
             'xinerama', 'xrandr', 'xcursor', 'xft', 'xi', 'xproto']
  x_headers += dependency(h).partial_dependency(compile_args: true,
                                                includes: true)
endforeach

wl_scan = find_program('wayland-scanner')
proto_dir = protos_dep.get_variable(pkgconfig: 'pkgdatadir')
xdg_xml  = proto_dir / 'stable/xdg-shell/xdg-shell.xml'
deco_xml = proto_dir / 'unstable/xdg-decoration/xdg-decoration-unstable-v1.xml'
viewp_xml = proto_dir / 'stable/viewporter/viewporter.xml'
textinput_xml = proto_dir / 'unstable/text-input/text-input-unstable-v3.xml'
primary_xml = proto_dir / 'unstable/primary-selection/primary-selection-unstable-v1.xml'
activation_xml = proto_dir / 'staging/xdg-activation/xdg-activation-v1.xml'
warp_xml = proto_dir / 'staging/pointer-warp/pointer-warp-v1.xml'
# ext-input-observation-v1: a draft (wayland-protocols MR !335) that reports the
# pointer position relative to a surface, even outside it. Vendored because it
# is not in wayland-protocols yet.
observation_xml = 'protocols/ext-input-observation-v1.xml'

client_proto_specs = [
  ['xdg-shell', xdg_xml,
   'xdg-shell-client-protocol.h', 'xdg-shell-protocol.c'],
  ['xdg-decoration', deco_xml,
   'xdg-decoration-client-protocol.h', 'xdg-decoration-protocol.c'],
  ['viewporter', viewp_xml,
   'viewporter-client-protocol.h', 'viewporter-protocol.c'],
  # zwp_text_input_v3: Wayland input-method protocol bridged by XIM (xim.c).
  ['text-input', textinput_xml,
   'text-input-unstable-v3-client-protocol.h', 'text-input-protocol.c'],
  # PRIMARY selection bridged in clipboard.c.
  ['primary-selection', primary_xml,
   'primary-selection-unstable-v1-client-protocol.h', 'primary-selection-protocol.c'],
]

client_proto_headers = []
client_proto_sources = []
foreach p : client_proto_specs
  client_proto_headers += custom_target(p[0] + '-client-header',
    input: p[1], output: p[2],
    command: [wl_scan, 'client-header', '@INPUT@', '@OUTPUT@'])
  client_proto_sources += custom_target(p[0] + '-client-code',
    input: p[1], output: p[3],
    command: [wl_scan, 'private-code', '@INPUT@', '@OUTPUT@'])
endforeach
client_protos = client_proto_headers + client_proto_sources

inc = include_directories('src/xlib', 'src/raster', 'src/wayland', 'src/xft')

raster_sources = files('src/raster/raster_cairo.c')
wayland_sources = files('src/wayland/wl.c', 'src/wayland/surface.c',
                        'src/wayland/decor.c', 'src/wayland/clipboard.c',
                        'src/wayland/wakeup.c')
xlib_sources = files(
  'src/xlib/aliases.c', 'src/xlib/atom.c', 'src/xlib/cde.c', 'src/xlib/color.c',
  'src/xlib/compat.c', 'src/xlib/context.c', 'src/xlib/cursor.c',
  'src/xlib/display.c', 'src/xlib/drawing.c', 'src/xlib/event.c',
  'src/xlib/extension.c', 'src/xlib/font.c', 'src/xlib/geometry.c',
  'src/xlib/image.c', 'src/xlib/input.c', 'src/xlib/keyboard.c', 'src/xlib/keymap.c',
  'src/xlib/region.c', 'src/xlib/resource.c', 'src/xlib/selection.c',
  'src/xlib/window.c', 'src/xlib/xim.c', 'src/xlib/xi2.c', 'src/xlib/xkb.c',
  'src/xlib/xmb.c', 'src/xlib/xtcompat.c', 'src/xlib/xlibint.c',
  'src/xlib/xresources.c', 'src/xlib/xftbridge.c', 'src/xlib/render.c',
  'src/xlib/xshape.c', 'src/xlib/broker.c', 'src/xlib/smprops.c',
  'src/xlib/dnd.c', 'src/xlib/xsettings.c', 'src/xlib/fdio.c',
  'src/xlib/xdnd.c', 'src/xlib/xfixes.c', 'src/xlib/xsync.c',
  'src/xlib/xdamage.c', 'src/xlib/session.c', 'src/xlib/xinerama.c',
  'src/xlib/util.c', 'src/xlib/layout.c')

libx11_deps = [x_headers, wl_dep, wcursor_dep, xkb_dep, cairo_dep, ft_dep, fc_dep,
               pixman_dep, threads_dep, m_dep]
libx11_map = files('src/xlib/libX11.map')
libx11_map_arg = '-Wl,--version-script=' + (meson.current_source_dir() / 'src/xlib/libX11.map')

# Installed as libX11.so.6 so that -lX11, dlopen("libX11.so.6") and the
# transitive dependency of libXext/libXrender/libcairo all resolve to us.
libx11 = shared_library('X11',
  raster_sources, wayland_sources, xlib_sources, client_protos,
  include_directories: inc,
  dependencies: libx11_deps,
  gnu_symbol_visibility: 'hidden',
  link_args: cc.get_supported_link_arguments(['-Wl,-Bsymbolic-functions']) + [libx11_map_arg],
  link_depends: libx11_map,
  version: '6.0.0',
  soversion: '6',
  install: true)

pkg = import('pkgconfig')
# The .pc versions are what consumers' configure scripts compare against.
# Xlib's real ABI/version is 1.x; many builds require `x11` and check nothing
# more, but reporting the project version (0.1.0) misleads version-gated checks
# and tools that display it.  Report the Xlib version we are ABI-compatible
# with.
pkg.generate(libx11,
  name: 'x11',
  filebase: 'x11',
  version: '1.8.13',
  description: 'Xlib API implemented on Wayland (Motif/Wayland)')

# An Xft built on the shim's own raster/font path.  There is no Render
# extension, and none is needed: the shim already rasterises text with
# FreeType/fontconfig/cairo, so libXft.so.2 here draws through the mw_xft_*
# bridge instead of uploading glyphs to a server.  Installed next to libX11 so
# that -lXft resolves to it.
libxft = shared_library('Xft',
  'src/xft/xft.c',
  include_directories: inc,
  dependencies: [x_headers, fc_dep, ft_dep, cairo_dep, xrender_dep, m_dep],
  link_with: libx11,
  gnu_symbol_visibility: 'hidden',
  version: '2.0.0',
  soversion: '2',
  install: true)

# libXft's real version line is 2.3.x; GTK2 requires `xft >= 2.0.0`, so a
# .pc version of 0.1.0 (the project version) fails its configure outright.
pkg.generate(libxft,
  name: 'xft',
  filebase: 'xft',
  version: '2.3.6',
  description: 'Xft over the Motif/Wayland raster font path',
  requires: 'x11')

# RandR lives in its own library, as in Xorg.  We advertise 1.4 (the single
# monitor covers the wl_output; XRRGetOutputInfo reports its physical size, so
# GDK derives a real DPI).  Installing libXrandr.so.2 here shadows the host's
# -- the same soname -- so GTK2/GDK use this facade instead of issuing RandR
# wire requests that we do not implement (which made XRRQueryVersion return 0
# and left GDK without monitor millimetres).
libxrandr = shared_library('Xrandr',
  'src/xrandr/xrandr.c',
  include_directories: inc,
  dependencies: [x_headers, m_dep],
  link_with: libx11,
  gnu_symbol_visibility: 'hidden',
  version: '2.0.2',
  soversion: '2',
  install: true)

pkg.generate(libxrandr,
  name: 'xrandr',
  filebase: 'xrandr',
  version: '1.4.0',
  description: 'X Resize and Rotate (RandR 1.4) over Wayland',
  requires: 'x11')

# libXfixes: GDK uses XFixes for clipboard owner-change notifications,
# regions and cursor changes.  Shadowing the host's libXfixes.so.3 (same
# soname) keeps GDK from sending XFixes protocol we do not speak; the work is
# in src/xlib/xfixes.c.
libxfixes = shared_library('Xfixes',
  'src/xfixes/xfixes.c',
  include_directories: inc,
  dependencies: x_headers,
  link_with: libx11,
  gnu_symbol_visibility: 'hidden',
  version: '3.1.0',
  soversion: '3',
  install: true)

pkg.generate(libxfixes,
  name: 'xfixes',
  filebase: 'xfixes',
  version: '6.0.2',
  description: 'XFixes over the Motif/Wayland shim',
  requires: 'x11')

# libXcursor: GDK loads themed cursors through it.  Named/shape lookups become
# Wayland cursor-theme lookups and image cursors become ARGB Wayland cursor
# buffers (src/xlib/cursor.c).
libxcursor = shared_library('Xcursor',
  'src/xcursor/xcursor.c',
  include_directories: inc,
  dependencies: x_headers,
  link_with: libx11,
  gnu_symbol_visibility: 'hidden',
  version: '1.2.3',
  soversion: '1',
  install: true)

pkg.generate(libxcursor,
  name: 'xcursor',
  filebase: 'xcursor',
  version: '1.2.3',
  description: 'X cursor loading over the Motif/Wayland shim',
  requires: 'x11')

# libXext: carries extutil (used by libXi/libXtst/libXv/... to find their
# display) plus SHAPE/MIT-SHM/Sync.  Shadowing the host's libXext.so.6 routes
# GDK's SHM/Sync calls to us.  XShape* lives here, as in Xorg, over the window
# shape state in libX11 (src/xlib/xshape.c).
libxext = shared_library('Xext',
  'src/xext/xext.c',
  include_directories: inc,
  dependencies: x_headers,
  link_with: libx11,
  gnu_symbol_visibility: 'hidden',
  version: '6.4.0',
  soversion: '6',
  install: true)

pkg.generate(libxext,
  name: 'xext',
  filebase: 'xext',
  version: '1.3.7',
  description: 'X extensions (SHAPE/SHM/Sync, extutil) over the Motif/Wayland shim',
  requires: 'x11')

# libXdamage / libXcomposite: GDK's composited-window path.  The shim owns
# _NET_WM_CM_S0 and exposes a depth-32 ARGB visual, so GTK requests RGBA
# windows; redirect is a no-op (the Wayland compositor does the compositing)
# and DAMAGE objects live in libX11 (src/xlib/xdamage.c).
libxdamage = shared_library('Xdamage',
  'src/xdamage/xdamage.c',
  include_directories: inc,
  dependencies: x_headers,
  link_with: libx11,
  gnu_symbol_visibility: 'hidden',
  version: '1.1.7',
  soversion: '1',
  install: true)

pkg.generate(libxdamage,
  name: 'xdamage',
  filebase: 'xdamage',
  version: '1.1.7',
  description: 'X Damage over the Motif/Wayland shim',
  requires: 'x11')

libxcomposite = shared_library('Xcomposite',
  'src/xcomposite/xcomposite.c',
  include_directories: inc,
  dependencies: x_headers,
  link_with: libx11,
  gnu_symbol_visibility: 'hidden',
  version: '1.0.0',
  soversion: '1',
  install: true)

pkg.generate(libxcomposite,
  name: 'xcomposite',
  filebase: 'xcomposite',
  version: '0.4.7',
  description: 'X Composite over the Motif/Wayland shim',
  requires: 'x11')

# libXinerama: the pre-RandR multi-monitor extension.  Reports the Wayland
# output(s) as Xinerama screens (src/xlib/xinerama.c).
libxinerama = shared_library('Xinerama',
  'src/xinerama/xinerama.c',
  include_directories: inc,
  dependencies: x_headers,
  link_with: libx11,
  gnu_symbol_visibility: 'hidden',
  version: '1.1.6',
  soversion: '1',
  install: true)

pkg.generate(libxinerama,
  name: 'xinerama',
  filebase: 'xinerama',
  version: '1.1.6',
  description: 'Xinerama monitor geometry over the Motif/Wayland shim',
  requires: 'x11')

# libX11-xcb: XCB-based toolkits call XGetXCBConnection to reach the server's
# MIT-SHM extension through XCB (Firefox's nsShmImage).  The shim has no XCB
# transport, so XGetXCBConnection returns a libxcb error-state connection and
# such probes see the extension as absent, falling back to XPutImage.  The
# same soname as Xorg's library lets it shadow the host one at run time.
libx11xcb = shared_library('X11-xcb',
  'src/x11xcb/x11xcb.c',
  include_directories: inc,
  dependencies: [x_headers, xcb_dep],
  link_with: libx11,
  gnu_symbol_visibility: 'hidden',
  version: '1.0.0',
  soversion: '1',
  install: true)

pkg.generate(libx11xcb,
  name: 'x11-xcb',
  filebase: 'x11-xcb',
  version: '1.8.13',
  description: 'Xlib/XCB glue for the Motif/Wayland Xlib shim',
  requires: 'x11')

# ---------------------------------------------------------------- tests/tools

if get_option('tests')
  test_draw = executable('test_draw', 'tests/test_draw.c',
    include_directories: inc,
    dependencies: [wl_dep],
    link_with: libx11,
    install: false)

  # Registered at the end of the file, once the headless compositor exists.
  test_core = executable('test_core', 'tests/test_core.c',
    include_directories: inc, link_with: [libx11, libxext])

  # Render through the real libXrender request encoders.
  test_render = executable('test_render', 'tests/test_render.c',
    include_directories: inc,
    dependencies: [xrender_dep],
    link_with: libx11)

  # A shared selection carried between two shim processes by the broker.
  test_broker = executable('test_broker', 'tests/test_broker.c',
    include_directories: inc,
    link_with: libx11)

  # The libXext/libXfixes/libXdamage/libX11-xcb facades through their public APIs.
  test_ext = executable('test_ext', 'tests/test_ext.c',
    include_directories: inc,
    dependencies: [xcb_dep],
    link_with: [libx11, libxext, libxfixes, libxdamage, libx11xcb])

  # White-box tests of the event queue, window tree, keymap and wire helpers.
  # Links libx11's objects directly so internal mw_* symbols stay hidden in
  # libX11.so.6.
  test_internal = executable('test_internal', 'tests/test_internal.c',
    client_proto_headers,
    objects: libx11.extract_all_objects(recursive: true),
    include_directories: inc,
    dependencies: libx11_deps)

  # Regression tests for the security fixes (malformed requests, hostile
  # properties, out-of-range arguments, object lifetimes).
  test_security = executable('test_security',
    ['tests/test_security.c', 'src/x11xcb/x11xcb.c'],
    client_proto_headers,
    objects: libx11.extract_all_objects(recursive: true),
    include_directories: inc,
    dependencies: libx11_deps + [xrender_dep, xcb_dep])

  # Motif-free reproduction of the menu item-selection path: override-redirect
  # popup + XGrabPointer(owner_events=True) + item child windows.  Driven by
  # tests/popup.input against the headless compositor.
  executable('test_popup', 'tests/test_popup.c',
    include_directories: inc,
    dependencies: [wl_dep],
    link_with: libx11,
    install: false)

  # XIM bridge: an input context that receives a scripted preedit and commit
  # from the headless compositor's text-input server (tests/test_xim.c).
  executable('test_xim', 'tests/test_xim.c',
    include_directories: inc,
    dependencies: [wl_dep],
    link_with: libx11,
    install: false)

  # Colours, bitmap files, text properties, input-context values.
  test_xutil = executable('test_xutil', 'tests/test_xutil.c',
    include_directories: inc, link_with: libx11, install: false)
  # libXext beyond SHM/Sync: XShape, extutil, GE, obsolete extensions.
  test_xext_compat = executable('test_xext_compat', 'tests/test_xext_compat.c',
    include_directories: inc, dependencies: x_headers,
    link_with: [libx11, libxext], install: false)
  # The libXrandr facade.
  test_xrandr = executable('test_xrandr', 'tests/test_xrandr.c',
    include_directories: inc, dependencies: x_headers,
    link_with: [libx11, libxrandr], install: false)
  # Xcursor files and themes, XLFD parsing, font lists, XftDrawChange.
  test_xcursor_xft = executable('test_xcursor_xft', 'tests/test_xcursor_xft.c',
    include_directories: inc, dependencies: [x_headers, fc_dep, ft_dep],
    link_with: [libx11, libxcursor, libxft], install: false)

  # Format-32 property semantics (long array) and mask-based event selection.
  test_props = executable('test_props', 'tests/test_props.c',
    include_directories: inc,
    dependencies: [wl_dep],
    link_with: libx11,
    install: false)

  # Clipboard bridge tests: an X client and a plain Wayland peer, run against
  # the same headless compositor (tests/integration/clipboard.sh).
  executable('clip_x', 'tests/clip_x.c',
    include_directories: inc,
    dependencies: [wl_dep],
    link_with: libx11,
    install: false)

  executable('clip_wl', 'tests/clip_wl.c', client_protos,
    include_directories: inc,
    dependencies: [wl_dep],
    install: false)

  # X XDND drop target for the XDND bridge test.
  executable('xdnd_target_x', 'tests/xdnd_target_x.c',
    include_directories: inc,
    link_with: libx11,
    install: false)

  # XFIXES / Xcursor facades: selection-owner notification + themed cursors.
  test_xfixes = executable('test_xfixes', 'tests/test_xfixes.c',
    include_directories: inc,
    dependencies: [wl_dep],
    link_with: [libx11, libxext, libxfixes, libxcursor],
    install: false)

  # libXext facade: MIT-SHM blit, Sync, and XShape via libX11.
  executable('test_xext', 'tests/test_xext.c',
    include_directories: inc,
    dependencies: [wl_dep],
    link_with: [libx11, libxext],
    install: false)

  # Compositing path: depth-32 ARGB visual, _NET_WM_CM_S0, XComposite/XDamage.
  executable('test_composite', 'tests/test_composite.c',
    include_directories: inc,
    dependencies: [wl_dep, dependency('xrender')],
    link_with: [libx11, libxcomposite, libxdamage],
    install: false)

  # XInput2 touch: device classes from the Wayland seat, XI_Touch* events.
  executable('test_xi2_touch', 'tests/test_xi2_touch.c',
    include_directories: inc,
    dependencies: [wl_dep, dependency('xi')],
    link_with: [libx11],
    install: false)

  # X11 session protocol: WM_SAVE_YOURSELF / WM_DELETE_WINDOW relayed.
  executable('test_session', 'tests/test_session.c',
    include_directories: inc,
    dependencies: [wl_dep],
    link_with: [libx11],
    install: false)

  # XEmbed primitives (same-process): reparent + ReparentNotify + _XEMBED message.
  executable('test_xembed', 'tests/test_xembed.c',
    include_directories: inc,
    dependencies: [wl_dep],
    link_with: [libx11],
    install: false)

  # Xft Render-level entry points draw through a Picture.
  executable('test_xftrender', 'tests/test_xftrender.c',
    include_directories: inc,
    dependencies: [wl_dep, dependency('xrender'), dependency('xft')],
    link_with: [libx11, libxft],
    install: false)

  # Xinerama monitors from the Wayland output.
  executable('test_xinerama', 'tests/test_xinerama.c',
    include_directories: inc,
    dependencies: [wl_dep],
    link_with: [libx11, libxinerama],
    install: false)

  # XI2 pointer/keyboard events from Wayland input.
  executable('test_xi2_events', 'tests/test_xi2_events.c',
    include_directories: inc,
    dependencies: [wl_dep, dependency('xi')],
    link_with: [libx11],
    install: false)

  # Clip masks, a transformed masked composite, Xft Render-level glyphs, and
  # XIGetSelectedEvents.
  executable('test_render_extra', 'tests/test_render_extra.c',
    include_directories: inc,
    dependencies: [wl_dep, xrender_dep, dependency('xft'), dependency('xi')],
    link_with: [libx11, libxft],
    install: false)

  # X XDND drag source (owns XdndSelection) for the X->Wayland XDND path.
  executable('xdnd_source_x', 'tests/xdnd_source_x.c',
    include_directories: inc,
    link_with: libx11,
    install: false)

  # Wayland drop target for the X->Wayland XDND path: maps a toplevel, accepts
  # the drag and receives the data the X source serves through the shim.
  executable('dnd_target_wl', 'tests/dnd_target_wl.c', client_protos,
    include_directories: inc,
    dependencies: [wl_dep],
    install: false)

  # Driven by input scripts in tests/integration/input.sh.
  executable('test_wheel', 'tests/test_wheel.c',
    include_directories: inc, link_with: libx11, install: false)
  executable('test_repeat', 'tests/test_repeat.c',
    include_directories: inc, link_with: libx11, install: false)
  executable('test_xft', 'tests/test_xft.c',
    include_directories: inc,
    dependencies: [xrender_dep, dependency('xft')],
    link_with: [libx11, libxft],
    install: false)
endif

if get_option('tools')
  server_proto_specs = [
    ['xdg-shell', xdg_xml,
     'xdg-shell-server.h', 'xdg-shell-protocol-server.c'],
    ['xdg-decoration', deco_xml,
     'xdg-decoration-server.h', 'xdg-decoration-protocol-server.c'],
    ['viewporter', viewp_xml,
     'viewporter-server.h', 'viewporter-protocol-server.c'],
    ['text-input', textinput_xml,
     'text-input-unstable-v3-server-protocol.h', 'text-input-protocol-server.c'],
    ['primary-selection', primary_xml,
     'primary-selection-unstable-v1-server-protocol.h', 'primary-selection-protocol-server.c'],
    # wp_pointer_warp_v1, xdg-activation-v1, and vendored ext-input-observation-v1.
    ['pointer-warp', warp_xml,
     'pointer-warp-v1-server.h', 'pointer-warp-v1-protocol-server.c'],
    ['xdg-activation', activation_xml,
     'xdg-activation-v1-server-protocol.h', 'xdg-activation-v1-protocol.c'],
    ['input-observation', observation_xml,
     'ext-input-observation-v1-server-protocol.h', 'ext-input-observation-v1-protocol-server.c'],
  ]
  server_protos = []
  foreach p : server_proto_specs
    server_protos += custom_target(p[0] + '-server-header',
      input: p[1], output: p[2],
      command: [wl_scan, 'server-header', '@INPUT@', '@OUTPUT@'])
    server_protos += custom_target(p[0] + '-server-code',
      input: p[1], output: p[3],
      command: [wl_scan, 'private-code', '@INPUT@', '@OUTPUT@'])
  endforeach
  wl_server_dep = dependency('wayland-server')
  headless_compositor = executable('headless-compositor',
    ['tools/headless-compositor.c', 'tools/hc_capture.c', 'tools/hc_extras.c',
     'tools/hc_data_device.c', 'tools/hc_script.c'], server_protos,
    include_directories: inc,
    dependencies: [wl_server_dep, xkb_dep, dependency('libpng')],
    install: false)

  # Relay an X session command ("save"/"close") to every shim process.
  executable('mw-session', 'tools/mw-session.c', install: false)
endif

# Test suites (meson test --suite NAME):
#   unit         the C test programs, each against a private headless
#                compositor (not whatever WAYLAND_DISPLAY names); TAP output
#   integration  scenarios with input scripts, pixel checks and Wayland peers
#                (tests/integration/*.sh); some need Python 3 with Pillow
#   motif, nedit, clients
#                real Motif programs, NEdit and X clients; skipped unless
#                MW_APPS_PREFIX / MW_SRC point at them (scripts/run-tests.sh)
#   abi          the exported symbols match tests/abi/*.symbols
if get_option('tests')
  if get_option('tools')
    with_compositor = find_program('tests/with-compositor.sh')
    foreach t : [['unit', test_core, 30], ['internal', test_internal, 30],
                 ['security', test_security, 60], ['render', test_render, 30],
                 ['ext', test_ext, 30], ['props', test_props, 30],
                 ['xutil', test_xutil, 30], ['xrandr', test_xrandr, 30],
                 ['xext-compat', test_xext_compat, 30],
                 ['xfixes-api', test_xfixes, 30],
                 ['xcursor-xft', test_xcursor_xft, 30]]
      test(t[0], with_compositor, args: [headless_compositor, t[1]],
        protocol: 'tap', suite: 'unit', timeout: t[2])
    endforeach
    test('broker', with_compositor, args: [headless_compositor, test_broker],
      suite: 'unit', timeout: 60)
    subdir('tests/integration')
  else
    test('unit', test_core, env: ['WAYLAND_DISPLAY=mw-no-such-display'],
      protocol: 'tap', suite: 'unit')
  endif
  subdir('tests/abi')
endif
