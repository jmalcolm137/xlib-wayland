# The exported symbols of every installed library, checked against the
# committed lists here (see check-exports.sh).
check_exports = find_program('check-exports.sh')
check_xorg = find_program('check-xorg.sh')
foreach l : [['X11', libx11], ['Xft', libxft], ['Xrandr', libxrandr],
             ['Xfixes', libxfixes], ['Xcursor', libxcursor], ['Xext', libxext],
             ['Xdamage', libxdamage], ['Xcomposite', libxcomposite],
             ['Xinerama', libxinerama], ['X11-xcb', libx11xcb]]
  test('exports-' + l[0], check_exports,
    args: [l[1], meson.current_source_dir() / 'lib' + l[0] + '.symbols'],
    suite: 'abi')
  # ... and against Xorg's library of the same name (see xorg/README).
  test('xorg-' + l[0], check_xorg,
    args: [l[1], meson.current_source_dir() / 'xorg' / 'lib' + l[0] + '.symbols',
           meson.current_source_dir() / 'xorg' / 'lib' + l[0] + '.gaps'],
    suite: 'abi')
endforeach
